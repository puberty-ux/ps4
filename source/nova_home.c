/*
 * Nova Vault - Home: sidebar of sections, "continue" card and live widgets
 * (approved board C, "Home option 1 - Sidebar").
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <mini18n.h>
#include <orbis/Rtc.h>

#include "saves.h"
#include "menu.h"
#include "settings.h"
#include "orbisPad.h"
#include "nova.h"

/* shared with the games screen */
nv_game_t* nv_games_last(void);
void nv_games_ensure(void);
void nv_games_open_title(const char* title_id, int tab, int action);
png_texture* nv_game_icon_tex(const nv_game_t* g);

static int home_sel = 0;
static int home_focus = 0;      /* 0 sidebar, 1 continue card buttons */
static int home_btn = 0;

void nv_home_input(void)
{
	nv_games_ensure();

	if (home_focus == 0)
	{
		if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_UP))
			home_sel = (home_sel + SEC_COUNT - 1) % SEC_COUNT;
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_DOWN))
			home_sel = (home_sel + 1) % SEC_COUNT;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_RIGHT) && nv_games_last())
		{
			home_focus = 1;
			home_btn = 0;
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS))
		{
			nv_press();
			if (home_sel != SEC_HOME)
			{
				nv_open_section(home_sel);
				return;
			}
			if (nv_games_last())
			{
				home_focus = 1;
				home_btn = 0;
			}
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE) && show_dialog(DIALOG_TYPE_YESNO, _("Exit Nova Vault?")))
		{
			extern int close_app;
			close_app = 1;
		}
	}
	else
	{
		nv_game_t* g = nv_games_last();

		if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_LEFT))
		{
			if (home_btn == 0) home_focus = 0;
			else home_btn--;
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_RIGHT) && home_btn < 2)
			home_btn++;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE) || orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_UP))
			home_focus = 0;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS) && g)
		{
			nv_games_open_title(g->title_id, home_btn == 1 ? 1 : 0, home_btn == 2 ? 1 : 0);
			return;
		}
	}

	if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_SQUARE) && nv_music_active())
	{
		nv_set_menu(MENU_NOVA_MUSIC);
		return;
	}
	if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_OPTIONS) && nv_music_active())
		nv_music_toggle();

	nv_home_draw();
}

static const char* _greeting(void)
{
	TimeTable tt;
	memset(&tt, 0, sizeof(tt));
	sceRtcGetCurrentClockLocalTime(&tt);
	if (tt.month < 1 || tt.month > 12)
		return _("Welcome back.");
	if (tt.hour < 5)  return _("Good night.");
	if (tt.hour < 12) return _("Good morning.");
	if (tt.hour < 18) return _("Good afternoon.");
	return _("Good evening.");
}

static void _widget(int x, int y, int w, int h, const char* title, float a)
{
	nv_glass(x, y, w, h, 30, a);
	nv_tx(x + 24, y + 22, title, NV_PX_SMALL - 1, 0, nv_alpha(NV_MUTED, a));
}

static void _draw_widgets(int x, int y, int w, int h, float a)
{
	static uint32_t last = 0;
	static int temp = -1, free_mb = -1;
	static uint64_t total = 0;
	char buf[96];
	int gap = 21, cw = (w - gap * 3) / 4;

	if (!last || SDL_GetTicks() - last > 1000)
	{
		last = SDL_GetTicks();
		temp = nv_cpu_temp();
		free_mb = nv_free_space_mb("/user", &total);
	}

	/* storage */
	_widget(x, y, cw, h, _("Storage"), a);
	float used = (free_mb >= 0 && total) ? 1.0f - (float) free_mb / total : 0;
	used *= nv_stagger(4);
	nv_ring(x + 24 + 63, y + 90 + 63, 63, 14, used, 0x7C9BFFFF, a);
	snprintf(buf, sizeof(buf), "%d%%", (int)(used * 100 + 0.5f));
	nv_tx_c(x + 24 + 63, y + 90 + 46, buf, NV_PX_SMALL, 1, nv_alpha(NV_TEXT, a));
	if (free_mb >= 0)
		snprintf(buf, sizeof(buf), "%.1f GB %s", free_mb / 1024.0, _("free"));
	else
		snprintf(buf, sizeof(buf), "%s", _("Unknown"));
	nv_tx(x + 24, y + 250, buf, NV_PX_BODY + 3, 1, nv_alpha(NV_TEXT, a));
	if (total)
	{
		snprintf(buf, sizeof(buf), "%s %.0f GB", _("of"), total / 1024.0);
		nv_tx(x + 24, y + 292, buf, NV_PX_TINY, 0, nv_alpha(NV_MUTED, a));
	}

	/* temperature */
	x += cw + gap;
	_widget(x, y, cw, h, _("Temperature"), a);
	uint32_t tc = temp < 0 ? NV_FAINT : temp >= 80 ? NV_DANGER : temp >= 70 ? NV_WARN : NV_OK;
	if (temp > 0) snprintf(buf, sizeof(buf), "%d\xC2\xB0", temp);
	else snprintf(buf, sizeof(buf), "--");
	nv_tx(x + 24, y + 70, buf, NV_PX_HERO, 1, nv_alpha(NV_TEXT, a));
	nv_progress(x + 24, y + 170, cw - 48, 9, temp > 0 ? (temp - 30) / 60.0f : 0, nv_alpha(tc, a));
	nv_tx(x + 24, y + 196, temp < 0 ? _("Not available") : temp >= 80 ? _("Hot - give it air") : temp >= 70 ? _("Warm") : _("Normal"),
		NV_PX_SMALL - 1, 0, nv_alpha(temp < 0 ? NV_FAINT : temp >= 80 ? NV_DANGER_TEXT : temp >= 70 ? NV_WARN_TEXT : NV_OK_TEXT, a));

	/* share */
	x += cw + gap;
	_widget(x, y, cw, h, _("Share"), a);
	if (nv_web_running() || nv_ftp_running())
	{
		nv_tx(x + 24, y + 70, _("On"), NV_PX_BODY + 3, 1, nv_alpha(NV_OK_TEXT, a));
		int ly = y + 120;
		if (nv_web_running())
		{
			snprintf(buf, sizeof(buf), "http://%s:%d", nv_local_ip(), nv_web_port());
			nv_tx_fit(x + 24, ly, cw - 48, buf, NV_PX_TINY, 1, nv_alpha(NV_BLUE, a));
			ly += 36;
		}
		if (nv_ftp_running())
		{
			snprintf(buf, sizeof(buf), "ftp://%s:%d", nv_local_ip(), nv_ftp_port());
			nv_tx_fit(x + 24, ly, cw - 48, buf, NV_PX_TINY, 1, nv_alpha(NV_BLUE, a));
		}
	}
	else
	{
		nv_tx(x + 24, y + 70, _("Off"), NV_PX_BODY + 3, 1, nv_alpha(NV_TEXT, a));
		nv_tx_wrap(x + 24, y + 120, cw - 48, _("Turn on to open your PS4 files on a phone or PC."), NV_PX_TINY, 0, nv_alpha(NV_MUTED, a), 30, 4);
	}

	/* now playing */
	x += cw + gap;
	_widget(x, y, cw, h, _("Now playing"), a);
	if (!nv_draw_mini_player(x + 24, y + 64, cw - 48, h - 88, a))
	{
		nv_fill_round_vgrad(x + 24, y + 70, 69, 69, 15, nv_alpha(0xFF6FAE80, a), nv_alpha(0x7C3AED80, a));
		nv_icon(NVI_MUSIC, x + 24 + 18, y + 70 + 18, 33, nv_alpha(0xFFFFFFC0, a));
		nv_tx(x + 24, y + 160, _("Nothing playing"), NV_PX_SMALL, 1, nv_alpha(NV_TEXT, a));
		nv_tx_wrap(x + 24, y + 196, cw - 48, _("Play songs from Files or your Library. They keep playing here."), NV_PX_TINY, 0, nv_alpha(NV_MUTED, a), 30, 4);
	}
}

/* compact player used on Home; returns 1 when something is playing */
int nv_draw_mini_player(int x, int y, int w, int h, float a)
{
	char title[256], t1[24];

	if (!nv_music_active())
		return 0;

	snprintf(title, sizeof(title), "%s", nv_music_track(nv_music_current()));
	char* dot = strrchr(title, '.');
	if (dot && dot != title) *dot = 0;

	nv_fill_round_vgrad(x, y + 6, 69, 69, 15, nv_alpha(0xFF6FAEFF, a), nv_alpha(0x7C3AEDFF, a));
	{
		/* dancing bars while music plays */
		float t = nv_time();
		for (int b = 0; b < 4; b++)
		{
			float v = nv_music_paused() ? 0.25f : 0.3f + 0.7f * fabsf(sinf(t * (4.2f + b * 1.3f) + b * 0.9f));
			int bh = (int)(36 * v);
			nv_fill_round(x + 14 + b * 11, y + 6 + 54 - bh, 7, bh, 3, nv_alpha(0xFFFFFFF0, a));
		}
	}
	nv_tx_fit(x + 84, y + 8, w - 84, title, NV_PX_SMALL, 1, nv_alpha(NV_TEXT, a));
	nv_tx_fit(x + 84, y + 42, w - 84, nv_music_folder(), NV_PX_TINY - 1, 0, nv_alpha(NV_MUTED, a));

	double len = nv_music_len(), pos = nv_music_pos();
	nv_progress(x, y + 100, w, 6, len > 0 ? (float)(pos / len) : 0, nv_alpha(0xFFFFFFFF, a));
	int t = (int) pos;
	snprintf(t1, sizeof(t1), "%d:%02d", t / 60, t % 60);
	nv_tx(x, y + 118, t1, NV_PX_TINY - 1, 0, nv_alpha(NV_MUTED, a));

	int cx = x + w / 2, cy = y + 186;
	nv_icon(NVI_PREV, cx - 96, cy - 16, 33, nv_alpha(0xFFFFFFFF, a));
	nv_fill_circle(cx, cy, 33, nv_alpha(0xFFFFFFFF, a));
	nv_icon(nv_music_paused() ? NVI_PLAY : NVI_PAUSE, cx - 16, cy - 16, 33, nv_alpha(NV_INK, a));
	nv_icon(NVI_NEXT, cx + 63, cy - 16, 33, nv_alpha(0xFFFFFFFF, a));

	if (h > 250)
		nv_tx_c(x + w / 2, y + h - 30, "\x11 " "Open   OPTIONS Pause", NV_PX_TINY - 1, 0, nv_alpha(NV_FAINT, a));
	return 1;
}

static void _draw_continue(int x, int y, int w, int h, float a)
{
	nv_game_t* g = nv_games_last();
	char buf[200];

	nv_glass(x, y, w, h, NV_RADIUS, a);
	if (home_focus == 1)
		nv_stroke_round(x - 4, y - 4, w + 8, h + 8, NV_RADIUS + 4, 3, nv_alpha(0xFFFFFF40, a));

	int iw = 354, ih = h - 54;
	png_texture* tex = g ? nv_game_icon_tex(g) : NULL;
	nv_fill_round_vgrad(x + 27, y + 27, iw, ih, 24, nv_alpha(0x33507FFF, a), nv_alpha(0x142238FF, a));
	if (tex && tex->texture)
	{
		/* PS4 icons are square: show it centred in the card art */
		int s = ih;
		DrawTexture(tex, x + 27 + (iw - s) / 2, y + 27, 0, s, s, nv_alpha(0xFFFFFFFF, a));
	}
	else
		nv_icon(NVI_GAMES, x + 27 + iw / 2 - 48, y + 27 + ih / 2 - 48, 96, nv_alpha(0xFFFFFF60, a));

	int tx = x + 27 + iw + 33, tw = w - (tx - x) - 33;
	if (!g)
	{
		nv_caps(tx, y + 34, _("GET STARTED"), a);
		nv_tx(tx, y + 66, _("Your games show up here"), NV_PX_H3 + 4, 1, nv_alpha(NV_TEXT, a));
		nv_tx_wrap(tx, y + 128, tw, _("Open Games to see every installed game, its version, cheats and saves."), NV_PX_SMALL, 0, nv_alpha(NV_MUTED, a), 30, 3);
		return;
	}

	nv_tx(tx, y + 30, _("CONTINUE"), NV_PX_CAPS + 1, 1, nv_alpha(NV_BLUE, a));
	nv_tx_fit(tx, y + 62, tw, g->name, NV_PX_H3 + 7, 1, nv_alpha(NV_TEXT, a));
	snprintf(buf, sizeof(buf), "%s \xC2\xB7 %s %s \xC2\xB7 %d %s \xC2\xB7 %s", g->title_id, _("version"), g->app_ver, g->save_count,
		g->save_count == 1 ? _("save") : _("saves"),
		g->cheat_state == 1 ? _("cheats on") : g->cheat_state == 2 ? _("cheats off") : _("no cheats yet"));
	nv_tx_fit(tx, y + 124, tw, buf, NV_PX_SMALL, 0, nv_alpha(NV_MUTED, a));

	int by = y + h - 27 - 60, bx = tx;
	bx += nv_button(bx, by, _("Cheats"), NVI_CHEATS, home_focus == 1 && home_btn == 0, a) + 15;
	bx += nv_button(bx, by, _("Saves"), NVI_SAVES, home_focus == 1 && home_btn == 1, a) + 15;
	nv_button(bx, by, _("Community saves"), NVI_ONLINE, home_focus == 1 && home_btn == 2, a);
}

void nv_home_draw(void)
{
	float a = nv_screen_t();
	int dy = nv_screen_dy();
	char buf[160];

	nv_wallpaper();
	nv_menubar(1.0f);

	/* sidebar */
	int sx = NV_MARGIN, sy = NV_TOP, sw = 378, sh = NV_BOTTOM - NV_TOP;
	nv_glass(sx, sy, sw, sh, NV_RADIUS, 1.0f);

	int ry = sy + 22, row = 66;
	if (home_focus == 0)
		nv_row_sel(1, sx + 15, ry + home_sel * row, sw - 30, 60, 18, 1.0f);
	else
	{
		nv_fill_round(sx + 15, ry + home_sel * row, sw - 30, 60, 18, 0xFFFFFF12);
		nv_row_sel_snap(1);
	}

	static float pop[SEC_COUNT];
	for (int i = 0; i < SEC_COUNT; i++)
	{
		const nv_section_t* s = nv_section(i);
		int on = (i == home_sel);
		float st = nv_stagger(i);
		pop[i] = apollo_config.doAni ? nv_spring(pop[i] * 100, (on && home_focus == 0) ? 100 : 0, 20) / 100.0f : (on && home_focus == 0);

		/* the selected icon grows a little and its label slides right */
		int ts = 42 + (int)(10 * pop[i]);
		int ty = ry + i * row + 9 - (ts - 42) / 2 + (int)((1 - st) * 16);
		nv_tile(s->icon, sx + 30 - (ts - 42) / 2, ty, ts, s->c1, s->c2, st);
		nv_tx(sx + 30 + 42 + 21 + (int)(8 * pop[i]), ry + i * row + 15 + (int)((1 - st) * 16), _(s->name), NV_PX_BODY - 1, on,
			nv_alpha(on ? 0xFFFFFFFF : NV_TEXT2, st));
	}

	nv_tx(sx + 30, sy + sh - 52, "Nova Vault " APOLLO_VERSION, NV_PX_TINY - 1, 0, NV_FAINT);

	/* content */
	int cx = sx + sw + 30, cw = NV_MAIN_R - cx;
	const nv_section_t* sel = nv_section(home_sel);

	nv_tx(cx + 6, NV_TOP + 6 + dy, _(sel->name), NV_PX_H1, 1, nv_alpha(NV_TEXT, a));
	if (home_sel == SEC_HOME)
		snprintf(buf, sizeof(buf), "%s %s", _greeting(), _(sel->desc));
	else
		snprintf(buf, sizeof(buf), "%s", _(sel->desc));
	nv_tx(cx + 6, NV_TOP + 72 + dy, buf, NV_PX_SMALL + 1, 0, nv_alpha(NV_MUTED, a));

	int cy = NV_TOP + 128 + dy;
	_draw_continue(cx, cy, cw, 288, a);

	int wy = cy + 288 + 27;
	_draw_widgets(cx, wy, cw, NV_BOTTOM - 66 - wy, a);

	if (home_focus == 0)
		snprintf(buf, sizeof(buf), "\x10 %s    \x13 %s    \xE2\x86\x92 %s%s", _("Open"), _("Exit"), _("Continue card"),
			nv_music_active() ? "    \x11 Now playing    OPTIONS Pause" : "    L3 Music player");
	else
		snprintf(buf, sizeof(buf), "\x10 %s    \xE2\x86\x90 \xE2\x86\x92 %s    \x13 %s", _("Open"), _("Move"), _("Back"));
	nv_hints(cx + 6, NV_BOTTOM - 40, buf, 1.0f);
}

/* called by SetMenu when a Nova screen opens */
void nv_games_enter(void);
void nv_files_enter_screen(void);
void nv_library_enter(void);
void nv_music_enter(void);
void nv_health_enter(void);

void nv_enter_menu(int id)
{
	switch (id)
	{
	case MENU_NOVA_GAMES:   nv_games_enter(); break;
	case MENU_NOVA_FILES:   nv_files_enter_screen(); break;
	case MENU_NOVA_LIBRARY: nv_library_enter(); break;
	case MENU_NOVA_STORE:   nv_store_enter(); break;
	case MENU_NOVA_MUSIC:   nv_music_enter(); break;
	case MENU_NOVA_HEALTH:  nv_health_enter(); break;
	}
}
