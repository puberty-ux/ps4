/*
 * Nova Vault back end for the Orbis Mozi player (plat.h).
 * The player draws 0xAARRGGBB frames into a memory buffer; Nova shows that
 * buffer through its SDL renderer, so the player runs inside the app
 * instead of taking over the screen. Audio goes to its own sceAudioOut port.
 *
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 * Based on src/plat_ps4.c of Orbis Mozi, Copyright (c) 2026 goph-R, MIT
 * (see LICENSE-OrbisMozi.txt in this folder).
 */
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <orbis/libkernel.h>
#include <orbis/AudioOut.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>
#include <SDL2/SDL.h>

#include "orbisPad.h"
#include "osd.h"
#include "plat.h"

extern SDL_Renderer* renderer;

static uint32_t*    g_buf = NULL;
static SDL_Texture* g_tex = NULL;
static int          g_w = 0, g_h = 0;
static int          g_audio = -1;

/* FFmpeg starts its worker threads with the default stack size; give every
 * thread without explicit attributes a generous 2 MB stack.
 * (The linker redirects pthread_create here via --wrap.) */
int __real_pthread_create(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*);

int __wrap_pthread_create(pthread_t* thread, const pthread_attr_t* attr, void* (*fn)(void*), void* arg)
{
	pthread_attr_t own;
	int rc;

	if (attr)
		return __real_pthread_create(thread, attr, fn, arg);

	pthread_attr_init(&own);
	pthread_attr_setstacksize(&own, 2 * 1024 * 1024);
	rc = __real_pthread_create(thread, &own, fn, arg);
	pthread_attr_destroy(&own);
	return rc;
}

/* fcntl(F_SETFL, O_NONBLOCK) is refused for sockets on the console, which
 * would leave libsmb2 blocking; use the PS4 socket option instead.
 * (The linker redirects fcntl here via --wrap.) */
#define PS4_SO_NBIO     0x1200
#define FREEBSD_FIONBIO 0x8004667eUL

int __real_fcntl(int fd, int cmd, ...);

int __wrap_fcntl(int fd, int cmd, ...)
{
	va_list ap;
	unsigned long arg;

	va_start(ap, cmd);
	arg = va_arg(ap, unsigned long);
	va_end(ap);

	int rc = __real_fcntl(fd, cmd, arg);
	if (rc < 0 && cmd == F_SETFL)
	{
		int on = (arg & O_NONBLOCK) != 0;
		if (setsockopt(fd, SOL_SOCKET, PS4_SO_NBIO, &on, sizeof(on)) == 0)
			return 0;
		if (ioctl(fd, FREEBSD_FIONBIO, &on) == 0)
			return 0;
	}
	return rc;
}

int plat_set_mode(int w, int h)
{
	if (w == g_w && h == g_h && g_buf && g_tex)
		return 0;

	uint32_t* buf = calloc((size_t) w * h, 4);
	SDL_Texture* tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
	if (!buf || !tex)
	{
		free(buf);
		if (tex) SDL_DestroyTexture(tex);
		osd_log("cannot switch the player screen to %dx%d", w, h);
		return -1;
	}

	SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
	free(g_buf);
	if (g_tex) SDL_DestroyTexture(g_tex);
	g_buf = buf;
	g_tex = tex;
	g_w = w;
	g_h = h;
	return 0;
}

int plat_init(void)
{
	/* 720p: less colour conversion per frame; the GPU scales it to the TV. */
	if (plat_set_mode(1280, 720) != 0)
		return -1;

	if (g_audio <= 0)
	{
		sceAudioOutInit();
		g_audio = sceAudioOutOpen(ORBIS_USER_SERVICE_USER_ID_SYSTEM, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0,
			AUDIO_GRAIN, AUDIO_RATE, ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
		if (g_audio <= 0)
			osd_log("sceAudioOutOpen failed (0x%08X)", (unsigned) g_audio);
	}
	return 0;
}

/* frees the frame buffers when the player is closed; the audio port stays */
void plat_release(void)
{
	free(g_buf);
	g_buf = NULL;
	if (g_tex) SDL_DestroyTexture(g_tex);
	g_tex = NULL;
	g_w = g_h = 0;
}

int plat_width(void)  { return g_w; }
int plat_height(void) { return g_h; }

uint32_t* plat_backbuffer(void)
{
	return g_buf;
}

void plat_flip(void)
{
	SDL_UpdateTexture(g_tex, NULL, g_buf, g_w * 4);
	SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
	SDL_RenderClear(renderer);
	SDL_RenderCopy(renderer, g_tex, NULL, NULL);
	SDL_RenderPresent(renderer);   /* vsync */
}

void plat_audio_write(const int16_t* pcm)
{
	if (g_audio <= 0 || sceAudioOutOutput(g_audio, pcm) < 0)
		sceKernelUsleep((unsigned)((uint64_t) AUDIO_GRAIN * 1000000 / AUDIO_RATE));
}

unsigned plat_pad(void)
{
	static const struct { unsigned sce, own; } map[] = {
		{ ORBIS_PAD_BUTTON_UP, PAD_UP },             { ORBIS_PAD_BUTTON_DOWN, PAD_DOWN },
		{ ORBIS_PAD_BUTTON_LEFT, PAD_LEFT },         { ORBIS_PAD_BUTTON_RIGHT, PAD_RIGHT },
		{ ORBIS_PAD_BUTTON_CROSS, PAD_CROSS },       { ORBIS_PAD_BUTTON_CIRCLE, PAD_CIRCLE },
		{ ORBIS_PAD_BUTTON_TRIANGLE, PAD_TRIANGLE }, { ORBIS_PAD_BUTTON_SQUARE, PAD_SQUARE },
		{ ORBIS_PAD_BUTTON_L1, PAD_L1 },             { ORBIS_PAD_BUTTON_R1, PAD_R1 },
		{ ORBIS_PAD_BUTTON_OPTIONS, PAD_OPTIONS },
	};
	OrbisPadData data;
	unsigned out = 0;
	OrbisPadConfig* conf = orbisPadGetConf();

	if (!conf || conf->padHandle < 0 || scePadReadState(conf->padHandle, &data) != 0 || !data.connected)
		return 0;

	for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++)
		if (data.buttons & map[i].sce)
			out |= map[i].own;

	return out;
}

/* Nova has its own keyboard dialogs; the player falls back to its built-in one */
int plat_keyboard(const char* title, char* buf, int buf_size, int password, void (*redraw)(void))
{
	(void) title; (void) buf; (void) buf_size; (void) password; (void) redraw;
	return -1;
}

uint64_t plat_time_us(void)
{
	return sceKernelGetProcessTime();
}

void plat_sleep_us(unsigned us)
{
	sceKernelUsleep(us);
}
