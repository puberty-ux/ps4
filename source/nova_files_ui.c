/*
 * Nova Vault - Files, a Finder-style window (approved board F):
 * locations on the left, the file list with kinds, sizes and dates, an
 * inspector with the actions for the selected file, and a status bar.
 * Videos and songs play straight from here.
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <mini18n.h>

#include "saves.h"
#include "menu.h"
#include "settings.h"
#include "orbisPad.h"
#include "common.h"
#include "nova.h"

static int opened = 0;
static int focus = 1;              /* 0 locations, 1 list, 2 inspector */
static int loc_sel = 5;
static int sel = 0;
static float scroll = 0;
static int act_sel = 0;
static nv_menu_t ctx;

/* folder history for the back / forward arrows */
static char hist[16][512];
static int hist_n = 0, hist_pos = -1;

static void _visit(const char* path)
{
	if (hist_pos >= 0 && strcmp(hist[hist_pos], path) == 0)
		return;
	if (hist_pos < 15)
		hist_pos++;
	else
		memmove(hist[0], hist[1], sizeof(hist[0]) * 15);
	snprintf(hist[hist_pos], sizeof(hist[0]), "%s", path);
	hist_n = hist_pos + 1;
}

static void _open(const char* path)
{
	nv_files_open(path);
	_visit(nv_files_cwd());
	sel = 0;
	scroll = 0;
	act_sel = 0;
}

static void _date(time_t t, char* out, size_t size)
{
	time_t now = time(NULL);
	struct tm tm_now = *localtime(&now);
	struct tm* tm = localtime(&t);
	if (tm && tm->tm_year == tm_now.tm_year)
		strftime(out, size, "%d %b %H:%M", tm);
	else if (tm)
		strftime(out, size, "%d %b %Y", tm);
	else
		snprintf(out, size, "-");
}

static void _file_tile(const nv_file_t* f, int x, int y, int s, float a)
{
	uint32_t c1, c2;
	int icon = nv_file_icon(f, &c1, &c2);
	nv_tile(icon, x, y, s, c1, c2, a);
}

static void _breadcrumb(int x, int y, int maxw, float a)
{
	char path[512], *parts[32];
	int n = 0;

	snprintf(path, sizeof(path), "%s", nv_files_cwd());
	for (char* p = strtok(path, "/"); p && n < 32; p = strtok(NULL, "/"))
		parts[n++] = p;

	/* show the last few parts that fit */
	int first = 0, w;
	do
	{
		w = 0;
		for (int i = first; i < n; i++)
			w += nv_tx_w(parts[i], NV_PX_SMALL + 1, i == n - 1) + 36;
		if (w > maxw && first < n - 1) first++;
		else break;
	} while (1);

	if (n == 0)
	{
		nv_tx(x, y, _("Whole PS4"), NV_PX_SMALL + 1, 1, nv_alpha(NV_TEXT, a));
		return;
	}

	if (first > 0)
		x = nv_tx(x, y, "\xE2\x80\xA6  \xE2\x80\xBA  ", NV_PX_SMALL + 1, 0, nv_alpha(0x5B6378FF, a));
	for (int i = first; i < n; i++)
	{
		x = nv_tx(x, y, parts[i], NV_PX_SMALL + 1, i == n - 1, nv_alpha(i == n - 1 ? NV_TEXT : NV_MUTED, a));
		if (i < n - 1)
			x = nv_tx(x, y, "  \xE2\x80\xBA  ", NV_PX_SMALL + 1, 0, nv_alpha(0x5B6378FF, a));
	}
}

static void _draw(void)
{
	float a = nv_screen_t();
	int dy = nv_screen_dy();
	char buf[200];
	int count = nv_files_count();

	nv_shell(SEC_FILES);

	int x = NV_MAIN_X, y = NV_TOP + dy, w = NV_MAIN_R - x, h = NV_BOTTOM - NV_TOP;
	nv_shadow(x, y, w, h, NV_RADIUS, a);
	nv_fill_round(x, y, w, h, NV_RADIUS, nv_alpha(0x161A2CB8, a));
	nv_stroke_round(x, y, w, h, NV_RADIUS, 2, nv_alpha(NV_GLASS_LINE, a));

	/* toolbar */
	int th = 84;
	nv_fill_round(x + 2, y + 2, w - 4, th, NV_RADIUS - 2, nv_alpha(0xFFFFFF08, a));
	nv_fill_rect(x, y + th, w, 2, nv_alpha(0xFFFFFF14, a));
	nv_icon(NVI_BACK, x + 30, y + 27, 30, nv_alpha(hist_pos > 0 ? NV_TEXT2 : 0x5B6378FF, a));
	nv_icon(NVI_CHEVRON, x + 72, y + 27, 30, nv_alpha(hist_pos < hist_n - 1 ? NV_TEXT2 : 0x5B6378FF, a));
	_breadcrumb(x + 126, y + 26, w - 700, a);

	uint64_t total = 0;
	int free_mb = nv_free_space_mb(nv_files_cwd(), &total);
	if (free_mb >= 0)
	{
		snprintf(buf, sizeof(buf), "%.1f GB %s", free_mb / 1024.0, _("free"));
		nv_tx_r(x + w - 30, y + 29, buf, NV_PX_TINY, 0, nv_alpha(NV_MUTED, a));
	}
	if (nv_files_clipboard_count())
	{
		snprintf(buf, sizeof(buf), "%d %s \xC2\xB7 R2 %s", nv_files_clipboard_count(),
			nv_files_clipboard_cut() ? _("cut") : _("copied"), _("to paste"));
		nv_badge(x + w - 30 - nv_tx_w(buf, NV_PX_CAPS + 1, 1) - 30 - 220, y + 24, buf, NV_WARN_TEXT, 0xFFB54729, a);
	}

	int by = y + th + 2, bh = h - th - 2 - 57;

	/* locations */
	int lw = 294;
	nv_fill_rect(x, by, lw, bh, nv_alpha(0x0000001F, a));
	nv_fill_rect(x + lw, by, 2, bh, nv_alpha(0xFFFFFF14, a));
	nv_caps(x + 30, by + 24, _("FAVOURITES"), a);
	int ry = by + 60;
	for (int i = 0; i < nv_files_root_count(); i++)
	{
		if (i == 3)
		{
			nv_caps(x + 30, ry + 18, _("LOCATIONS"), a);
			ry += 60;
		}
		const char* rp = nv_files_root_path(i);
		int here = strncmp(nv_files_cwd(), rp, strlen(rp)) == 0 && (strlen(rp) > 1 || strcmp(nv_files_cwd(), "/") == 0);
		if (focus == 0 && i == loc_sel)
			nv_row_sel(5, x + 15, ry, lw - 30, 48, 12, a);
		else if (here)
			nv_fill_round(x + 15, ry, lw - 30, 48, 12, nv_alpha(0xFFFFFF14, a));

		static const uint32_t tint[] = { 0x6CC6FFFF, 0xFF6FAEFF, 0xFF7A93FF, 0x5BE38FFF, 0x5BE38FFF, 0xA9B1C6FF, 0xA9B1C6FF, 0xFFC04DFF, 0xB48CFFFF, 0xFF9AA5FF };
		nv_icon(nv_files_root_icon(i), x + 30, ry + 11, 26, nv_alpha(tint[i % 10], a));
		nv_tx_fit(x + 72, ry + 11, lw - 96, nv_files_root_name(i), NV_PX_TINY + 1, (focus == 0 && i == loc_sel) || here,
			nv_alpha((focus == 0 && i == loc_sel) || here ? 0xFFFFFFFF : NV_TEXT2, a));
		ry += 51;
	}

	/* inspector */
	int iw = 375, ix = x + w - iw;
	nv_fill_rect(ix - 2, by, 2, bh, nv_alpha(0xFFFFFF14, a));

	/* list */
	int lx = x + lw + 2, lwid = ix - 2 - lx;
	int col_kind = lx + lwid - 30 - 165 - 18 - 135 - 18 - 180, col_size = lx + lwid - 30 - 165 - 18 - 135, col_date = lx + lwid - 30 - 165;
	nv_tx(lx + 30, by + 15, _("Name"), NV_PX_CAPS + 1, 1, nv_alpha(NV_FAINT, a));
	nv_tx(col_kind, by + 15, _("Kind"), NV_PX_CAPS + 1, 1, nv_alpha(NV_FAINT, a));
	nv_tx(col_size, by + 15, _("Size"), NV_PX_CAPS + 1, 1, nv_alpha(NV_FAINT, a));
	nv_tx(col_date, by + 15, _("Modified"), NV_PX_CAPS + 1, 1, nv_alpha(NV_FAINT, a));
	nv_fill_rect(lx, by + 54, lwid, 2, nv_alpha(0xFFFFFF0F, a));

	int rh = 63, ly = by + 63, lh = bh - 63 - 6, visible = lh / rh;
	if (!count)
		nv_empty(lx + lwid / 2, ly + lh / 2, NVI_FILES, _("This folder is empty"), _("Paste with R2, or press \x12 for a new folder."), a);

	int target = (int) scroll;
	if (sel < target) target = sel;
	if (sel >= target + visible) target = sel - visible + 1;
	if (target < 0) target = 0;
	scroll = nv_spring(scroll, target, 20);

	SDL_Rect clip = { lx, ly, lwid, lh };
	SDL_RenderSetClipRect(renderer, &clip);
	int first = (int) scroll;
	for (int i = first; i < count && i <= first + visible + 1; i++)
	{
		nv_file_t* f = nv_files_get(i);
		int ry2 = ly + (int)((i - scroll) * rh);
		int on = (i == sel);

		if (on)
			nv_fill_round(lx + 12, ry2, lwid - 24, rh - 3, 13, nv_alpha(focus == 1 ? NV_FINDER : 0x2F6FEB60, a));
		else if (i % 2)
			nv_fill_round(lx + 12, ry2, lwid - 24, rh - 3, 13, nv_alpha(0xFFFFFF06, a));

		if (f->marked)
		{
			nv_fill_circle(lx + 30, ry2 + rh / 2 - 1, 10, nv_alpha(NV_WARN, a));
			nv_icon(NVI_CHECK, lx + 22, ry2 + rh / 2 - 9, 16, nv_alpha(NV_INK, a));
		}
		_file_tile(f, lx + 48, ry2 + 9, 45, a);
		nv_tx_fit(lx + 108, ry2 + 16, col_kind - lx - 130, f->name, NV_PX_SMALL, on, nv_alpha(on ? 0xFFFFFFFF : 0xE3E7F0FF, a));

		uint32_t mc = nv_alpha(on && focus == 1 ? 0xFFFFFFD9 : NV_MUTED, a);
		nv_tx_fit(col_kind, ry2 + 18, 170, nv_file_kind(f), NV_PX_TINY, 0, mc);
		if (!f->is_dir)
		{
			nv_human_size(f->size, buf, sizeof(buf));
			nv_tx(col_size, ry2 + 18, buf, NV_PX_TINY, 0, mc);
		}
		else
			nv_tx(col_size, ry2 + 18, "\xE2\x80\x94", NV_PX_TINY, 0, mc);
		_date(f->mtime, buf, sizeof(buf));
		nv_tx(col_date, ry2 + 18, buf, NV_PX_TINY, 0, mc);
	}
	SDL_RenderSetClipRect(renderer, NULL);

	/* inspector content */
	nv_file_t* f = nv_files_get(sel);
	int px = ix + 24, pw = iw - 48;
	if (f)
	{
		uint32_t c1, c2;
		int icon = nv_file_icon(f, &c1, &c2);
		int isv = nv_is_video_file(f->name);
		nv_fill_round_vgrad(px, by + 24, pw, 210, 21, nv_alpha(isv ? 0x2B3F6BFF : c1, a), nv_alpha(isv ? 0x6B2B55FF : c2, a));
		if (isv || nv_is_audio_file(f->name))
		{
			nv_fill_circle(px + pw / 2, by + 24 + 105, 39, nv_alpha(0xFFFFFFE6, a));
			nv_icon(NVI_PLAY, px + pw / 2 - 15, by + 24 + 105 - 18, 36, nv_alpha(NV_INK, a));
		}
		else
			nv_icon(icon, px + pw / 2 - 42, by + 24 + 105 - 42, 84, nv_alpha(0xFFFFFFFF, a));

		int ty = by + 258;
		int lines = nv_tx_wrap(px, ty, pw, f->name, NV_PX_SMALL + 1, 1, nv_alpha(NV_TEXT, a), 32, 2);
		ty += lines * 32 + 6;
		if (f->is_dir)
			snprintf(buf, sizeof(buf), "%s", nv_file_kind(f));
		else
		{
			char sz[32];
			nv_human_size(f->size, sz, sizeof(sz));
			snprintf(buf, sizeof(buf), "%s \xC2\xB7 %s", nv_file_kind(f), sz);
		}
		nv_tx_fit(px, ty, pw, buf, NV_PX_TINY - 1, 0, nv_alpha(NV_MUTED, a));
		char d[48];
		_date(f->mtime, d, sizeof(d));
		snprintf(buf, sizeof(buf), "%s %s", _("Modified"), d);
		nv_tx_fit(px, ty + 30, pw, buf, NV_PX_TINY - 1, 0, nv_alpha(NV_MUTED, a));

		/* actions: 2 columns */
		int ids[ACT_COUNT];
		int n = nv_files_actions(sel, ids);
		if (n > 10) n = 10;
		if (act_sel >= n) act_sel = n - 1;
		int gy = ty + 84, gw = (pw - 9) / 2, gh = 51;
		for (int i = 0; i < n; i++)
		{
			int gx = px + (i % 2) * (gw + 9), gyy = gy + (i / 2) * (gh + 9);
			int hot = (focus == 2 && i == act_sel);
			int danger = (ids[i] == ACT_DELETE);
			if (hot)
				nv_fill_round(gx, gyy, gw, gh, 13, nv_alpha(danger ? NV_DANGER : 0xFFFFFFFF, a));
			else
			{
				nv_fill_round(gx, gyy, gw, gh, 13, nv_alpha(i == 0 ? 0xFFFFFF29 : 0xFFFFFF14, a));
				nv_stroke_round(gx, gyy, gw, gh, 13, 2, nv_alpha(0xFFFFFF1F, a));
			}
			uint32_t fg = hot ? (danger ? 0xFFFFFFFF : NV_INK) : (danger ? NV_DANGER_TEXT : NV_TEXT);
			char label[40];
			snprintf(label, sizeof(label), "%s", nv_files_action_name(ids[i]));
			char* sp = strstr(label, " to Library");
			if (sp) *sp = 0;
			nv_tx_c(gx + gw / 2, gyy + 13, label, NV_PX_TINY, 1, nv_alpha(fg, a));
		}
	}
	else
		nv_empty(ix + iw / 2, by + bh / 2 - 40, NVI_INFO, _("Nothing selected"), NULL, a);

	/* status bar */
	int sy = y + h - 57;
	nv_fill_rect(x, sy, w, 2, nv_alpha(0xFFFFFF14, a));
	int marked = nv_files_marked_count();
	if (marked)
		snprintf(buf, sizeof(buf), "%d %s \xC2\xB7 %d %s", count, _("items"), marked, _("selected"));
	else
		snprintf(buf, sizeof(buf), "%d %s", count, _("items"));
	nv_tx(x + 30, sy + 15, buf, NV_PX_TINY - 1, 0, nv_alpha(NV_MUTED, a));
	nv_tx_r(x + w - 30, sy + 15, focus == 0 ? "\x10 Open    \xE2\x86\x92 Files    \x13 Home"
		: focus == 2 ? "\x10 Do it    \xE2\x86\x90 Files    \x13 Back"
		: "\x10 Open / Play    \x12 Actions    \x11 Select    R2 Paste    \xE2\x86\x92 Inspector    \x13 Up",
		NV_PX_TINY - 1, 0, nv_alpha(0xC3C9D8FF, a));

	if (ctx.open)
		nv_menu_draw(&ctx, ix - 560, by + 40);
}

static void _open_ctx(void)
{
	nv_file_t* f = nv_files_get(sel);
	int ids[ACT_COUNT];
	int n = nv_files_actions(f ? sel : -1, ids);

	nv_menu_open(&ctx, f ? f->name : nv_files_cwd());
	for (int i = 0; i < n; i++)
		nv_menu_add(&ctx, ids[i], nv_files_action_icon(ids[i]), nv_files_action_name(ids[i]), ids[i] == ACT_DELETE);
	nv_row_sel_snap(30);
}

static void _run(int act)
{
	int before = nv_files_count();
	nv_files_run(act, sel);
	if (act == ACT_OPEN)
	{
		_visit(nv_files_cwd());
		sel = 0;
		scroll = 0;
	}
	if (nv_files_count() != before && sel >= nv_files_count())
		sel = nv_files_count() ? nv_files_count() - 1 : 0;
}

void nv_menu_files(void)
{
	if (!opened)
	{
		opened = 1;
		_open(nv_files_cwd());
	}

	int count = nv_files_count();

	if (ctx.open)
	{
		int r = nv_menu_input(&ctx);
		if (r >= 0)
		{
			_run(r);
			if (menu_id != MENU_NOVA_FILES) return;
		}
		_draw();
		return;
	}

	if (focus == 0)
	{
		if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_UP))
			loc_sel = (loc_sel + nv_files_root_count() - 1) % nv_files_root_count();
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_DOWN))
			loc_sel = (loc_sel + 1) % nv_files_root_count();
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_RIGHT))
			focus = 1;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS))
		{
			mkdirs(nv_files_root_path(loc_sel));
			_open(nv_files_root_path(loc_sel));
			focus = 1;
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE))
		{
			nv_set_menu(MENU_MAIN_SCREEN);
			return;
		}
	}
	else if (focus == 2)
	{
		int ids[ACT_COUNT];
		int n = nv_files_actions(sel, ids);
		if (n > 10) n = 10;

		if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_UP) && act_sel >= 2) act_sel -= 2;
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_DOWN) && act_sel + 2 < n) act_sel += 2;
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_LEFT))
		{
			if (act_sel % 2) act_sel--;
			else focus = 1;
		}
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_RIGHT) && act_sel % 2 == 0 && act_sel + 1 < n) act_sel++;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE)) focus = 1;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS) && n)
		{
			_run(ids[act_sel]);
			if (menu_id != MENU_NOVA_FILES) return;
			focus = 1;
		}
	}
	else
	{
		if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_UP) && count) { sel = (sel + count - 1) % count; act_sel = 0; }
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_DOWN) && count) { sel = (sel + 1) % count; act_sel = 0; }
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_L1) && count) { sel = sel > 10 ? sel - 10 : 0; }
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_R1) && count) { sel = sel + 10 < count ? sel + 10 : count - 1; }
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_LEFT)) focus = 0;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_RIGHT) && count) { focus = 2; act_sel = 0; }
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_TRIANGLE)) _open_ctx();
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_SQUARE) && count)
		{
			nv_files_mark(sel);
			if (sel < count - 1) sel++;
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_R2))
			nv_files_paste();
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_L2))
		{
			/* back in history */
			if (hist_pos > 0)
			{
				hist_pos--;
				nv_files_open(hist[hist_pos]);
				sel = 0;
				scroll = 0;
			}
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS) && count)
		{
			nv_file_t* f = nv_files_get(sel);
			if (f->is_dir)
			{
				nv_files_enter(sel);
				_visit(nv_files_cwd());
				sel = 0;
				scroll = 0;
			}
			else if (nv_play_media(nv_files_cwd(), f->name))
			{
				if (menu_id != MENU_NOVA_FILES) return;
			}
			else
				_open_ctx();
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE))
		{
			if (strcmp(nv_files_cwd(), "/") == 0)
			{
				nv_set_menu(MENU_MAIN_SCREEN);
				return;
			}
			/* keep the folder we came out of selected */
			char prev[256];
			const char* c = nv_files_cwd();
			size_t l = strlen(c);
			const char* s = c + l - 2;
			while (s > c && *s != '/') s--;
			snprintf(prev, sizeof(prev), "%.*s", (int)(l - 1 - (s - c) - 1), s + 1);
			nv_files_up();
			_visit(nv_files_cwd());
			sel = 0;
			for (int i = 0; i < nv_files_count(); i++)
				if (strcmp(nv_files_get(i)->name, prev) == 0)
					sel = i;
			scroll = sel > 4 ? sel - 4 : 0;
		}
	}

	_draw();
}

void nv_files_enter_screen(void)
{
	if (opened)
		nv_files_reload();
	else
	{
		opened = 1;
		_visit(nv_files_cwd());
	}
	if (sel >= nv_files_count())
		sel = 0;
}
