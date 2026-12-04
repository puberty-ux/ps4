/*
 * Nova Vault - background music player (FFmpeg decode -> sceAudioOut).
 * Plays MP3, FLAC, M4A/AAC, OGG/Opus/Vorbis, WAV, AC3, WMA ... in its own
 * thread, so the music keeps going while the rest of the app is used.
 * The play list is a queue: songs can be added, moved and removed while
 * it plays, and it can be saved as a Library folder.
 *
 * Threading: the decode thread reads the queue (tracks, track_count, cur)
 * only while holding 'lock'; the UI thread changes them only while holding
 * it. Requests from the UI (skip_to, stop_req, seek_by, paused) are single
 * ints the decode thread polls.
 *
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <pthread.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <orbis/libkernel.h>
#include <orbis/AudioOut.h>
#include <orbis/UserService.h>

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libavutil/log.h>

#include <SDL2/SDL.h>
#include <mini18n.h>
#include "saves.h"
#include "nova.h"

#define RATE        48000
#define GRAIN       256
#define MAX_TRACKS  1024

static char  queue_title[512];       /* shown as "playing from" */
static int   shuffle = 0;
static int   repeat_mode = NV_REPEAT_OFF;
static char* tracks[MAX_TRACKS];
static int   track_count = 0;

static volatile int cur = -1;        /* index of the loaded track, -1 = none */
static volatile int paused = 0;
static volatile int skip_to = -1;    /* track change request */
static volatile double seek_by = 0;  /* seconds, request */
static volatile double pos_s = 0, dur_s = 0;
static volatile int quit = 0;
static volatile int stop_req = 0;    /* stop request */
static volatile double seek_open = 0; /* start position of the next track opened */
static volatile int gain_q15 = 32768; /* software volume, 32768 = 100 % */
static int bgm_list_dirty = 0;       /* the in-game plugin needs the new list */
static int cfg_dirty = 0;            /* volume / repeat changed: save nova.cfg soon */
static uint32_t cfg_changed = 0;

static pthread_t thread;
static volatile int thread_up = 0;
static int audio_port = -1;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static char err_text[128] = "";
static volatile unsigned err_serial = 0;   /* counts failures, so the UI can tell about each one */

static const char* audio_ext[] = { ".mp3", ".flac", ".m4a", ".aac", ".ogg", ".oga", ".opus", ".wav", ".ac3", ".wma", ".mka", ".mp2", NULL };

int nv_is_audio_file(const char* name)
{
	const char* dot = strrchr(name, '.');
	if (!dot) return 0;
	for (int i = 0; audio_ext[i]; i++)
		if (strcasecmp(dot, audio_ext[i]) == 0)
			return 1;
	return 0;
}

int nv_is_video_file(const char* name)
{
	static const char* v[] = { ".mkv", ".mp4", ".m4v", ".avi", ".mov", ".webm", ".flv", ".ts", ".m2ts", ".mts", ".mpg", ".mpeg", ".vob", ".wmv", ".asf", ".3gp", ".ogv", NULL };
	const char* dot = strrchr(name, '.');
	if (!dot) return 0;
	for (int i = 0; v[i]; i++)
		if (strcasecmp(dot, v[i]) == 0)
			return 1;
	return 0;
}

static int _cmp(const void* a, const void* b)
{
	return strcasecmp(*(char* const*) a, *(char* const*) b);
}

static const char* _base(const char* p)
{
	const char* b = strrchr(p, '/');
	return b ? b + 1 : p;
}

/* volume 0..100 -> Q15 gain on a squared curve (sounds even to the ear) */
static void _apply_volume(int v)
{
	if (v < 0) v = 0;
	if (v > 100) v = 100;
	gain_q15 = (v * v * 32768) / 10000;
}

/* the track that follows 'from' when a song ends by itself (lock held) */
static int _auto_next(int from)
{
	if (track_count <= 0)
		return -1;
	if (repeat_mode == NV_REPEAT_ONE && from >= 0 && from < track_count)
		return from;
	if (shuffle && track_count > 1)
	{
		int n;
		do n = rand() % track_count; while (n == from);
		return n;
	}
	if (from + 1 < track_count)
		return from + 1;
	return repeat_mode == NV_REPEAT_ALL ? 0 : -1;
}

/* the track for the Next button: always moves on, wraps at the end (lock held) */
static int _manual_next(int from)
{
	if (track_count <= 0)
		return -1;
	if (shuffle && track_count > 1)
	{
		int n;
		do n = rand() % track_count; while (n == from);
		return n;
	}
	return (from + 1) % track_count;
}

/* ---------------------------------------------------------------- */
/*  FFmpeg logging                                                  */
/*                                                                  */
/*  FFmpeg's default logger prints to the console from the decode   */
/*  thread. Nova sends only real errors to its own log instead      */
/*  (the video player installs its own logger while a video plays,  */
/*  nova_video.c puts this one back afterwards).                    */
/* ---------------------------------------------------------------- */

void nv_av_log(void* avcl, int level, const char* fmt, va_list vl)
{
	char line[256];
	(void) avcl;
	if (level > AV_LOG_ERROR)
		return;
	vsnprintf(line, sizeof(line), fmt, vl);
	line[strcspn(line, "\r\n")] = 0;
	LOG("ffmpeg: %s", line);
}

/* ---------------------------------------------------------------- */
/*  Output: two buffers taking turns                                */
/*                                                                  */
/*  sceAudioOutOutput() returns when the PREVIOUS buffer has been   */
/*  played and keeps reading the one just passed. That buffer must  */
/*  stay untouched until the next call, so two buffers alternate.   */
/* ---------------------------------------------------------------- */

static int16_t out_buf[2][GRAIN * 2];
static int out_turn = 0;

static void _output(const int16_t* pcm, int frames)
{
	int16_t* o = out_buf[out_turn];
	int g = gain_q15;

	out_turn ^= 1;
	if (frames > GRAIN) frames = GRAIN;
	for (int i = 0; i < frames * 2; i++)
		o[i] = (g == 32768) ? pcm[i] : (int16_t)(((int32_t) pcm[i] * g) >> 15);
	if (frames < GRAIN)
		memset(o + frames * 2, 0, (size_t)(GRAIN - frames) * 4);

	if (audio_port > 0)
		sceAudioOutOutput(audio_port, o);
	else
		sceKernelUsleep(GRAIN * 1000000 / RATE);
}

/* fills err_text with a reason a person can act on */
static void _fail(const char* why)
{
	snprintf(err_text, sizeof(err_text), "%s", why);
}

/* the converter turns whatever the decoder produces into 48 kHz stereo
 * 16-bit. It is set up from each decoded frame (not from what FFmpeg
 * guessed before decoding) and rebuilt when a frame looks different. */
typedef struct
{
	SwrContext* swr;
	int fmt, rate;
	AVChannelLayout layout;
} conv_t;

static int _conv_ready(conv_t* c, const AVFrame* f)
{
	if (c->swr && c->fmt == f->format && c->rate == f->sample_rate && !av_channel_layout_compare(&c->layout, &f->ch_layout))
		return 1;

	swr_free(&c->swr);
	av_channel_layout_uninit(&c->layout);

	AVChannelLayout in, stereo = AV_CHANNEL_LAYOUT_STEREO;
	if (f->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC || av_channel_layout_check(&f->ch_layout) == 0)
		av_channel_layout_default(&in, f->ch_layout.nb_channels);       /* "N channels, order unknown" */
	else if (av_channel_layout_copy(&in, &f->ch_layout) < 0)
		return 0;

	int ok = swr_alloc_set_opts2(&c->swr, &stereo, AV_SAMPLE_FMT_S16, RATE, &in, f->format, f->sample_rate, 0, NULL) >= 0 &&
		swr_init(c->swr) >= 0;
	av_channel_layout_uninit(&in);
	if (!ok)
	{
		swr_free(&c->swr);
		return 0;
	}

	c->fmt = f->format;
	c->rate = f->sample_rate;
	av_channel_layout_copy(&c->layout, &f->ch_layout);
	return 1;
}

/* a decoded frame the converter can safely read */
static int _frame_ok(const AVFrame* f)
{
	int ch = f->ch_layout.nb_channels;
	if (f->nb_samples <= 0 || ch <= 0 || ch > 32 || f->sample_rate < 4000 || f->sample_rate > 768000 || f->format < 0)
		return 0;
	if (!f->extended_data || !f->extended_data[0])
		return 0;
	if (av_sample_fmt_is_planar(f->format))
		for (int c = 0; c < ch; c++)
			if (!f->extended_data[c])
				return 0;
	return 1;
}

/* plays one file; returns 1 when it played, -1 when it couldn't be opened, 0 when quitting */
static int _play_file(const char* path)
{
	AVFormatContext* fmt = NULL;
	AVCodecContext* dec = NULL;
	conv_t conv;
	AVPacket* pkt = NULL;
	AVFrame* frm = NULL;
	int16_t* pcm = NULL;
	int pcm_cap = 0, pcm_len = 0;   /* in stereo frames */
	int aidx, ret = -1, got_sound = 0;
	struct stat st;

	memset(&conv, 0, sizeof(conv));
	pos_s = 0;
	dur_s = 0;
	av_log_set_callback(nv_av_log);

	/* simple checks first: a clear message instead of a crash deep in a decoder */
	nv_crumb("music: check %s", _base(path));
	if (stat(path, &st) != 0)
	{
		_fail(strncmp(path, "/mnt/usb", 8) == 0 ? "The file isn't there (is the USB drive plugged in?)" : "The file isn't there anymore");
		goto done;
	}
	if (S_ISDIR(st.st_mode) || st.st_size < 128)
	{
		_fail("This file is empty or damaged");
		goto done;
	}
	if (!nv_is_audio_file(path))
	{
		_fail("This isn't a music file Nova can play");
		goto done;
	}

	pkt = av_packet_alloc();
	frm = av_frame_alloc();
	if (!pkt || !frm)
	{
		_fail("Not enough memory to play this");
		goto done;
	}

	nv_crumb("music: open");
	if (avformat_open_input(&fmt, path, NULL, NULL) < 0)
	{
		_fail("Can't open this file (damaged or not really music)");
		goto done;
	}

	/* album pictures and other extra streams are never read or decoded */
	aidx = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
	for (unsigned i = 0; i < fmt->nb_streams; i++)
		if ((int) i != aidx || (fmt->streams[i]->disposition & AV_DISPOSITION_ATTACHED_PIC))
			fmt->streams[i]->discard = AVDISCARD_ALL;

	/* a short look at the start is enough for audio */
	fmt->probesize = 2 * 1024 * 1024;
	fmt->max_analyze_duration = 3 * AV_TIME_BASE;
	nv_crumb("music: probe");
	if (avformat_find_stream_info(fmt, NULL) < 0 && aidx < 0)
	{
		_fail("Can't read this file's format");
		goto done;
	}
	if (aidx < 0)
	{
		aidx = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
		if (aidx >= 0)
			fmt->streams[aidx]->discard = AVDISCARD_DEFAULT;
	}
	if (aidx < 0)
	{
		_fail("No sound in this file");
		goto done;
	}

	nv_crumb("music: decoder %s", avcodec_get_name(fmt->streams[aidx]->codecpar->codec_id));
	const AVCodec* codec = avcodec_find_decoder(fmt->streams[aidx]->codecpar->codec_id);
	if (!codec)
	{
		snprintf(err_text, sizeof(err_text), "This audio format (%s) isn't supported", avcodec_get_name(fmt->streams[aidx]->codecpar->codec_id));
		goto done;
	}
	dec = avcodec_alloc_context3(codec);
	if (!dec || avcodec_parameters_to_context(dec, fmt->streams[aidx]->codecpar) < 0)
	{
		_fail("Can't prepare the decoder");
		goto done;
	}
	dec->thread_count = 1;                       /* music needs no decoder threads */
	dec->pkt_timebase = fmt->streams[aidx]->time_base;
	if (avcodec_open2(dec, codec, NULL) < 0)
	{
		_fail("This audio can't be decoded");
		goto done;
	}

	err_text[0] = 0;
	ret = 1;
	if (fmt->duration > 0)
		dur_s = fmt->duration / (double) AV_TIME_BASE;

	/* continue where the game plugin (or a saved position) left off */
	if (seek_open > 1)
	{
		if (av_seek_frame(fmt, -1, (int64_t)(seek_open * AV_TIME_BASE), AVSEEK_FLAG_BACKWARD) >= 0)
			pos_s = seek_open;
	}
	seek_open = 0;

	AVRational tb = fmt->streams[aidx]->time_base;
	nv_crumb("music: playing");

	while (!quit)
	{
		if (skip_to >= 0 || stop_req)
			break;

		if (seek_by != 0)
		{
			double target = pos_s + seek_by;
			seek_by = 0;
			if (target < 0) target = 0;
			if (dur_s > 0 && target > dur_s - 1) target = dur_s - 1;
			if (av_seek_frame(fmt, -1, (int64_t)(target * AV_TIME_BASE), AVSEEK_FLAG_BACKWARD) >= 0)
			{
				avcodec_flush_buffers(dec);
				pcm_len = 0;
				pos_s = target;
			}
		}

		if (paused)
		{
			sceKernelUsleep(20000);
			continue;
		}

		/* play whole grains first */
		if (pcm_len >= GRAIN)
		{
			_output(pcm, GRAIN);
			memmove(pcm, pcm + GRAIN * 2, (size_t)(pcm_len - GRAIN) * 4);
			pcm_len -= GRAIN;
			pos_s += (double) GRAIN / RATE;
			continue;
		}

		int rr = av_read_frame(fmt, pkt);
		if (rr < 0)
		{
			/* end of file: play what's left, padded with silence */
			if (pcm_len > 0)
				_output(pcm, pcm_len);
			pcm_len = 0;
			if (!got_sound && rr != AVERROR_EOF)
				_fail("Reading this file failed");
			break;
		}

		if (pkt->stream_index == aidx && avcodec_send_packet(dec, pkt) >= 0)
		{
			while (avcodec_receive_frame(dec, frm) >= 0)
			{
				if (!_frame_ok(frm) || !_conv_ready(&conv, frm))
				{
					av_frame_unref(frm);
					continue;          /* skip a strange frame instead of reading memory that isn't there */
				}

				int max_out = swr_get_out_samples(conv.swr, frm->nb_samples);
				if (max_out <= 0)
				{
					av_frame_unref(frm);
					continue;
				}
				if (pcm_len + max_out > pcm_cap)
				{
					int cap = pcm_len + max_out + 4096;
					int16_t* grown = realloc(pcm, (size_t) cap * 4);
					if (!grown)
					{
						av_frame_unref(frm);
						continue;      /* drop this frame rather than write through NULL */
					}
					pcm = grown;
					pcm_cap = cap;
				}
				uint8_t* dst = (uint8_t*)(pcm + pcm_len * 2);
				int n = swr_convert(conv.swr, &dst, max_out, (const uint8_t**) frm->extended_data, frm->nb_samples);
				if (n > 0)
				{
					pcm_len += n;
					if (!got_sound)
						nv_crumb("music: first sound");
					got_sound = 1;
				}

				if (frm->pts != AV_NOPTS_VALUE && pcm_len < GRAIN * 4)
					pos_s = frm->pts * av_q2d(tb) - (double) pcm_len / RATE;
				av_frame_unref(frm);
			}
		}
		av_packet_unref(pkt);
	}

	if (ret > 0 && !got_sound && !quit && skip_to < 0 && !stop_req)
	{
		/* opened fine but nothing could be decoded */
		if (!err_text[0])
			_fail("This file has no sound Nova can decode");
		ret = -1;
	}
	if (quit)
		ret = 0;

done:
	free(pcm);
	swr_free(&conv.swr);
	av_channel_layout_uninit(&conv.layout);
	avcodec_free_context(&dec);
	avformat_close_input(&fmt);
	av_frame_free(&frm);
	av_packet_free(&pkt);
	if (ret < 0)
	{
		err_serial++;
		LOG("Music: %s (%s)", err_text, path);
		nv_crumb("music: failed (%s)", err_text);
	}
	return ret;
}

static void* _thread(void* arg)
{
	char path[1024];
	int fails = 0;
	(void) arg;

	while (!quit)
	{
		pthread_mutex_lock(&lock);
		if (skip_to >= 0)
		{
			cur = skip_to < track_count ? skip_to : -1;
			skip_to = -1;
			stop_req = 0;
			fails = 0;
		}
		int idx = cur;
		int valid = idx >= 0 && idx < track_count;
		if (valid)
			snprintf(path, sizeof(path), "%s", tracks[idx]);
		pthread_mutex_unlock(&lock);

		if (!valid)
		{
			sceKernelUsleep(50000);
			continue;
		}

		int r = _play_file(path);
		if (r == 0)
			break;

		pthread_mutex_lock(&lock);
		if (stop_req)
		{
			stop_req = 0;
			if (skip_to < 0)
				cur = -1;
		}
		else if (skip_to < 0)
		{
			/* the song ended (or couldn't be opened): go on, but give up
			 * after every song in the list failed once in a row */
			fails = (r < 0) ? fails + 1 : 0;
			if (fails >= track_count || (r < 0 && repeat_mode == NV_REPEAT_ONE))
			{
				cur = -1;
				fails = 0;
			}
			else
				cur = _auto_next(idx);
		}
		pthread_mutex_unlock(&lock);
	}

	thread_up = 0;
	return NULL;
}

static void _open_port(void)
{
	if (audio_port <= 0)
	{
		sceAudioOutInit();
		audio_port = sceAudioOutOpen(ORBIS_USER_SERVICE_USER_ID_SYSTEM, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0,
			GRAIN, RATE, ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
		LOG("Music audio port: %d", audio_port);
	}
	_apply_volume(nv_cfg.music_volume);
	repeat_mode = nv_cfg.music_repeat;
}

static void _ensure_thread(void)
{
	if (!thread_up && track_count)
	{
		quit = 0;
		thread_up = 1;
		if (pthread_create(&thread, NULL, &_thread, NULL) == 0)
			pthread_detach(thread);
		else
			thread_up = 0;
	}
}

/* starts playing track 'start' of the list just built; called with the lock held, releases it */
static void _start_locked(int start)
{
	bgm_list_dirty = 1;
	paused = 0;
	stop_req = 0;
	skip_to = track_count ? start : -1;
	if (!track_count)
		cur = -1;
	pthread_mutex_unlock(&lock);

	_ensure_thread();
}

static void _clear_locked(void)
{
	for (int i = 0; i < track_count; i++)
		free(tracks[i]);
	track_count = 0;
}

int nv_music_play(const char* folder, const char* file)
{
	struct dirent* d;
	DIR* dir;
	char base[512], full[1024];
	size_t fl = strlen(folder);

	_open_port();
	snprintf(base, sizeof(base), "%s%s", folder, (fl && folder[fl - 1] == '/') ? "" : "/");

	pthread_mutex_lock(&lock);
	_clear_locked();
	snprintf(queue_title, sizeof(queue_title), "%s", base);

	if ((dir = opendir(base)) != NULL)
	{
		while ((d = readdir(dir)) != NULL && track_count < MAX_TRACKS)
			if (d->d_name[0] != '.' && nv_is_audio_file(d->d_name))
			{
				snprintf(full, sizeof(full), "%s%s", base, d->d_name);
				char* s = strdup(full);
				if (s) tracks[track_count++] = s;
			}
		closedir(dir);
	}
	qsort(tracks, track_count, sizeof(char*), &_cmp);

	int start = 0;
	for (int i = 0; i < track_count; i++)
		if (file && strcmp(_base(tracks[i]), file) == 0)
			start = i;

	_start_locked(start);
	return track_count;
}

int nv_music_play_list(const char* title, char* const* paths, int count, int start)
{
	_open_port();

	pthread_mutex_lock(&lock);
	_clear_locked();
	snprintf(queue_title, sizeof(queue_title), "%s", title ? title : "");
	for (int i = 0; i < count && track_count < MAX_TRACKS; i++)
		if (paths[i] && nv_is_audio_file(paths[i]))
		{
			char* s = strdup(paths[i]);
			if (s) tracks[track_count++] = s;
		}

	if (start < 0 || start >= track_count) start = 0;
	_start_locked(start);
	return track_count;
}

/* ---------------------------------------------------------------- */
/*  Queue / playlist editing                                        */
/* ---------------------------------------------------------------- */

int nv_music_enqueue(const char* path, int play_next)
{
	if (!path || !nv_is_audio_file(path))
		return 0;

	_open_port();
	pthread_mutex_lock(&lock);

	if (track_count >= MAX_TRACKS)
	{
		pthread_mutex_unlock(&lock);
		return 0;
	}

	if (cur < 0 && skip_to < 0)
	{
		/* nothing playing: the song joins the end of the (stopped) queue and starts */
		char* s = strdup(path);
		if (!s) { pthread_mutex_unlock(&lock); return 0; }
		if (!track_count)
			snprintf(queue_title, sizeof(queue_title), "%s", _("Queue"));
		tracks[track_count++] = s;
		_start_locked(track_count - 1);
		return 2;
	}

	if (track_count >= MAX_TRACKS)
	{
		pthread_mutex_unlock(&lock);
		return 0;
	}

	char* s = strdup(path);
	if (!s)
	{
		pthread_mutex_unlock(&lock);
		return 0;
	}

	int base = skip_to >= 0 ? skip_to : cur;
	int at = play_next ? base + 1 : track_count;
	if (at < 0) at = 0;
	if (at > track_count) at = track_count;

	memmove(&tracks[at + 1], &tracks[at], sizeof(char*) * (track_count - at));
	tracks[at] = s;
	track_count++;
	if (cur >= at) cur++;
	if (skip_to >= at) skip_to++;
	snprintf(queue_title, sizeof(queue_title), "%s", _("Queue"));
	bgm_list_dirty = 1;
	pthread_mutex_unlock(&lock);
	return 1;
}

int nv_music_remove(int i)
{
	pthread_mutex_lock(&lock);
	if (i < 0 || i >= track_count)
	{
		pthread_mutex_unlock(&lock);
		return 0;
	}

	free(tracks[i]);
	memmove(&tracks[i], &tracks[i + 1], sizeof(char*) * (track_count - i - 1));
	track_count--;

	if (skip_to > i) skip_to--;
	else if (skip_to == i) skip_to = (i < track_count) ? i : -1;

	if (cur > i)
		cur--;
	else if (cur == i)
	{
		/* the song that plays was removed: go on with the one now in its place */
		if (i < track_count)
			skip_to = i;
		else
		{
			stop_req = 1;
			skip_to = -1;
		}
	}

	if (!track_count)
	{
		skip_to = -1;
		if (cur >= 0) stop_req = 1;
	}
	bgm_list_dirty = 1;
	pthread_mutex_unlock(&lock);
	return 1;
}

int nv_music_move(int i, int dir)
{
	int j = i + dir;

	pthread_mutex_lock(&lock);
	if (i < 0 || i >= track_count || j < 0 || j >= track_count || dir == 0)
	{
		pthread_mutex_unlock(&lock);
		return i;
	}

	char* t = tracks[i];
	tracks[i] = tracks[j];
	tracks[j] = t;
	if (cur == i) cur = j;
	else if (cur == j) cur = i;
	if (skip_to == i) skip_to = j;
	else if (skip_to == j) skip_to = i;
	bgm_list_dirty = 1;
	pthread_mutex_unlock(&lock);
	return j;
}

void nv_music_clear(void)
{
	pthread_mutex_lock(&lock);
	if (cur >= 0)
		stop_req = 1;
	skip_to = -1;
	paused = 0;
	_clear_locked();
	cur = -1;
	queue_title[0] = 0;
	bgm_list_dirty = 1;
	pthread_mutex_unlock(&lock);
}

int nv_music_save_queue(const char* name)
{
	char* copy[MAX_TRACKS];
	int n = 0;

	int idx = nv_lib_create(LIB_MUSIC, name);
	if (idx < 0)
		return -1;

	pthread_mutex_lock(&lock);
	for (int i = 0; i < track_count; i++)
		if ((copy[n] = strdup(tracks[i])) != NULL)
			n++;
	pthread_mutex_unlock(&lock);

	int added = nv_lib_add_many(LIB_MUSIC, idx, copy, n);
	for (int i = 0; i < n; i++)
		free(copy[i]);
	return added;
}

/* ---------------------------------------------------------------- */
/*  Transport                                                       */
/* ---------------------------------------------------------------- */

void nv_music_set_shuffle(int on) { shuffle = on; }
int  nv_music_shuffle(void)       { return shuffle; }

int nv_music_repeat(void) { return repeat_mode; }

void nv_music_set_repeat(int mode)
{
	if (mode < NV_REPEAT_OFF || mode > NV_REPEAT_ONE)
		mode = NV_REPEAT_OFF;
	repeat_mode = mode;
	nv_cfg.music_repeat = mode;
	cfg_dirty = 1;
	cfg_changed = SDL_GetTicks();
}

int nv_music_volume(void) { return nv_cfg.music_volume; }

void nv_music_set_volume(int v)
{
	if (v < 0) v = 0;
	if (v > 100) v = 100;
	nv_cfg.music_volume = v;
	_apply_volume(v);
	cfg_dirty = 1;
	cfg_changed = SDL_GetTicks();
}

void nv_music_toggle(void)   { if (cur >= 0) paused = !paused; }

/* pauses for something else (a video); playback resumes with nv_music_toggle */
void nv_music_pause(void)    { if (cur >= 0) paused = 1; }

void nv_music_stop(void)
{
	pthread_mutex_lock(&lock);
	skip_to = -1;
	paused = 0;
	if (cur >= 0)
		stop_req = 1;
	pthread_mutex_unlock(&lock);
}

void nv_music_seek(double s) { if (cur >= 0) seek_by += s; }

void nv_music_next(void)
{
	pthread_mutex_lock(&lock);
	if (track_count)
		skip_to = _manual_next(skip_to >= 0 ? skip_to : cur);
	paused = 0;
	pthread_mutex_unlock(&lock);
	_ensure_thread();
}

void nv_music_prev(void)
{
	pthread_mutex_lock(&lock);
	if (track_count)
	{
		int c = cur;
		if (c < 0) skip_to = 0;
		else if (pos_s > 3) skip_to = c;                       /* restart the song */
		else if (c > 0) skip_to = c - 1;
		else skip_to = repeat_mode == NV_REPEAT_ALL ? track_count - 1 : 0;
	}
	paused = 0;
	pthread_mutex_unlock(&lock);
	_ensure_thread();
}

void nv_music_select(int i)
{
	pthread_mutex_lock(&lock);
	if (i >= 0 && i < track_count)
		skip_to = i;
	paused = 0;
	pthread_mutex_unlock(&lock);
	_ensure_thread();
}

/* "loaded" rather than "sound is coming out": true while paused too */
int  nv_music_active(void)        { return cur >= 0 || skip_to >= 0; }
int  nv_music_paused(void)        { return paused; }
int  nv_music_current(void)       { return cur; }
int  nv_music_count(void)         { return track_count; }
/* the strings below belong to the queue: use them right away, on the UI thread */
const char* nv_music_track(int i) { return (i >= 0 && i < track_count) ? _base(tracks[i]) : ""; }
const char* nv_music_path(int i)  { return (i >= 0 && i < track_count) ? tracks[i] : ""; }
const char* nv_music_folder(void) { return queue_title; }
const char* nv_music_error(void)  { return err_text; }
double nv_music_pos(void)         { return pos_s < 0 ? 0 : pos_s; }
double nv_music_len(void)         { return dur_s; }


/* ===================================================================== */
/*  Hand-over with the "Music in games" GoldHEN plugin                    */
/*                                                                        */
/*  Nova writes the playlist and where it is to /data/novavault/bgm.*.   */
/*  When you leave Nova and start a game, the plugin continues from      */
/*  there; when you come back, Nova continues from where the game got.   */
/* ===================================================================== */

#define BGM_STATE APOLLO_PATH "bgm.state"
#define BGM_LIST  APOLLO_PATH "bgm.list"

static unsigned bgm_serial = 0;

static void _bgm_write_list(void)
{
	FILE* f = fopen(BGM_LIST ".tmp", "w");
	if (!f) return;
	pthread_mutex_lock(&lock);
	fprintf(f, "#%s\n", queue_title);
	for (int i = 0; i < track_count; i++)
		fprintf(f, "%s\n", tracks[i]);
	pthread_mutex_unlock(&lock);
	fclose(f);
	rename(BGM_LIST ".tmp", BGM_LIST);
}

static void _bgm_write_state(void)
{
	FILE* f = fopen(BGM_STATE ".tmp", "w");
	if (!f) return;
	bgm_serial++;
	fprintf(f, "serial=%u\nowner=nova\nplaying=%d\nindex=%d\nshuffle=%d\nrepeat=%d\nvolume=%d\npos=%.2f\n",
		bgm_serial, (cur >= 0 && !paused) ? 1 : 0, cur < 0 ? 0 : cur, shuffle, repeat_mode, nv_cfg.game_volume, pos_s < 0 ? 0 : pos_s);
	fclose(f);
	rename(BGM_STATE ".tmp", BGM_STATE);
}

/* the game plugin played on while Nova was in the background: follow it */
static void _bgm_follow(void)
{
	char line[128], owner[8] = "";
	unsigned serial = 0;
	int st_playing = 0, index = 0;
	double pos = 0;

	FILE* f = fopen(BGM_STATE, "r");
	if (!f) return;
	while (fgets(line, sizeof(line), f))
	{
		char* v = strchr(line, '=');
		if (!v) continue;
		*v++ = 0;
		v[strcspn(v, "\r\n")] = 0;
		if (!strcmp(line, "serial")) serial = strtoul(v, NULL, 10);
		else if (!strcmp(line, "owner")) snprintf(owner, sizeof(owner), "%s", v);
		else if (!strcmp(line, "playing")) st_playing = atoi(v);
		else if (!strcmp(line, "index")) index = atoi(v);
		else if (!strcmp(line, "pos")) pos = atof(v);
	}
	fclose(f);

	if (strcmp(owner, "game") || serial == bgm_serial)
		return;
	bgm_serial = serial;

	if (!st_playing)
	{
		if (cur >= 0) paused = 1;
		return;
	}

	/* same playlist (Nova wrote it): jump to the game's song and spot */
	pthread_mutex_lock(&lock);
	if (track_count && index >= 0 && index < track_count)
	{
		seek_open = pos;
		skip_to = index;
		paused = 0;
	}
	pthread_mutex_unlock(&lock);
	_ensure_thread();
}

void nv_music_tick(void)
{
	static uint32_t last_frame = 0, last_write = 0;
	static int last_cur = -2, last_paused = -1, last_shuffle = -1, last_repeat = -1;
	uint32_t now = SDL_GetTicks();
	static unsigned shown_err = 0;

	/* tell about a song that couldn't play (the decode thread only sets the text) */
	if (err_serial != shown_err)
	{
		shown_err = err_serial;
		if (err_text[0])
			nv_music_hud(err_text, 0);
	}

	/* volume / repeat are saved a moment after the last change, not on every press */
	if (cfg_dirty && now - cfg_changed > 1000)
	{
		cfg_dirty = 0;
		nv_config_save();
	}

	/* a big gap between frames: the app was in the background */
	if (last_frame && now - last_frame > 1500 && nv_cfg.game_music)
		_bgm_follow();
	last_frame = now;

	if (!nv_cfg.game_music)
		return;

	if (bgm_list_dirty)
	{
		bgm_list_dirty = 0;
		_bgm_write_list();
		_bgm_write_state();
		last_write = now;
	}

	if (cur != last_cur || paused != last_paused || shuffle != last_shuffle || repeat_mode != last_repeat ||
		(cur >= 0 && !paused && now - last_write > 1000))
	{
		last_cur = cur;
		last_paused = paused;
		last_shuffle = shuffle;
		last_repeat = repeat_mode;
		_bgm_write_state();
		last_write = now;
	}
}
