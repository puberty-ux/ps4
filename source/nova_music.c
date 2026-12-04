/*
 * Nova Vault - background music player (FFmpeg decode -> sceAudioOut).
 * Plays MP3, FLAC, M4A/AAC, OGG/Opus/Vorbis, WAV, AC3, WMA ... in its own
 * thread, so the music keeps going while the rest of the app is used.
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <pthread.h>
#include <orbis/libkernel.h>
#include <orbis/AudioOut.h>
#include <orbis/UserService.h>

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>

#include <SDL2/SDL.h>
#include "saves.h"
#include "nova.h"

#define RATE        48000
#define GRAIN       256
#define MAX_TRACKS  1024

static char  dir_path[512];          /* shown as "playing from" */
static int   shuffle = 0;
static char* tracks[MAX_TRACKS];
static int   track_count = 0;

static volatile int cur = -1;
static volatile int playing = 0;     /* 1 = sound is coming out */
static volatile int paused = 0;
static volatile int skip_to = -1;    /* track change request */
static volatile double seek_by = 0;  /* seconds, request */
static volatile double pos_s = 0, dur_s = 0;
static volatile int quit = 0;
static volatile int stop_req = 0;    /* stop request */
static volatile double seek_open = 0; /* start position of the next track opened */
static int list_dirty = 0;

static pthread_t thread;
static int thread_up = 0;
static int audio_port = -1;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static char err_text[128] = "";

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

static int _next_index(void)
{
	if (track_count <= 1)
		return cur + 1;
	if (shuffle)
	{
		int n;
		do n = rand() % track_count; while (n == cur);
		return n;
	}
	return cur + 1;
}

/* plays one file; returns 1 to go to the next track, 0 when stopped */
static int _play_file(const char* path)
{
	AVFormatContext* fmt = NULL;
	AVCodecContext* dec = NULL;
	SwrContext* swr = NULL;
	AVPacket* pkt = av_packet_alloc();
	AVFrame* frm = av_frame_alloc();
	int16_t out[GRAIN * 2];
	int16_t* pcm = NULL;
	int pcm_cap = 0, pcm_len = 0;   /* in stereo frames */
	int aidx, ret = 1;

	pos_s = 0;
	dur_s = 0;

	if (avformat_open_input(&fmt, path, NULL, NULL) < 0 || avformat_find_stream_info(fmt, NULL) < 0)
	{
		snprintf(err_text, sizeof(err_text), "Can't open this file");
		goto done;
	}

	aidx = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
	if (aidx < 0)
	{
		snprintf(err_text, sizeof(err_text), "No sound in this file");
		goto done;
	}

	const AVCodec* codec = avcodec_find_decoder(fmt->streams[aidx]->codecpar->codec_id);
	dec = codec ? avcodec_alloc_context3(codec) : NULL;
	if (!dec || avcodec_parameters_to_context(dec, fmt->streams[aidx]->codecpar) < 0 || avcodec_open2(dec, codec, NULL) < 0)
	{
		snprintf(err_text, sizeof(err_text), "This audio format isn't supported");
		goto done;
	}

	AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
	if (swr_alloc_set_opts2(&swr, &stereo, AV_SAMPLE_FMT_S16, RATE, &dec->ch_layout, dec->sample_fmt, dec->sample_rate, 0, NULL) < 0 || swr_init(swr) < 0)
	{
		snprintf(err_text, sizeof(err_text), "Can't convert this audio");
		goto done;
	}

	err_text[0] = 0;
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
	playing = 1;

	while (!quit)
	{
		if (skip_to >= 0 || stop_req)
			break;

		if (seek_by != 0)
		{
			double target = pos_s + seek_by;
			seek_by = 0;
			if (target < 0) target = 0;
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

		/* drain whole grains first */
		if (pcm_len >= GRAIN)
		{
			memcpy(out, pcm, GRAIN * 4);
			memmove(pcm, pcm + GRAIN * 2, (size_t)(pcm_len - GRAIN) * 4);
			pcm_len -= GRAIN;
			if (audio_port > 0)
				sceAudioOutOutput(audio_port, out);
			else
				sceKernelUsleep(GRAIN * 1000000 / RATE);
			pos_s += (double) GRAIN / RATE;
			continue;
		}

		if (av_read_frame(fmt, pkt) < 0)
		{
			/* end of file: play what's left, padded with silence */
			if (pcm_len > 0)
			{
				memset(out, 0, sizeof(out));
				memcpy(out, pcm, (size_t) pcm_len * 4);
				pcm_len = 0;
				if (audio_port > 0) sceAudioOutOutput(audio_port, out);
			}
			break;
		}

		if (pkt->stream_index == aidx && avcodec_send_packet(dec, pkt) >= 0)
		{
			while (avcodec_receive_frame(dec, frm) >= 0)
			{
				int max_out = swr_get_out_samples(swr, frm->nb_samples);
				if (pcm_len + max_out > pcm_cap)
				{
					pcm_cap = pcm_len + max_out + 4096;
					pcm = realloc(pcm, (size_t) pcm_cap * 4);
				}
				uint8_t* dst = (uint8_t*)(pcm + pcm_len * 2);
				int n = swr_convert(swr, &dst, max_out, (const uint8_t**) frm->extended_data, frm->nb_samples);
				if (n > 0)
					pcm_len += n;

				if (frm->pts != AV_NOPTS_VALUE && pcm_len < GRAIN * 4)
					pos_s = frm->pts * av_q2d(tb) - (double) pcm_len / RATE;
			}
		}
		av_packet_unref(pkt);
	}

	if (quit)
		ret = 0;

done:
	playing = 0;
	free(pcm);
	swr_free(&swr);
	avcodec_free_context(&dec);
	avformat_close_input(&fmt);
	av_frame_free(&frm);
	av_packet_free(&pkt);
	if (err_text[0])
		LOG("Music: %s (%s)", err_text, path);
	return ret;
}

static void* _thread(void* arg)
{
	char path[1024];
	(void) arg;

	while (!quit)
	{
		pthread_mutex_lock(&lock);
		if (skip_to >= 0)
		{
			cur = skip_to;
			skip_to = -1;
		}
		int idx = cur;
		if (idx >= 0 && idx < track_count)
			snprintf(path, sizeof(path), "%s", tracks[idx]);
		pthread_mutex_unlock(&lock);

		if (idx < 0 || idx >= track_count)
		{
			sceKernelUsleep(50000);
			continue;
		}

		int next = _play_file(path);
		if (!next)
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
			// end of track: go on to the next one, stop after the last
			int n = _next_index();
			if (n < track_count)
				cur = n;
			else
				cur = -1;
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
}

static void _start(int start)
{
	list_dirty = 1;
	paused = 0;
	stop_req = 0;
	skip_to = track_count ? start : -1;
	pthread_mutex_unlock(&lock);

	if (!thread_up && track_count)
	{
		quit = 0;
		thread_up = (pthread_create(&thread, NULL, &_thread, NULL) == 0);
		if (thread_up)
			pthread_detach(thread);
	}
}

static void _clear(void)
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

	_open_port();
	snprintf(base, sizeof(base), "%s%s", folder, folder[strlen(folder) - 1] == '/' ? "" : "/");

	pthread_mutex_lock(&lock);
	_clear();
	snprintf(dir_path, sizeof(dir_path), "%s", base);

	if ((dir = opendir(base)) != NULL)
	{
		while ((d = readdir(dir)) != NULL && track_count < MAX_TRACKS)
			if (d->d_name[0] != '.' && nv_is_audio_file(d->d_name))
			{
				snprintf(full, sizeof(full), "%s%s", base, d->d_name);
				tracks[track_count++] = strdup(full);
			}
		closedir(dir);
	}
	qsort(tracks, track_count, sizeof(char*), &_cmp);

	int start = 0;
	for (int i = 0; i < track_count; i++)
		if (file && strcmp(_base(tracks[i]), file) == 0)
			start = i;

	_start(start);
	return track_count;
}

int nv_music_play_list(const char* title, char* const* paths, int count, int start)
{
	_open_port();

	pthread_mutex_lock(&lock);
	_clear();
	snprintf(dir_path, sizeof(dir_path), "%s", title);
	for (int i = 0; i < count && track_count < MAX_TRACKS; i++)
		if (paths[i] && nv_is_audio_file(paths[i]))
			tracks[track_count++] = strdup(paths[i]);

	if (start >= track_count) start = 0;
	_start(start);
	return track_count;
}

void nv_music_set_shuffle(int on) { shuffle = on; }
int  nv_music_shuffle(void)       { return shuffle; }

void nv_music_toggle(void)   { if (cur >= 0) paused = !paused; }
void nv_music_pause(void)    { paused = 1; }

void nv_music_stop(void)
{
	pthread_mutex_lock(&lock);
	skip_to = -1;
	paused = 0;
	if (cur >= 0)
		stop_req = 1;
	pthread_mutex_unlock(&lock);
}
void nv_music_seek(double s) { seek_by += s; }

void nv_music_next(void)
{
	pthread_mutex_lock(&lock);
	if (track_count)
		skip_to = shuffle ? _next_index() % track_count : (cur + 1) % track_count;
	paused = 0;
	pthread_mutex_unlock(&lock);
}

void nv_music_prev(void)
{
	pthread_mutex_lock(&lock);
	if (track_count)
		skip_to = (pos_s > 3 || cur <= 0) ? (cur < 0 ? 0 : cur) : cur - 1;
	paused = 0;
	pthread_mutex_unlock(&lock);
}

void nv_music_select(int i)
{
	pthread_mutex_lock(&lock);
	if (i >= 0 && i < track_count)
		skip_to = i;
	paused = 0;
	pthread_mutex_unlock(&lock);
}

int  nv_music_active(void)        { return cur >= 0; }
int  nv_music_paused(void)        { return paused; }
int  nv_music_current(void)       { return cur; }
int  nv_music_count(void)         { return track_count; }
const char* nv_music_track(int i) { return (i >= 0 && i < track_count) ? _base(tracks[i]) : ""; }
const char* nv_music_path(int i)  { return (i >= 0 && i < track_count) ? tracks[i] : ""; }
const char* nv_music_folder(void) { return dir_path; }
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
	fprintf(f, "#%s\n", dir_path);
	for (int i = 0; i < track_count; i++)
		fprintf(f, "%s\n", tracks[i]);
	fclose(f);
	rename(BGM_LIST ".tmp", BGM_LIST);
}

static void _bgm_write_state(void)
{
	FILE* f = fopen(BGM_STATE ".tmp", "w");
	if (!f) return;
	bgm_serial++;
	fprintf(f, "serial=%u\nowner=nova\nplaying=%d\nindex=%d\nshuffle=%d\nvolume=%d\npos=%.2f\n",
		bgm_serial, (cur >= 0 && !paused) ? 1 : 0, cur < 0 ? 0 : cur, shuffle, nv_cfg.game_volume, pos_s < 0 ? 0 : pos_s);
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
	if (track_count && index < track_count)
	{
		pthread_mutex_lock(&lock);
		seek_open = pos;
		skip_to = index;
		paused = 0;
		pthread_mutex_unlock(&lock);
	}
}

void nv_music_tick(void)
{
	static uint32_t last_frame = 0, last_write = 0;
	static int last_cur = -2, last_paused = -1, last_shuffle = -1;
	uint32_t now = SDL_GetTicks();

	/* a big gap between frames: the app was in the background */
	if (last_frame && now - last_frame > 1500 && nv_cfg.game_music)
		_bgm_follow();
	last_frame = now;

	if (!nv_cfg.game_music)
		return;

	if (list_dirty)
	{
		list_dirty = 0;
		_bgm_write_list();
		_bgm_write_state();
		last_write = now;
	}

	if (cur != last_cur || paused != last_paused || shuffle != last_shuffle ||
		(cur >= 0 && !paused && now - last_write > 1000))
	{
		last_cur = cur;
		last_paused = paused;
		last_shuffle = shuffle;
		_bgm_write_state();
		last_write = now;
	}
}
