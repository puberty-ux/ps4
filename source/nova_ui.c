/*
 * Nova Vault - UI kit: rounded glass panels, spring animation, text helpers
 * and the new main dashboard.
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <mini18n.h>
#include <SDL2/SDL.h>

#include "saves.h"
#include "menu.h"
#include "libfont.h"
#include "nova.h"

#define NV_PI 3.14159265f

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

void nv_frame_begin(void)
{
	uint32_t now = SDL_GetTicks();

	if (nv_last_ticks)
		nv_frame_dt = (now - nv_last_ticks) / 1000.0f;

	// clamp: dialogs block the loop, don't jump on return
	if (nv_frame_dt > 0.05f || nv_frame_dt <= 0.0f)
		nv_frame_dt = 1.0f / 60.0f;

	nv_last_ticks = now;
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
	float t = (SDL_GetTicks() - nv_enter_ticks) / 320.0f;
	return nv_ease_out(t);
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

void nv_panel(int x, int y, int w, int h, float a)
{
	nv_shadow(x, y, w, h, 28, a);
	nv_fill_round_vgrad(x, y, w, h, 28, nv_alpha(0x1A2236E0, a), nv_alpha(0x121827E6, a));
	nv_stroke_round(x, y, w, h, 28, 2, nv_alpha(0xFFFFFF16, a));
}

/* selection pill that glides between rows; one per key (screen) */
#define NV_HL_KEYS 32
static struct { float x, y, w, h; int init; } nv_hl[NV_HL_KEYS];

void nv_highlight(int key, int x, int y, int w, int h, float a)
{
	key = (key < 0 ? -key : key) % NV_HL_KEYS;

	if (!nv_hl[key].init || fabsf(nv_hl[key].y - y) > 900)
	{
		nv_hl[key].x = x; nv_hl[key].y = y; nv_hl[key].w = w; nv_hl[key].h = h;
		nv_hl[key].init = 1;
	}

	nv_hl[key].x = nv_spring(nv_hl[key].x, x, 18);
	nv_hl[key].y = nv_spring(nv_hl[key].y, y, 18);
	nv_hl[key].w = nv_spring(nv_hl[key].w, w, 18);
	nv_hl[key].h = nv_spring(nv_hl[key].h, h, 18);

	int hx = nv_hl[key].x, hy = nv_hl[key].y, hw = nv_hl[key].w, hh = nv_hl[key].h;

	nv_fill_round(hx - 4, hy - 4, hw + 8, hh + 8, 20, nv_alpha(0x4D8DFF22, a));
	nv_fill_round_vgrad(hx, hy, hw, hh, 16, nv_alpha(0x3A6FE0F0, a), nv_alpha(0x2B58C4F0, a));
	nv_stroke_round(hx, hy, hw, hh, 16, 2, nv_alpha(0xFFFFFF40, a));
}

/* selection overlay drawn on top of Apollo's list text: translucent, spring animated */
void nv_select_bar(int key, int x, int y, int w, int h, uint8_t alpha)
{
	float a = alpha / 255.0f;
	key = 16 + ((key < 0 ? -key : key) % 16);

	if (!nv_hl[key].init || fabsf(nv_hl[key].y - y) > 600 || fabsf(nv_hl[key].x - x) > 600)
	{
		nv_hl[key].x = x; nv_hl[key].y = y; nv_hl[key].w = w; nv_hl[key].h = h;
		nv_hl[key].init = 1;
	}
	nv_hl[key].x = nv_spring(nv_hl[key].x, x, 20);
	nv_hl[key].y = nv_spring(nv_hl[key].y, y, 20);
	nv_hl[key].w = nv_spring(nv_hl[key].w, w, 20);

	int hx = nv_hl[key].x, hy = nv_hl[key].y, hw = nv_hl[key].w;
	nv_fill_round(hx, hy - 4, hw, h + 8, 14, nv_alpha(0x4D8DFF30, a));
	nv_stroke_round(hx, hy - 4, hw, h + 8, 14, 2, nv_alpha(0x7EAEFFA0, a));
	nv_fill_round(hx + 8, hy + 4, 6, h - 8, 3, nv_alpha(0x7EAEFFFF, a));
}

void nv_progress(int x, int y, int w, int h, float frac, uint32_t rgba)
{
	if (frac < 0) frac = 0;
	if (frac > 1) frac = 1;

	nv_fill_round(x, y, w, h, h / 2, 0xFFFFFF18);
	if (frac > 0)
		nv_fill_round(x, y, (int)(w * frac) < h ? h : (int)(w * frac), h, h / 2, rgba);
}

void nv_toggle(int x, int y, int on, float a)
{
	nv_fill_round(x, y, 76, 40, 20, nv_alpha(on ? NV_ACCENT_DEEP : 0x3A4560FF, a));
	nv_fill_circle(on ? x + 56 : x + 20, y + 20, 16, nv_alpha(0xFFFFFFFF, a));
}

/* ===================================================================== */
/*  Text                                                                  */
/* ===================================================================== */

int nv_text(int x, int y, const char* s, int sw, int sh, uint32_t rgba)
{
	if (!s || !(rgba & 0xFF)) return x;
	SetFontAlign(FONT_ALIGN_LEFT);
	SetFontSize(sw, sh);
	SetFontColor(rgba, 0);
	return (int) DrawString(x, y, s);
}

int nv_text_width(const char* s, int sw, int sh)
{
	if (!s) return 0;
	SetFontSize(sw, sh);
	return WidthFromStr(s);
}

int nv_text_right(int x, int y, const char* s, int sw, int sh, uint32_t rgba)
{
	return nv_text(x - nv_text_width(s, sw, sh), y, s, sw, sh, rgba);
}

int nv_text_center(int cx, int y, const char* s, int sw, int sh, uint32_t rgba)
{
	return nv_text(cx - nv_text_width(s, sw, sh) / 2, y, s, sw, sh, rgba);
}

void nv_text_fit(int x, int y, int maxw, const char* s, int sw, int sh, uint32_t rgba)
{
	char buf[256];

	if (!s) return;
	snprintf(buf, sizeof(buf), "%s", s);

	if (nv_text_width(buf, sw, sh) > maxw)
	{
		/* binary search the longest prefix that fits with an ellipsis */
		int lo = 0, hi = (int) strlen(buf), len = (int) strlen(buf);
		char tmp[260];

		while (lo < hi)
		{
			int mid = (lo + hi + 1) / 2;
			while (mid > 0 && (buf[mid] & 0xC0) == 0x80) mid--;   /* UTF-8 boundary */
			if (mid <= lo) { hi = lo; break; }
			snprintf(tmp, sizeof(tmp), "%.*s\xE2\x80\xA6", mid, buf);
			if (nv_text_width(tmp, sw, sh) <= maxw) lo = mid;
			else hi = mid - 1;
		}
		while (lo > 0 && (buf[lo] & 0xC0) == 0x80) lo--;
		while (lo > 0 && buf[lo - 1] == ' ') lo--;
		(void) len;
		snprintf(tmp, sizeof(tmp), "%.*s\xE2\x80\xA6", lo, buf);
		nv_text(x, y, tmp, sw, sh, rgba);
		return;
	}
	nv_text(x, y, buf, sw, sh, rgba);
}

int nv_pill(int x, int y, const char* s, uint32_t fg, uint32_t bg, float a)
{
	int w = nv_text_width(s, NV_FONT_TINY) + 36;
	nv_fill_round(x, y, w, 44, 22, nv_alpha(bg, a));
	nv_text(x + 18, y + 4, s, NV_FONT_TINY, nv_alpha(fg, a));
	return w;
}

void nv_header(const char* title, const char* subtitle, float a)
{
	float t = nv_screen_t();
	int dy = (int)((1.0f - t) * 24);

	nv_text(110, 40 + dy, title, NV_FONT_HERO, nv_alpha(NV_TEXT, a * t));
	if (subtitle)
		nv_text(112, 122 + dy, subtitle, NV_FONT_SMALL, nv_alpha(NV_MUTED, a * t));
}

void nv_icon_tile(int x, int y, int size, const char* label, uint32_t bg, float a)
{
	nv_fill_round(x, y, size, size, size / 4, nv_alpha(bg, a));
	if (label)
		nv_text_center(x + size / 2, y + size / 2 - 26, label, NV_FONT_SMALL, nv_alpha(0xFFFFFFFF, a));
}

/* ===================================================================== */
/*  Main dashboard                                                        */
/* ===================================================================== */

typedef struct
{
	const char* name;
	const char* desc;
	const char* glyph;   /* short label drawn on the coloured tile */
	uint32_t    tint;
	int         menu;
} nv_dash_item_t;

static const nv_dash_item_t dash_items[] = {
	{ "Games & Cheats",  "Your installed games with their exact version. Download GoldHEN cheats made for that version and community saves, in one place.", "GM", 0x2E6BE6FF, MENU_NOVA_GAMES },
	{ "HDD Saves",       "Saves on the internal drive: resign, unlock, apply save patches, copy to USB, export decrypted files.", "HD", 0x24456EFF, MENU_HDD_SAVES },
	{ "USB Saves",       "Saves on USB drives: import to the PS4, resign for your account, convert PS1/PS2 formats.", "US", 0x1F5A5AFF, MENU_USB_SAVES },
	{ "Online Saves",    "Community saves from the Apollo database. Nova backs up your save to USB and asks before replacing it.", "DB", 0x13506AFF, MENU_ONLINE_DB },
	{ "File Explorer",   "Browse the HDD and USB. Copy, cut, paste, rename, zip, unzip 7z/rar, see file details and install PKGs.", "FX", 0x5B3FA8FF, MENU_NOVA_FILES },
	{ "Network & FTP",   "Start an FTP server to reach your PS4 from a PC, or browse a PC/NAS FTP server and download files.", "FT", 0x1F7A57FF, MENU_NOVA_NETWORK },
	{ "Stream",          "Stream your PS4 screen to a PC or phone with Remote Play, step by step.", "ST", 0x8A3D6BFF, MENU_NOVA_STREAM },
	{ "System & Fan",    "Live temperatures, fan threshold with an automatic safety mode, storage and system info.", "SY", 0x8A5A1EFF, MENU_NOVA_SYSTEM },
	{ "Trophies",        "Back up trophy sets, lock or unlock trophies (local only).", "TR", 0x6B5B1EFF, MENU_TROPHIES },
	{ "User Tools",      "Account activation, database rebuild, passcode recovery and other tools.", "UT", 0x404B66FF, MENU_USER_BACKUP },
	{ "Settings",        "Sound, animations, sort order, online database and update options.", "SE", 0x3A4560FF, MENU_SETTINGS },
	{ "About",           "Credits: Nova Vault is built on Apollo Save Tool by Bucanero.", "AB", 0x3A4560FF, MENU_CREDITS },
};

#define DASH_COUNT ((int)(sizeof(dash_items) / sizeof(dash_items[0])))

int nv_dashboard_count(void)
{
	return DASH_COUNT;
}

int nv_dashboard_target(int sel)
{
	if (sel < 0 || sel >= DASH_COUNT)
		return MENU_MAIN_SCREEN;
	return dash_items[sel].menu;
}

static void _draw_wrapped(int x, int y, int maxw, const char* text, int sw, int sh, uint32_t rgba, int line_h, int max_lines)
{
	char line[256] = "";
	char word[128];
	const char* p = text;
	int lines = 0;

	while (*p && lines < max_lines)
	{
		int n = 0;
		while (*p == ' ') p++;
		while (*p && *p != ' ' && n < (int)sizeof(word) - 1) word[n++] = *p++;
		word[n] = 0;
		if (!n) break;

		char test[384];
		snprintf(test, sizeof(test), "%s%s%s", line, line[0] ? " " : "", word);
		if (nv_text_width(test, sw, sh) > maxw && line[0])
		{
			nv_text(x, y + lines * line_h, line, sw, sh, rgba);
			lines++;
			snprintf(line, sizeof(line), "%s", word);
		}
		else
			snprintf(line, sizeof(line), "%s", test);
	}

	if (line[0] && lines < max_lines)
		nv_text(x, y + lines * line_h, line, sw, sh, rgba);
}

static void _stat_tile(int x, int y, int w, const char* label, const char* value, uint32_t dot, float a)
{
	nv_fill_round(x, y, w, 150, 22, nv_alpha(0x0E1320C0, a));
	nv_stroke_round(x, y, w, 150, 22, 2, nv_alpha(0xFFFFFF10, a));
	nv_fill_circle(x + 34, y + 44, 8, nv_alpha(dot, a));
	nv_text(x + 56, y + 22, label, NV_FONT_TINY, nv_alpha(NV_MUTED, a));
	nv_text_fit(x + 28, y + 72, w - 56, value, NV_FONT_BODY, nv_alpha(NV_TEXT, a));
}

void nv_draw_dashboard(int sel)
{
	static uint32_t stat_ticks = 0;
	static char s_temp[32] = "--", s_ip[32] = "--", s_space[48] = "--", s_ftp[48] = "Off";
	static uint32_t c_temp = NV_FAINT, c_ftp = NV_FAINT;

	float t = nv_screen_t();
	float a = t;
	int slide = (int)((1.0f - t) * 60);

	// refresh the live tiles twice a second
	if (SDL_GetTicks() - stat_ticks > 500 || !stat_ticks)
	{
		int temp = nv_cpu_temp();
		uint64_t total = 0;
		int free_mb = nv_free_space_mb("/user", &total);

		stat_ticks = SDL_GetTicks();
		if (temp > 0)
		{
			snprintf(s_temp, sizeof(s_temp), "%d C", temp);
			c_temp = (temp >= 80) ? NV_DANGER : (temp >= 70) ? NV_WARN : NV_OK;
		}
		else
			snprintf(s_temp, sizeof(s_temp), "%s", _("N/A"));

		snprintf(s_ip, sizeof(s_ip), "%s", nv_local_ip());

		if (free_mb >= 0)
			snprintf(s_space, sizeof(s_space), "%.1f GB %s", free_mb / 1024.0, _("free"));

		if (nv_ftp_running())
		{
			snprintf(s_ftp, sizeof(s_ftp), "%s :%d", _("On"), nv_ftp_port());
			c_ftp = NV_OK;
		}
		else
		{
			snprintf(s_ftp, sizeof(s_ftp), "%s", _("Off"));
			c_ftp = NV_FAINT;
		}
	}

	DrawBackgroundTexture(0, 0xFF);

	/* ---- sidebar ---- */
	int sx = 48 - slide, sy = 48, sw = 520, sh = SCREEN_HEIGHT - 96;
	nv_panel(sx, sy, sw, sh, a);

	DrawTexture(&menu_textures[logo_png_index], sx + 30, sy + 30, 0, 92, 90, nv_alpha(0xFFFFFFFF, a));
	nv_text(sx + 140, sy + 34, APP_NAME, NV_FONT_TITLE, nv_alpha(NV_TEXT, a));
	nv_text(sx + 142, sy + 94, APP_TAGLINE, NV_FONT_TINY, nv_alpha(NV_MUTED, a));

	int list_y = sy + 160, row_h = 66;
	nv_highlight(0, sx + 18, list_y + sel * row_h, sw - 36, row_h - 8, a);

	for (int i = 0; i < DASH_COUNT; i++)
	{
		int ry = list_y + i * row_h;
		int on = (i == sel);
		nv_fill_round(sx + 34, ry + 9, 40, 40, 11, nv_alpha(dash_items[i].tint, a));
		nv_text_center(sx + 54, ry + 11, dash_items[i].glyph, NV_FONT_TINY, nv_alpha(0xFFFFFFFF, a));
		nv_text(sx + 94, ry + 6, _(dash_items[i].name), NV_FONT_BODY, nv_alpha(on ? 0xFFFFFFFF : 0xC9D2E4FF, a));
	}

	/* ---- right side ---- */
	int rx = 616 + slide / 2, rw = SCREEN_WIDTH - rx - 48;

	nv_text(rx, 60, _("Welcome back"), NV_FONT_HERO, nv_alpha(NV_TEXT, a));
	nv_text(rx + 2, 142, _("Pick a section on the left. Nothing risky happens without asking you first."), NV_FONT_SMALL, nv_alpha(NV_MUTED, a));

	// selected section card
	int cy = 220, ch = 380;
	nv_panel(rx, cy, rw, ch, a);
	nv_fill_round(rx + 40, cy + 40, 150, 150, 38, nv_alpha(dash_items[sel].tint, a));
	nv_text_center(rx + 115, cy + 82, dash_items[sel].glyph, NV_FONT_TITLE, nv_alpha(0xFFFFFFFF, a));
	nv_text(rx + 230, cy + 44, _(dash_items[sel].name), NV_FONT_HERO, nv_alpha(NV_TEXT, a));
	_draw_wrapped(rx + 232, cy + 136, rw - 290, _(dash_items[sel].desc), NV_FONT_SMALL, nv_alpha(0xC9D2E4FF, a), 52, 4);

	int bx = rx + 232, by = cy + ch - 96;
	nv_fill_round_vgrad(bx, by, 300, 64, 18, nv_alpha(0x3A78F0FF, a), nv_alpha(0x2B5CCCFF, a));
	nv_text_center(bx + 150, by + 8, "\x10 " "Open", NV_FONT_BODY, nv_alpha(0xFFFFFFFF, a));

	// live tiles
	int ty = cy + ch + 40, tw = (rw - 3 * 28) / 4;
	_stat_tile(rx,                  ty, tw, _("Temperature"), s_temp, c_temp, a);
	_stat_tile(rx + (tw + 28),      ty, tw, _("PS4 IP address"), s_ip, NV_ACCENT, a);
	_stat_tile(rx + (tw + 28) * 2,  ty, tw, _("Internal storage"), s_space, NV_VIOLET, a);
	_stat_tile(rx + (tw + 28) * 3,  ty, tw, _("FTP server"), s_ftp, c_ftp, a);

	// music keeps playing in the background: mini player
	int music = nv_draw_mini_player(rx, ty + 180, rw, a);

	// footer
	nv_text(rx, SCREEN_HEIGHT - 118, music ? "\x10 Open    \x11 Now playing    OPTIONS Pause    \x13 Exit"
		: "\x10 Open    \x13 Exit    Up/Down Move", NV_FONT_SMALL, nv_alpha(NV_MUTED, a));
	nv_text_right(SCREEN_WIDTH - 60, SCREEN_HEIGHT - 118, "v" APOLLO_VERSION, NV_FONT_SMALL, nv_alpha(NV_FAINT, a));
}
