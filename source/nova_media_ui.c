/*
 * Nova Vault - Library (your music and video folders) and Now Playing
 * (approved board H). Music keeps playing in the background.
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <mini18n.h>

#include "saves.h"
#include "menu.h"
#include "settings.h"
#include "common.h"
#include "orbisPad.h"
#include "util.h"
#include "nova.h"

/* ===================================================================== */
/*  Library                                                               */
/* ===================================================================== */

static int kind = LIB_MUSIC;
static int focus = 0;            /* 0 folders, 1 buttons, 2 items */
static int fsel = 0;             /* 0 = "New folder", then folders */
static float fscroll = 0;
static int bsel = 0;
static int isel = 0;
static float iscroll = 0;
static nv_menu_t ctx;

static char** items = NULL;
static int item_n = 0;
static char* item_ok = NULL;     /* file still exists */
static int items_for = -2, items_kind = -1;

static void _free_items(void)
{
	if (items) nv_lib_free(items, item_n);
	free(item_ok);
	items = NULL;
	item_ok = NULL;
	item_n = 0;
}

static void _load_items(int force)
{
	int folder = fsel - 1;
	if (!force && folder == items_for && kind == items_kind)
		return;

	_free_items();
	items_for = folder;
	items_kind = kind;
	if (folder < 0)
		return;

	item_n = nv_lib_load(kind, folder, &items);
	item_ok = calloc(item_n ? item_n : 1, 1);
	for (int i = 0; i < item_n; i++)
	{
		struct stat st;
		item_ok[i] = (stat(items[i], &st) == 0);
	}
	if (isel >= item_n) isel = item_n ? item_n - 1 : 0;
}

static const char* _base(const char* p)
{
	const char* b = strrchr(p, '/');
	return b ? b + 1 : p;
}

static const char* _where(const char* p)
{
	if (strncmp(p, "/mnt/usb", 8) == 0) { static char u[8]; snprintf(u, sizeof(u), "USB %c", p[8]); return u; }
	if (strncmp(p, NV_LIB_PATH, strlen(NV_LIB_PATH)) == 0) return _("Saved on this PS4");
	if (strncmp(p, "/data/", 6) == 0) return _("This PS4");
	return _("PS4");
}

static void _play_item(int i)
{
	if (i < 0 || i >= item_n)
		return;

	if (!item_ok[i])
	{
		show_message("%s\n%s\n\n%s", _("This file isn't there right now:"), items[i], _("Plug in the USB drive it was on, or save copies to this PS4."));
		return;
	}

	if (kind == LIB_MUSIC)
	{
		/* play the folder from this song, skipping missing files */
		char* ok[NV_LIB_MAX_ITEMS];
		int n = 0, start = 0;
		for (int k = 0; k < item_n; k++)
			if (item_ok[k])
			{
				if (k == i) start = n;
				ok[n++] = items[k];
			}
		nv_music_play_list(nv_lib_name(kind, fsel - 1), ok, n, start);
		nv_set_menu(MENU_NOVA_MUSIC);
	}
	else
		nv_play_video(items[i]);
}

static void _new_folder(void)
{
	char name[64];
	snprintf(name, sizeof(name), "%s", kind == LIB_MUSIC ? _("My music") : _("My videos"));
	if (!osk_dialog_get_text(_("Folder name"), name, sizeof(name)))
		return;

	int idx = nv_lib_create(kind, name);
	if (idx < 0)
		show_message(_("That name can't be used for a folder."));
	else
	{
		fsel = idx + 1;
		_load_items(1);
		show_message("%s\n\n%s", _("Folder created."),
			_("Add songs or videos from Files: select a file, press \x12 and choose Add to Library folder."));
	}
}

static int _buttons(const char** labels, int* icons)
{
	int n = 0;
	if (kind == LIB_MUSIC)
	{
		labels[n] = _("Play"); icons[n++] = NVI_PLAY;
		labels[n] = _("Shuffle"); icons[n++] = NVI_SHUFFLE;
	}
	else
	{
		labels[n] = _("Play first"); icons[n++] = NVI_PLAY;
	}
	labels[n] = _("Save copies to PS4"); icons[n++] = NVI_SAVE_DL;
	labels[n] = _("Rename"); icons[n++] = NVI_RENAME;
	labels[n] = _("Delete"); icons[n++] = NVI_TRASH;
	return n;
}

static void _press_button(int b)
{
	int folder = fsel - 1;
	char name[64];
	int shift = (kind == LIB_MUSIC) ? 0 : 1;   /* videos have no shuffle */

	if (b == 0)
	{
		nv_music_set_shuffle(0);
		_play_item(0);
		return;
	}
	if (b + shift == 1)
	{
		nv_music_set_shuffle(1);
		_play_item(item_n ? rand() % item_n : 0);
		return;
	}

	switch (b + shift)
	{
	case 2:
		if (!item_n) break;
		if (show_dialog(DIALOG_TYPE_YESNO, "%s\n\n%s", _("Copy every file of this folder into the PS4?"),
			_("They keep playing without the USB drive. This uses space on the PS4.")))
		{
			int n = nv_lib_save_copies(kind, folder);
			_load_items(1);
			notify_popup(NOTIFICATION_ICON_DEFAULT, "%d %s", n, _("files saved to this PS4"));
		}
		break;
	case 3:
		snprintf(name, sizeof(name), "%s", nv_lib_name(kind, folder));
		if (osk_dialog_get_text(_("New name"), name, sizeof(name)) && !nv_lib_rename(kind, folder, name))
			show_message(_("That name can't be used, or another folder has it."));
		_load_items(1);
		break;
	case 4:
		if (show_dialog(DIALOG_TYPE_YESNO, "%s\n%s\n\n%s", _("Delete this folder?"), nv_lib_name(kind, folder),
			_("Your songs and videos are not deleted, only this list. Saved copies stay in Files > Music / Videos.")))
		{
			nv_lib_delete(kind, folder);
			fsel = 0;
			focus = 0;
			_load_items(1);
		}
		break;
	}
}

static void _draw_library(void)
{
	float a = nv_screen_t();
	int dy = nv_screen_dy();
	char buf[200];
	static const char* tabs[2];
	tabs[0] = _("Music"); tabs[1] = _("Videos");
	uint32_t c1 = kind == LIB_MUSIC ? 0xFF6FAEFF : 0xFF7A93FF, c2 = kind == LIB_MUSIC ? 0xFF2D55FF : 0xE0245EFF;
	int kicon = kind == LIB_MUSIC ? NVI_MUSIC : NVI_VIDEO;

	nv_shell(SEC_LIBRARY);

	/* folders */
	int x = NV_MAIN_X, y = NV_TOP + dy, w = 495, h = NV_BOTTOM - NV_TOP;
	nv_glass(x, y, w, h, NV_RADIUS, a);
	nv_tx(x + 30, y + 27, _("Library"), NV_PX_H2, 1, nv_alpha(NV_TEXT, a));
	nv_tx(x + 30, y + 84, _("Your own folders of songs and videos"), NV_PX_TINY, 0, nv_alpha(NV_MUTED, a));
	nv_tabs(x + 30, y + 132, tabs, 2, kind, 0, a);
	nv_tx_r(x + w - 30, y + 150, "L1 / R1", NV_PX_TINY - 1, 0, nv_alpha(NV_FAINT, a));

	int n = nv_lib_count(kind) + 1, rh = 87, ly = y + 222, lh = h - 222 - 18, visible = lh / rh;
	int target = (int) fscroll;
	if (fsel < target) target = fsel;
	if (fsel >= target + visible) target = fsel - visible + 1;
	fscroll = nv_spring(fscroll, target, 18);

	SDL_Rect clip = { x, ly, w, lh };
	SDL_RenderSetClipRect(renderer, &clip);
	if (focus == 0)
		nv_row_sel(6, x + 15, ly + (int)((fsel - fscroll) * rh), w - 30, rh - 6, 18, a);
	else
		nv_fill_round(x + 15, ly + (int)((fsel - fscroll) * rh), w - 30, rh - 6, 18, nv_alpha(0xFFFFFF14, a));

	for (int i = (int) fscroll; i < n && i <= (int) fscroll + visible + 1; i++)
	{
		int ry = ly + (int)((i - fscroll) * rh);
		if (i == 0)
		{
			nv_fill_round(x + 30, ry + 12, 60, 60, 16, nv_alpha(0xFFFFFF1A, a));
			nv_icon(NVI_PLUS, x + 30 + 15, ry + 12 + 15, 30, nv_alpha(NV_TEXT, a));
			nv_tx(x + 111, ry + 27, kind == LIB_MUSIC ? _("New music folder") : _("New video folder"), NV_PX_SMALL + 1, 1, nv_alpha(NV_TEXT, a));
			continue;
		}
		nv_tile(kicon, x + 30, ry + 12, 60, c1, c2, a);
		nv_tx_fit(x + 111, ry + 13, w - 150, nv_lib_name(kind, i - 1), NV_PX_SMALL + 1, 1, nv_alpha(NV_TEXT, a));
		int c = nv_lib_items(kind, i - 1);
		snprintf(buf, sizeof(buf), "%d %s", c, kind == LIB_MUSIC ? (c == 1 ? _("song") : _("songs")) : (c == 1 ? _("video") : _("videos")));
		nv_tx(x + 111, ry + 47, buf, NV_PX_CAPS + 1, 0, nv_alpha(NV_MUTED, a));
	}
	SDL_RenderSetClipRect(renderer, NULL);

	/* folder detail */
	int dx = x + w + 24, dw = NV_MAIN_R - dx;
	nv_glass(dx, y, dw, h, NV_RADIUS, a);

	if (fsel == 0)
	{
		nv_empty(dx + dw / 2, y + h / 2 - 60, kicon,
			kind == LIB_MUSIC ? _("Make a music folder") : _("Make a video folder"),
			_("Press \x10 to name it. Then add files from Files with \x12 > Add to Library folder."), a);
		nv_tx_c(dx + dw / 2, y + h / 2 + 120, _("Songs and videos stay where they are. Save copies to keep them on the PS4."),
			NV_PX_TINY, 0, nv_alpha(NV_FAINT, a));
		goto hints;
	}

	int folder = fsel - 1;
	nv_shadow(dx + 33, y + 30, 144, 144, 33, a);
	nv_fill_round_vgrad(dx + 33, y + 30, 144, 144, 36, nv_alpha(c1, a), nv_alpha(c2, a));
	nv_icon(kicon, dx + 33 + 36, y + 30 + 36, 72, nv_alpha(0xFFFFFFFF, a));
	nv_tx_fit(dx + 204, y + 48, dw - 240, nv_lib_name(kind, folder), NV_PX_H2 + 2, 1, nv_alpha(NV_TEXT, a));
	int missing = 0;
	for (int i = 0; i < item_n; i++) missing += !item_ok[i];
	snprintf(buf, sizeof(buf), "%d %s%s", item_n, kind == LIB_MUSIC ? _("songs") : _("videos"),
		missing ? _(" \xC2\xB7 some files are on a USB drive that isn't plugged in") : "");
	nv_tx_fit(dx + 204, y + 112, dw - 240, buf, NV_PX_SMALL, 0, nv_alpha(missing ? NV_WARN_TEXT : NV_MUTED, a));

	const char* bl[6];
	int bi[6];
	int nb = _buttons(bl, bi);
	int bx = dx + 33;
	for (int i = 0; i < nb; i++)
	{
		if (i == nb - 1)
			bx += nv_button_danger(bx, y + 198, bl[i], bi[i], focus == 1 && bsel == i, a) + 15;
		else
			bx += nv_button(bx, y + 198, bl[i], bi[i], focus == 1 && bsel == i, a) + 15;
	}

	int iy = y + 294, ih = h - 294 - 24, irh = 72, ivis = ih / irh;
	nv_fill_rect(dx + 33, iy - 15, dw - 66, 2, nv_alpha(0xFFFFFF14, a));

	if (!item_n)
	{
		nv_empty(dx + dw / 2, iy + ih / 2 - 20, NVI_FILES, _("This folder is empty"),
			_("Open Files, select songs with \x11, press \x12 and pick Add to Library folder."), a);
		goto hints;
	}

	target = (int) iscroll;
	if (isel < target) target = isel;
	if (isel >= target + ivis) target = isel - ivis + 1;
	iscroll = nv_spring(iscroll, target, 18);

	SDL_Rect clip2 = { dx, iy, dw, ih };
	SDL_RenderSetClipRect(renderer, &clip2);
	if (focus == 2)
		nv_row_sel(7, dx + 21, iy + (int)((isel - iscroll) * irh), dw - 42, irh - 6, 15, a);

	for (int i = (int) iscroll; i < item_n && i <= (int) iscroll + ivis + 1; i++)
	{
		int ry = iy + (int)((i - iscroll) * irh);
		int playing = (kind == LIB_MUSIC && nv_music_active() && strcmp(nv_music_path(nv_music_current()), items[i]) == 0);
		uint32_t tc = item_ok[i] ? NV_TEXT : NV_FAINT;

		snprintf(buf, sizeof(buf), "%d", i + 1);
		if (playing)
			nv_icon(nv_music_paused() ? NVI_PAUSE : NVI_VOLUME, dx + 45, ry + 21, 27, nv_alpha(0xFF9ACBFF, a));
		else
			nv_tx_c(dx + 60, ry + 21, buf, NV_PX_TINY, 0, nv_alpha(NV_FAINT, a));

		char title[256];
		snprintf(title, sizeof(title), "%s", _base(items[i]));
		char* dot = strrchr(title, '.');
		if (dot && dot != title) *dot = 0;
		nv_tx_fit(dx + 105, ry + 19, dw - 520, title, NV_PX_SMALL + 1, playing, nv_alpha(playing ? 0xFF9ACBFF : tc, a));

		const char* where = item_ok[i] ? _where(items[i]) : _("Missing");
		nv_tx_r(dx + dw - 150, ry + 22, where, NV_PX_TINY, 0, nv_alpha(item_ok[i] ? NV_MUTED : NV_WARN_TEXT, a));
		const char* ext = strrchr(items[i], '.');
		if (ext)
		{
			char up[8];
			snprintf(up, sizeof(up), "%s", ext + 1);
			for (char* p = up; *p; p++) if (*p >= 'a' && *p <= 'z') *p -= 32;
			nv_tx_r(dx + dw - 45, ry + 22, up, NV_PX_TINY, 1, nv_alpha(NV_FAINT, a));
		}
	}
	SDL_RenderSetClipRect(renderer, NULL);

hints:
	if (ctx.open)
		nv_menu_draw(&ctx, dx + dw / 2 - 270, y + 300);
}

void nv_menu_library(void)
{
	int n = nv_lib_count(kind) + 1;
	if (fsel >= n) fsel = n - 1;
	_load_items(0);

	if (ctx.open)
	{
		int r = nv_menu_input(&ctx);
		if (r == 0) _play_item(isel);
		else if (r == 1)
		{
			if (nv_lib_remove(kind, fsel - 1, isel))
				_load_items(1);
		}
		else if (r == 2)
		{
			char dir[1024];
			snprintf(dir, sizeof(dir), "%s", items[isel]);
			char* s = strrchr(dir, '/');
			if (s) s[1] = 0;
			nv_files_open(dir);
			nv_set_menu(MENU_NOVA_FILES);
			return;
		}
		if (menu_id != MENU_NOVA_LIBRARY) return;
		_draw_library();
		return;
	}

	if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_L1) || orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_R1))
	{
		kind = !kind;
		fsel = 0;
		focus = 0;
		isel = 0;
		_load_items(1);
	}
	else if (focus == 0)
	{
		if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_UP)) { fsel = (fsel + n - 1) % n; isel = 0; iscroll = 0; }
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_DOWN)) { fsel = (fsel + 1) % n; isel = 0; iscroll = 0; }
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS) || orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_RIGHT))
		{
			if (fsel == 0)
			{
				if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS))
					_new_folder();
			}
			else
			{
				focus = item_n ? 2 : 1;
				bsel = 0;
			}
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE))
		{
			nv_set_menu(MENU_MAIN_SCREEN);
			return;
		}
	}
	else if (focus == 1)
	{
		const char* bl[6];
		int bi[6];
		int nb = _buttons(bl, bi);

		if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_LEFT))
		{
			if (bsel > 0) bsel--;
			else focus = 0;
		}
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_RIGHT) && bsel < nb - 1) bsel++;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_DOWN) && item_n) focus = 2;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE)) focus = 0;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS))
		{
			_press_button(bsel);
			if (menu_id != MENU_NOVA_LIBRARY) return;
		}
	}
	else
	{
		if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_UP))
		{
			if (isel > 0) isel--;
			else focus = 1;
		}
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_DOWN) && isel < item_n - 1) isel++;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_LEFT) || orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE)) focus = 0;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS))
		{
			nv_music_set_shuffle(0);
			_play_item(isel);
			if (menu_id != MENU_NOVA_LIBRARY) return;
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_TRIANGLE) && item_n)
		{
			nv_menu_open(&ctx, _base(items[isel]));
			nv_menu_add(&ctx, 0, NVI_PLAY, _("Play"), 0);
			nv_menu_add(&ctx, 1, NVI_CLOSE, _("Remove from this folder"), 1);
			nv_menu_add(&ctx, 2, NVI_FILES, _("Show in Files"), 0);
			nv_row_sel_snap(30);
		}
	}

	_draw_library();
}

void nv_library_enter(void)
{
	nv_lib_reload(LIB_MUSIC);
	nv_lib_reload(LIB_VIDEOS);
	_load_items(1);
}

/* ===================================================================== */
/*  Now Playing                                                           */
/* ===================================================================== */

static int mu_sel = 0;
static float mu_scroll = 0;
static int mu_focus = 1;   /* 0 controls, 1 queue */

static void _mu_time(double s, char* out, size_t size)
{
	int t = (int)(s + 0.5);
	if (t < 0) t = 0;
	if (t >= 3600) snprintf(out, size, "%d:%02d:%02d", t / 3600, (t / 60) % 60, t % 60);
	else snprintf(out, size, "%d:%02d", t / 60, t % 60);
}

static void _mu_title(const char* file, char* out, size_t size)
{
	snprintf(out, size, "%s", file);
	char* dot = strrchr(out, '.');
	if (dot && dot != out) *dot = 0;
}

static void _mu_fmt(const char* file, char* out, size_t size)
{
	const char* dot = strrchr(file, '.');
	int n = 0;
	if (dot)
		for (dot++; *dot && n < (int) size - 1; dot++)
			out[n++] = (*dot >= 'a' && *dot <= 'z') ? *dot - 32 : *dot;
	out[n] = 0;
}

static void _draw_music(void)
{
	float a = nv_screen_t();
	int dy = nv_screen_dy();
	int cur = nv_music_current(), count = nv_music_count();
	char title[256], fmt[16], t1[24], t2[24], buf[320];

	nv_shell(SEC_LIBRARY);

	/* player card */
	int x = NV_MAIN_X, y = NV_TOP + dy, w = 690, h = NV_BOTTOM - NV_TOP;
	nv_glass(x, y, w, h, NV_RADIUS, a);

	int art = 420, ax = x + (w - art) / 2, ay = y + 48;
	nv_shadow(ax, ay, art, art, 48, a);
	nv_fill_round_vgrad(ax, ay, art, art, 48, nv_alpha(0xFF6FAEFF, a), nv_alpha(0x7C3AEDFF, a));
	nv_fill_circle(ax + art / 2, ay + art / 2, 150, nv_alpha(0x0000002E, a));
	nv_fill_circle(ax + art / 2, ay + art / 2, 108, nv_alpha(0xFFFFFF14, a));
	nv_icon(NVI_MUSIC, ax + art / 2 - 60, ay + art / 2 - 60, 120, nv_alpha(0xFFFFFFE6, a));

	if (cur >= 0)
	{
		_mu_title(nv_music_track(cur), title, sizeof(title));
		_mu_fmt(nv_music_track(cur), fmt, sizeof(fmt));
	}
	else
	{
		snprintf(title, sizeof(title), "%s", _("Nothing playing"));
		fmt[0] = 0;
	}

	int ty = ay + art + 36;
	nv_tx_fit(x + 54, ty, w - 108, title, NV_PX_H3 + 4, 1, nv_alpha(NV_TEXT, a));
	if (cur >= 0)
		snprintf(buf, sizeof(buf), "%s \xC2\xB7 %s", nv_music_folder(), fmt);
	else
		snprintf(buf, sizeof(buf), "%s", nv_music_error()[0] ? nv_music_error() : _("Pick a song on the right"));
	nv_tx_fit(x + 54, ty + 54, w - 108, buf, NV_PX_SMALL - 1, 0, nv_alpha(NV_MUTED, a));

	double pos = nv_music_pos(), len = nv_music_len();
	nv_progress(x + 54, ty + 114, w - 108, 9, len > 0 ? (float)(pos / len) : 0, nv_alpha(0xFFFFFFFF, a));
	_mu_time(pos, t1, sizeof(t1));
	if (len > 0) { _mu_time(len - pos, t2 + 1, sizeof(t2) - 1); t2[0] = '-'; }
	else snprintf(t2, sizeof(t2), "--:--");
	nv_tx(x + 54, ty + 138, t1, NV_PX_TINY - 1, 0, nv_alpha(NV_FAINT, a));
	nv_tx_r(x + w - 54, ty + 138, t2, NV_PX_TINY - 1, 0, nv_alpha(NV_FAINT, a));

	int cy = ty + 228, cx = x + w / 2;
	nv_icon(NVI_SHUFFLE, cx - 255, cy - 18, 36, nv_alpha(nv_music_shuffle() ? 0xFF9ACBFF : NV_MUTED, a));
	nv_icon(NVI_PREV, cx - 144, cy - 24, 48, nv_alpha(0xFFFFFFFF, a));
	nv_fill_circle(cx, cy, 54, nv_alpha(0xFFFFFFFF, a));
	nv_icon((cur >= 0 && !nv_music_paused()) ? NVI_PAUSE : NVI_PLAY, cx - 27, cy - 27, 54, nv_alpha(NV_INK, a));
	nv_icon(NVI_NEXT, cx + 96, cy - 24, 48, nv_alpha(0xFFFFFFFF, a));
	nv_icon(NVI_CLOSE, cx + 219, cy - 18, 36, nv_alpha(NV_MUTED, a));

	nv_tx_wrap(x + 54, y + h - 90, w - 108, _("Keeps playing in the background. A mini player stays on Home and R3 pauses from any screen."),
		NV_PX_TINY - 1, 0, nv_alpha(NV_FAINT, a), 27, 2);

	/* queue */
	int qx = x + w + 24, qw = NV_MAIN_R - qx;
	nv_glass(qx, y, qw, h, NV_RADIUS, a);
	nv_tx(qx + 33, y + 27, _("Music"), NV_PX_H2, 1, nv_alpha(NV_TEXT, a));
	snprintf(buf, sizeof(buf), "%s \xC2\xB7 %d %s", nv_music_folder(), count, count == 1 ? _("song") : _("songs"));
	nv_tx_fit(qx + 33, y + 84, qw - 66, buf, NV_PX_TINY, 0, nv_alpha(NV_MUTED, a));

	int rh = 69, ly = y + 144, lh = h - 144 - 84, visible = lh / rh;
	nv_fill_rect(qx + 33, ly - 12, qw - 66, 2, nv_alpha(0xFFFFFF14, a));

	int target = (int) mu_scroll;
	if (mu_sel < target) target = mu_sel;
	if (mu_sel >= target + visible) target = mu_sel - visible + 1;
	mu_scroll = nv_spring(mu_scroll, target, 18);

	SDL_Rect clip = { qx, ly, qw, lh };
	SDL_RenderSetClipRect(renderer, &clip);
	if (count)
		nv_row_sel(8, qx + 21, ly + (int)((mu_sel - mu_scroll) * rh), qw - 42, rh - 6, 15, a);

	for (int i = (int) mu_scroll; i < count && i <= (int) mu_scroll + visible + 1; i++)
	{
		int ry = ly + (int)((i - mu_scroll) * rh);
		int on = (i == cur);

		if (on)
			nv_icon(nv_music_paused() ? NVI_PAUSE : NVI_VOLUME, qx + 45, ry + 19, 27, nv_alpha(0xFF9ACBFF, a));
		else
		{
			snprintf(buf, sizeof(buf), "%d", i + 1);
			nv_tx_c(qx + 60, ry + 19, buf, NV_PX_TINY, 0, nv_alpha(NV_FAINT, a));
		}
		_mu_title(nv_music_track(i), title, sizeof(title));
		_mu_fmt(nv_music_track(i), fmt, sizeof(fmt));
		nv_tx_fit(qx + 105, ry + 17, qw - 260, title, NV_PX_SMALL + 1, on, nv_alpha(on ? 0xFF9ACBFF : NV_TEXT, a));
		nv_tx_r(qx + qw - 48, ry + 20, fmt, NV_PX_TINY, 1, nv_alpha(NV_FAINT, a));
	}
	SDL_RenderSetClipRect(renderer, NULL);
}

void nv_menu_music(void)
{
	int count = nv_music_count();

	if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_L1))
		nv_music_prev();
	else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_R1))
		nv_music_next();
	else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_UP) && count)
		mu_sel = (mu_sel + count - 1) % count;
	else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_DOWN) && count)
		mu_sel = (mu_sel + 1) % count;
	else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS) && count)
	{
		if (mu_sel == nv_music_current())
			nv_music_toggle();
		else
			nv_music_select(mu_sel);
	}
	else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_OPTIONS))
		nv_music_toggle();
	else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_LEFT))
		nv_music_seek(-nv_cfg.skip_seconds);
	else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_RIGHT))
		nv_music_seek(nv_cfg.skip_seconds);
	else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_TRIANGLE))
		nv_music_set_shuffle(!nv_music_shuffle());
	else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_SQUARE))
		nv_music_stop();
	else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE))
	{
		if (!nv_cfg.bg_music)
			nv_music_stop();
		int back = last_menu_id[MENU_NOVA_MUSIC];
		nv_set_menu(back == MENU_NOVA_MUSIC ? MENU_MAIN_SCREEN : back);
		return;
	}

	_draw_music();
	nv_hints(NV_MAIN_X + 690 + 24 + 33, NV_BOTTOM - 48,
		"\x10 Play / Pause    L1 / R1 Prev / Next    \xE2\x86\x90 \xE2\x86\x92 Skip    \x12 Shuffle    \x11 Stop    \x13 Back", 1.0f);
	(void) mu_focus;
}

void nv_music_enter(void)
{
	mu_sel = nv_music_current() >= 0 ? nv_music_current() : 0;
	mu_scroll = mu_sel > 4 ? mu_sel - 4 : 0;
}
