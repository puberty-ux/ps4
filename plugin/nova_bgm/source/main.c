/*
 * Nova Vault BGM - a GoldHEN plugin that keeps Nova Vault's music playing
 * inside games.
 *
 * GoldHEN loads it into every game (plugins.ini [default]). It reads the
 * playlist and position Nova Vault saved (/data/novavault/bgm.*), plays it
 * with the game's sound, and writes the position back so Nova continues
 * from the same spot. Controls in game:
 *   L3 + R3 (press both)            pause / play
 *   L3 + R3 (hold both for 1 sec)   next song
 * Formats: MP3, FLAC, WAV, OGG Vorbis.
 *
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 * Decoders: minimp3 (CC0), dr_flac / dr_wav (public domain), stb_vorbis (public domain).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <stdarg.h>
#include <pthread.h>
#include <orbis/libkernel.h>
#include <orbis/AudioOut.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>
#include <GoldHEN.h>

#define MINIMP3_NO_STDIO
#include "minimp3_ex.h"
#define DR_FLAC_NO_STDIO
#include "dr_flac.h"
#define DR_WAV_NO_STDIO
#include "dr_wav.h"
#define STB_VORBIS_NO_PUSHDATA_API
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.h"

#define attr_public __attribute__((visibility("default")))
#define attr_module_hidden __attribute__((weak)) __attribute__((visibility("hidden")))

attr_public const char* g_pluginName = "nova_bgm";
attr_public const char* g_pluginDesc = "Nova Vault music in games";
attr_public const char* g_pluginAuth = "puberty-ux";
attr_public uint32_t g_pluginVersion = 0x00000100;

#define STATE_PATH  "/data/novavault/bgm.state"
#define LIST_PATH   "/data/novavault/bgm.list"
#define RATE        48000
#define GRAIN       1024
#define MAX_TRACKS  1000

/* ------------------------------------------------------------------ */
/*  small helpers                                                       */
/* ------------------------------------------------------------------ */

static uint64_t now_ms(void) { return sceKernelGetProcessTime() / 1000; }

static void notify(const char* fmt, ...)
{
	OrbisNotificationRequest req;
	va_list ap;
	memset(&req, 0, sizeof(req));
	va_start(ap, fmt);
	vsnprintf(req.message, sizeof(req.message), fmt, ap);
	va_end(ap);
	req.type = NotificationRequest;
	req.useIconImageUri = 1;
	req.targetId = -1;
	strcpy(req.iconUri, "cxml://psnotification/tex_icon_system");
	sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}

/* games are sandboxed: open files outside the sandbox (USB) for a moment */
static FILE* open_file(const char* path, const char* mode)
{
	struct jailbreak_backup jb;
	int jailed = sys_sdk_jailbreak(&jb) == 0;
	FILE* f = fopen(path, mode);
	if (jailed) sys_sdk_unjailbreak(&jb);
	return f;
}

static int rename_file(const char* a, const char* b)
{
	struct jailbreak_backup jb;
	int jailed = sys_sdk_jailbreak(&jb) == 0;
	int r = rename(a, b);
	if (jailed) sys_sdk_unjailbreak(&jb);
	return r;
}

/* ------------------------------------------------------------------ */
/*  shared state with Nova Vault                                        */
/* ------------------------------------------------------------------ */

typedef struct
{
	unsigned serial;
	char owner[8];
	int playing, index, shuffle, volume;
	double pos;
} state_t;

static char* tracks[MAX_TRACKS];
static int track_n = 0;

static int read_state(state_t* s)
{
	char line[128];
	FILE* f = open_file(STATE_PATH, "r");
	memset(s, 0, sizeof(*s));
	s->volume = 70;
	if (!f) return 0;
	while (fgets(line, sizeof(line), f))
	{
		char* v = strchr(line, '=');
		if (!v) continue;
		*v++ = 0;
		v[strcspn(v, "\r\n")] = 0;
		if (!strcmp(line, "serial")) s->serial = strtoul(v, NULL, 10);
		else if (!strcmp(line, "owner")) snprintf(s->owner, sizeof(s->owner), "%s", v);
		else if (!strcmp(line, "playing")) s->playing = atoi(v);
		else if (!strcmp(line, "index")) s->index = atoi(v);
		else if (!strcmp(line, "shuffle")) s->shuffle = atoi(v);
		else if (!strcmp(line, "volume")) s->volume = atoi(v);
		else if (!strcmp(line, "pos")) s->pos = atof(v);
	}
	fclose(f);
	return 1;
}

static void write_state(state_t* s)
{
	FILE* f = open_file(STATE_PATH ".tmp", "w");
	if (!f) return;
	s->serial++;
	fprintf(f, "serial=%u\nowner=game\nplaying=%d\nindex=%d\nshuffle=%d\nvolume=%d\npos=%.2f\n",
		s->serial, s->playing, s->index, s->shuffle, s->volume, s->pos);
	fclose(f);
	rename_file(STATE_PATH ".tmp", STATE_PATH);
	snprintf(s->owner, sizeof(s->owner), "game");
}

static void read_list(void)
{
	char line[1100];
	for (int i = 0; i < track_n; i++) free(tracks[i]);
	track_n = 0;

	FILE* f = open_file(LIST_PATH, "r");
	if (!f) return;
	while (fgets(line, sizeof(line), f) && track_n < MAX_TRACKS)
	{
		line[strcspn(line, "\r\n")] = 0;
		if (line[0] == '/')
			tracks[track_n++] = strdup(line);
	}
	fclose(f);
}

/* ------------------------------------------------------------------ */
/*  decoders                                                            */
/* ------------------------------------------------------------------ */

enum { D_NONE, D_MP3, D_FLAC, D_WAV, D_OGG };

typedef struct
{
	int type;
	FILE* f;
	mp3dec_io_t io;
	mp3dec_ex_t mp3;
	drflac* flac;
	drwav wav;
	stb_vorbis* ogg;
	int rate, ch;
} dec_t;

static size_t io_read(void* buf, size_t size, void* user) { return fread(buf, 1, size, (FILE*) user); }
static int io_seek(uint64_t pos, void* user) { return fseek((FILE*) user, (long) pos, SEEK_SET); }

static size_t dr_read(void* user, void* buf, size_t n) { return fread(buf, 1, n, (FILE*) user); }
static drflac_bool32 fl_seek(void* user, int off, drflac_seek_origin o)
{
	return fseek((FILE*) user, off, o == DRFLAC_SEEK_SET ? SEEK_SET : o == DRFLAC_SEEK_END ? SEEK_END : SEEK_CUR) == 0;
}
static drflac_bool32 fl_tell(void* user, drflac_int64* cur) { *cur = ftell((FILE*) user); return 1; }
static drwav_bool32 wv_seek(void* user, int off, drwav_seek_origin o)
{
	return fseek((FILE*) user, off, o == DRWAV_SEEK_SET ? SEEK_SET : o == DRWAV_SEEK_END ? SEEK_END : SEEK_CUR) == 0;
}
static drwav_bool32 wv_tell(void* user, drwav_int64* cur) { *cur = ftell((FILE*) user); return 1; }

static int ends(const char* s, const char* e)
{
	size_t a = strlen(s), b = strlen(e);
	return a >= b && !strcasecmp(s + a - b, e);
}

static void dec_close(dec_t* d)
{
	if (d->type == D_MP3) mp3dec_ex_close(&d->mp3);
	if (d->type == D_FLAC && d->flac) drflac_close(d->flac);
	if (d->type == D_WAV) drwav_uninit(&d->wav);
	if (d->type == D_OGG && d->ogg) stb_vorbis_close(d->ogg);
	if (d->f) fclose(d->f);
	memset(d, 0, sizeof(*d));
}

static int dec_open(dec_t* d, const char* path)
{
	memset(d, 0, sizeof(*d));
	d->f = open_file(path, "rb");
	if (!d->f) return 0;

	if (ends(path, ".mp3") || ends(path, ".mp2"))
	{
		d->io.read = io_read; d->io.read_data = d->f;
		d->io.seek = io_seek; d->io.seek_data = d->f;
		if (mp3dec_ex_open_cb(&d->mp3, &d->io, MP3D_SEEK_TO_SAMPLE)) goto fail;
		d->type = D_MP3;
		d->rate = d->mp3.info.hz;
		d->ch = d->mp3.info.channels;
	}
	else if (ends(path, ".flac"))
	{
		d->flac = drflac_open(dr_read, fl_seek, fl_tell, d->f, NULL);
		if (!d->flac) goto fail;
		d->type = D_FLAC;
		d->rate = d->flac->sampleRate;
		d->ch = d->flac->channels;
	}
	else if (ends(path, ".wav"))
	{
		if (!drwav_init(&d->wav, dr_read, wv_seek, wv_tell, d->f, NULL)) goto fail;
		d->type = D_WAV;
		d->rate = d->wav.sampleRate;
		d->ch = d->wav.channels;
	}
	else if (ends(path, ".ogg") || ends(path, ".oga"))
	{
		int err = 0;
		d->ogg = stb_vorbis_open_file(d->f, 0, &err, NULL);
		if (!d->ogg) goto fail;
		stb_vorbis_info i = stb_vorbis_get_info(d->ogg);
		d->type = D_OGG;
		d->rate = i.sample_rate;
		d->ch = i.channels;
	}
	else
		goto fail;

	if (d->rate <= 0 || d->ch <= 0) goto fail;
	return 1;

fail:
	dec_close(d);
	return 0;
}

static void dec_seek(dec_t* d, double sec)
{
	uint64_t frame = (uint64_t)(sec * d->rate);
	switch (d->type)
	{
	case D_MP3:  mp3dec_ex_seek(&d->mp3, frame * d->ch); break;
	case D_FLAC: drflac_seek_to_pcm_frame(d->flac, frame); break;
	case D_WAV:  drwav_seek_to_pcm_frame(&d->wav, frame); break;
	case D_OGG:  stb_vorbis_seek(d->ogg, (unsigned) frame); break;
	}
}

/* reads up to 'frames' frames as interleaved stereo s16 at the source rate */
static int dec_read(dec_t* d, int16_t* out, int frames)
{
	static int16_t tmp[4096 * 8];
	int ch = d->ch > 8 ? 8 : d->ch;
	if (frames > 4096) frames = 4096;
	int got = 0;

	switch (d->type)
	{
	case D_MP3:  got = (int)(mp3dec_ex_read(&d->mp3, tmp, (size_t) frames * d->ch) / d->ch); break;
	case D_FLAC: got = (int) drflac_read_pcm_frames_s16(d->flac, frames, tmp); break;
	case D_WAV:  got = (int) drwav_read_pcm_frames_s16(&d->wav, frames, tmp); break;
	case D_OGG:  got = stb_vorbis_get_samples_short_interleaved(d->ogg, d->ch, tmp, frames * d->ch); break;
	}

	for (int i = 0; i < got; i++)
	{
		if (ch == 1)
			out[i * 2] = out[i * 2 + 1] = tmp[i];
		else
		{
			out[i * 2] = tmp[i * d->ch];
			out[i * 2 + 1] = tmp[i * d->ch + 1];
		}
	}
	return got;
}

/* ------------------------------------------------------------------ */
/*  player                                                              */
/* ------------------------------------------------------------------ */

static volatile int quit = 0;
static state_t st;
static int pad = -1;

static const char* base(const char* p)
{
	const char* b = strrchr(p, '/');
	return b ? b + 1 : p;
}

/* returns 1 = toggle, 2 = next */
static int read_combo(void)
{
	static uint64_t both_since = 0;
	static int fired = 0;
	OrbisPadData data;

	if (pad < 0)
	{
		int user = 0;
		if (sceUserServiceGetInitialUser(&user) == 0)
			pad = scePadGetHandle(user, 0, 0);
		if (pad < 0) return 0;
	}
	if (scePadReadState(pad, &data) != 0 || !data.connected)
		return 0;

	int both = (data.buttons & ORBIS_PAD_BUTTON_L3) && (data.buttons & ORBIS_PAD_BUTTON_R3);
	if (both)
	{
		if (!both_since) { both_since = now_ms(); fired = 0; }
		else if (!fired && now_ms() - both_since >= 1000) { fired = 1; return 2; }
		return 0;
	}
	if (both_since)
	{
		int r = (!fired && now_ms() - both_since < 1000) ? 1 : 0;
		both_since = 0;
		return r;
	}
	return 0;
}

static int next_index(void)
{
	if (track_n <= 1) return st.index + 1;
	if (st.shuffle)
	{
		int n;
		do n = rand() % track_n; while (n == st.index);
		return n;
	}
	return st.index + 1;
}

static void* player(void* arg)
{
	static int16_t src[4096 * 2], out[GRAIN * 2];
	static dec_t d;
	int port = -1;
	(void) arg;

	memset(&d, 0, sizeof(d));
	sceKernelUsleep(4 * 1000 * 1000);    /* let the game start first */

	read_state(&st);
	read_list();
	srand((unsigned) now_ms());

	double frac = 0;          /* resampler phase */
	int src_n = 0, src_pos = 0;
	uint64_t last_save = now_ms(), last_loop = now_ms();
	int open_index = -1;

	while (!quit)
	{
		uint64_t now = now_ms();

		/* coming back from suspend (PS button): Nova may have changed things */
		if (now - last_loop > 1500)
		{
			state_t s;
			if (read_state(&s) && s.serial != st.serial && strcmp(s.owner, "game"))
			{
				st = s;
				read_list();
				open_index = -1;
			}
		}
		last_loop = now;

		int combo = read_combo();
		if (combo == 1)
		{
			if (!st.playing && !track_n) read_list();
			st.playing = !st.playing && track_n > 0;
			notify(st.playing ? "\xE2\x99\xAB Playing" : "\xE2\x99\xAB Paused");
			write_state(&st);
		}
		else if (combo == 2 && track_n)
		{
			st.index = next_index() % track_n;
			st.pos = 0;
			st.playing = 1;
			open_index = -1;
			write_state(&st);
		}

		if (!st.playing || !track_n)
		{
			if (d.type) dec_close(&d), open_index = -1;
			sceKernelUsleep(100 * 1000);
			continue;
		}

		if (open_index != st.index)
		{
			if (d.type) dec_close(&d);
			if (st.index < 0 || st.index >= track_n) st.index = 0;
			if (!dec_open(&d, tracks[st.index]))
			{
				/* can't play this one (format or missing): skip it */
				st.index = next_index();
				if (st.index >= track_n) { st.playing = 0; write_state(&st); }
				st.pos = 0;
				continue;
			}
			if (st.pos > 1) dec_seek(&d, st.pos);
			open_index = st.index;
			src_n = src_pos = 0;
			frac = 0;
			notify("\xE2\x99\xAB %s", base(tracks[st.index]));

			if (port < 0)
			{
				sceAudioOutInit();
				port = sceAudioOutOpen(ORBIS_USER_SERVICE_USER_ID_SYSTEM, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0, GRAIN, RATE, ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
				if (port < 0) { quit = 1; break; }
			}
		}

		/* fill one grain, resampling to 48 kHz */
		double step = (double) d.rate / RATE;
		int i = 0, ended = 0;
		while (i < GRAIN)
		{
			if (src_pos + 1 >= src_n)
			{
				/* keep the last frame for interpolation */
				if (src_n > 0)
				{
					src[0] = src[(src_n - 1) * 2];
					src[1] = src[(src_n - 1) * 2 + 1];
					src_pos -= src_n - 1;
					src_n = 1;
				}
				int got = dec_read(&d, src + src_n * 2, 2048);
				if (got <= 0) { ended = 1; break; }
				src_n += got;
			}
			int16_t* a = src + src_pos * 2;
			int16_t* b = a + 2;
			for (int c = 0; c < 2; c++)
			{
				int v = (int)(a[c] + (b[c] - a[c]) * frac);
				out[i * 2 + c] = (int16_t)(v * st.volume / 100);
			}
			i++;
			frac += step;
			while (frac >= 1.0) { frac -= 1.0; src_pos++; }
		}
		if (i < GRAIN) memset(out + i * 2, 0, (GRAIN - i) * 4);
		sceAudioOutOutput(port, out);
		st.pos += (double) i / RATE;

		if (ended)
		{
			st.index = next_index();
			st.pos = 0;
			if (st.index >= track_n) { st.index = 0; st.playing = 0; }
			open_index = -1;
			write_state(&st);
			last_save = now_ms();
		}
		else if (now_ms() - last_save > 1000)
		{
			write_state(&st);
			last_save = now_ms();
		}
	}

	if (d.type) dec_close(&d);
	if (port >= 0)
	{
		sceAudioOutOutput(port, NULL);
		sceAudioOutClose(port);
	}
	return NULL;
}

static pthread_t thread;

int32_t attr_public plugin_load(int32_t argc, const char* argv[])
{
	(void) argc; (void) argv;
	pthread_attr_t attr;
	quit = 0;
	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, 512 * 1024);
	pthread_create(&thread, &attr, player, NULL);
	pthread_attr_destroy(&attr);
	return 0;
}

int32_t attr_public plugin_unload(int32_t argc, const char* argv[])
{
	(void) argc; (void) argv;
	quit = 1;
	pthread_join(thread, NULL);
	return 0;
}

int32_t attr_module_hidden module_start(int64_t argc, const void* args) { return 0; }
int32_t attr_module_hidden module_stop(int64_t argc, const void* args) { return 0; }
