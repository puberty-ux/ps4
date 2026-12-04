/*
 * Nova Vault - Store screen: Apps (homebrew), Updates (official game
 * updates and GoldHEN game patches) and Downloads (the download manager).
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <mini18n.h>

#include "saves.h"
#include "menu.h"
#include "settings.h"
#include "common.h"
#include "util.h"
#include "orbisPad.h"
#include "nova.h"

enum { T_APPS, T_UPDATES, T_DOWNLOADS, T_COUNT };

static int tab = T_APPS;
static int focus = 0;           /* 0 list, 1 buttons */
static int sel = 0;             /* -1 = tab bar */
static float scroll = 0;
static int bsel = 0;
static nv_menu_t ctx;

/* apps filter */
static int cat_filter = -1;
static char query[64] = "";
static int* view = NULL;
static int view_n = 0, view_for = -1;

static const char* cat_names[APP_CATS] = { "Other", "Games", "Emulators", "Utilities", "Media", "Plugins" };

static uint32_t _hue(const char* id)
{
	static const uint32_t hues[] = { 0x33507FFF, 0x7A2E24FF, 0x5B2A55FF, 0x33283FFF, 0x1F5A5AFF, 0x2F5233FF, 0x3D4A2AFF, 0x4A3A7AFF };
	unsigned h = 0;
	while (*id) h = h * 31 + (unsigned char) *id++;
	return hues[h % 8];
}

static void _tile(const char* name, const char* id, int x, int y, int s, float a)
{
	char ini[4];
	int n = 0;
	for (const char* p = name; *p && n < 2; p++)
		if ((p == name || p[-1] == ' ') && ((*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z')))
			ini[n++] = (*p >= 'a' && *p <= 'z') ? *p - 32 : *p;
	ini[n] = 0;
	nv_fill_round_vgrad(x, y, s, s, s / 4, nv_alpha(_hue(id), a), nv_alpha(0x111827FF, a));
	nv_tx_c(x + s / 2, y + s / 2 - s * 22 / 100, ini, s * 34 / 100, 1, nv_alpha(0xFFFFFFFF, a));
}

static int _contains(const char* hay, const char* needle)
{
	size_t n = strlen(needle);
	if (!n) return 1;
	for (; *hay; hay++)
		if (!strncasecmp(hay, needle, n))
			return 1;
	return 0;
}

static void _build_view(void)
{
	int total = nv_store_count();
	int key = total * 31 + cat_filter * 7 + (int) strlen(query) * 131 + query[0];
	if (key == view_for && view)
		return;
	view_for = key;

	free(view);
	view = calloc(total ? total : 1, sizeof(int));
	view_n = 0;
	for (int i = 0; view && i < total; i++)
	{
		nv_app_t* a = nv_store_app(i);
		if (cat_filter >= 0 && a->cat != cat_filter) continue;
		if (query[0] && !_contains(a->name, query) && !_contains(a->author, query) && !_contains(a->tid, query)) continue;
		view[view_n++] = i;
	}
	if (sel >= view_n) sel = view_n ? view_n - 1 : 0;
}

static int _rows(void)
{
	switch (tab)
	{
	case T_APPS:      _build_view(); return view_n;
	case T_UPDATES:   return nv_updates_count() + 1;     /* row 0: GoldHEN patches */
	case T_DOWNLOADS: return nv_dl_count() + 1;          /* row 0: download from a link */
	}
	return 0;
}

static void _speed(double bps, char* out, size_t size)
{
	if (bps >= 1048576) snprintf(out, size, "%.1f MB/s", bps / 1048576);
	else snprintf(out, size, "%.0f KB/s", bps / 1024);
}

/* ---------- buttons for the selected row ---------- */

enum { B_INSTALL, B_DOWNLOAD, B_UPDATE, B_RECHECK, B_PATCHES, B_LINK, B_PAUSE, B_RESUME, B_DO_INSTALL, B_CANCEL, B_REMOVE, B_SHOW };

static int _buttons(int* ids, const char** labels, int* icons)
{
	int n = 0;
	#define BTN(i, l, ic) { ids[n] = i; labels[n] = l; icons[n] = ic; n++; }

	if (tab == T_APPS && sel >= 0 && sel < view_n)
	{
		BTN(B_INSTALL, _("Download & install"), NVI_DOWNLOAD);
		BTN(B_DOWNLOAD, _("Download only"), NVI_SAVE_DL);
	}
	else if (tab == T_UPDATES && sel == 0)
	{
		BTN(B_PATCHES, nv_patches_installed() ? _("Update game patches") : _("Get game patches"), NVI_DOWNLOAD);
		BTN(B_RECHECK, _("Check games again"), NVI_REFRESH);
	}
	else if (tab == T_UPDATES && sel > 0)
	{
		nv_update_t* u = nv_update(sel - 1);
		if (u && u->state == UPD_AVAILABLE) BTN(B_UPDATE, _("Download & install update"), NVI_DOWNLOAD);
		BTN(B_RECHECK, _("Check again"), NVI_REFRESH);
	}
	else if (tab == T_DOWNLOADS && sel == 0)
		BTN(B_LINK, _("Download from a link"), NVI_LINK)
	else if (tab == T_DOWNLOADS && sel > 0)
	{
		nv_dl_t* j = nv_dl_get(sel - 1);
		if (j)
		{
			if (j->state == DL_RUNNING || j->state == DL_QUEUED) BTN(B_PAUSE, _("Pause"), NVI_PAUSE);
			if (j->state == DL_PAUSED || j->state == DL_FAILED) BTN(B_RESUME, _("Resume"), NVI_PLAY);
			if (j->state == DL_DONE && j->kind == DL_KIND_PKG) BTN(B_DO_INSTALL, _("Install"), NVI_PKG);
			if (j->state != DL_DONE && j->state != DL_INSTALLED && j->state != DL_CANCELLED) BTN(B_CANCEL, _("Cancel"), NVI_CLOSE);
			if (j->state != DL_RUNNING) BTN(B_REMOVE, _("Remove"), NVI_TRASH);
			if (j->state == DL_DONE || j->state == DL_INSTALLED) BTN(B_SHOW, _("Show in Files"), NVI_FILES);
		}
	}
	#undef BTN
	return n;
}

static void _app_download(nv_app_t* a, int install)
{
	char url[512], dest[512], title[160];
	char* urls[1] = { url };

	if (!a)
		return;

	nv_store_package_url(a, url, sizeof(url));
	snprintf(dest, sizeof(dest), APOLLO_PATH "downloads/%s-%s.pkg", a->tid, a->version[0] ? a->version : "app");
	snprintf(title, sizeof(title), "%s %s", a->name, a->version);
	if (nv_dl_add(title, a->tid, dest, urls, NULL, 1, DL_KIND_PKG, install) > 0)
		nv_toast("%s %s", _("Downloading"), a->name);
	else
		show_message(_("The download list is full. Remove finished downloads first."));
}

static void _link_download(void)
{
	char url[512] = "https://";
	if (!osk_dialog_get_text(_("Download link (http or https)"), url, sizeof(url)) || strlen(url) < 10)
		return;

	const char* base = strrchr(url, '/');
	char name[200], dest[512];
	snprintf(name, sizeof(name), "%s", base && base[1] ? base + 1 : "download.bin");
	name[strcspn(name, "?#")] = 0;
	if (!name[0]) snprintf(name, sizeof(name), "download.bin");
	snprintf(dest, sizeof(dest), APOLLO_PATH "downloads/%s", name);

	int is_pkg = strlen(name) > 4 && !strcasecmp(name + strlen(name) - 4, ".pkg");
	int install = 0;
	if (is_pkg)
		install = show_dialog(DIALOG_TYPE_YESNO, "%s\n%s", name, _("Install it when the download finishes?"));

	char* urls[1] = { url };
	if (nv_dl_add(name, "", dest, urls, NULL, 1, is_pkg ? DL_KIND_PKG : DL_KIND_FILE, install) > 0)
		nv_toast("%s %s", _("Downloading"), name);
}

static void _press(int id)
{
	nv_press();
	switch (id)
	{
	case B_INSTALL:
	case B_DOWNLOAD:
		if (sel >= 0 && sel < view_n)
			_app_download(nv_store_app(view[sel]), id == B_INSTALL);
		break;
	case B_UPDATE:
	{
		nv_update_t* u = nv_update(sel - 1);
		if (!u) break;
		char sz[32];
		nv_human_size(u->size, sz, sizeof(sz));
		if (!show_dialog(DIALOG_TYPE_YESNO, "%s\n%s  %s \xE2\x86\x92 %s  (%s)\n\n%s", u->name, u->tid, u->installed, u->latest, sz,
			_("Download Sony's official update and install it? Make sure there is enough free space.")))
			break;
		if (nv_update_download(u))
			nv_toast("%s %s", _("Downloading update for"), u->name);
		else
			show_message(_("The update's files could not be found. Try again later."));
		break;
	}
	case B_RECHECK:
		nv_updates_check();
		break;
	case B_PATCHES:
		if (nv_patches_download())
			nv_toast(_("Downloading GoldHEN game patches"));
		break;
	case B_LINK:
		_link_download();
		break;
	default:
	{
		nv_dl_t* j = nv_dl_get(sel - 1);
		if (!j) break;
		if (id == B_PAUSE) nv_dl_pause(j);
		else if (id == B_RESUME) nv_dl_resume(j);
		else if (id == B_DO_INSTALL) nv_dl_finish(j);
		else if (id == B_CANCEL && show_dialog(DIALOG_TYPE_YESNO, "%s\n%s", _("Cancel this download?"), j->title)) nv_dl_cancel(j);
		else if (id == B_REMOVE)
		{
			int del = (j->state != DL_INSTALLED) && show_dialog(DIALOG_TYPE_YESNO, "%s\n%s", _("Also delete the downloaded file?"), j->title);
			nv_dl_remove(j, del || j->state == DL_INSTALLED);
			if (sel > nv_dl_count()) sel = nv_dl_count();
			bsel = 0;
			focus = 0;
		}
		else if (id == B_SHOW)
		{
			char dir[512];
			snprintf(dir, sizeof(dir), "%s", j->dest);
			char* s = strrchr(dir, '/');
			if (s) s[1] = 0;
			nv_files_open(dir);
			nv_set_menu(MENU_NOVA_FILES);
		}
		break;
	}
	}
}

/* ---------- drawing ---------- */

static void _draw_row(int i, int x, int y, int w, float a)
{
	char buf[256];

	if (tab == T_APPS)
	{
		nv_app_t* p = nv_store_app(view[i]);
		if (!p) return;
		_tile(p->name, p->tid, x + 30, y + 12, 60, a);
		nv_tx_fit(x + 111, y + 13, w - 150, p->name, NV_PX_SMALL + 1, 1, nv_alpha(NV_TEXT, a));
		snprintf(buf, sizeof(buf), "%s%s%s \xC2\xB7 %s", p->author, p->author[0] ? " \xC2\xB7 " : "", p->version, _(cat_names[p->cat]));
		nv_tx_fit(x + 111, y + 47, w - 150, buf, NV_PX_CAPS + 1, 0, nv_alpha(NV_MUTED, a));
	}
	else if (tab == T_UPDATES)
	{
		if (i == 0)
		{
			nv_tile(NVI_CHEATS, x + 30, y + 12, 60, 0xFFC04DFF, 0xFF7A1AFF, a);
			nv_tx(x + 111, y + 13, _("GoldHEN game patches"), NV_PX_SMALL + 1, 1, nv_alpha(NV_TEXT, a));
			nv_tx(x + 111, y + 47, nv_patches_installed() ? _("Installed \xC2\xB7 60 FPS, resolution and more") : _("Not installed yet"),
				NV_PX_CAPS + 1, 0, nv_alpha(NV_MUTED, a));
			return;
		}
		nv_update_t* u = nv_update(i - 1);
		_tile(u->name, u->tid, x + 30, y + 12, 60, a);
		nv_tx_fit(x + 111, y + 13, w - 330, u->name, NV_PX_SMALL + 1, 1, nv_alpha(NV_TEXT, a));
		snprintf(buf, sizeof(buf), "%s \xC2\xB7 v%s", u->tid, u->installed);
		nv_tx(x + 111, y + 47, buf, NV_PX_CAPS + 1, 0, nv_alpha(NV_MUTED, a));

		const char* st = u->state == UPD_CHECKING ? _("Checking") : u->state == UPD_AVAILABLE ? u->latest :
			u->state == UPD_CURRENT ? _("Up to date") : _("No updates");
		uint32_t fg = u->state == UPD_AVAILABLE ? NV_BLUE : u->state == UPD_CURRENT ? NV_OK_TEXT : NV_MUTED;
		uint32_t bg = u->state == UPD_AVAILABLE ? 0x9EC1FF2E : u->state == UPD_CURRENT ? 0x34C7592E : 0xFFFFFF14;
		if (u->state == UPD_AVAILABLE)
			snprintf(buf, sizeof(buf), "%s %s", _("Update"), u->latest), st = buf;
		nv_badge(x + w - 39 - nv_tx_w(st, NV_PX_CAPS + 1, 1) - 30, y + 24, st, fg, bg, a);
	}
	else
	{
		if (i == 0)
		{
			nv_fill_round(x + 30, y + 12, 60, 60, 16, nv_alpha(0xFFFFFF1A, a));
			nv_icon(NVI_LINK, x + 45, y + 27, 30, nv_alpha(NV_TEXT, a));
			nv_tx(x + 111, y + 27, _("Download from a link"), NV_PX_SMALL + 1, 1, nv_alpha(NV_TEXT, a));
			return;
		}
		nv_dl_t* j = nv_dl_get(i - 1);
		nv_tile(j->kind == DL_KIND_PKG ? NVI_PKG : j->kind == DL_KIND_GOLDHEN_PATCHES ? NVI_CHEATS : NVI_FILE, x + 30, y + 12, 60,
			0x64D2FFFF, 0x0A84FFFF, a);
		nv_tx_fit(x + 111, y + 10, w - 150, j->title, NV_PX_SMALL + 1, 1, nv_alpha(NV_TEXT, a));

		char d[32], t[32], sp[32];
		nv_human_size(j->done, d, sizeof(d));
		nv_human_size(j->total, t, sizeof(t));
		float frac = j->total ? (float) j->done / j->total : 0;
		switch (j->state)
		{
		case DL_RUNNING:
			_speed(j->speed, sp, sizeof(sp));
			if (j->total) snprintf(buf, sizeof(buf), "%s / %s \xC2\xB7 %s", d, t, sp);
			else snprintf(buf, sizeof(buf), "%s \xC2\xB7 %s", d, sp);
			break;
		case DL_QUEUED:    snprintf(buf, sizeof(buf), "%s", _("Waiting")); break;
		case DL_PAUSED:    snprintf(buf, sizeof(buf), "%s \xC2\xB7 %s", _("Paused"), d); break;
		case DL_DONE:      snprintf(buf, sizeof(buf), "%s \xC2\xB7 %s", _("Downloaded"), d); frac = 1; break;
		case DL_INSTALLED: snprintf(buf, sizeof(buf), "%s", j->kind == DL_KIND_PKG ? _("Sent to the PS4 installer") : _("Done")); frac = 1; break;
		case DL_CANCELLED: snprintf(buf, sizeof(buf), "%s", _("Cancelled")); break;
		default:           snprintf(buf, sizeof(buf), "%s: %s", _("Failed"), j->err); break;
		}
		nv_tx_fit(x + 111, y + 42, w - 150, buf, NV_PX_CAPS, 0, nv_alpha(j->state == DL_FAILED ? NV_DANGER_TEXT : NV_MUTED, a));
		if (j->state == DL_RUNNING || j->state == DL_PAUSED || j->state == DL_QUEUED)
			nv_progress(x + 111, y + 70, w - 160, 6, frac, nv_alpha(j->state == DL_RUNNING ? 0x64D2FFFF : 0xFFFFFF80, a));
	}
}

static void _draw_detail(int x, int y, int w, int h, float a)
{
	char buf[400];
	int ids[8], icons[8];
	const char* labels[8];
	int nb = _buttons(ids, labels, icons);
	int by = y + h - 33 - 60;

	if (tab == T_APPS)
	{
		if (nv_store_state() == 1 || !view_n || sel < 0)
		{
			if (nv_store_state() == 1)
				nv_empty(x + w / 2, y + h / 2 - 40, NVI_DOWNLOAD, _("Loading the homebrew store..."), _("api.pkg-zone.com"), a);
			else if (nv_store_state() == 3)
				nv_empty(x + w / 2, y + h / 2 - 40, NVI_ONLINE, _("Can't reach the store"), _("Check the internet connection, then press \x11 to try again."), a);
			else if (!view_n)
				nv_empty(x + w / 2, y + h / 2 - 40, NVI_SEARCH, _("Nothing found"), _("Press \x11 to search again or \x12 to pick a category."), a);
			else
				nv_empty(x + w / 2, y + h / 2 - 40, NVI_DOWNLOAD, _("Homebrew apps"), _("Pick an app on the left."), a);
			return;
		}
		nv_app_t* p = (sel >= 0 && sel < view_n) ? nv_store_app(view[sel]) : NULL;
		if (!p)
			return;
		png_texture* cov = nv_store_cover(p);
		nv_shadow(x + 33, y + 33, 210, 210, 36, a);
		if (cov)
			DrawTexture(cov, x + 33, y + 33, 0, 210, 210, nv_alpha(0xFFFFFFFF, a));
		else
			_tile(p->name, p->tid, x + 33, y + 33, 210, a);

		nv_tx_fit(x + 276, y + 45, w - 310, p->name, NV_PX_H2, 1, nv_alpha(NV_TEXT, a));
		snprintf(buf, sizeof(buf), "%s%s%s", p->author[0] ? _("by ") : "", p->author, p->author[0] ? "" : p->tid);
		nv_tx_fit(x + 276, y + 105, w - 310, buf, NV_PX_SMALL, 0, nv_alpha(NV_MUTED, a));
		int bx = x + 276;
		if (p->version[0]) bx += nv_badge(bx, y + 150, p->version, NV_TEXT2, 0xFFFFFF1A, a) + 9;
		if (p->size[0]) bx += nv_badge(bx, y + 150, p->size, NV_TEXT2, 0xFFFFFF1A, a) + 9;
		if (p->fw[0]) { snprintf(buf, sizeof(buf), "FW %s", p->fw); bx += nv_badge(bx, y + 150, buf, NV_TEXT2, 0xFFFFFF1A, a) + 9; }
		nv_badge(bx, y + 150, _(cat_names[p->cat]), NV_BLUE, 0x9EC1FF26, a);
		snprintf(buf, sizeof(buf), "%s %s \xC2\xB7 %lld %s", _("Updated"), p->updated, p->downloads, _("downloads"));
		nv_tx_fit(x + 276, y + 204, w - 310, buf, NV_PX_TINY, 0, nv_alpha(NV_FAINT, a));

		nv_fill_rect(x + 33, y + 270, w - 66, 2, nv_alpha(0xFFFFFF14, a));
		nv_tx_wrap(x + 33, y + 294, w - 66, p->desc ? p->desc : "", NV_PX_SMALL, 0, nv_alpha(NV_TEXT2, a), 32, (by - y - 330) / 32);
	}
	else if (tab == T_UPDATES)
	{
		if (sel <= 0 || !nv_update(sel - 1))
		{
			nv_tile(NVI_CHEATS, x + 33, y + 33, 144, 0xFFC04DFF, 0xFF7A1AFF, a);
			nv_tx(x + 204, y + 48, _("GoldHEN game patches"), NV_PX_H2, 1, nv_alpha(NV_TEXT, a));
			nv_tx(x + 204, y + 108, nv_patches_installed() ? _("Installed") : _("Not installed"), NV_PX_SMALL, 0, nv_alpha(NV_MUTED, a));
			nv_tx_wrap(x + 33, y + 210, w - 66, _("Community patches for many games: 60 FPS modes, higher resolution, skipping intros and more. "
				"Nova downloads the whole collection from the GoldHEN patch repository. Turn patches on in a game with GoldHEN's in-game menu > Patches."),
				NV_PX_SMALL, 0, nv_alpha(NV_TEXT2, a), 32, 6);
			nv_tx_wrap(x + 33, y + 430, w - 66, _("Official updates: Nova asks Sony's update server for every installed game. Only games you have installed are shown, "
				"and updates are Sony's own files."), NV_PX_TINY, 0, nv_alpha(NV_FAINT, a), 28, 4);
		}
		else
		{
			nv_update_t* u = nv_update(sel - 1);
			_tile(u->name, u->tid, x + 33, y + 33, 144, a);
			nv_tx_fit(x + 204, y + 48, w - 240, u->name, NV_PX_H2, 1, nv_alpha(NV_TEXT, a));
			nv_tx(x + 204, y + 108, u->tid, NV_PX_SMALL, 0, nv_alpha(NV_MUTED, a));

			char sz[32];
			nv_human_size(u->size, sz, sizeof(sz));
			nv_tx(x + 33, y + 210, _("Installed"), NV_PX_SMALL, 0, nv_alpha(NV_MUTED, a));
			nv_tx(x + 300, y + 210, u->installed, NV_PX_SMALL, 1, nv_alpha(NV_TEXT, a));
			nv_tx(x + 33, y + 255, _("Latest from Sony"), NV_PX_SMALL, 0, nv_alpha(NV_MUTED, a));
			nv_tx(x + 300, y + 255, u->state == UPD_CHECKING ? _("Checking...") : u->latest[0] ? u->latest : _("No update released"),
				NV_PX_SMALL, 1, nv_alpha(u->state == UPD_AVAILABLE ? NV_BLUE : NV_TEXT, a));
			if (u->size)
			{
				nv_tx(x + 33, y + 300, _("Download size"), NV_PX_SMALL, 0, nv_alpha(NV_MUTED, a));
				nv_tx(x + 300, y + 300, sz, NV_PX_SMALL, 1, nv_alpha(NV_TEXT, a));
			}

			static char names[24][96], vers[24][16];
			static char loaded_for[16] = "";
			static int pn = 0;
			if (strcmp(loaded_for, u->tid))
			{
				snprintf(loaded_for, sizeof(loaded_for), "%s", u->tid);
				pn = nv_patches_for(u->tid, names, vers, 24);
			}
			nv_fill_rect(x + 33, y + 360, w - 66, 2, nv_alpha(0xFFFFFF14, a));
			nv_tx(x + 33, y + 381, _("GoldHEN game patches"), NV_PX_SMALL + 1, 1, nv_alpha(NV_TEXT, a));
			if (!pn)
				nv_tx_wrap(x + 33, y + 423, w - 66, nv_patches_installed() ? _("No community patches for this game.") :
					_("Get the patch collection (first row on the left) to see patches for this game."), NV_PX_TINY, 0, nv_alpha(NV_MUTED, a), 28, 2);
			for (int i = 0; i < pn && y + 423 + i * 36 < by - 40; i++)
			{
				snprintf(buf, sizeof(buf), "%s%s%s%s", names[i], vers[i][0] ? "  (v" : "", vers[i], vers[i][0] ? ")" : "");
				nv_icon(NVI_CHECK, x + 33, y + 425 + i * 36, 22, nv_alpha(strcmp(vers[i], u->installed) && vers[i][0] ? NV_FAINT : NV_OK, a));
				nv_tx_fit(x + 66, y + 423 + i * 36, w - 100, buf, NV_PX_TINY, 0,
					nv_alpha(strcmp(vers[i], u->installed) && vers[i][0] ? NV_FAINT : NV_TEXT2, a));
			}
		}
	}
	else
	{
		if (sel <= 0 || !nv_dl_get(sel - 1))
		{
			nv_tile(NVI_LINK, x + 33, y + 33, 144, 0x64D2FFFF, 0x0A84FFFF, a);
			nv_tx(x + 204, y + 48, _("Downloads"), NV_PX_H2, 1, nv_alpha(NV_TEXT, a));
			snprintf(buf, sizeof(buf), "%d %s \xC2\xB7 %d %s", nv_dl_count(), _("in the list"), nv_dl_pending(), _("waiting or running"));
			nv_tx(x + 204, y + 108, buf, NV_PX_SMALL, 0, nv_alpha(NV_MUTED, a));
			nv_tx_wrap(x + 33, y + 210, w - 66, _("Downloads keep going while you use the rest of Nova Vault, one at a time. "
				"They can be paused and resumed, even after closing the app. Files are saved in Files > Downloads, and packages can install themselves when they finish."),
				NV_PX_SMALL, 0, nv_alpha(NV_TEXT2, a), 32, 6);
		}
		else
		{
			nv_dl_t* j = nv_dl_get(sel - 1);
			char d[32], t[32], sp[32];
			nv_tile(j->kind == DL_KIND_PKG ? NVI_PKG : NVI_FILE, x + 33, y + 33, 144, 0x64D2FFFF, 0x0A84FFFF, a);
			nv_tx_wrap(x + 204, y + 48, w - 240, j->title, NV_PX_H3, 1, nv_alpha(NV_TEXT, a), 42, 2);
			nv_human_size(j->done, d, sizeof(d));
			nv_human_size(j->total, t, sizeof(t));
			float frac = j->total ? (float) j->done / j->total : (j->state >= DL_DONE ? 1 : 0);
			nv_progress(x + 33, y + 220, w - 66, 12, frac, nv_alpha(0x64D2FFFF, a));
			if (j->total) snprintf(buf, sizeof(buf), "%s / %s  (%d%%)", d, t, (int)(frac * 100));
			else snprintf(buf, sizeof(buf), "%s", d);
			nv_tx(x + 33, y + 252, buf, NV_PX_SMALL, 1, nv_alpha(NV_TEXT, a));
			if (j->state == DL_RUNNING)
			{
				_speed(j->speed, sp, sizeof(sp));
				if (j->total > j->done && j->speed > 1)
				{
					int left = (int)((j->total - j->done) / j->speed);
					snprintf(buf, sizeof(buf), "%s \xC2\xB7 %d:%02d %s", sp, left / 60, left % 60, _("left"));
				}
				else
					snprintf(buf, sizeof(buf), "%s", sp);
				nv_tx_r(x + w - 33, y + 252, buf, NV_PX_SMALL, 0, nv_alpha(NV_MUTED, a));
			}
			nv_tx_fit(x + 33, y + 300, w - 66, j->dest, NV_PX_TINY, 0, nv_alpha(NV_FAINT, a));
			if (j->state == DL_FAILED)
				nv_tx_wrap(x + 33, y + 345, w - 66, j->err, NV_PX_SMALL, 0, nv_alpha(NV_DANGER_TEXT, a), 30, 3);
			if (j->n_urls > 1)
			{
				snprintf(buf, sizeof(buf), "%d %s", j->n_urls, _("parts, joined into one file"));
				nv_tx(x + 33, y + 345, buf, NV_PX_TINY, 0, nv_alpha(NV_MUTED, a));
			}
		}
	}

	int bx = x + 33;
	for (int i = 0; i < nb; i++)
	{
		int danger = ids[i] == B_CANCEL || ids[i] == B_REMOVE;
		if (danger)
			bx += nv_button_danger(bx, by, labels[i], icons[i], focus == 1 && bsel == i, a) + 15;
		else
			bx += nv_button(bx, by, labels[i], icons[i], focus == 1 && bsel == i, a) + 15;
	}
}

static void _draw(void)
{
	float a = nv_screen_t();
	int dy = nv_screen_dy();
	char buf[200];
	static const char* tabs[T_COUNT];
	tabs[0] = _("Apps"); tabs[1] = _("Updates"); tabs[2] = _("Downloads");

	nv_shell(SEC_STORE);

	int x = NV_MAIN_X, y = NV_TOP + dy, w = 640, h = NV_BOTTOM - NV_TOP;
	nv_glass(x, y, w, h, NV_RADIUS, a);
	nv_tx(x + 30, y + 24, _("Store"), NV_PX_H2, 1, nv_alpha(NV_TEXT, a));
	if (nv_dl_pending())
	{
		snprintf(buf, sizeof(buf), "%d %s", nv_dl_pending(), _("downloading"));
		nv_badge(x + w - 30 - nv_tx_w(buf, NV_PX_CAPS + 1, 1) - 30, y + 30, buf, NV_BLUE, 0x9EC1FF26, a);
	}
	nv_tabs(x + 30, y + 90, tabs, T_COUNT, tab, focus == 0 && sel < 0, a);

	/* subtitle */
	if (tab == T_APPS)
	{
		if (nv_store_state() == 2)
			snprintf(buf, sizeof(buf), "%s \xC2\xB7 %d %s%s%s%s", cat_filter < 0 ? _("All apps") : _(cat_names[cat_filter]), view_n, _("apps"),
				query[0] ? " \xC2\xB7 \"" : "", query, query[0] ? "\"" : "");
		else
			snprintf(buf, sizeof(buf), "%s", nv_store_state() == 1 ? _("Loading...") : _("Not loaded"));
	}
	else if (tab == T_UPDATES)
	{
		if (nv_updates_busy()) snprintf(buf, sizeof(buf), "%s", _("Asking Sony for updates..."));
		else snprintf(buf, sizeof(buf), "%d %s", nv_updates_available(), nv_updates_available() == 1 ? _("update available") : _("updates available"));
	}
	else
		snprintf(buf, sizeof(buf), "%s", _("Pause, resume and install"));
	nv_tx_fit(x + 30, y + 168, w - 60, buf, NV_PX_TINY, 0, nv_alpha(NV_MUTED, a));

	int rows = _rows(), rh = 90, ly = y + 210, lh = h - 210 - 66, visible = lh / rh;
	int cur = sel < 0 ? 0 : sel;
	int target = (int) scroll;
	if (cur < target) target = cur;
	if (cur >= target + visible) target = cur - visible + 1;
	scroll = nv_spring(scroll, target, 20);

	SDL_Rect clip = { x, ly, w, lh };
	SDL_RenderSetClipRect(renderer, &clip);
	if (sel >= 0 && rows)
	{
		if (focus == 0)
			nv_row_sel(16, x + 15, ly + (int)((sel - scroll) * rh), w - 30, rh - 6, 18, a);
		else
			nv_fill_round(x + 15, ly + (int)((sel - scroll) * rh), w - 30, rh - 6, 18, nv_alpha(0xFFFFFF14, a));
	}
	for (int i = (int) scroll; i < rows && i <= (int) scroll + visible + 1; i++)
	{
		float st = nv_stagger(i - (int) scroll);
		_draw_row(i, x, ly + (int)((i - scroll) * rh) + (int)((1 - st) * 18), w, a * st);
	}
	SDL_RenderSetClipRect(renderer, NULL);

	if (tab == T_APPS && nv_store_state() == 1)
		nv_empty(x + w / 2, ly + 240, NVI_DOWNLOAD, _("Loading..."), NULL, a);

	int dx = x + w + 24, dw = NV_MAIN_R - dx;
	nv_glass(dx, y, dw, h, NV_RADIUS, a);
	_draw_detail(dx, y, dw, h, a);

	nv_hints(x + 30, NV_BOTTOM - 48, focus == 1 ? "\x10 Do it    \xE2\x86\x90 \xE2\x86\x92 Buttons    \x13 List"
		: tab == T_APPS ? "\x10 Open   \x11 Search   \x12 Category   L1/R1 Tabs" : "\x10 Open    L1 / R1 Tabs    \x13 Home", 1.0f);

	if (ctx.open)
		nv_menu_draw(&ctx, x + 60, y + 200);
}

void nv_menu_store(void)
{
	int rows = _rows();

	if (ctx.open)
	{
		int r = nv_menu_input(&ctx);
		if (r >= 0)
		{
			cat_filter = r - 1;
			sel = 0;
			scroll = 0;
			nv_list_enter();
		}
		_draw();
		return;
	}

	int new_tab = -1;
	if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_L1))
		new_tab = (tab + T_COUNT - 1) % T_COUNT;
	else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_R1))
		new_tab = (tab + 1) % T_COUNT;
	else if (focus == 0 && sel < 0)
	{
		if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_LEFT) && tab > 0) new_tab = tab - 1;
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_RIGHT) && tab < T_COUNT - 1) new_tab = tab + 1;
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_DOWN) && rows) sel = 0;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE)) { nv_set_menu(MENU_MAIN_SCREEN); return; }
	}
	else if (focus == 0)
	{
		if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_UP)) { sel--; bsel = 0; }
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_DOWN) && sel < rows - 1) { sel++; bsel = 0; }
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_L2)) sel = sel > 8 ? sel - 8 : 0;
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_R2)) sel = sel + 8 < rows ? sel + 8 : rows - 1;
		else if ((orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS) || orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_RIGHT)) && rows)
		{
			int ids[8], icons[8];
			const char* labels[8];
			if (_buttons(ids, labels, icons))
			{
				focus = 1;
				bsel = 0;
				nv_press();
			}
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_SQUARE) && tab == T_APPS)
		{
			if (nv_store_state() == 3 || nv_store_state() == 0)
				nv_store_load(1);
			else if (osk_dialog_get_text(_("Search apps"), query, sizeof(query)) || 1)
			{
				sel = 0;
				scroll = 0;
				nv_list_enter();
			}
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_TRIANGLE) && tab == T_APPS)
		{
			nv_menu_open(&ctx, _("Show"));
			nv_menu_add(&ctx, 0, NVI_LIST, _("All apps"), 0);
			for (int c = 1; c < APP_CATS; c++)
				nv_menu_add(&ctx, c + 1, -1, _(cat_names[c]), 0);
			nv_menu_add(&ctx, 1, -1, _(cat_names[0]), 0);
			nv_row_sel_snap(30);
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE))
		{
			nv_set_menu(MENU_MAIN_SCREEN);
			return;
		}
	}
	else
	{
		int ids[8], icons[8];
		const char* labels[8];
		int nb = _buttons(ids, labels, icons);

		if (!nb) focus = 0;
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_LEFT))
		{
			if (bsel > 0) bsel--;
			else focus = 0;
		}
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_RIGHT) && bsel < nb - 1) bsel++;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE)) focus = 0;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS))
		{
			_press(ids[bsel < nb ? bsel : 0]);
			if (menu_id != MENU_NOVA_STORE) return;
			int n2 = _buttons(ids, labels, icons);
			if (bsel >= n2) bsel = n2 ? n2 - 1 : 0;
		}
	}

	if (new_tab >= 0)
	{
		tab = new_tab;
		sel = -1;
		focus = 0;
		scroll = 0;
		bsel = 0;
		nv_list_enter();
		if (tab == T_UPDATES && !nv_updates_count() && !nv_updates_busy())
			nv_updates_check();
	}

	if (sel >= rows) sel = rows - 1;
	if (sel < -1) sel = -1;
	_draw();
}

void nv_store_enter(void)
{
	extern void nv_games_ensure(void);
	nv_games_ensure();
	nv_store_load(0);
	nv_list_enter();
	if (sel < -1) sel = -1;
}
