/*
 * Nova Vault - Library (your music and video folders) and Now Playing
 * (approved board H). Music keeps playing in the background.
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <math.h>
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

/*
 * Left: Music / Videos tabs, "All songs" (found automatically on USB drives
 * and the PS4), "New folder", then your folders. Right: the selected one.
 * Rows: -1 = the tab bar, 0 = All, 1 = New folder, 2.. = your folders.
 */
static int kind = LIB_MUSIC;
static int focus = 0;            /* 0 left list, 1 buttons, 2 items */
static int fsel = 0;
static float fscroll = 0;
static int bsel = 0;
static int isel = 0;
static float iscroll = 0;
static nv_menu_t ctx;

static char** items = NULL;
static int item_n = 0;
static char* item_ok = NULL;
static int items_for = -99, items_kind = -1, items_scan = -1;

#define ROW_TABS  (-1)
#define ROW_ALL   0
#define ROW_NEW   1
#define FOLDER(i) ((i) - 2)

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
	int scan_state = nv_lib_scanned() * 2 + nv_lib_scanning();
	if (!force && fsel == items_for && kind == items_kind && (fsel != ROW_ALL || scan_state == items_scan))
		return;

	_free_items();
	items_for = fsel;
	items_kind = kind;
	items_scan = scan_state;

	if (fsel == ROW_ALL)
		item_n = nv_lib_all_load(kind, &items);
	else if (fsel >= 2)
		item_n = nv_lib_load(kind, FOLDER(fsel), &items);
	else
		return;

	item_ok = calloc(item_n ? item_n : 1, 1);
	for (int i = 0; i < item_n; i++)
	{
		struct stat st;
		item_ok[i] = (fsel == ROW_ALL) || (stat(items[i], &st) == 0);
	}
	if (isel >= item_n) isel = item_n ? item_n - 1 : 0;
	nv_list_enter();
}

static const char* _base(const char* p)
{
	const char* b = strrchr(p, '/');
	return b ? b + 1 : p;
}

static const char* _where(const char* p)
{
	if (strncmp(p, "/mnt/usb", 8) == 0) { static char u[8]; snprintf(u, sizeof(u), "USB %c", p[8]); return u; }
	if (strncmp(p, NV_LIB_PATH, strlen(NV_LIB_PATH)) == 0) return _("Saved on PS4");
	return _("This PS4");
}

static const char* _folder_name(void)
{
	return fsel == ROW_ALL ? (kind == LIB_MUSIC ? _("All songs") : _("All videos")) : nv_lib_name(kind, FOLDER(fsel));
}

static void _play_item(int i, int shuffle)
{
	if (i < 0 || i >= item_n)
		return;

	nv_music_set_shuffle(shuffle);
	if (!item_ok[i])
	{
		show_message("%s\n%s\n\n%s", _("This file isn't there right now:"), items[i], _("Plug in the USB drive it was on, or save copies to this PS4."));
		return;
	}

	if (kind == LIB_MUSIC)
	{
		char** ok = calloc(item_n, sizeof(char*));
		int n = 0, start = 0;
		for (int k = 0; ok && k < item_n; k++)
			if (item_ok[k])
			{
				if (k == i) start = n;
				ok[n++] = items[k];
			}
		nv_music_play_list(_folder_name(), ok, n, start);
		free(ok);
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
	{
		show_message("%s\n\n%s", _("That folder could not be made."), _("Use letters and numbers, without / \\ : * ? \" < > |"));
		return;
	}

	fsel = idx + 2;
	focus = 1;
	bsel = 2;      /* "Add files" */
	_load_items(1);
}

enum { B_PLAY, B_SHUFFLE, B_ADD, B_RESCAN, B_COPIES, B_RENAME, B_DELETE };

static int _buttons(int* ids, const char** labels, int* icons)
{
	int n = 0;
	#define BTN(id, l, ic) { ids[n] = id; labels[n] = l; icons[n] = ic; n++; }
	BTN(B_PLAY, kind == LIB_MUSIC ? _("Play") : _("Play first"), NVI_PLAY);
	if (kind == LIB_MUSIC) BTN(B_SHUFFLE, _("Shuffle"), NVI_SHUFFLE);
	if (fsel == ROW_ALL)
		BTN(B_RESCAN, _("Look again"), NVI_REFRESH)
	else
	{
		BTN(B_ADD, kind == LIB_MUSIC ? _("Add songs") : _("Add videos"), NVI_PLUS);
		BTN(B_COPIES, _("Save copies to PS4"), NVI_SAVE_DL);
		BTN(B_RENAME, _("Rename"), NVI_RENAME);
		BTN(B_DELETE, _("Delete"), NVI_TRASH);
	}
	#undef BTN
	return n;
}

static void _press_button(int id)
{
	int folder = FOLDER(fsel);
	char name[64];

	nv_press();
	switch (id)
	{
	case B_PLAY:    _play_item(0, 0); break;
	case B_SHUFFLE: _play_item(item_n ? rand() % item_n : 0, 1); break;
	case B_RESCAN:  nv_lib_scan(); break;
	case B_ADD:
		nv_files_pick_begin(kind, folder);
		break;
	case B_COPIES:
		if (!item_n) break;
		if (show_dialog(DIALOG_TYPE_YESNO, "%s\n\n%s", _("Copy every file of this folder into the PS4?"),
			_("They keep playing without the USB drive. This uses space on the PS4.")))
		{
			int n = nv_lib_save_copies(kind, folder);
			_load_items(1);
			nv_toast("%d %s", n, _("files saved to this PS4"));
		}
		break;
	case B_RENAME:
		snprintf(name, sizeof(name), "%s", nv_lib_name(kind, folder));
		if (osk_dialog_get_text(_("New name"), name, sizeof(name)) && !nv_lib_rename(kind, folder, name))
			show_message(_("That name can't be used, or another folder has it."));
		_load_items(1);
		break;
	case B_DELETE:
		if (show_dialog(DIALOG_TYPE_YESNO, "%s\n%s\n\n%s", _("Delete this folder?"), nv_lib_name(kind, folder),
			_("Your songs and videos are not deleted, only this list. Saved copies stay in Files > Music / Videos.")))
		{
			nv_lib_delete(kind, folder);
			fsel = ROW_ALL;
			focus = 0;
			_load_items(1);
		}
		break;
	}
}

static void _eq_bars(int x, int y, int h, uint32_t c, float a)
{
	/* little "now playing" equaliser */
	float t = nv_time();
	for (int b = 0; b < 3; b++)
	{
		float v = nv_music_paused() ? 0.3f : 0.35f + 0.65f * fabsf(sinf(t * (5.0f + b * 1.7f) + b));
		int bh = (int)(h * v);
		nv_fill_round(x + b * 9, y + h - bh, 6, bh, 3, nv_alpha(c, a));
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

	/* left list */
	int x = NV_MAIN_X, y = NV_TOP + dy, w = 495, h = NV_BOTTOM - NV_TOP;
	nv_glass(x, y, w, h, NV_RADIUS, a);
	nv_tx(x + 30, y + 27, _("Library"), NV_PX_H2, 1, nv_alpha(NV_TEXT, a));
	nv_tabs(x + 30, y + 96, tabs, 2, kind, focus == 0 && fsel == ROW_TABS, a);
	nv_tx_r(x + w - 30, y + 114, "L1 / R1", NV_PX_TINY - 1, 0, nv_alpha(NV_FAINT, a));

	int n = nv_lib_count(kind) + 2, rh = 87, ly = y + 186, lh = h - 186 - 18, visible = lh / rh;
	int cur = fsel < 0 ? 0 : fsel;
	int target = (int) fscroll;
	if (cur < target) target = cur;
	if (cur >= target + visible) target = cur - visible + 1;
	fscroll = nv_spring(fscroll, target, 20);

	SDL_Rect clip = { x, ly, w, lh };
	SDL_RenderSetClipRect(renderer, &clip);
	if (fsel >= 0)
	{
		if (focus == 0)
			nv_row_sel(6, x + 15, ly + (int)((fsel - fscroll) * rh), w - 30, rh - 6, 18, a);
		else
			nv_fill_round(x + 15, ly + (int)((fsel - fscroll) * rh), w - 30, rh - 6, 18, nv_alpha(0xFFFFFF14, a));
	}

	for (int i = (int) fscroll; i < n && i <= (int) fscroll + visible + 1; i++)
	{
		float st = nv_stagger(i - (int) fscroll);
		float ra = a * st;
		int ry = ly + (int)((i - fscroll) * rh) + (int)((1 - st) * 20);
		int big = (i == fsel && focus == 0) ? 4 : 0;

		if (i == ROW_ALL)
		{
			nv_tile(kind == LIB_MUSIC ? NVI_LIBRARY : NVI_VIDEO, x + 30 - big, ry + 12 - big, 60 + big * 2, 0xB48CFFFF, 0x6A3CFFFF, ra);
			nv_tx(x + 111, ry + 13, _folder_name(), NV_PX_SMALL + 1, 1, nv_alpha(NV_TEXT, ra));
			if (nv_lib_scanning())
				snprintf(buf, sizeof(buf), "%s", _("Looking on USB and the PS4..."));
			else
				snprintf(buf, sizeof(buf), "%d %s \xC2\xB7 %s", nv_lib_all_count(kind), kind == LIB_MUSIC ? _("songs") : _("videos"), _("found automatically"));
			nv_tx_fit(x + 111, ry + 47, w - 150, buf, NV_PX_CAPS + 1, 0, nv_alpha(NV_MUTED, ra));
			continue;
		}
		if (i == ROW_NEW)
		{
			nv_fill_round(x + 30 - big, ry + 12 - big, 60 + big * 2, 60 + big * 2, 16, nv_alpha(0xFFFFFF1A, ra));
			nv_icon(NVI_PLUS, x + 45, ry + 27, 30, nv_alpha(NV_TEXT, ra));
			nv_tx(x + 111, ry + 27, kind == LIB_MUSIC ? _("New music folder") : _("New video folder"), NV_PX_SMALL + 1, 1, nv_alpha(NV_TEXT, ra));
			continue;
		}
		nv_tile(kicon, x + 30 - big, ry + 12 - big, 60 + big * 2, c1, c2, ra);
		nv_tx_fit(x + 111, ry + 13, w - 150, nv_lib_name(kind, FOLDER(i)), NV_PX_SMALL + 1, 1, nv_alpha(NV_TEXT, ra));
		int c = nv_lib_item_count(kind, FOLDER(i));
		snprintf(buf, sizeof(buf), "%d %s", c, kind == LIB_MUSIC ? (c == 1 ? _("song") : _("songs")) : (c == 1 ? _("video") : _("videos")));
		nv_tx(x + 111, ry + 47, buf, NV_PX_CAPS + 1, 0, nv_alpha(NV_MUTED, ra));
	}
	SDL_RenderSetClipRect(renderer, NULL);

	/* right side */
	int dx = x + w + 24, dw = NV_MAIN_R - dx;
	nv_glass(dx, y, dw, h, NV_RADIUS, a);

	if (fsel == ROW_NEW || fsel == ROW_TABS)
	{
		nv_empty(dx + dw / 2, y + h / 2 - 60, kicon,
			kind == LIB_MUSIC ? _("Make a music folder") : _("Make a video folder"),
			_("Press \x10, name it, then pick songs or videos to put in it."), a);
		nv_tx_c(dx + dw / 2, y + h / 2 + 120, _("Files stay where they are. \"Save copies to PS4\" keeps them without the USB drive."),
			NV_PX_TINY, 0, nv_alpha(NV_FAINT, a));
		goto done;
	}

	nv_shadow(dx + 33, y + 30, 144, 144, 33, a);
	if (fsel == ROW_ALL)
		nv_fill_round_vgrad(dx + 33, y + 30, 144, 144, 36, nv_alpha(0xB48CFFFF, a), nv_alpha(0x6A3CFFFF, a));
	else
		nv_fill_round_vgrad(dx + 33, y + 30, 144, 144, 36, nv_alpha(c1, a), nv_alpha(c2, a));
	nv_icon(fsel == ROW_ALL ? NVI_LIBRARY : kicon, dx + 33 + 36, y + 30 + 36, 72, nv_alpha(0xFFFFFFFF, a));
	nv_tx_fit(dx + 204, y + 48, dw - 240, _folder_name(), NV_PX_H2 + 2, 1, nv_alpha(NV_TEXT, a));

	int missing = 0;
	for (int i = 0; i < item_n; i++) missing += !item_ok[i];
	if (fsel == ROW_ALL && nv_lib_scanning())
		snprintf(buf, sizeof(buf), "%s", _("Looking on USB drives and the PS4..."));
	else
		snprintf(buf, sizeof(buf), "%d %s%s", item_n, kind == LIB_MUSIC ? _("songs") : _("videos"),
			missing ? _(" \xC2\xB7 some are on a USB drive that isn't plugged in") : (fsel == ROW_ALL ? _(" on USB and this PS4") : ""));
	nv_tx_fit(dx + 204, y + 112, dw - 240, buf, NV_PX_SMALL, 0, nv_alpha(missing ? NV_WARN_TEXT : NV_MUTED, a));

	int bids[8], bicons[8];
	const char* bl[8];
	int nb = _buttons(bids, bl, bicons);
	int bx = dx + 33;
	for (int i = 0; i < nb; i++)
	{
		if (bids[i] == B_DELETE)
			bx += nv_button_danger(bx, y + 198, bl[i], bicons[i], focus == 1 && bsel == i, a) + 15;
		else
			bx += nv_button(bx, y + 198, bl[i], bicons[i], focus == 1 && bsel == i, a) + 15;
	}

	int iy = y + 294, ih = h - 294 - 70, irh = 72, ivis = ih / irh;
	nv_fill_rect(dx + 33, iy - 15, dw - 66, 2, nv_alpha(0xFFFFFF14, a));

	if (!item_n)
	{
		if (fsel == ROW_ALL)
			nv_empty(dx + dw / 2, iy + ih / 2 - 20, kicon, nv_lib_scanning() ? _("Looking...") : _("Nothing found yet"),
				_("Put songs or videos on a USB drive (any folder), plug it in and press Look again."), a);
		else
			nv_empty(dx + dw / 2, iy + ih / 2 - 20, NVI_PLUS, _("This folder is empty"),
				kind == LIB_MUSIC ? _("Press Add songs to pick them from USB or the PS4.") : _("Press Add videos to pick them from USB or the PS4."), a);
		goto done;
	}

	int target2 = (int) iscroll;
	if (isel < target2) target2 = isel;
	if (isel >= target2 + ivis) target2 = isel - ivis + 1;
	iscroll = nv_spring(iscroll, target2, 20);

	SDL_Rect clip2 = { dx, iy, dw, ih };
	SDL_RenderSetClipRect(renderer, &clip2);
	if (focus == 2)
		nv_row_sel(7, dx + 21, iy + (int)((isel - iscroll) * irh), dw - 42, irh - 6, 15, a);

	const char* playing_path = (kind == LIB_MUSIC && nv_music_active()) ? nv_music_path(nv_music_current()) : "";
	for (int i = (int) iscroll; i < item_n && i <= (int) iscroll + ivis + 1; i++)
	{
		float st = nv_stagger(i - (int) iscroll);
		float ra = a * st;
		int ry = iy + (int)((i - iscroll) * irh) + (int)((1 - st) * 16);
		int playing = playing_path[0] && strcmp(playing_path, items[i]) == 0;
		uint32_t tc = item_ok[i] ? NV_TEXT : NV_FAINT;

		if (playing)
			_eq_bars(dx + 48, ry + 20, 27, 0xFF9ACBFF, ra);
		else
		{
			snprintf(buf, sizeof(buf), "%d", i + 1);
			nv_tx_c(dx + 60, ry + 21, buf, NV_PX_TINY, 0, nv_alpha(NV_FAINT, ra));
		}

		char title[256];
		snprintf(title, sizeof(title), "%s", _base(items[i]));
		char* dot = strrchr(title, '.');
		if (dot && dot != title) *dot = 0;
		nv_tx_fit(dx + 105, ry + 19, dw - 520, title, NV_PX_SMALL + 1, playing, nv_alpha(playing ? 0xFF9ACBFF : tc, ra));

		nv_tx_r(dx + dw - 150, ry + 22, item_ok[i] ? _where(items[i]) : _("Missing"), NV_PX_TINY, 0, nv_alpha(item_ok[i] ? NV_MUTED : NV_WARN_TEXT, ra));
		const char* ext = strrchr(items[i], '.');
		if (ext)
		{
			char up[8];
			snprintf(up, sizeof(up), "%s", ext + 1);
			for (char* p = up; *p; p++) if (*p >= 'a' && *p <= 'z') *p -= 32;
			nv_tx_r(dx + dw - 45, ry + 22, up, NV_PX_TINY, 1, nv_alpha(NV_FAINT, ra));
		}
	}
	SDL_RenderSetClipRect(renderer, NULL);

done:
	if (focus == 0)
		nv_hints(dx + 33, NV_BOTTOM - 48, fsel == ROW_TABS ? "\xE2\x86\x90 \xE2\x86\x92 Music / Videos    \xE2\x86\x93 Folders    \x13 Home"
			: "\x10 Open    \xE2\x86\x91 \xE2\x86\x93 Move    L1 / R1 Music / Videos    \x13 Home", 1.0f);
	else if (focus == 1)
		nv_hints(dx + 33, NV_BOTTOM - 48, "\x10 Do it    \xE2\x86\x90 \xE2\x86\x92 Buttons    \xE2\x86\x93 List    \x13 Folders", 1.0f);
	else
		nv_hints(dx + 33, NV_BOTTOM - 48, "\x10 Play    \x12 More    \xE2\x86\x91 Buttons    \x13 Folders", 1.0f);

	if (ctx.open)
		nv_menu_draw(&ctx, dx + dw / 2 - 270, y + 300);
}

static void _switch_kind(int k)
{
	if (k == kind) return;
	kind = k;
	isel = 0;
	iscroll = 0;
	nv_row_sel_snap(6);
	_load_items(1);
}

void nv_menu_library(void)
{
	int n = nv_lib_count(kind) + 2;
	if (fsel >= n) fsel = n - 1;
	_load_items(0);

	if (ctx.open)
	{
		int r = nv_menu_input(&ctx);
		if (r == 0) _play_item(isel, 0);
		else if (r == 1 && fsel >= 2)
		{
			if (nv_lib_remove(kind, FOLDER(fsel), isel))
				_load_items(1);
		}
		else if (r == 2 && isel < item_n)
		{
			char dir[1024];
			snprintf(dir, sizeof(dir), "%s", items[isel]);
			char* s = strrchr(dir, '/');
			if (s) s[1] = 0;
			nv_files_open(dir);
			nv_set_menu(MENU_NOVA_FILES);
			return;
		}
		else if (r == 3 && isel < item_n)
			nv_lib_add_dialog(items[isel]);
		else if ((r == 4 || r == 5) && isel < item_n)
		{
			int q = nv_music_enqueue(items[isel], r == 4);
			if (q == 2) nv_toast("%s", _("Playing"));
			else if (q == 1) nv_toast("%s", r == 4 ? _("Plays next") : _("Added to the queue"));
			else nv_toast("%s", _("Could not add it to the queue"));
		}
		if (menu_id != MENU_NOVA_LIBRARY) return;
		_draw_library();
		return;
	}

	if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_L1))
		_switch_kind(LIB_MUSIC);
	else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_R1))
		_switch_kind(LIB_VIDEOS);
	else if (focus == 0)
	{
		if (fsel == ROW_TABS)
		{
			if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_LEFT)) _switch_kind(LIB_MUSIC);
			else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_RIGHT)) _switch_kind(LIB_VIDEOS);
			else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_DOWN) || orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS)) fsel = ROW_ALL;
		}
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_UP))
		{
			fsel--;
			isel = 0;
			iscroll = 0;
		}
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_DOWN) && fsel < n - 1)
		{
			fsel++;
			isel = 0;
			iscroll = 0;
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS))
		{
			nv_press();
			if (fsel == ROW_NEW)
				_new_folder();
			else
			{
				focus = item_n ? 2 : 1;
				bsel = 0;
			}
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_RIGHT) && fsel != ROW_NEW)
		{
			focus = item_n ? 2 : 1;
			bsel = 0;
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE))
		{
			nv_set_menu(MENU_MAIN_SCREEN);
			return;
		}
	}
	else if (focus == 1)
	{
		int bids[8], bicons[8];
		const char* bl[8];
		int nb = _buttons(bids, bl, bicons);

		if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_LEFT))
		{
			if (bsel > 0) bsel--;
			else focus = 0;
		}
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_RIGHT) && bsel < nb - 1) bsel++;
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_DOWN) && item_n) focus = 2;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE)) focus = 0;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS))
		{
			_press_button(bids[bsel < nb ? bsel : 0]);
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
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_L2)) isel = isel > 10 ? isel - 10 : 0;
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_R2)) isel = isel + 10 < item_n ? isel + 10 : item_n - 1;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_LEFT) || orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE)) focus = 0;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS))
		{
			nv_press();
			_play_item(isel, 0);
			if (menu_id != MENU_NOVA_LIBRARY) return;
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_TRIANGLE) && item_n)
		{
			nv_menu_open(&ctx, _base(items[isel]));
			nv_menu_add(&ctx, 0, NVI_PLAY, _("Play"), 0);
			if (kind == LIB_MUSIC && item_ok[isel])
			{
				nv_menu_add(&ctx, 4, NVI_NEXT, _("Play next"), 0);
				nv_menu_add(&ctx, 5, NVI_LIST, _("Add to queue"), 0);
			}
			if (fsel >= 2)
				nv_menu_add(&ctx, 1, NVI_CLOSE, _("Remove from this folder"), 1);
			else
				nv_menu_add(&ctx, 3, NVI_LIBRARY, _("Add to a folder"), 0);
			nv_menu_add(&ctx, 2, NVI_FILES, _("Show in Files"), 0);
			nv_row_sel_snap(30);
		}
	}

	if (fsel != items_for)
		_load_items(0);
	_draw_library();
}

void nv_library_enter(void)
{
	nv_lib_reload(LIB_MUSIC);
	nv_lib_reload(LIB_VIDEOS);
	if (!nv_lib_scanned() && !nv_lib_scanning())
		nv_lib_scan();
	_load_items(1);
	nv_list_enter();
}

/* ===================================================================== */
/*  Now Playing                                                           */
/*                                                                        */
/*  Left: the player (art, progress, controls, volume). Right: the queue. */
/*  Triangle opens song options: play next, move, remove, save the queue  */
/*  as a Library folder, shuffle / repeat, clear.                         */
/* ===================================================================== */

static int mu_sel = 0;
static float mu_scroll = 0;
static nv_menu_t mu_ctx;

enum { Q_PLAY, Q_PLAY_NEXT, Q_UP, Q_DOWN, Q_REMOVE, Q_SHUFFLE, Q_REPEAT, Q_SAVE, Q_CLEAR };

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

static const char* _repeat_name(int m)
{
	return m == NV_REPEAT_ALL ? _("Repeat: all songs") : m == NV_REPEAT_ONE ? _("Repeat: this song") : _("Repeat: off");
}

static void _volume_step(int d)
{
	char t[48];
	nv_music_set_volume(nv_music_volume() + d);
	snprintf(t, sizeof(t), "%s %d%%", _("Volume"), nv_music_volume());
	nv_music_hud(t, 1);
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

	int art = 390, ax = x + (w - art) / 2, ay = y + 42;
	nv_shadow(ax, ay, art, art, 48, a);
	nv_fill_round_vgrad(ax, ay, art, art, 48, nv_alpha(0xFF6FAEFF, a), nv_alpha(0x7C3AEDFF, a));
	{
		/* the art breathes with the music: rings pulse and bars dance */
		float t = nv_time();
		int playing = nv_music_active() && !nv_music_paused();
		float beat = playing ? 0.5f + 0.5f * sinf(t * 7.5f) : 0;
		nv_fill_circle(ax + art / 2, ay + art / 2, 140 + (int)(beat * 10), nv_alpha(0x0000002E, a));
		nv_fill_circle(ax + art / 2, ay + art / 2, 100 + (int)(beat * 6), nv_alpha(0xFFFFFF14, a));
		for (int b = 0; b < 7; b++)
		{
			float v = playing ? 0.25f + 0.75f * fabsf(sinf(t * (3.1f + b * 0.9f) + b * 1.3f)) : 0.2f + 0.05f * (b % 3);
			int bh = (int)(140 * v);
			nv_fill_round(ax + art / 2 - 7 * 14 + b * 28 - 6, ay + art / 2 + 70 - bh, 17, bh, 8, nv_alpha(0xFFFFFFE6, a));
		}
	}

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

	int ty = ay + art + 30;
	nv_tx_fit(x + 54, ty, w - 108, title, NV_PX_H3 + 4, 1, nv_alpha(NV_TEXT, a));
	if (cur >= 0)
		snprintf(buf, sizeof(buf), "%s \xC2\xB7 %s", nv_music_folder(), fmt);
	else
		snprintf(buf, sizeof(buf), "%s", nv_music_error()[0] ? nv_music_error() : _("Pick a song in Files or the Library"));
	nv_tx_fit(x + 54, ty + 52, w - 108, buf, NV_PX_SMALL - 1, 0, nv_alpha(NV_MUTED, a));

	double pos = nv_music_pos(), len = nv_music_len();
	float frac = len > 0 ? (float)(pos / len) : 0;
	if (frac > 1) frac = 1;
	nv_progress(x + 54, ty + 108, w - 108, 9, frac, nv_alpha(0xFFFFFFFF, a));
	_mu_time(pos, t1, sizeof(t1));
	if (len > 0) { _mu_time(len > pos ? len - pos : 0, t2 + 1, sizeof(t2) - 1); t2[0] = '-'; }
	else snprintf(t2, sizeof(t2), "--:--");
	nv_tx(x + 54, ty + 130, t1, NV_PX_TINY - 1, 0, nv_alpha(NV_FAINT, a));
	nv_tx_r(x + w - 54, ty + 130, t2, NV_PX_TINY - 1, 0, nv_alpha(NV_FAINT, a));

	/* controls: shuffle, previous, play / pause, next, repeat */
	int cy = ty + 214, cx = x + w / 2;
	int rep = nv_music_repeat();
	nv_icon(NVI_SHUFFLE, cx - 255, cy - 18, 36, nv_alpha(nv_music_shuffle() ? 0xFF9ACBFF : NV_MUTED, a));
	nv_icon(NVI_PREV, cx - 144, cy - 24, 48, nv_alpha(0xFFFFFFFF, a));
	nv_fill_circle(cx, cy, 54, nv_alpha(0xFFFFFFFF, a));
	nv_icon((cur >= 0 && !nv_music_paused()) ? NVI_PAUSE : NVI_PLAY, cx - 27, cy - 27, 54, nv_alpha(NV_INK, a));
	nv_icon(NVI_NEXT, cx + 96, cy - 24, 48, nv_alpha(0xFFFFFFFF, a));
	nv_icon(NVI_REPEAT, cx + 219, cy - 18, 36, nv_alpha(rep ? 0xFF9ACBFF : NV_MUTED, a));
	if (rep == NV_REPEAT_ONE)
	{
		nv_fill_circle(cx + 255, cy - 18, 11, nv_alpha(0xFF9ACBFF, a));
		nv_tx_c(cx + 255, cy - 29, "1", NV_PX_CAPS - 2, 1, nv_alpha(NV_INK, a));
	}

	/* volume */
	int vy = cy + 84, vol = nv_music_volume();
	nv_icon(NVI_VOLUME, x + 54, vy - 14, 28, nv_alpha(NV_MUTED, a));
	nv_progress(x + 102, vy - 4, w - 102 - 150, 8, vol / 100.0f, nv_alpha(0xFF9ACBFF, a));
	snprintf(buf, sizeof(buf), "%d%%", vol);
	nv_tx_r(x + w - 108, vy - 14, buf, NV_PX_TINY - 1, 1, nv_alpha(NV_TEXT2, a));
	nv_tx_r(x + w - 54, vy - 14, "L2 R2", NV_PX_CAPS - 2, 0, nv_alpha(NV_FAINT, a));

	nv_tx_wrap(x + 54, y + h - 84, w - 108, nv_cfg.game_music
		? _("Keeps playing in games too: in a game, L3 + R3 pauses, hold both for the next song.")
		: _("Press L3 anywhere in Nova Vault to come back here. Hold L3 and press up / down for volume."),
		NV_PX_TINY - 1, 0, nv_alpha(NV_FAINT, a), 27, 2);

	/* queue */
	int qx = x + w + 24, qw = NV_MAIN_R - qx;
	nv_glass(qx, y, qw, h, NV_RADIUS, a);
	nv_tx(qx + 33, y + 27, _("Queue"), NV_PX_H2, 1, nv_alpha(NV_TEXT, a));
	if (count)
		snprintf(buf, sizeof(buf), "%s \xC2\xB7 %d %s%s%s", nv_music_folder(), count, count == 1 ? _("song") : _("songs"),
			nv_music_shuffle() ? " \xC2\xB7 " : "", nv_music_shuffle() ? _("shuffle") : "");
	else
		snprintf(buf, sizeof(buf), "%s", _("Empty: add songs with \"Add to queue\" in Files or the Library"));
	nv_tx_fit(qx + 33, y + 84, qw - 66, buf, NV_PX_TINY, 0, nv_alpha(NV_MUTED, a));

	int rh = 69, ly = y + 144, lh = h - 144 - 84, visible = lh / rh;
	nv_fill_rect(qx + 33, ly - 12, qw - 66, 2, nv_alpha(0xFFFFFF14, a));

	if (mu_sel >= count) mu_sel = count ? count - 1 : 0;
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
			_eq_bars(qx + 46, ry + 18, 27, 0xFF9ACBFF, a);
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

	nv_hints(qx + 33, NV_BOTTOM - 48,
		"\x10 Play    \x12 Options    L1 / R1 Prev / Next    \xE2\x86\x90 \xE2\x86\x92 Skip    L2 / R2 Volume    \x11 Stop    \x13 Back", 1.0f);

	if (mu_ctx.open)
		nv_menu_draw(&mu_ctx, qx + qw / 2 - 270, y + 150);
}

static void _open_queue_menu(void)
{
	int count = nv_music_count();
	char t[96];

	if (count)
	{
		_mu_title(nv_music_track(mu_sel), t, sizeof(t));
		nv_menu_open(&mu_ctx, t);
		nv_menu_add(&mu_ctx, Q_PLAY, NVI_PLAY, mu_sel == nv_music_current() ? _("Play from the start") : _("Play now"), 0);
		if (mu_sel != nv_music_current() && nv_music_current() >= 0)
			nv_menu_add(&mu_ctx, Q_PLAY_NEXT, NVI_NEXT, _("Play next"), 0);
		if (mu_sel > 0)
			nv_menu_add(&mu_ctx, Q_UP, NVI_CHEVRON, _("Move up"), 0);
		if (mu_sel < count - 1)
			nv_menu_add(&mu_ctx, Q_DOWN, NVI_CHEVRON, _("Move down"), 0);
		nv_menu_add(&mu_ctx, Q_REMOVE, NVI_CLOSE, _("Remove from the queue"), 1);
	}
	else
		nv_menu_open(&mu_ctx, _("Queue"));

	nv_menu_add(&mu_ctx, Q_SHUFFLE, NVI_SHUFFLE, nv_music_shuffle() ? _("Shuffle: on") : _("Shuffle: off"), 0);
	nv_menu_add(&mu_ctx, Q_REPEAT, NVI_REPEAT, _repeat_name(nv_music_repeat()), 0);
	if (count)
	{
		nv_menu_add(&mu_ctx, Q_SAVE, NVI_FOLDER_PLUS, _("Save the queue as a playlist"), 0);
		nv_menu_add(&mu_ctx, Q_CLEAR, NVI_TRASH, _("Clear the queue"), 1);
	}
	nv_row_sel_snap(30);
}

static void _queue_action(int id)
{
	char name[64];

	switch (id)
	{
	case Q_PLAY:
		nv_music_select(mu_sel);
		break;

	case Q_PLAY_NEXT:
	{
		/* move the song right after the one playing */
		int c = nv_music_current(), i = mu_sel;
		if (c < 0) break;
		while (i > c + 1) i = nv_music_move(i, -1);
		while (i < c) { i = nv_music_move(i, +1); c = nv_music_current(); }
		mu_sel = i;
		nv_toast("%s", _("Plays next"));
		break;
	}

	case Q_UP:
		mu_sel = nv_music_move(mu_sel, -1);
		break;

	case Q_DOWN:
		mu_sel = nv_music_move(mu_sel, +1);
		break;

	case Q_REMOVE:
		nv_music_remove(mu_sel);
		if (mu_sel >= nv_music_count()) mu_sel = nv_music_count() ? nv_music_count() - 1 : 0;
		break;

	case Q_SHUFFLE:
		nv_music_set_shuffle(!nv_music_shuffle());
		nv_music_hud(nv_music_shuffle() ? _("Shuffle on") : _("Shuffle off"), 0);
		break;

	case Q_REPEAT:
		nv_music_set_repeat((nv_music_repeat() + 1) % 3);
		nv_music_hud(_repeat_name(nv_music_repeat()), 0);
		break;

	case Q_SAVE:
		snprintf(name, sizeof(name), "%s", _("My playlist"));
		if (!osk_dialog_get_text(_("Playlist name"), name, sizeof(name)))
			break;
		{
			int n = nv_music_save_queue(name);
			if (n < 0)
				show_message("%s\n\n%s", _("That name can't be used for a playlist."), _("Use letters and numbers, without / \\ : * ? \" < > |"));
			else
				nv_toast("%d %s %s", n, n == 1 ? _("song saved to") : _("songs saved to"), name);
		}
		break;

	case Q_CLEAR:
		if (show_dialog(DIALOG_TYPE_YESNO, "%s", _("Stop the music and clear the queue?")))
		{
			nv_music_clear();
			mu_sel = 0;
		}
		break;
	}
}

static void _music_back(void)
{
	if (!nv_cfg.bg_music)
		nv_music_stop();
	int back = last_menu_id[MENU_NOVA_MUSIC];
	nv_set_menu(back == MENU_NOVA_MUSIC ? MENU_MAIN_SCREEN : back);
}

void nv_menu_music(void)
{
	int count = nv_music_count();

	if (mu_ctx.open)
	{
		int r = nv_menu_input(&mu_ctx);
		if (r >= 0)
		{
			_queue_action(r);
			if (menu_id != MENU_NOVA_MUSIC) return;
		}
		_draw_music();
		return;
	}

	if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_L1))
		nv_music_prev();
	else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_R1))
		nv_music_next();
	else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_L2))
		_volume_step(-5);
	else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_R2))
		_volume_step(+5);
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
		_open_queue_menu();
	else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_SQUARE))
		nv_music_stop();
	else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE))
	{
		_music_back();
		return;
	}

	_draw_music();
}

void nv_music_enter(void)
{
	mu_sel = nv_music_current() >= 0 ? nv_music_current() : 0;
	mu_scroll = mu_sel > 4 ? mu_sel - 4 : 0;
	mu_ctx.open = 0;
}

/* ===================================================================== */
/*  Global music keys (work on every Nova screen)                         */
/*                                                                        */
/*   L3 (tap)              open Now Playing / go back where you were      */
/*   L3 held + up / down   volume                                         */
/*   L3 held + left/right  previous / next song                           */
/*   R3                    pause / play (main loop)                       */
/* ===================================================================== */

static char hud_text[160] = "";
static uint32_t hud_at = 0;
static int hud_volume = 0;

void nv_music_hud(const char* text, int show_volume)
{
	snprintf(hud_text, sizeof(hud_text), "%s", text ? text : "");
	hud_at = SDL_GetTicks();
	if (!hud_at) hud_at = 1;
	hud_volume = show_volume;
}

void nv_music_hud_draw(void)
{
	if (!hud_at)
		return;
	uint32_t d = SDL_GetTicks() - hud_at;
	if (d > 1700)
	{
		hud_at = 0;
		return;
	}

	float a = d < 150 ? d / 150.0f : d > 1350 ? (1700 - d) / 350.0f : 1.0f;
	int tw = nv_tx_w(hud_text, NV_PX_SMALL, 1);
	int w = hud_volume ? 480 : tw + 120;
	if (w > 1100) w = 1100;
	int h = 72, x = (SCREEN_WIDTH - w) / 2, y = NV_TOP + 12;

	nv_shadow(x, y, w, h, 36, a);
	nv_fill_round(x, y, w, h, 36, nv_alpha(0x262B42F5, a));
	nv_stroke_round(x, y, w, h, 36, 2, nv_alpha(0xFFFFFF26, a));
	nv_fill_circle(x + 42, y + 36, 21, nv_alpha(0xFF2D55FF, a));
	nv_icon(hud_volume ? NVI_VOLUME : NVI_MUSIC, x + 29, y + 23, 26, nv_alpha(0xFFFFFFFF, a));
	if (hud_volume)
	{
		nv_tx(x + 84, y + 12, hud_text, NV_PX_TINY, 1, nv_alpha(NV_TEXT, a));
		nv_progress(x + 84, y + 46, w - 120, 8, nv_music_volume() / 100.0f, nv_alpha(0xFF9ACBFF, a));
	}
	else
		nv_tx_fit(x + 84, y + 21, w - 114, hud_text, NV_PX_SMALL, 1, nv_alpha(NV_TEXT, a));
}

/* screens the L3 shortcut may leave and come back to safely */
static int _shortcut_allowed(int id)
{
	return id == MENU_MAIN_SCREEN || id == MENU_SETTINGS || (id >= MENU_NOVA_GAMES && id <= MENU_NOVA_HEALTH);
}

void nv_music_keys(void)
{
	static int l3_held = 0, l3_used = 0;
	static unsigned prev_raw = 0;
	static uint32_t rep_at = 0;
	const unsigned dpad = ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_DOWN | ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT;
	unsigned raw = orbisPadRawButtons();
	uint32_t now = SDL_GetTicks();

	if (orbisPadIsDown(ORBIS_PAD_BUTTON_L3))
	{
		unsigned edge = raw & ~prev_raw;
		if (!l3_held)
		{
			l3_held = 1;
			l3_used = 0;
		}

		/* the real d-pad only: tilting the stick while clicking it changes nothing */
		if (edge & (ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_DOWN))
		{
			_volume_step((edge & ORBIS_PAD_BUTTON_UP) ? 5 : -5);
			rep_at = now + 320;
			l3_used = 1;
		}
		else if ((raw & (ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_DOWN)) && now >= rep_at)
		{
			_volume_step((raw & ORBIS_PAD_BUTTON_UP) ? 5 : -5);
			rep_at = now + 90;
		}
		else if (edge & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT))
		{
			l3_used = 1;
			if (nv_music_count())
			{
				if (edge & ORBIS_PAD_BUTTON_RIGHT) nv_music_next(); else nv_music_prev();
				nv_music_hud((edge & ORBIS_PAD_BUTTON_RIGHT) ? _("Next song") : _("Previous song"), 0);
			}
			else
				nv_music_hud(_("The queue is empty"), 0);
		}

		orbisPadConsume(dpad | ORBIS_PAD_BUTTON_L3);
		prev_raw = raw;
		return;
	}

	prev_raw = raw;
	if (!l3_held)
		return;

	/* L3 was let go: a plain tap opens or closes Now Playing */
	l3_held = 0;
	if (l3_used || !_shortcut_allowed(menu_id))
		return;

	if (menu_id == MENU_NOVA_MUSIC)
	{
		mu_ctx.open = 0;
		_music_back();
	}
	else
		nv_set_menu(MENU_NOVA_MUSIC);
}
