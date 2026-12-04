/*
 * Nova Vault - v2 UI kit: glass panels, spring animation, crisp text,
 * icons, controls, the menu bar, sidebar sections and the icon rail.
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <stdarg.h>
#include <time.h>
#include <mini18n.h>
#include <SDL2/SDL.h>

#include "saves.h"
#include "menu.h"
#include "libfont.h"
#include "ttf_render.h"
#include "orbisPad.h"
#include "settings.h"
#include <orbis/Rtc.h>
#include "nova.h"

/*
 * The toolchain's SDL headers are older than the SDL-PS4 2.0.18 library we
 * link against, which has SDL_RenderGeometry: declare what's missing.
 */
#if !SDL_VERSION_ATLEAST(2, 0, 18)
typedef struct SDL_Vertex
{
	SDL_FPoint position;
	SDL_Color  color;
	SDL_FPoint tex_coord;
} SDL_Vertex;

extern DECLSPEC int SDLCALL SDL_RenderGeometry(SDL_Renderer* renderer, SDL_Texture* texture,
	const SDL_Vertex* vertices, int num_vertices, const int* indices, int num_indices);
#endif

/* ===================================================================== */
/*  Animation                                                             */
/* ===================================================================== */

static uint32_t nv_last_ticks = 0;
static float nv_frame_dt = 1.0f / 60.0f;
static uint32_t nv_enter_ticks = 0;
int nv_live_wallpaper = 1;

void nv_frame_begin(void)
{
	uint32_t now = SDL_GetTicks();

	if (nv_last_ticks)
		nv_frame_dt = (now - nv_last_ticks) / 1000.0f;

	// clamp: dialogs block the loop, don't jump on return
	if (nv_frame_dt > 0.05f || nv_frame_dt <= 0.0f)
		nv_frame_dt = 1.0f / 60.0f;

	nv_last_ticks = now;
	ttf_line_frame();
}

/* list entrance: row i fades and slides in a little after row i-1 */
static uint32_t nv_list_ticks = 0;

void nv_list_enter(void)
{
	nv_list_ticks = SDL_GetTicks();
}

float nv_stagger(int i)
{
	if (!apollo_config.doAni)
		return 1.0f;
	if (i > 14) i = 14;
	uint32_t start = nv_enter_ticks > nv_list_ticks ? nv_enter_ticks : nv_list_ticks;
	float t = ((int)(SDL_GetTicks() - start) - i * 28) / 220.0f;
	if (t <= 0) return 0;
	return nv_ease_out(t);
}

/* short flash on the selection after pressing X */
static uint32_t nv_press_ticks = 0;

void nv_press(void)
{
	nv_press_ticks = SDL_GetTicks();
}

float nv_press_t(void)
{
	uint32_t d = SDL_GetTicks() - nv_press_ticks;
	return d > 220 ? 0.0f : 1.0f - d / 220.0f;
}

float nv_time(void)
{
	return SDL_GetTicks() / 1000.0f;
}

float nv_dt(void)
{
	return nv_frame_dt;
}

/* critically damped approach: frame-rate independent */
float nv_spring(float current, float target, float stiffness)
{
	float k = 1.0f - expf(-stiffness * nv_frame_dt);
	float v = current + (target - current) * k;

	if (fabsf(target - v) < 0.25f)
		v = target;

	return v;
}

float nv_ease_out(float t)
{
	if (t <= 0) return 0;
	if (t >= 1) return 1;
	t = 1.0f - t;
	return 1.0f - t * t * t;
}

void nv_screen_enter(void)
{
	nv_enter_ticks = SDL_GetTicks();
}

float nv_screen_t(void)
{
	if (!apollo_config.doAni)
		return 1.0f;

	float t = (SDL_GetTicks() - nv_enter_ticks) / 230.0f;
	return nv_ease_out(t);
}

int nv_screen_dy(void)
{
	return (int)((1.0f - nv_screen_t()) * 28);
}

uint32_t nv_mix(uint32_t x, uint32_t y, float t)
{
	if (t <= 0) return x;
	if (t >= 1) return y;
	uint32_t out = 0;
	for (int sh = 0; sh < 32; sh += 8)
	{
		int ca = (x >> sh) & 0xFF, cb = (y >> sh) & 0xFF;
		out |= (uint32_t)(ca + (cb - ca) * t) << sh;
	}
	return out;
}

uint32_t nv_alpha(uint32_t rgba, float a)
{
	if (a < 0) a = 0;
	if (a > 1) a = 1;
	return (rgba & 0xFFFFFF00) | (uint32_t)((rgba & 0xFF) * a);
}

/* ===================================================================== */
/*  Primitives (SDL_RenderGeometry, GLES2 accelerated)                    */
/* ===================================================================== */

void nv_fill_triangle(float x1, float y1, float x2, float y2, float x3, float y3, uint32_t rgba)
{
	SDL_Color c = { (rgba >> 24) & 0xFF, (rgba >> 16) & 0xFF, (rgba >> 8) & 0xFF, rgba & 0xFF };
	SDL_Vertex v[3];

	memset(v, 0, sizeof(v));
	v[0].position.x = x1; v[0].position.y = y1; v[0].color = c;
	v[1].position.x = x2; v[1].position.y = y2; v[1].color = c;
	v[2].position.x = x3; v[2].position.y = y3; v[2].color = c;
	SDL_RenderGeometry(renderer, NULL, v, 3, NULL, 0);
}

#define CORNER_SEGS 8
#define MAX_PTS     (4 * (CORNER_SEGS + 1))

static SDL_Color _col(uint32_t c)
{
	SDL_Color s = { RGBA_R(c), RGBA_G(c), RGBA_B(c), RGBA_A(c) };
	return s;
}

static int _round_outline(float x, float y, float w, float h, float r, SDL_FPoint* pts)
{
	int n = 0;
	// corner centres and start angles, clockwise on screen (y grows downwards)
	const float cx[4] = { x + r,     x + w - r, x + w - r, x + r     };
	const float cy[4] = { y + r,     y + r,     y + h - r, y + h - r };
	const float a0[4] = { NV_PI,     NV_PI * 1.5f, 0,      NV_PI / 2 };

	if (r < 1)
	{
		pts[0].x = x;     pts[0].y = y;
		pts[1].x = x + w; pts[1].y = y;
		pts[2].x = x + w; pts[2].y = y + h;
		pts[3].x = x;     pts[3].y = y + h;
		return 4;
	}

	for (int c = 0; c < 4; c++)
		for (int i = 0; i <= CORNER_SEGS; i++)
		{
			float a = a0[c] + (NV_PI / 2) * i / CORNER_SEGS;
			pts[n].x = cx[c] + cosf(a) * r;
			pts[n].y = cy[c] + sinf(a) * r;
			n++;
		}

	return n;
}

static void _fill_polygon(const SDL_FPoint* pts, int n, float y0, float h, uint32_t top, uint32_t bottom)
{
	SDL_Vertex v[MAX_PTS + 1];
	int idx[MAX_PTS * 3];
	float sx = 0, sy = 0;
	SDL_Color ct = _col(top), cb = _col(bottom);

	for (int i = 0; i < n; i++) { sx += pts[i].x; sy += pts[i].y; }

	v[0].position.x = sx / n;
	v[0].position.y = sy / n;
	for (int i = 1; i <= n; i++)
		v[i].position = pts[i - 1];

	for (int i = 0; i <= n; i++)
	{
		float t = (h > 0) ? (v[i].position.y - y0) / h : 0;
		if (t < 0) t = 0;
		if (t > 1) t = 1;

		v[i].color.r = ct.r + (cb.r - ct.r) * t;
		v[i].color.g = ct.g + (cb.g - ct.g) * t;
		v[i].color.b = ct.b + (cb.b - ct.b) * t;
		v[i].color.a = ct.a + (cb.a - ct.a) * t;
		v[i].tex_coord.x = 0;
		v[i].tex_coord.y = 0;
	}

	for (int i = 0; i < n; i++)
	{
		idx[i * 3 + 0] = 0;
		idx[i * 3 + 1] = 1 + i;
		idx[i * 3 + 2] = 1 + ((i + 1) % n);
	}

	SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
	SDL_RenderGeometry(renderer, NULL, v, n + 1, idx, n * 3);
}

void nv_fill_rect(int x, int y, int w, int h, uint32_t rgba)
{
	SDL_Rect r = { x, y, w, h };
	SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
	SDL_SetRenderDrawColor(renderer, RGBA_R(rgba), RGBA_G(rgba), RGBA_B(rgba), RGBA_A(rgba));
	SDL_RenderFillRect(renderer, &r);
}

void nv_fill_round(int x, int y, int w, int h, int r, uint32_t rgba)
{
	nv_fill_round_vgrad(x, y, w, h, r, rgba, rgba);
}

void nv_fill_round_vgrad(int x, int y, int w, int h, int r, uint32_t top, uint32_t bottom)
{
	SDL_FPoint pts[MAX_PTS];

	if (w <= 0 || h <= 0 || (!(top & 0xFF) && !(bottom & 0xFF)))
		return;

	if (r * 2 > w) r = w / 2;
	if (r * 2 > h) r = h / 2;

	int n = _round_outline(x, y, w, h, r, pts);
	_fill_polygon(pts, n, y, h, top, bottom);
}

void nv_stroke_round(int x, int y, int w, int h, int r, int t, uint32_t rgba)
{
	SDL_FPoint outer[MAX_PTS], inner[MAX_PTS];
	SDL_Vertex v[MAX_PTS * 2];
	int idx[MAX_PTS * 6];

	if (w <= 2 * t || h <= 2 * t || !(rgba & 0xFF))
		return;

	if (r * 2 > w) r = w / 2;
	if (r * 2 > h) r = h / 2;

	int n = _round_outline(x, y, w, h, r, outer);
	int ri = (r > t) ? r - t : 0;
	int m = _round_outline(x + t, y + t, w - 2 * t, h - 2 * t, ri, inner);
	if (m != n)
		return;

	SDL_Color c = _col(rgba);
	for (int i = 0; i < n; i++)
	{
		v[i * 2].position = outer[i];
		v[i * 2 + 1].position = inner[i];
		v[i * 2].color = v[i * 2 + 1].color = c;
		v[i * 2].tex_coord.x = v[i * 2].tex_coord.y = 0;
		v[i * 2 + 1].tex_coord.x = v[i * 2 + 1].tex_coord.y = 0;
	}

	for (int i = 0; i < n; i++)
	{
		int a = i * 2, b = ((i + 1) % n) * 2;
		idx[i * 6 + 0] = a;     idx[i * 6 + 1] = a + 1; idx[i * 6 + 2] = b;
		idx[i * 6 + 3] = b;     idx[i * 6 + 4] = a + 1; idx[i * 6 + 5] = b + 1;
	}

	SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
	SDL_RenderGeometry(renderer, NULL, v, n * 2, idx, n * 6);
}

void nv_fill_circle(int cx, int cy, int r, uint32_t rgba)
{
	nv_fill_round(cx - r, cy - r, r * 2, r * 2, r, rgba);
}

void nv_shadow(int x, int y, int w, int h, int r, float a)
{
	// three soft layers fake a blurred drop shadow
	nv_fill_round(x - 6, y + 2, w + 12, h + 18, r + 8, nv_alpha(0x00000028, a));
	nv_fill_round(x - 3, y + 4, w + 6, h + 10, r + 4, nv_alpha(0x00000030, a));
	nv_fill_round(x, y + 6, w, h + 2, r, nv_alpha(0x00000040, a));
}


void nv_glass(int x, int y, int w, int h, int r, float a)
{
	if (a <= 0.01f) return;
	nv_shadow(x, y, w, h, r, a * 0.7f);
	nv_fill_round(x, y, w, h, r, nv_alpha(NV_GLASS, a));
	nv_stroke_round(x, y, w, h, r, 2, nv_alpha(NV_GLASS_LINE, a));
}

void nv_panel(int x, int y, int w, int h, float a)
{
	nv_glass(x, y, w, h, NV_RADIUS, a);
}

void nv_progress(int x, int y, int w, int h, float frac, uint32_t rgba)
{
	if (frac < 0) frac = 0;
	if (frac > 1) frac = 1;

	nv_fill_round(x, y, w, h, h / 2, nv_alpha(0xFFFFFF1F, (rgba & 0xFF) / 255.0f));
	if (frac > 0)
		nv_fill_round(x, y, (int)(w * frac) < h ? h : (int)(w * frac), h, h / 2, rgba);
}

/* arc from 12 o'clock, clockwise */
void nv_ring(int cx, int cy, int r, int thick, float frac, uint32_t rgba, float a)
{
	#define RING_SEGS 72
	SDL_Vertex v[(RING_SEGS + 1) * 2];
	int idx[RING_SEGS * 6];

	for (int pass = 0; pass < 2; pass++)
	{
		float f = pass ? frac : 1.0f;
		uint32_t c = pass ? nv_alpha(rgba, a) : nv_alpha(0xFFFFFF1F, a);
		if (f <= 0.001f) continue;
		if (f > 1) f = 1;

		int segs = (int)(RING_SEGS * f);
		if (segs < 2) segs = 2;
		SDL_Color col = { RGBA_R(c), RGBA_G(c), RGBA_B(c), RGBA_A(c) };

		for (int i = 0; i <= segs; i++)
		{
			float ang = -NV_PI / 2 + 2 * NV_PI * f * i / segs;
			float co = cosf(ang), si = sinf(ang);
			v[i * 2].position.x = cx + co * r;
			v[i * 2].position.y = cy + si * r;
			v[i * 2 + 1].position.x = cx + co * (r - thick);
			v[i * 2 + 1].position.y = cy + si * (r - thick);
			v[i * 2].color = v[i * 2 + 1].color = col;
			v[i * 2].tex_coord.x = v[i * 2].tex_coord.y = 0;
			v[i * 2 + 1].tex_coord.x = v[i * 2 + 1].tex_coord.y = 0;
		}
		for (int i = 0; i < segs; i++)
		{
			idx[i * 6 + 0] = i * 2;     idx[i * 6 + 1] = i * 2 + 1; idx[i * 6 + 2] = i * 2 + 2;
			idx[i * 6 + 3] = i * 2 + 2; idx[i * 6 + 4] = i * 2 + 1; idx[i * 6 + 5] = i * 2 + 3;
		}
		SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
		SDL_RenderGeometry(renderer, NULL, v, (segs + 1) * 2, idx, segs * 6);

		/* round caps on the value arc */
		if (pass && f < 1)
		{
			int cr = thick / 2;
			float a0 = -NV_PI / 2, a1 = -NV_PI / 2 + 2 * NV_PI * f;
			nv_fill_circle(cx + cosf(a0) * (r - cr), cy + sinf(a0) * (r - cr), cr, c);
			nv_fill_circle(cx + cosf(a1) * (r - cr), cy + sinf(a1) * (r - cr), cr, c);
		}
	}
}

#define NV_SW_KEYS 64
static struct { int x, y; float k; } nv_sw[NV_SW_KEYS];

void nv_switch(int x, int y, int on, float a)
{
	/* the knob slides and the track fades to green */
	int slot = ((unsigned)(x * 31 + y * 17)) % NV_SW_KEYS;
	if (nv_sw[slot].x != x || nv_sw[slot].y != y)
	{
		nv_sw[slot].x = x;
		nv_sw[slot].y = y;
		nv_sw[slot].k = on;
	}
	nv_sw[slot].k = apollo_config.doAni ? nv_spring(nv_sw[slot].k * 100, on * 100, 24) / 100.0f : on;
	float k = nv_sw[slot].k;

	nv_fill_round(x, y, 69, 42, 21, nv_alpha(nv_mix(0xFFFFFF38, NV_GREEN, k), a));
	int kx = x + 21 + (int)(27 * k);
	nv_fill_circle(kx, y + 22, 16, nv_alpha(0x00000030, a));
	nv_fill_circle(kx, y + 21, 15, nv_alpha(0xFFFFFFFF, a));
}

/* selection that glides between rows; one per key */
#define NV_HL_KEYS 32
static struct { float x, y, w, h; int init; } nv_hl[NV_HL_KEYS];

void nv_row_sel_snap(int key)
{
	nv_hl[(key < 0 ? -key : key) % NV_HL_KEYS].init = 0;
}

void nv_row_sel(int key, int x, int y, int w, int h, int r, float a)
{
	key = (key < 0 ? -key : key) % NV_HL_KEYS;

	if (!nv_hl[key].init || fabsf(nv_hl[key].y - y) > 700 || fabsf(nv_hl[key].x - x) > 700 || !apollo_config.doAni)
	{
		nv_hl[key].x = x; nv_hl[key].y = y; nv_hl[key].w = w; nv_hl[key].h = h;
		nv_hl[key].init = 1;
	}

	nv_hl[key].x = nv_spring(nv_hl[key].x, x, 22);
	nv_hl[key].y = nv_spring(nv_hl[key].y, y, 22);
	nv_hl[key].w = nv_spring(nv_hl[key].w, w, 22);
	nv_hl[key].h = nv_spring(nv_hl[key].h, h, 22);

	int hx = nv_hl[key].x, hy = nv_hl[key].y, hw = nv_hl[key].w, hh = nv_hl[key].h;
	float p = nv_press_t();
	if (p > 0)
	{
		int g = (int)(p * 6);
		hx -= g / 2; hy -= g / 2; hw += g; hh += g;
	}
	nv_fill_round(hx, hy, hw, hh, r, nv_alpha(nv_mix(NV_SEL, 0xFFFFFF59, p), a));
	nv_stroke_round(hx, hy, hw, hh, r, 2, nv_alpha(NV_SEL_LINE, a));
}

/* ---------- living wallpaper: drifting colour glows and twinkling stars ---------- */

static SDL_Texture* glow_tex = NULL;

static void _make_glow(void)
{
	const int n = 256;
	uint32_t* px = malloc(n * n * 4);
	if (!px) return;

	for (int y = 0; y < n; y++)
		for (int x = 0; x < n; x++)
		{
			float dx = (x - n / 2 + 0.5f) / (n / 2), dy = (y - n / 2 + 0.5f) / (n / 2);
			float d = sqrtf(dx * dx + dy * dy);
			float v = d >= 1 ? 0 : (1 - d) * (1 - d);       /* soft falloff */
			px[y * n + x] = ((uint32_t)(v * 255) << 24) | 0x00FFFFFF;
		}

	glow_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, n, n);
	if (glow_tex)
	{
		SDL_UpdateTexture(glow_tex, NULL, px, n * 4);
		SDL_SetTextureBlendMode(glow_tex, SDL_BLENDMODE_BLEND);
	}
	free(px);
}

static void _glow(float cx, float cy, float r, uint32_t rgb, float alpha)
{
	SDL_Rect d = { (int)(cx - r), (int)(cy - r), (int)(r * 2), (int)(r * 2) };
	SDL_SetTextureColorMod(glow_tex, (rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
	SDL_SetTextureAlphaMod(glow_tex, (uint8_t)(alpha * 255));
	SDL_RenderCopy(renderer, glow_tex, NULL, &d);
}

#define STARS 90

void nv_wallpaper(void)
{
	static float sx[STARS], sy[STARS], ss[STARS], sp[STARS], sv[STARS];
	static int stars_ready = 0;

	if (!nv_live_wallpaper)
	{
		DrawBackgroundTexture(0, 0xFF);
		return;
	}

	if (!glow_tex)
		_make_glow();

	float t = nv_time();

	SDL_SetRenderDrawColor(renderer, 0x0B, 0x0E, 0x1A, 0xFF);
	SDL_RenderClear(renderer);

	if (glow_tex)
	{
		/* slow Lissajous drift, 40-90 s loops */
		_glow(1650 + 160 * sinf(t * 0.071f), -40 + 120 * cosf(t * 0.053f), 980, 0x5878FF, 0.50f);
		_glow(330 + 220 * cosf(t * 0.047f), 1140 + 90 * sinf(t * 0.083f), 900, 0xAA5AE6, 0.42f);
		_glow(1150 + 260 * sinf(t * 0.039f + 1.7f), 900 + 110 * cosf(t * 0.061f), 700, 0x14AABE, 0.22f);
		_glow(700 + 300 * cosf(t * 0.031f + 0.6f), 260 + 140 * sinf(t * 0.044f), 520, 0x7C5CFF, 0.16f + 0.05f * sinf(t * 0.5f));
	}

	if (!stars_ready)
	{
		srand(4242);
		for (int i = 0; i < STARS; i++)
		{
			sx[i] = rand() % SCREEN_WIDTH;
			sy[i] = rand() % SCREEN_HEIGHT;
			ss[i] = 1.5f + (rand() % 100) / 60.0f;
			sp[i] = (rand() % 628) / 100.0f;
			sv[i] = 0.4f + (rand() % 100) / 90.0f;
		}
		srand(SDL_GetTicks());
		stars_ready = 1;
	}

	/* all stars in one draw call */
	SDL_Vertex v[STARS * 4];
	int idx[STARS * 6];
	for (int i = 0; i < STARS; i++)
	{
		float x = fmodf(sx[i] + t * 4.0f * sv[i], SCREEN_WIDTH);
		float y = sy[i];
		float a = 0.25f + 0.45f * (0.5f + 0.5f * sinf(t * sv[i] * 1.6f + sp[i]));
		float r = ss[i];
		SDL_Color c = { 0xFF, 0xFF, 0xFF, (uint8_t)(a * 200) };
		for (int k = 0; k < 4; k++)
		{
			v[i * 4 + k].color = c;
			v[i * 4 + k].tex_coord.x = v[i * 4 + k].tex_coord.y = 0;
		}
		v[i * 4 + 0].position.x = x - r; v[i * 4 + 0].position.y = y;
		v[i * 4 + 1].position.x = x;     v[i * 4 + 1].position.y = y - r;
		v[i * 4 + 2].position.x = x + r; v[i * 4 + 2].position.y = y;
		v[i * 4 + 3].position.x = x;     v[i * 4 + 3].position.y = y + r;
		idx[i * 6 + 0] = i * 4; idx[i * 6 + 1] = i * 4 + 1; idx[i * 6 + 2] = i * 4 + 2;
		idx[i * 6 + 3] = i * 4; idx[i * 6 + 4] = i * 4 + 2; idx[i * 6 + 5] = i * 4 + 3;
	}
	SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
	SDL_RenderGeometry(renderer, NULL, v, STARS * 4, idx, STARS * 6);

	/* a shooting star every ~14 s */
	float cyc = fmodf(t, 14.0f);
	if (cyc < 0.9f)
	{
		float k = cyc / 0.9f;
		int seed = (int)(t / 14.0f);
		float x0 = 300 + (seed * 397) % 1300, y0 = 60 + (seed * 211) % 300;
		float hx = x0 + k * 520, hy = y0 + k * 210;
		float a = sinf(k * NV_PI);
		SDL_Vertex tr[3];
		SDL_Color head = { 0xFF, 0xFF, 0xFF, (uint8_t)(a * 220) }, tail = { 0x9E, 0xC1, 0xFF, 0 };
		tr[0].position.x = hx; tr[0].position.y = hy; tr[0].color = head;
		tr[1].position.x = hx - 220; tr[1].position.y = hy - 90; tr[1].color = tail;
		tr[2].position.x = hx - 214; tr[2].position.y = hy - 96; tr[2].color = tail;
		for (int k2 = 0; k2 < 3; k2++) tr[k2].tex_coord.x = tr[k2].tex_coord.y = 0;
		SDL_RenderGeometry(renderer, NULL, tr, 3, NULL, 0);
		nv_fill_circle(hx, hy, 3, (uint32_t)(0xFFFFFF00 | (uint8_t)(a * 230)));
	}
}

/* ===================================================================== */
/*  Text                                                                  */
/* ===================================================================== */

int draw_icon(int x, int y, char c);
int skip_icon(int x, int y, char c);

static int _line_h(int px)
{
	return (px * 4 + 2) / 3;
}

static int _plain_text(const char* s)
{
	for (; *s; s++)
		if ((unsigned char) *s < 32 && *s != '\n') return 0;
	return 1;
}

int nv_tx(int x, int y, const char* s, int px, int bold, uint32_t rgba)
{
	if (!s || !*s || !(rgba & 0xFF))
		return x;

	int sh = _line_h(px);

	/* plain text: one cached texture per line, one draw call */
	if (_plain_text(s))
		return ttf_draw_line(x, y, s, rgba, sh, bold ? 1 : 0);

	/* text with controller button icons */
	SetFontSize(px, sh - 4);
	SetFontColor(rgba, 0);
	ttf_set_weight(bold ? 1 : 0);
	int end = display_ttf_string(x, y, s, rgba, 0, px, sh, &draw_icon);
	ttf_set_weight(-1);
	return end;
}

int nv_tx_w(const char* s, int px, int bold)
{
	if (!s || !*s)
		return 0;

	int sh = _line_h(px);
	if (_plain_text(s))
		return ttf_line_width(s, sh, bold ? 1 : 0);

	SetFontSize(px, sh - 4);
	ttf_set_weight(bold ? 1 : 0);
	int w = display_ttf_string(0, 0, s, 0, 0, px, sh, &skip_icon);
	ttf_set_weight(-1);
	return w;
}

int nv_tx_r(int right, int y, const char* s, int px, int bold, uint32_t rgba)
{
	return nv_tx(right - nv_tx_w(s, px, bold), y, s, px, bold, rgba);
}

int nv_tx_c(int cx, int y, const char* s, int px, int bold, uint32_t rgba)
{
	return nv_tx(cx - nv_tx_w(s, px, bold) / 2, y, s, px, bold, rgba);
}

#define FIT_SLOTS 512
static struct { uint32_t h; int maxw, px, bold, len; } fit_cache[FIT_SLOTS];

void nv_tx_fit(int x, int y, int maxw, const char* s, int px, int bold, uint32_t rgba)
{
	char tmp[300];

	if (!s || !*s)
		return;

	/* remember where long strings were cut, so it is worked out once */
	uint32_t h = 2166136261u;
	for (const char* p = s; *p; p++) h = (h ^ (unsigned char) *p) * 16777619u;
	int slot = (h ^ (uint32_t) maxw * 31 ^ (uint32_t) px * 7 ^ bold) % FIT_SLOTS;
	if (fit_cache[slot].h == h && fit_cache[slot].maxw == maxw && fit_cache[slot].px == px && fit_cache[slot].bold == bold)
	{
		int len = fit_cache[slot].len;
		if (len < 0)
			nv_tx(x, y, s, px, bold, rgba);
		else
		{
			snprintf(tmp, sizeof(tmp), "%.*s\xE2\x80\xA6", len, s);
			nv_tx(x, y, tmp, px, bold, rgba);
		}
		return;
	}
	fit_cache[slot].h = h;
	fit_cache[slot].maxw = maxw;
	fit_cache[slot].px = px;
	fit_cache[slot].bold = bold;
	fit_cache[slot].len = -1;

	if (nv_tx_w(s, px, bold) <= maxw)
	{
		nv_tx(x, y, s, px, bold, rgba);
		return;
	}

	/* binary search the longest prefix that fits with an ellipsis */
	int lo = 0, hi = (int) strlen(s);
	if (hi > 250) hi = 250;
	while (lo < hi)
	{
		int mid = (lo + hi + 1) / 2;
		while (mid > lo && (s[mid] & 0xC0) == 0x80) mid--;
		if (mid <= lo) break;
		snprintf(tmp, sizeof(tmp), "%.*s\xE2\x80\xA6", mid, s);
		if (nv_tx_w(tmp, px, bold) <= maxw) lo = mid;
		else hi = mid - 1;
	}
	while (lo > 0 && (s[lo] & 0xC0) == 0x80) lo--;
	while (lo > 0 && s[lo - 1] == ' ') lo--;
	fit_cache[slot].len = lo;
	snprintf(tmp, sizeof(tmp), "%.*s\xE2\x80\xA6", lo, s);
	nv_tx(x, y, tmp, px, bold, rgba);
}

int nv_tx_wrap(int x, int y, int maxw, const char* s, int px, int bold, uint32_t rgba, int line_h, int max_lines)
{
	char line[400];
	int lines = 0;

	if (!s) return 0;

	while (*s && lines < max_lines)
	{
		int len = 0, fit = 0;

		if (*s == '\n') { s++; lines++; continue; }

		/* grow word by word while it fits */
		while (s[len] && s[len] != '\n')
		{
			int next = len;
			while (s[next] == ' ') next++;
			while (s[next] && s[next] != ' ' && s[next] != '\n') next++;
			if (next >= (int) sizeof(line) - 4) break;
			snprintf(line, sizeof(line), "%.*s", next, s);
			if (nv_tx_w(line, px, bold) > maxw && fit > 0) break;
			fit = next;
			len = next;
			if (nv_tx_w(line, px, bold) > maxw) break;
		}
		if (fit == 0) fit = len ? len : 1;

		snprintf(line, sizeof(line), "%.*s", fit, s);
		if (lines == max_lines - 1 && s[fit] && s[fit] != '\n')
			nv_tx_fit(x, y + lines * line_h, maxw, s, px, bold, rgba);
		else
			nv_tx(x, y + lines * line_h, line, px, bold, rgba);

		s += fit;
		while (*s == ' ') s++;
		if (*s == '\n') s++;
		lines++;
	}
	return lines;
}

/* ===================================================================== */
/*  Icons                                                                 */
/* ===================================================================== */

void nv_ui_load(void)
{
	LoadMenuTexture(APOLLO_APP_PATH "images/nv_glyphs64.png", nv_glyphs64_index);
	LoadMenuTexture(APOLLO_APP_PATH "images/nv_glyphs128.png", nv_glyphs128_index);
}

void nv_icon(int id, int x, int y, int size, uint32_t rgba)
{
	int big = size > 72;
	png_texture* t = &menu_textures[big ? nv_glyphs128_index : nv_glyphs64_index];
	int cell = big ? 128 : 64;

	if (!t->texture || id < 0 || id >= NVI_COUNT || !(rgba & 0xFF))
		return;

	SDL_Rect src = { (id % NVI_COLS) * cell, (id / NVI_COLS) * cell, cell, cell };
	SDL_Rect dst = { x, y, size, size };
	SDL_SetTextureBlendMode(t->texture, SDL_BLENDMODE_BLEND);
	SDL_SetTextureColorMod(t->texture, RGBA_R(rgba), RGBA_G(rgba), RGBA_B(rgba));
	SDL_SetTextureAlphaMod(t->texture, RGBA_A(rgba));
	SDL_RenderCopy(renderer, t->texture, &src, &dst);
}

void nv_tile(int id, int x, int y, int size, uint32_t c1, uint32_t c2, float a)
{
	int r = size * 27 / 100;
	nv_fill_round_vgrad(x, y, size, size, r, nv_alpha(c1, a), nv_alpha(c2, a));
	int g = size * 60 / 100;
	nv_icon(id, x + (size - g) / 2, y + (size - g) / 2, g, nv_alpha(0xFFFFFFFF, a));
}

/* ===================================================================== */
/*  Controls                                                              */
/* ===================================================================== */

#define BTN_H   60
#define BTN_PAD 27

int nv_button_w(const char* label, int icon)
{
	return BTN_PAD * 2 + nv_tx_w(label, NV_PX_SMALL, 1) + (icon >= 0 ? 36 : 0);
}

static int _button(int x, int y, const char* label, int icon, int focused, int danger, float a)
{
	int w = nv_button_w(label, icon);
	uint32_t fg;

	if (focused)
	{
		nv_fill_round(x - 5, y - 5, w + 10, BTN_H + 10, 23, nv_alpha(0xFFFFFF40, a));
		nv_fill_round(x, y, w, BTN_H, 18, nv_alpha(danger ? 0xFF6B7AFF : 0xFFFFFFFF, a));
		fg = danger ? 0xFFFFFFFF : NV_INK;
	}
	else
	{
		nv_fill_round(x, y, w, BTN_H, 18, nv_alpha(0xFFFFFF14, a));
		nv_stroke_round(x, y, w, BTN_H, 18, 2, nv_alpha(0xFFFFFF2E, a));
		fg = danger ? NV_DANGER_TEXT : NV_TEXT;
	}

	int tx = x + BTN_PAD;
	if (icon >= 0)
	{
		nv_icon(icon, tx, y + (BTN_H - 27) / 2, 27, nv_alpha(fg, a));
		tx += 36;
	}
	nv_tx(tx, y + (BTN_H - 28) / 2, label, NV_PX_SMALL, focused, nv_alpha(fg, a));
	return w;
}

int nv_button(int x, int y, const char* label, int icon, int focused, float a)
{
	return _button(x, y, label, icon, focused, 0, a);
}

int nv_button_danger(int x, int y, const char* label, int icon, int focused, float a)
{
	return _button(x, y, label, icon, focused, 1, a);
}

#define NV_TAB_KEYS 16
static struct { int x, y; float px, pw; } nv_tb[NV_TAB_KEYS];

int nv_tabs(int x, int y, const char* const* names, int n, int sel, int focused, float a)
{
	int w = 12, tx = x + 6, selx = tx, selw = 0;
	for (int i = 0; i < n; i++)
	{
		int tw = nv_tx_w(names[i], NV_PX_SMALL, 1) + 54;
		if (i == sel) { selx = tx; selw = tw; }
		tx += tw;
		w += tw;
	}

	/* the white pill slides to the selected tab */
	int slot = ((unsigned)(x * 13 + y * 7)) % NV_TAB_KEYS;
	if (nv_tb[slot].x != x || nv_tb[slot].y != y || !apollo_config.doAni)
	{
		nv_tb[slot].x = x;
		nv_tb[slot].y = y;
		nv_tb[slot].px = selx;
		nv_tb[slot].pw = selw;
	}
	nv_tb[slot].px = nv_spring(nv_tb[slot].px, selx, 26);
	nv_tb[slot].pw = nv_spring(nv_tb[slot].pw, selw, 26);

	if (focused)
	{
		float pulse = 0.55f + 0.25f * sinf(nv_time() * 5.0f);
		nv_stroke_round(x - 5, y - 5, w + 10, 63 + 10, 23, 3, nv_alpha(0xFFFFFFFF, a * pulse));
	}
	nv_fill_round(x, y, w, 63, 18, nv_alpha(0x00000040, a));
	nv_fill_round((int) nv_tb[slot].px, y + 6, (int) nv_tb[slot].pw, 51, 14, nv_alpha(0xFFFFFFFF, a));

	tx = x + 6;
	for (int i = 0; i < n; i++)
	{
		int tw = nv_tx_w(names[i], NV_PX_SMALL, 1) + 54;
		/* text turns dark while the pill is under it */
		float over = 1.0f - fabsf((tx + tw / 2) - (nv_tb[slot].px + nv_tb[slot].pw / 2)) / (tw * 0.6f);
		if (over < 0) over = 0;
		if (over > 1) over = 1;
		nv_tx(tx + 27, y + 17, names[i], NV_PX_SMALL, 1, nv_alpha(nv_mix(NV_TEXT2, NV_INK, over), a));
		tx += tw;
	}
	return w;
}

int nv_badge(int x, int y, const char* s, uint32_t fg, uint32_t bg, float a)
{
	int w = nv_tx_w(s, NV_PX_CAPS + 1, 1) + 30;
	nv_fill_round(x, y, w, 36, 12, nv_alpha(bg, a));
	nv_tx(x + 15, y + 6, s, NV_PX_CAPS + 1, 1, nv_alpha(fg, a));
	return w;
}

void nv_caps(int x, int y, const char* s, float a)
{
	nv_tx(x, y, s, NV_PX_CAPS, 1, nv_alpha(NV_FAINT, a));
}

void nv_hints(int x, int y, const char* s, float a)
{
	nv_tx(x, y, s, NV_PX_SMALL, 0, nv_alpha(0xC3C9D8FF, a));
}

void nv_empty(int cx, int cy, int icon, const char* title, const char* text, float a)
{
	nv_fill_circle(cx, cy - 60, 66, nv_alpha(0xFFFFFF12, a));
	nv_icon(icon, cx - 36, cy - 96, 72, nv_alpha(NV_MUTED, a));
	nv_tx_c(cx, cy + 30, title, NV_PX_H3, 1, nv_alpha(NV_TEXT, a));
	if (text)
		nv_tx_c(cx, cy + 84, text, NV_PX_SMALL, 0, nv_alpha(NV_MUTED, a));
}

/* ===================================================================== */
/*  Sections, menu bar and rail                                           */
/* ===================================================================== */

static const nv_section_t sections[SEC_COUNT] = {
	{ "Home",     "Pick up where you left off.",                              NVI_HOME,     0x5AA9FFFF, 0x2F5BFFFF },
	{ "Games",    "Every installed game with its exact version.",             NVI_GAMES,    0xB48CFFFF, 0x6A3CFFFF },
	{ "Cheats",   "Turn GoldHEN cheats on or off for each game.",             NVI_CHEATS,   0xFFC04DFF, 0xFF7A1AFF },
	{ "Saves",    "Back up, resign, unlock and patch your saves.",            NVI_SAVES,    0x43E3C8FF, 0x0E9F9AFF },
	{ "Files",    "Browse the HDD and USB like Finder.",                      NVI_FILES,    0x6CC6FFFF, 0x2D7FF9FF },
	{ "Library",  "Your own folders of songs and videos.",                    NVI_LIBRARY,  0xFF6FAEFF, 0xFF2D55FF },
	{ "Store",    "Homebrew apps, game updates, patches and downloads.",      NVI_DOWNLOAD, 0x64D2FFFF, 0x0A84FFFF },
	{ "Share",    "Open your PS4 files from a phone or PC browser, or FTP.",  NVI_SHARE,    0x5BE38FFF, 0x18A957FF },
	{ "Online",   "Community saves for your games.",                          NVI_ONLINE,   0x8C9BFFFF, 0x4253E6FF },
	{ "System",   "Temperatures, storage and console info.",                  NVI_SYSTEM,   0x9AA6BCFF, 0x4A5568FF },
	{ "Health",   "Drive health, system checks and game integrity.",          NVI_HEALTH,   0xFF8FA3FF, 0xE11D48FF },
	{ "Trophies", "Back up and manage trophies.",                             NVI_TROPHIES, 0xFFD966FF, 0xE5A000FF },
	{ "Settings", "Every option in one place.",                               NVI_SETTINGS, 0xC3CAD6FF, 0x6B7280FF },
};

const nv_section_t* nv_section(int i)
{
	return &sections[(i < 0 || i >= SEC_COUNT) ? 0 : i];
}

int nv_section_for_menu(int id)
{
	switch (id)
	{
	case MENU_NOVA_GAMES:    return SEC_GAMES;
	case MENU_HDD_SAVES:
	case MENU_USB_SAVES:
	case MENU_USER_BACKUP:
	case MENU_PS1VMC_SAVES:
	case MENU_PS2VMC_SAVES:
	case MENU_DCVMC_SAVES:   return SEC_SAVES;
	case MENU_NOVA_FILES:    return SEC_FILES;
	case MENU_NOVA_STORE:    return SEC_STORE;
	case MENU_NOVA_LIBRARY:
	case MENU_NOVA_MUSIC:    return SEC_LIBRARY;
	case MENU_NOVA_SHARE:    return SEC_SHARE;
	case MENU_ONLINE_DB:     return SEC_ONLINE;
	case MENU_NOVA_SYSTEM:   return SEC_SYSTEM;
	case MENU_NOVA_HEALTH:   return SEC_HEALTH;
	case MENU_TROPHIES:      return SEC_TROPHIES;
	case MENU_SETTINGS:
	case MENU_CREDITS:       return SEC_SETTINGS;
	case MENU_PATCHES:
	case MENU_PATCH_VIEW:
	case MENU_CODE_OPTIONS:
	case MENU_SAVE_DETAILS:
	case MENU_HEX_EDITOR:
		return (last_menu_id[MENU_PATCHES] == MENU_ONLINE_DB) ? SEC_ONLINE :
		       (last_menu_id[MENU_PATCHES] == MENU_TROPHIES) ? SEC_TROPHIES :
		       (last_menu_id[MENU_PATCHES] == MENU_NOVA_GAMES) ? SEC_GAMES : SEC_SAVES;
	}
	return SEC_HOME;
}

void nv_open_section(int i)
{
	switch (i)
	{
	case SEC_HOME:     nv_set_menu(MENU_MAIN_SCREEN); break;
	case SEC_GAMES:    nv_games_open(2); break;
	case SEC_CHEATS:   nv_games_open(0); break;
	case SEC_SAVES:    nv_set_menu(MENU_HDD_SAVES); break;
	case SEC_FILES:    nv_set_menu(MENU_NOVA_FILES); break;
	case SEC_LIBRARY:  nv_set_menu(MENU_NOVA_LIBRARY); break;
	case SEC_STORE:    nv_set_menu(MENU_NOVA_STORE); break;
	case SEC_SHARE:    nv_set_menu(MENU_NOVA_SHARE); break;
	case SEC_ONLINE:   nv_set_menu(MENU_ONLINE_DB); break;
	case SEC_SYSTEM:   nv_set_menu(MENU_NOVA_SYSTEM); break;
	case SEC_HEALTH:   nv_set_menu(MENU_NOVA_HEALTH); break;
	case SEC_TROPHIES: nv_set_menu(MENU_TROPHIES); break;
	case SEC_SETTINGS: nv_set_menu(MENU_SETTINGS); break;
	}
}

static int _weekday(int y, int m, int d)
{
	static const int t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
	if (m < 3) y -= 1;
	return (y + y / 4 - y / 100 + y / 400 + t[(m - 1) % 12] + d) % 7;
}

void nv_menubar(float a)
{
	static uint32_t last = 0;
	static char s_temp[16] = "", s_ip[32] = "", s_time[32] = "";
	static const char* days[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };

	if (!last || SDL_GetTicks() - last > 1000)
	{
		TimeTable tt;
		int t = nv_cpu_temp();

		last = SDL_GetTicks();
		if (t > 0) snprintf(s_temp, sizeof(s_temp), "%d\xC2\xB0" "C", t);
		else s_temp[0] = 0;
		snprintf(s_ip, sizeof(s_ip), "%s", nv_local_ip());
		memset(&tt, 0, sizeof(tt));
		sceRtcGetCurrentClockLocalTime(&tt);
		if (tt.month >= 1 && tt.month <= 12)
			snprintf(s_time, sizeof(s_time), "%s %d:%02d", days[_weekday(tt.year, tt.month, tt.day)], tt.hour, tt.minute);
	}

	nv_fill_rect(0, 0, SCREEN_WIDTH, NV_BAR_H, nv_alpha(0x0A0C1659, a));
	nv_fill_rect(0, NV_BAR_H - 2, SCREEN_WIDTH, 2, nv_alpha(0xFFFFFF0F, a));

	if (menu_textures[logo_png_index].texture)
		DrawTexture(&menu_textures[logo_png_index], 34, 11, 0, 38, 38, nv_alpha(0xFFFFFFFF, a));
	nv_tx(84, 16, "Nova Vault", NV_PX_SMALL, 1, nv_alpha(NV_TEXT, a));

	int x = SCREEN_WIDTH - 36;
	x -= nv_tx_w(s_time, NV_PX_TINY + 1, 1);
	nv_tx(x, 17, s_time, NV_PX_TINY + 1, 1, nv_alpha(NV_TEXT, a));

	x -= 30 + nv_tx_w(s_ip, NV_PX_TINY + 1, 0);
	nv_tx(x, 17, s_ip, NV_PX_TINY + 1, 0, nv_alpha(NV_TEXT2, a));
	nv_icon(NVI_SHARE, x - 30, 18, 22, nv_alpha(NV_TEXT2, a));
	x -= 30;

	if (s_temp[0])
	{
		x -= 30 + nv_tx_w(s_temp, NV_PX_TINY + 1, 0);
		nv_tx(x, 17, s_temp, NV_PX_TINY + 1, 0, nv_alpha(NV_TEXT2, a));
		nv_icon(NVI_THERMO, x - 28, 18, 22, nv_alpha(NV_TEXT2, a));
		x -= 28;
	}

	if (nv_music_active())
	{
		x -= 36;
		nv_icon(nv_music_paused() ? NVI_PAUSE : NVI_MUSIC, x, 18, 22, nv_alpha(0xFF9ACBFF, a));
	}
	if (nv_ftp_running() || nv_web_running())
	{
		x -= 40;
		nv_fill_circle(x + 9, 30, 6, nv_alpha(NV_OK, a));
	}
}

void nv_rail(int active, float a)
{
	nv_glass(NV_MARGIN, NV_TOP, NV_RAIL_W, NV_BOTTOM - NV_TOP, NV_RADIUS, a);

	/* 13 sections: 56 px tiles every 71 px fit between the menu bar and the bottom edge */
	int y = NV_TOP + 16;
	for (int i = 0; i < SEC_COUNT; i++)
	{
		const nv_section_t* s = &sections[i];
		int x = NV_MARGIN + (NV_RAIL_W - 56) / 2;

		if (i == active)
			nv_stroke_round(x - 5, y - 5, 66, 66, 20, 4, nv_alpha(0xFFFFFFD9, a));
		nv_tile(s->icon, x, y, 56, s->c1, s->c2, a * (i == active ? 1.0f : 0.72f));
		y += 71;
	}
}

void nv_shell(int active)
{
	float a = nv_screen_t();
	nv_wallpaper();
	nv_menubar(1.0f);
	nv_rail(active, 1.0f);
	(void) a;
}

/* ===================================================================== */
/*  Context menu                                                          */
/* ===================================================================== */

void nv_menu_open(nv_menu_t* m, const char* title)
{
	memset(m, 0, sizeof(*m));
	snprintf(m->title, sizeof(m->title), "%s", title ? title : "");
	m->open = 1;
	m->t = apollo_config.doAni ? 0.0f : 1.0f;
}

void nv_menu_add(nv_menu_t* m, int id, int icon, const char* label, int danger)
{
	if (m->count >= NV_MENU_MAX) return;
	m->ids[m->count] = id;
	m->icons[m->count] = icon;
	m->danger[m->count] = danger;
	snprintf(m->labels[m->count], sizeof(m->labels[0]), "%s", label);
	m->count++;
}

int nv_menu_input(nv_menu_t* m)
{
	if (!m->open) return -1;

	/* an empty menu can only be closed (and must not divide by zero below) */
	if (m->count <= 0)
	{
		if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE) || orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_TRIANGLE) ||
			orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS))
		{
			m->open = 0;
			return -2;
		}
		return -1;
	}
	if (m->sel < 0 || m->sel >= m->count)
		m->sel = 0;

	if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_UP))
		m->sel = (m->sel + m->count - 1) % m->count;
	else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_DOWN))
		m->sel = (m->sel + 1) % m->count;
	else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE) || orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_TRIANGLE))
	{
		m->open = 0;
		return -2;
	}
	else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS) && m->count)
	{
		m->open = 0;
		return m->ids[m->sel];
	}
	return -1;
}

void nv_menu_draw(nv_menu_t* m, int x, int y)
{
	if (!m->open) return;

	m->t = nv_spring(m->t * 100, 100, 26) / 100.0f;
	float a = m->t;
	int row = 60, w = 540;
	int vis = m->count < NV_MENU_VISIBLE ? m->count : NV_MENU_VISIBLE;
	int h = 78 + vis * row + 18;

	/* long lists scroll so the selection stays in view */
	int first = (int)(m->scroll + 0.5f);
	if (m->sel < first) first = m->sel;
	if (m->sel >= first + vis) first = m->sel - vis + 1;
	if (first > m->count - vis) first = m->count - vis;
	if (first < 0) first = 0;
	m->scroll = nv_spring(m->scroll, first, 22);

	if (y + h > NV_BOTTOM) y = NV_BOTTOM - h;
	if (y < NV_TOP) y = NV_TOP;
	if (x + w > NV_MAIN_R) x = NV_MAIN_R - w;
	y += (int)((1 - a) * 18);

	nv_fill_rect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, nv_alpha(0x00000059, a));
	nv_shadow(x, y, w, h, 24, a);
	nv_fill_round(x, y, w, h, 24, nv_alpha(0x23283EF5, a));
	nv_stroke_round(x, y, w, h, 24, 2, nv_alpha(0xFFFFFF24, a));
	nv_tx_fit(x + 30, y + 24, w - 60, m->title, NV_PX_TINY, 1, nv_alpha(NV_FAINT, a));

	int ry = y + 72;
	float sc = m->scroll;
	SDL_Rect clip = { x, ry - 4, w, vis * row + 4 };
	SDL_RenderSetClipRect(renderer, &clip);
	nv_row_sel(30, x + 12, ry + (int)((m->sel - sc) * row), w - 24, row - 6, 14, a);
	for (int i = (int) sc; i < m->count && i <= (int) sc + vis; i++)
	{
		int iy = ry + (int)((i - sc) * row);
		uint32_t c = m->danger[i] ? NV_DANGER_TEXT : NV_TEXT;
		if (m->icons[i] >= 0)
			nv_icon(m->icons[i], x + 30, iy + 14, 27, nv_alpha(c, a));
		nv_tx_fit(x + 78, iy + 13, w - 108, m->labels[i], NV_PX_BODY - 1, i == m->sel, nv_alpha(c, a));
	}
	SDL_RenderSetClipRect(renderer, NULL);
	if (m->count > vis)
	{
		/* scroll bar */
		int track = vis * row - 12, bar = track * vis / m->count;
		int by = ry + 6 + (int)((track - bar) * (sc / (float)(m->count - vis)));
		nv_fill_round(x + w - 12, by, 5, bar, 2, nv_alpha(0xFFFFFF40, a));
	}
}

/* ---------- toast: a short message that slides up and fades ---------- */

static char toast_text[200] = "";
static uint32_t toast_ticks = 0;

void nv_toast(const char* fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(toast_text, sizeof(toast_text), fmt, ap);
	va_end(ap);
	toast_ticks = SDL_GetTicks();
}

void nv_toast_draw(void)
{
	uint32_t d = SDL_GetTicks() - toast_ticks;
	if (!toast_text[0] || d > 2200)
		return;

	float a = d < 200 ? d / 200.0f : d > 1800 ? (2200 - d) / 400.0f : 1.0f;
	float k = nv_ease_out(d / 300.0f);
	int w = nv_tx_w(toast_text, NV_PX_SMALL, 1) + 108;
	int x = (SCREEN_WIDTH - w) / 2, y = NV_BOTTOM - 120 + (int)((1 - k) * 30);

	nv_shadow(x, y, w, 72, 36, a);
	nv_fill_round(x, y, w, 72, 36, nv_alpha(0x262B42F5, a));
	nv_stroke_round(x, y, w, 72, 36, 2, nv_alpha(0xFFFFFF26, a));
	nv_fill_circle(x + 42, y + 36, 18, nv_alpha(NV_GREEN, a));
	nv_icon(NVI_CHECK, x + 30, y + 24, 24, nv_alpha(0xFFFFFFFF, a));
	nv_tx(x + 78, y + 21, toast_text, NV_PX_SMALL, 1, nv_alpha(NV_TEXT, a));
}

/* blocking picker sheet (used from actions that run outside a screen) */
int nv_pick(const char* title, const char* const* items, int n, int sel)
{
	nv_menu_t m;
	int picked = -1;

	nv_menu_open(&m, title);
	for (int i = 0; i < n; i++)
		nv_menu_add(&m, i, -1, items[i], 0);
	m.sel = (sel >= 0 && sel < n) ? sel : 0;
	nv_row_sel_snap(30);

	while (m.open)
	{
		SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0xFF);
		SDL_RenderClear(renderer);
		nv_frame_begin();
		orbisPadUpdate();

		int r = nv_menu_input(&m);
		if (r >= 0) picked = r;

		nv_wallpaper();
		nv_menubar(1.0f);
		nv_menu_draw(&m, (SCREEN_WIDTH - 540) / 2, 300);
		SDL_RenderPresent(renderer);
	}

	return picked;
}
