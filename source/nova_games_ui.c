/*
 * Nova Vault - Games & Cheats (approved board E).
 * Left: every installed game. Right: the selected game with Cheats, Saves
 * and Info tabs. Cheats can be shown or hidden one by one for GoldHEN.
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <mini18n.h>

#include "saves.h"
#include "menu.h"
#include "settings.h"
#include "common.h"
#include "util.h"
#include "orbisPad.h"
#include "nova.h"

extern save_list_t hdd_saves;
int nv_ensure_hdd_saves(void);

enum { TAB_CHEATS, TAB_SAVES, TAB_INFO, TAB_COUNT };

static int scanned = 0;
static int sel = 0;
static float scroll = 0;
static int focus = 0;           /* 0 list, 1 detail */
static int tab = TAB_CHEATS;
static int row = 0;             /* selected row inside the tab; rows then buttons */
static int on_tabs = 0;         /* focus on the Cheats / Saves / Info tab bar */
static int btn = 0;
static int on_buttons = 0;
static float drow_scroll = 0;
static int pending_online = 0;

static nv_mods_t mods;
static int mods_for = -1;

static save_entry_t* game_saves[64];
static int game_saves_n = 0;
static int saves_for = -1;

static save_entry_t online_entry;
static save_entry_t view_entry;

/* ---------- shared helpers ---------- */

void nv_games_ensure(void)
{
	if (scanned)
		return;

	init_loading_screen(_("Finding installed games..."));
	nv_games_scan();
	stop_loading_screen();
	scanned = 1;
	mods_for = saves_for = -1;
}

nv_game_t* nv_games_last(void)
{
	if (!scanned || !nv_games_count())
		return NULL;

	for (int i = 0; i < nv_games_count(); i++)
		if (nv_cfg.last_game[0] && strcmp(nv_game(i)->title_id, nv_cfg.last_game) == 0)
			return nv_game(i);

	return nv_game(0);
}

int nv_load_texture(const char* path, png_texture* out);

/* game icons: decoded only once the selection rests for a moment, and the
 * last dozen are kept, so scrolling through games never stutters */
#define ICON_CACHE 12
static struct { char tid[16]; png_texture tex; uint32_t used; int tried; } icons[ICON_CACHE];

png_texture* nv_game_icon_tex(const nv_game_t* g)
{
	static char want[16] = "";
	static uint32_t want_since = 0;
	char path[256];

	if (!g)
		return NULL;

	for (int i = 0; i < ICON_CACHE; i++)
		if (icons[i].tried && strcmp(icons[i].tid, g->title_id) == 0)
		{
			icons[i].used = SDL_GetTicks();
			return icons[i].tex.texture ? &icons[i].tex : NULL;
		}

	if (strcmp(want, g->title_id))
	{
		snprintf(want, sizeof(want), "%s", g->title_id);
		want_since = SDL_GetTicks();
		return NULL;
	}
	if (SDL_GetTicks() - want_since < 160)
		return NULL;

	/* load into the least recently used slot */
	int lru = 0;
	for (int i = 1; i < ICON_CACHE; i++)
		if (icons[i].used < icons[lru].used)
			lru = i;
	if (icons[lru].tex.texture)
		SDL_DestroyTexture(icons[lru].tex.texture);
	memset(&icons[lru], 0, sizeof(icons[lru]));
	snprintf(icons[lru].tid, sizeof(icons[lru].tid), "%s", g->title_id);
	icons[lru].tried = 1;
	icons[lru].used = SDL_GetTicks();
	if (nv_game_icon_path(g, path, sizeof(path)))
		nv_load_texture(path, &icons[lru].tex);

	return icons[lru].tex.texture ? &icons[lru].tex : NULL;
}

static void _remember(const nv_game_t* g)
{
	if (g && strcmp(nv_cfg.last_game, g->title_id))
	{
		snprintf(nv_cfg.last_game, sizeof(nv_cfg.last_game), "%s", g->title_id);
		nv_config_save();
	}
}

void nv_games_open(int t)
{
	tab = t;
	focus = 0;
	row = btn = on_buttons = 0;
	nv_set_menu(MENU_NOVA_GAMES);
}

void nv_games_open_title(const char* title_id, int t, int online)
{
	nv_games_ensure();
	for (int i = 0; i < nv_games_count(); i++)
		if (strcmp(nv_game(i)->title_id, title_id) == 0)
			sel = i;

	tab = t;
	focus = 1;
	row = btn = on_buttons = 0;
	pending_online = online;
	nv_set_menu(MENU_NOVA_GAMES);
}

static uint32_t _hue(const char* id)
{
	static const uint32_t hues[] = { 0x33507FFF, 0x7A2E24FF, 0x5B2A55FF, 0x33283FFF, 0x1F5A5AFF, 0x2F5233FF, 0x3D4A2AFF, 0x4A3A7AFF };
	unsigned h = 0;
	while (*id) h = h * 31 + (unsigned char) *id++;
	return hues[h % 8];
}

static void _initials(const char* name, char* out)
{
	int n = 0;
	for (const char* p = name; *p && n < 2; p++)
		if ((p == name || p[-1] == ' ') && ((*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z')))
			out[n++] = (*p >= 'a' && *p <= 'z') ? *p - 32 : *p;
	out[n] = 0;
}

static void _game_tile(const nv_game_t* g, int x, int y, int s, float a)
{
	char ini[4];
	_initials(g->name, ini);
	nv_fill_round_vgrad(x, y, s, s, s * 25 / 100, nv_alpha(_hue(g->title_id), a), nv_alpha(0x111827FF, a));
	nv_tx_c(x + s / 2, y + s / 2 - s * 22 / 100, ini, s * 34 / 100, 1, nv_alpha(0xFFFFFFFF, a));
}

/* ---------- actions ---------- */

static void _get_cheats(nv_game_t* g)
{
	nv_cheat_ref_t refs[48];
	int n, exact = -1;
	char others[512] = "";

	init_loading_screen(_("Checking the GoldHEN cheat repository..."));
	n = nv_cheats_lookup(g->title_id, refs, 48);
	stop_loading_screen();

	if (n <= 0)
	{
		show_message("%s\n%s (%s)", _("No GoldHEN cheats exist for this game yet."), g->name, g->title_id);
		return;
	}

	for (int i = 0; i < n; i++)
		if (strcmp(refs[i].version, g->app_ver) == 0 && (exact < 0 || strcmp(refs[i].format, "json") == 0))
			exact = i;

	for (int i = 0; i < n && strlen(others) < sizeof(others) - 24; i++)
		if (!strstr(others, refs[i].version))
		{
			strcat(others, others[0] ? ", " : "");
			strcat(others, refs[i].version);
		}

	if (exact < 0)
	{
		show_message("%s v%s.\n\n%s\n%s\n\n%s", _("No cheats for your version"), g->app_ver,
			_("Cheats exist for these versions:"), others,
			_("Cheats for another version can crash the game, so Nova Vault won't install them. Update the game to a listed version."));
		return;
	}

	if (!show_dialog(DIALOG_TYPE_YESNO, "%s\n%s (%s)\n\n%s: %s\n\n%s", refs[exact].name, g->title_id, g->app_ver,
		_("File"), refs[exact].file,
		_("Install this cheat file? GoldHEN applies the cheats in-game. Stay offline while using cheats.")))
		return;

	if (nv_cheats_install(&refs[exact]))
	{
		nv_game_refresh_cheat_state(g);
		mods_for = -1;
		show_message("%s\n%s", _("Cheats installed. Start the game, then open GoldHEN's Cheat Menu to use them."), refs[exact].file);
	}
	else
		show_message(_("Download failed. Check the internet connection."));
}

static void _online_saves(nv_game_t* g)
{
	static char path[256], name[128], tid[16];

	if (online_entry.codes)
	{
		list_node_t* node;
		code_entry_t* code;
		for (node = list_head(online_entry.codes); (code = list_get(node)); node = list_next(node))
			apollo_free_code_entry(code);
		list_free(online_entry.codes);
	}

	memset(&online_entry, 0, sizeof(online_entry));
	snprintf(path, sizeof(path), "%sPS4/%s/", ONLINE_URL, g->title_id);
	snprintf(name, sizeof(name), "%s", g->name);
	snprintf(tid, sizeof(tid), "%s", g->title_id);
	online_entry.name = name;
	online_entry.title_id = tid;
	online_entry.path = path;
	online_entry.dir_name = "";
	online_entry.flags = SAVE_FLAG_ONLINE | SAVE_FLAG_PS4;
	online_entry.type = FILE_TYPE_ZIP;

	init_loading_screen(_("Looking for community saves..."));
	int n = ReadOnlineSaves(&online_entry);
	stop_loading_screen();

	if (n <= 0)
	{
		show_message("%s\n%s (%s)\n\n%s", _("No community saves for this game yet."), g->name, g->title_id,
			_("You can share yours: in Saves, export it to a zip and upload it to github.com/bucanero/apollo-saves."));
		return;
	}

	selected_entry = &online_entry;
	nv_set_menu(MENU_PATCHES);
}

static void _share_cheat(nv_game_t* g)
{
	char dst[256];
	const char* base = strrchr(g->cheat_file, '/');

	if (!g->cheat_state || !base)
		return;

	if (dir_exists(USB0_PATH) != SUCCESS)
	{
		show_message("%s\n\n%s", _("Plug in a USB drive to copy the cheat file to it."),
			_("Or turn on Share and download it from your phone or PC: Share > Phone & PC browser > GoldHEN cheats."));
		return;
	}

	snprintf(dst, sizeof(dst), USB0_PATH "NovaVault/cheats/");
	mkdirs(dst);
	strncat(dst, base + 1, sizeof(dst) - strlen(dst) - 1);
	if (copy_file(g->cheat_file, dst) == SUCCESS)
		show_message("%s\n%s", _("Cheat file copied to:"), dst);
	else
		show_message(_("Copy failed."));
}

static void _load_mods(nv_game_t* g)
{
	if (mods_for == sel)
		return;
	mods_for = sel;
	memset(&mods, 0, sizeof(mods));
	if (g->cheat_state)
		nv_mods_load(g, &mods);
}

/*
 * Rebuilt every frame on purpose: the entries point into Apollo's HDD save
 * list, which Apollo frees and reloads (Saves screen, copy, delete ...).
 * A cached list kept pointers to freed entries. Walking a few hundred saves
 * per frame costs nothing.
 */
static void _load_saves(nv_game_t* g)
{
	list_node_t* node;
	save_entry_t* item;

	/* read the save list from disk only when the game changes (or it was freed) */
	if (saves_for != sel)
	{
		saves_for = sel;
		nv_ensure_hdd_saves();
	}
	game_saves_n = 0;

	if (!hdd_saves.list)
		return;

	for (node = list_head(hdd_saves.list); (item = list_get(node)); node = list_next(node))
		if (item->title_id && item->type != FILE_TYPE_MENU && strcmp(item->title_id, g->title_id) == 0 && game_saves_n < 64)
			game_saves[game_saves_n++] = item;
}

/* ---------- rows per tab ---------- */

static int _row_count(nv_game_t* g)
{
	switch (tab)
	{
	case TAB_CHEATS: return g->cheat_state ? 1 + (mods.editable ? mods.count : 0) : 0;
	case TAB_SAVES:  return game_saves_n;
	case TAB_INFO:   return 5;
	}
	return 0;
}

static int _buttons(nv_game_t* g, const char** labels, int* icons)
{
	int n = 0;
	switch (tab)
	{
	case TAB_CHEATS:
		labels[n] = g->cheat_state ? _("Check for updates") : _("Get cheats"); icons[n++] = NVI_DOWNLOAD;
		if (g->cheat_state) { labels[n] = _("Copy to USB"); icons[n++] = NVI_UPLOAD; }
		labels[n] = _("Open cheats folder"); icons[n++] = NVI_FILES;
		break;
	case TAB_SAVES:
		labels[n] = _("Community saves"); icons[n++] = NVI_ONLINE;
		labels[n] = _("All saves on this PS4"); icons[n++] = NVI_SAVES;
		labels[n] = _("Saves on USB"); icons[n++] = NVI_DRIVE;
		break;
	case TAB_INFO:
		labels[n] = _("Open game folder"); icons[n++] = NVI_FILES;
		labels[n] = _("Open save folder"); icons[n++] = NVI_SAVES;
		break;
	}
	return n;
}

static void _press_button(nv_game_t* g, int b)
{
	char path[256];

	switch (tab)
	{
	case TAB_CHEATS:
		if (b == 0) _get_cheats(g);
		else if (b == 1 && g->cheat_state) _share_cheat(g);
		else
		{
			nv_files_open(NV_GOLDHEN_CHEATS);
			nv_set_menu(MENU_NOVA_FILES);
		}
		break;
	case TAB_SAVES:
		if (b == 0) _online_saves(g);
		else if (b == 1) nv_set_menu(MENU_HDD_SAVES);
		else nv_set_menu(MENU_USB_SAVES);
		break;
	case TAB_INFO:
		if (b == 0) snprintf(path, sizeof(path), "/user/app/%s/", g->title_id);
		else snprintf(path, sizeof(path), "/user/home/%08x/savedata/%s/", apollo_config.user_id, g->title_id);
		nv_files_open(path);
		nv_set_menu(MENU_NOVA_FILES);
		break;
	}
}

static void _press_row(nv_game_t* g, int r)
{
	if (tab == TAB_CHEATS && g->cheat_state)
	{
		if (r == 0)
		{
			if (nv_cheats_toggle(g))
			{
				mods_for = -1;
				nv_toast("%s: %s", g->name, g->cheat_state == 1 ? _("cheats on") : _("cheats off"));
			}
			else
				show_message(_("Can't change the cheat file."));
		}
		else if (mods.editable && r - 1 < mods.count)
		{
			if (g->cheat_state != 1)
			{
				show_message(_("Turn the cheat file on first."));
				return;
			}
			if (!nv_mods_set_shown(g, &mods, r - 1, !mods.shown[r - 1]))
				show_message(_("Can't change the cheat file."));
		}
	}
	else if (tab == TAB_SAVES && r < game_saves_n)
	{
		selected_entry = game_saves[r];
		if (!selected_entry->codes && !hdd_saves.ReadCodes(selected_entry))
		{
			show_message("%s\n%s", _("No data found in folder:"), selected_entry->path);
			return;
		}
		nv_set_menu(MENU_PATCHES);
	}
	else if (tab == TAB_INFO && r == 2 && g->cheat_state)
	{
		char* text = nv_cheats_describe(g);
		if (!text) return;

		code_entry_t* centry = calloc(1, sizeof(code_entry_t));
		centry->name = strdup(g->title_id);
		centry->codes = text;
		memset(&view_entry, 0, sizeof(view_entry));
		view_entry.name = g->name;
		view_entry.title_id = g->title_id;
		view_entry.path = "";
		view_entry.dir_name = "";
		view_entry.type = FILE_TYPE_PS4;
		selected_entry = &view_entry;
		selected_centry = centry;
		nv_set_menu(MENU_SAVE_DETAILS);
	}
	else if (tab == TAB_INFO && (r == 3 || r == 4))
		_press_button(g, r == 4 ? 0 : 1);
}

/* ---------- drawing ---------- */

static void _draw_list(float a, int dy)
{
	int x = NV_MAIN_X, y = NV_TOP + dy, w = 495, h = NV_BOTTOM - NV_TOP;
	int count = nv_games_count(), rh = 90;
	char buf[96];

	nv_glass(x, y, w, h, NV_RADIUS, a);
	nv_tx(x + 30, y + 27, tab == TAB_CHEATS ? _("Cheats") : _("Games"), NV_PX_H2, 1, nv_alpha(NV_TEXT, a));
	snprintf(buf, sizeof(buf), "%d %s \xC2\xB7 %s", count, _("installed"), _("matched to the exact version"));
	nv_tx_fit(x + 30, y + 84, w - 60, buf, NV_PX_TINY, 0, nv_alpha(NV_MUTED, a));

	int ly = y + 136, lh = h - 136 - 18;
	int visible = lh / rh;

	if (!count)
	{
		nv_empty(x + w / 2, y + h / 2, NVI_GAMES, _("No games found"), _("Install a game, then press \x11 to look again."), a);
		return;
	}

	int target = (int) scroll;
	if (sel < target) target = sel;
	if (sel >= target + visible) target = sel - visible + 1;
	scroll = nv_spring(scroll, target, 18);

	SDL_Rect clip = { x, ly, w, lh };
	SDL_RenderSetClipRect(renderer, &clip);

	if (focus == 0)
		nv_row_sel(2, x + 15, ly + (int)((sel - scroll) * rh), w - 30, rh - 6, 18, a);
	else
		nv_fill_round(x + 15, ly + (int)((sel - scroll) * rh), w - 30, rh - 6, 18, nv_alpha(0xFFFFFF14, a));

	int first = (int) scroll;
	for (int i = first; i < count && i <= first + visible + 1; i++)
	{
		nv_game_t* g = nv_game(i);
		float st = nv_stagger(i - first);
		float a0 = a;
		a = a0 * st;
		int ry = ly + (int)((i - scroll) * rh) + (int)((1 - st) * 18);

		_game_tile(g, x + 30, ry + 12, 63, a);
		nv_tx_fit(x + 30 + 63 + 18, ry + 14, w - 180, g->name, NV_PX_SMALL + 1, 1, nv_alpha(NV_TEXT, a));
		snprintf(buf, sizeof(buf), "v%s \xC2\xB7 %s", g->app_ver, g->title_id);
		nv_tx(x + 30 + 63 + 18, ry + 48, buf, NV_PX_CAPS + 1, 0, nv_alpha(NV_MUTED, a));
		if (g->cheat_state)
			nv_fill_circle(x + w - 42, ry + 42, 6, nv_alpha(g->cheat_state == 1 ? NV_WARN : NV_FAINT, a));
		a = a0;
	}
	SDL_RenderSetClipRect(renderer, NULL);
}

static void _info_row(int x, int y, int w, const char* k, const char* v, int selected, float a)
{
	nv_tx(x, y, k, NV_PX_SMALL + 1, 0, nv_alpha(NV_MUTED, a));
	nv_tx_fit(x + 270, y, w - 270, v, NV_PX_SMALL + 1, selected, nv_alpha(NV_TEXT, a));
}

static void _draw_detail(nv_game_t* g, float a, int dy)
{
	int x = NV_MAIN_X + 495 + 24, y = NV_TOP + dy, w = NV_MAIN_R - x, h = NV_BOTTOM - NV_TOP;
	char buf[300];
	static const char* tab_names[TAB_COUNT];
	tab_names[0] = _("Cheats"); tab_names[1] = _("Saves"); tab_names[2] = _("Info");

	nv_glass(x, y, w, h, NV_RADIUS, a);
	if (!g) return;

	/* header */
	png_texture* tex = nv_game_icon_tex(g);
	nv_shadow(x + 33, y + 30, 144, 144, 33, a);
	if (tex)
		DrawTexture(tex, x + 33, y + 30, 0, 144, 144, nv_alpha(0xFFFFFFFF, a));
	else
		_game_tile(g, x + 33, y + 30, 144, a);

	nv_tx_fit(x + 33 + 144 + 27, y + 48, w - 260, g->name, NV_PX_H2 + 2, 1, nv_alpha(NV_TEXT, a));
	snprintf(buf, sizeof(buf), "%s \xC2\xB7 %s %s \xC2\xB7 %d %s", g->title_id, _("installed version"), g->app_ver, g->save_count, _("saves"));
	nv_tx_fit(x + 33 + 144 + 27, y + 112, w - 260, buf, NV_PX_SMALL, 0, nv_alpha(NV_MUTED, a));

	nv_tabs(x + 33, y + 204, tab_names, TAB_COUNT, tab, focus == 1 && on_tabs, a);
	nv_tx_r(x + w - 33, y + 222, "L1 / R1", NV_PX_TINY, 0, nv_alpha(NV_FAINT, a));

	int cy = y + 300, ch = h - 300 - 120;
	int rows = _row_count(g);
	const char* blabels[4];
	int bicons[4];
	int nb = _buttons(g, blabels, bicons);
	int rsel = (focus == 1 && !on_buttons && !on_tabs) ? row : -1;

	if (tab == TAB_CHEATS)
	{
		if (!g->cheat_state)
		{
			nv_empty(x + w / 2, cy + ch / 2, NVI_CHEATS, _("No cheats installed"),
				_("Press Get cheats to download the file made for your version."), a);
		}
		else
		{
			const char* base = strrchr(g->cheat_file, '/');
			int shown = 0;
			for (int i = 0; i < mods.count; i++) shown += mods.shown[i];

			snprintf(buf, sizeof(buf), "%s \xC2\xB7 GoldHEN \xC2\xB7 %s", _("In-game cheats"), base ? base + 1 : "");
			nv_tx_fit(x + 33, cy - 6, w - 300, buf, NV_PX_TINY, 0, nv_alpha(NV_MUTED, a));
			if (mods.editable)
			{
				snprintf(buf, sizeof(buf), "%d / %d %s", shown, mods.count, _("in menu"));
				nv_tx_r(x + w - 33, cy - 6, buf, NV_PX_TINY, 1, nv_alpha(NV_BLUE, a));
			}

			int rh = 84, ly = cy + 36, lh = ch - 36, visible = lh / rh;
			int target = (int) drow_scroll;
			int cur = rsel < 0 ? row : rsel;
			if (cur < target) target = cur;
			if (cur >= target + visible) target = cur - visible + 1;
			drow_scroll = nv_spring(drow_scroll, target, 18);

			SDL_Rect clip = { x, ly, w, lh };
			SDL_RenderSetClipRect(renderer, &clip);
			for (int i = (int) drow_scroll; i < rows && i <= (int) drow_scroll + visible + 1; i++)
			{
				int ry = ly + (int)((i - drow_scroll) * rh);
				int on = (i == 0) ? (g->cheat_state == 1) : mods.shown[i - 1];
				uint32_t bg = (i == 0) ? (on ? 0x34C7591F : NV_ROW) : (on && g->cheat_state == 1 ? 0xFFB5471A : NV_ROW);

				nv_fill_round(x + 33, ry, w - 66, rh - 9, 21, nv_alpha(bg, a));
				if (i == rsel)
					nv_stroke_round(x + 33, ry, w - 66, rh - 9, 21, 3, nv_alpha(0xFFFFFFB0, a));
				nv_switch(x + 54, ry + (rh - 9 - 42) / 2, on, a);

				if (i == 0)
				{
					nv_tx(x + 150, ry + 10, _("Cheat file"), NV_PX_SMALL + 1, 1, nv_alpha(NV_TEXT, a));
					nv_tx(x + 150, ry + 44, on ? _("GoldHEN loads these cheats") : _("Off - GoldHEN ignores this file"), NV_PX_CAPS + 1, 0, nv_alpha(NV_MUTED, a));
				}
				else
				{
					nv_tx_fit(x + 150, ry + 10, w - 360, mods.name[i - 1], NV_PX_SMALL + 1, 1, nv_alpha(NV_TEXT, a));
					nv_tx(x + 150, ry + 44, on ? _("Shows in GoldHEN's cheat menu") : _("Hidden from the cheat menu"), NV_PX_CAPS + 1, 0, nv_alpha(NV_MUTED, a));
					if (mods.type[i - 1][0])
						nv_badge(x + w - 33 - 24 - nv_tx_w(mods.type[i - 1], NV_PX_CAPS + 1, 1) - 30, ry + 21, mods.type[i - 1], NV_TEXT2, 0x00000040, a);
				}
			}
			SDL_RenderSetClipRect(renderer, NULL);

			if (!mods.editable)
				nv_tx_wrap(x + 33, ly + rh + 12, w - 66, _("This cheat file is in SHN or MC4 format: turn single cheats on in GoldHEN's in-game Cheat Menu."),
					NV_PX_SMALL, 0, nv_alpha(NV_MUTED, a), 32, 3);
		}
	}
	else if (tab == TAB_SAVES)
	{
		if (!game_saves_n)
			nv_empty(x + w / 2, cy + ch / 2, NVI_SAVES, _("No saves for this game"),
				_("Play the game once, or get a community save below."), a);

		int rh = 93;
		for (int i = 0; i < game_saves_n && i < ch / rh; i++)
		{
			save_entry_t* s = game_saves[i];
			int ry = cy + i * rh;
			nv_fill_round(x + 33, ry, w - 66, rh - 9, 21, nv_alpha(NV_ROW, a));
			if (i == rsel)
				nv_stroke_round(x + 33, ry, w - 66, rh - 9, 21, 3, nv_alpha(0xFFFFFFB0, a));
			nv_tile(NVI_SAVES, x + 54, ry + 12, 60, 0x43E3C8FF, 0x0E9F9AFF, a);
			nv_tx_fit(x + 135, ry + 12, w - 450, s->name ? s->name : s->dir_name, NV_PX_SMALL + 1, 1, nv_alpha(NV_TEXT, a));
			nv_tx_fit(x + 135, ry + 48, w - 450, s->dir_name, NV_PX_CAPS + 1, 0, nv_alpha(NV_MUTED, a));

			const char* st = (s->flags & SAVE_FLAG_LOCKED) ? _("Locked") : (s->flags & SAVE_FLAG_OWNER) ? _("Yours") : _("Needs resign");
			uint32_t fg = (s->flags & SAVE_FLAG_LOCKED) ? NV_DANGER_TEXT : (s->flags & SAVE_FLAG_OWNER) ? NV_OK_TEXT : NV_WARN_TEXT;
			uint32_t bg = (s->flags & SAVE_FLAG_LOCKED) ? 0xFF6B7A2E : (s->flags & SAVE_FLAG_OWNER) ? 0x34C7592E : 0xFFB5472E;
			nv_badge(x + w - 60 - nv_tx_w(st, NV_PX_CAPS + 1, 1) - 30, ry + 24, st, fg, bg, a);
		}
	}
	else
	{
		char p1[200], p2[200];
		int ry = cy, rh = 60;
		snprintf(buf, sizeof(buf), "%s (%s %s)", g->app_ver, _("base"), g->base_ver);
		snprintf(p1, sizeof(p1), "/user/home/%08x/savedata/%s", apollo_config.user_id, g->title_id);
		snprintf(p2, sizeof(p2), "/user/app/%s", g->title_id);

		const char* keys[5] = { _("Title ID"), _("Installed version"), _("Cheat file"), _("Save folder"), _("Game files") };
		const char* vals[5] = { g->title_id, buf, g->cheat_state ? g->cheat_file : _("None installed"), p1, p2 };
		for (int i = 0; i < 5; i++)
		{
			if (i == rsel)
				nv_fill_round(x + 21, ry + i * rh - 9, w - 42, rh, 15, nv_alpha(NV_SEL, a));
			_info_row(x + 39, ry + i * rh, w - 78, keys[i], vals[i], i == rsel, a);
		}
		nv_tx_wrap(x + 39, ry + 5 * rh + 24, w - 78, _("\x10 on Cheat file shows the full cheat list. \x10 on a folder opens it in Files."),
			NV_PX_TINY, 0, nv_alpha(NV_FAINT, a), 28, 2);
	}

	/* buttons */
	int bx = x + 33, by = y + h - 33 - 60;
	for (int i = 0; i < nb; i++)
		bx += nv_button(bx, by, blabels[i], bicons[i], focus == 1 && on_buttons && btn == i, a) + 15;
}

void nv_menu_games(void)
{
	nv_games_ensure();

	int count = nv_games_count();
	if (sel >= count) sel = count ? count - 1 : 0;
	nv_game_t* g = count ? nv_game(sel) : NULL;

	if (g)
	{
		if (tab == TAB_CHEATS) _load_mods(g);
		if (tab == TAB_SAVES) _load_saves(g);
	}

	int rows = g ? _row_count(g) : 0;
	const char* bl[4];
	int bi[4];
	int nb = g ? _buttons(g, bl, bi) : 0;

	if (pending_online && g)
	{
		pending_online = 0;
		_remember(g);
		_online_saves(g);
		return;
	}

	int new_tab = -1;
	if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_L1))
		new_tab = (tab + TAB_COUNT - 1) % TAB_COUNT;
	else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_R1))
		new_tab = (tab + 1) % TAB_COUNT;
	else if (focus == 1 && on_tabs)
	{
		if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_LEFT))
		{
			if (tab > 0) new_tab = tab - 1;
			else { focus = 0; on_tabs = 0; }
		}
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_RIGHT) && tab < TAB_COUNT - 1)
			new_tab = tab + 1;
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_DOWN) || orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS))
		{
			on_tabs = 0;
			row = btn = 0;
			on_buttons = (rows == 0);
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE))
		{
			focus = 0;
			on_tabs = 0;
		}
	}

	if (new_tab >= 0)
	{
		tab = new_tab;
		row = btn = on_buttons = 0;
		drow_scroll = 0;
		nv_list_enter();
	}
	else if (focus == 1 && on_tabs)
		(void) 0;
	else if (focus == 0)
	{
		if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_UP) && count)
			sel = (sel + count - 1) % count;
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_DOWN) && count)
			sel = (sel + 1) % count;
		else if ((orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_RIGHT) || orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS)) && g)
		{
			focus = 1;
			row = btn = 0;
			on_tabs = 0;
			on_buttons = (rows == 0);
			nv_press();
			_remember(g);
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_SQUARE))
		{
			scanned = 0;
			return;
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE))
		{
			nv_set_menu(MENU_MAIN_SCREEN);
			return;
		}
	}
	else
	{
		if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE))
			focus = 0;
		else if (on_buttons)
		{
			if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_LEFT))
			{
				if (btn > 0) btn--;
				else focus = 0;
			}
			else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_RIGHT) && btn < nb - 1)
				btn++;
			else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_UP))
			{
				on_buttons = 0;
				if (rows) row = rows - 1;
				else on_tabs = 1;
			}
			else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS))
			{
				_press_button(g, btn);
				if (menu_id != MENU_NOVA_GAMES) return;
			}
		}
		else
		{
			if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_UP))
			{
				if (row > 0) row--;
				else on_tabs = 1;
			}
			else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_DOWN))
			{
				if (row < rows - 1) row++;
				else { on_buttons = 1; btn = 0; }
			}
			else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_LEFT))
				focus = 0;
			else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS))
			{
				nv_press();
				_press_row(g, row);
				if (menu_id != MENU_NOVA_GAMES) return;
			}
		}
	}

	float a = nv_screen_t();
	int dy = nv_screen_dy();
	nv_shell(tab == TAB_CHEATS ? SEC_CHEATS : SEC_GAMES);
	_draw_list(a, dy);
	_draw_detail(g, a, dy);
}

void nv_games_enter(void)
{
	mods_for = -1;
	saves_for = -1;
	if (nv_games_count())
		nv_game_refresh_cheat_state(nv_game(sel));
}
