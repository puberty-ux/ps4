/*
 * Nova Vault - new screens: Games & Cheats, File Explorer, Network & FTP,
 * Stream, System & Fan. Drawn with the Nova UI kit (nova_ui.c).
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <curl/curl.h>
#include <mini18n.h>
#include <orbis/libkernel.h>

#include "orbisPad.h"
#include "saves.h"
#include "menu.h"
#include "libfont.h"
#include "common.h"
#include "util.h"
#include "nova.h"

void nv_set_menu(int id);

/* ===================================================================== */
/*  Shared pieces                                                          */
/* ===================================================================== */

static int pad_up(void)      { return orbisPadGetButtonHold(ORBIS_PAD_BUTTON_UP); }
static int pad_down(void)    { return orbisPadGetButtonHold(ORBIS_PAD_BUTTON_DOWN); }
static int pad_left(void)    { return orbisPadGetButtonHold(ORBIS_PAD_BUTTON_LEFT); }
static int pad_right(void)   { return orbisPadGetButtonHold(ORBIS_PAD_BUTTON_RIGHT); }
static int pad_cross(void)   { return orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS); }
static int pad_circle(void)  { return orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE); }
static int pad_square(void)  { return orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_SQUARE); }
static int pad_tri(void)     { return orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_TRIANGLE); }

static void _move(int* sel, int count, int step)
{
	if (count <= 0) { *sel = 0; return; }
	*sel += step;
	if (*sel < 0) *sel = (step == -1) ? count - 1 : 0;
	if (*sel >= count) *sel = (step == 1) ? 0 : count - 1;
}

static int _list_nav(int* sel, int count)
{
	if (pad_up())        _move(sel, count, -1);
	else if (pad_down()) _move(sel, count, 1);
	else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_L1)) _move(sel, count, -8);
	else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_R1)) _move(sel, count, 8);
	else return 0;
	return 1;
}

/* keeps the selected row visible with a smooth scroll */
static int _scroll(float* pos, int sel, int visible)
{
	int target = (int)*pos;

	if (sel < target) target = sel;
	if (sel >= target + visible) target = sel - visible + 1;
	if (target < 0) target = 0;

	*pos = nv_spring(*pos, target, 16);
	return target;
}

static void _wallpaper(void)
{
	DrawBackgroundTexture(0, 0xFF);
}

/* ---------- popup (action menu) ---------- */

typedef struct
{
	int open;
	int sel;
	int count;
	int ids[24];
	const char* labels[24];
	char title[96];
	float t;
} nv_popup_t;

static void _popup_open(nv_popup_t* p, const char* title)
{
	p->open = 1;
	p->sel = 0;
	p->count = 0;
	p->t = 0;
	snprintf(p->title, sizeof(p->title), "%s", title);
}

static void _popup_add(nv_popup_t* p, int id, const char* label)
{
	if (p->count < 24)
	{
		p->ids[p->count] = id;
		p->labels[p->count] = label;
		p->count++;
	}
}

/* returns the chosen id, -1 while open, -2 when cancelled */
static int _popup_input(nv_popup_t* p)
{
	if (pad_up()) _move(&p->sel, p->count, -1);
	else if (pad_down()) _move(&p->sel, p->count, 1);
	else if (pad_circle() || pad_tri()) { p->open = 0; return -2; }
	else if (pad_cross()) { p->open = 0; return p->ids[p->sel]; }
	return -1;
}

static void _popup_draw(nv_popup_t* p)
{
	p->t = nv_spring(p->t, 1.0f, 14);
	float a = p->t;
	int w = 760, row = 72;
	int h = 140 + p->count * row;
	int x = (SCREEN_WIDTH - w) / 2;
	int y = (SCREEN_HEIGHT - h) / 2 + (int)((1.0f - a) * 40);

	nv_fill_rect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, nv_alpha(0x00000090, a));
	nv_panel(x, y, w, h, a);
	nv_text(x + 44, y + 30, p->title, NV_FONT_BODY, nv_alpha(NV_MUTED, a));

	nv_highlight(9, x + 24, y + 104 + p->sel * row, w - 48, row - 8, a);
	for (int i = 0; i < p->count; i++)
		nv_text(x + 52, y + 108 + i * row, p->labels[i], NV_FONT_BODY, nv_alpha(NV_TEXT, a));
}

/* ===================================================================== */
/*  Games & Cheats                                                         */
/* ===================================================================== */

static int games_scanned = 0;
static int games_sel = 0;
static float games_scroll = 0;
static int games_icon_for = -1;
static save_entry_t nv_online_entry;
static save_entry_t nv_game_entry;

static void _load_game_icon(int idx)
{
	char path[256];
	nv_game_t* g = nv_game(idx);

	if (idx == games_icon_for)
		return;

	games_icon_for = idx;
	menu_textures[icon_png_file_index].size = 0;
	if (g && nv_game_icon_path(g, path, sizeof(path)))
		LoadMenuTexture(path, icon_png_file_index);
}

static uint32_t _tint_for(const char* id)
{
	static const uint32_t tints[] = { 0x2E6BE6FF, 0x7A2E24FF, 0x24456EFF, 0x5B2A55FF, 0x1F5A5AFF, 0x6B4A1EFF, 0x2F5233FF, 0x33283FFF };
	unsigned h = 0;
	for (const char* p = id; *p; p++) h = h * 31 + *p;
	return tints[h % 8];
}

static void _initials(const char* name, char* out)
{
	int n = 0;
	for (const char* p = name; *p && n < 2; p++)
		if ((p == name || p[-1] == ' ') && ((*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9')))
			out[n++] = *p;
	if (!n) out[n++] = name[0] ? name[0] : '?';
	out[n] = 0;
}

static void _game_badges(int x, int y, nv_game_t* g, float a)
{
	char buf[48];

	if (g->cheat_state == 1)
		x += nv_pill(x, y, _("Cheats on"), 0x8BE0B4FF, 0x12291FFF, a) + 12;
	else if (g->cheat_state == 2)
		x += nv_pill(x, y, _("Cheats off"), 0xF5C46BFF, 0x3A2A0EFF, a) + 12;

	if (g->save_count)
	{
		snprintf(buf, sizeof(buf), "%d %s", g->save_count, g->save_count == 1 ? _("save") : _("saves"));
		nv_pill(x, y, buf, 0x9EC1FFFF, 0x1E2E52FF, a);
	}
}

static void _draw_games(void)
{
	float a = nv_screen_t();
	int count = nv_games_count();
	char sub[128];

	_wallpaper();
	snprintf(sub, sizeof(sub), "%d %s  |  %s", count, _("games installed"), _("cheats are matched to your exact game version"));
	nv_header(_("Games & Cheats"), sub, 1.0f);

	int lx = 96, ly = 200, lw = 1100, lh = 760, row = 108;
	int visible = (lh - 40) / row;
	nv_panel(lx, ly, lw, lh, a);

	if (!count)
	{
		nv_text(lx + 50, ly + 60, _("No installed games found."), NV_FONT_BODY, nv_alpha(NV_MUTED, a));
		return;
	}

	int top = _scroll(&games_scroll, games_sel, visible);
	(void) top;
	int first = (int) games_scroll;
	float frac = games_scroll - first;

	SDL_Rect clip = { lx, ly + 16, lw, lh - 32 };
	SDL_RenderSetClipRect(renderer, &clip);

	nv_highlight(1, lx + 18, ly + 20 + (int)((games_sel - games_scroll) * row), lw - 36, row - 10, a);

	for (int i = first; i < count && i <= first + visible; i++)
	{
		nv_game_t* g = nv_game(i);
		int ry = ly + 20 + (int)((i - first - frac) * row);
		char ini[4], meta[64];

		_initials(g->name, ini);
		nv_fill_round(lx + 40, ry + 12, 74, 74, 18, nv_alpha(_tint_for(g->title_id), a));
		nv_text_center(lx + 77, ry + 22, ini, NV_FONT_SMALL, nv_alpha(0xFFFFFFFF, a));

		nv_text_fit(lx + 140, ry + 8, 560, g->name, NV_FONT_BODY, nv_alpha(NV_TEXT, a));
		snprintf(meta, sizeof(meta), "%s  |  v%s", g->title_id, g->app_ver);
		nv_text(lx + 142, ry + 56, meta, NV_FONT_TINY, nv_alpha(i == games_sel ? 0xD6E2FFFF : NV_MUTED, a));
		_game_badges(lx + 720, ry + 30, g, a);
	}

	SDL_RenderSetClipRect(renderer, NULL);

	/* detail card */
	nv_game_t* g = nv_game(games_sel);
	int dx = lx + lw + 40, dw = SCREEN_WIDTH - dx - 96;
	nv_panel(dx, ly, dw, lh, a);

	if (menu_textures[icon_png_file_index].size)
		DrawTexture(&menu_textures[icon_png_file_index], dx + 40, ly + 40, 0, dw - 80, (dw - 80) * 9 / 16 > 300 ? 300 : (dw - 80) * 9 / 16, nv_alpha(0xFFFFFFFF, a));
	else
	{
		char ini[4];
		_initials(g->name, ini);
		nv_fill_round(dx + 40, ly + 40, dw - 80, 300, 26, nv_alpha(_tint_for(g->title_id), a));
		nv_text_center(dx + dw / 2, ly + 150, ini, NV_FONT_HERO, nv_alpha(0xFFFFFFFF, a));
	}

	nv_text_fit(dx + 40, ly + 370, dw - 80, g->name, NV_FONT_TITLE, nv_alpha(NV_TEXT, a));
	char line[96];
	snprintf(line, sizeof(line), "%s %s   %s v%s", _("Title ID"), g->title_id, _("Version"), g->app_ver);
	nv_text(dx + 40, ly + 446, line, NV_FONT_TINY, nv_alpha(NV_MUTED, a));

	const char* cheat_line = g->cheat_state == 1 ? _("GoldHEN cheats installed and on") :
		g->cheat_state == 2 ? _("GoldHEN cheats installed but turned off") : _("No cheats installed for this version yet");
	nv_fill_circle(dx + 52, ly + 524, 8, nv_alpha(g->cheat_state == 1 ? NV_OK : g->cheat_state == 2 ? NV_WARN : NV_FAINT, a));
	nv_text(dx + 74, ly + 500, cheat_line, NV_FONT_TINY, nv_alpha(0xC9D2E4FF, a));

	snprintf(line, sizeof(line), "%d %s", g->save_count, _("save(s) on this PS4"));
	nv_fill_circle(dx + 52, ly + 574, 8, nv_alpha(g->save_count ? NV_ACCENT : NV_FAINT, a));
	nv_text(dx + 74, ly + 550, line, NV_FONT_TINY, nv_alpha(0xC9D2E4FF, a));

	nv_fill_round_vgrad(dx + 40, ly + lh - 110, dw - 80, 66, 18, nv_alpha(0x3A78F0FF, a), nv_alpha(0x2B5CCCFF, a));
	nv_text_center(dx + dw / 2, ly + lh - 104, "\x10 Cheats & saves", NV_FONT_BODY, nv_alpha(0xFFFFFFFF, a));
}

void nv_menu_games(void)
{
	if (!games_scanned)
	{
		init_loading_screen(_("Finding installed games..."));
		nv_games_scan();
		stop_loading_screen();
		games_scanned = 1;
		games_icon_for = -1;
	}

	if (_list_nav(&games_sel, nv_games_count()))
		(void) 0;
	else if (pad_circle())
	{
		nv_set_menu(MENU_MAIN_SCREEN);
		return;
	}
	else if (pad_square())
	{
		games_scanned = 0;
		return;
	}
	else if (pad_cross() && nv_games_count())
	{
		nv_set_menu(MENU_NOVA_GAME);
		return;
	}

	_load_game_icon(games_sel);
	_draw_games();
}

/* ---------- game detail: cheats & saves ---------- */

enum { GA_GET_CHEATS, GA_VIEW_CHEATS, GA_TOGGLE_CHEATS, GA_ONLINE_SAVES, GA_HDD_SAVES, GA_CHEAT_FOLDER, GA_COUNT };

static int detail_sel = 0;
static int detail_actions[GA_COUNT];
static int detail_count = 0;

static void _detail_build(nv_game_t* g)
{
	detail_count = 0;
	detail_actions[detail_count++] = GA_GET_CHEATS;
	if (g->cheat_state)
	{
		detail_actions[detail_count++] = GA_VIEW_CHEATS;
		detail_actions[detail_count++] = GA_TOGGLE_CHEATS;
	}
	detail_actions[detail_count++] = GA_ONLINE_SAVES;
	detail_actions[detail_count++] = GA_HDD_SAVES;
	detail_actions[detail_count++] = GA_CHEAT_FOLDER;
	if (detail_sel >= detail_count)
		detail_sel = detail_count - 1;
}

static const char* _detail_label(nv_game_t* g, int act, char* buf, size_t size)
{
	switch (act)
	{
	case GA_GET_CHEATS:    snprintf(buf, size, "%s v%s", g->cheat_state ? _("Update GoldHEN cheats for") : _("Get GoldHEN cheats for"), g->app_ver); break;
	case GA_VIEW_CHEATS:   snprintf(buf, size, "%s", _("See the cheat list")); break;
	case GA_TOGGLE_CHEATS: snprintf(buf, size, "%s", g->cheat_state == 1 ? _("Turn cheats off") : _("Turn cheats on")); break;
	case GA_ONLINE_SAVES:  snprintf(buf, size, "%s", _("Community saves for this game")); break;
	case GA_HDD_SAVES:     snprintf(buf, size, "%s (%d)", _("Your saves on this PS4"), g->save_count); break;
	case GA_CHEAT_FOLDER:  snprintf(buf, size, "%s", _("Open the GoldHEN cheats folder")); break;
	default: buf[0] = 0;
	}
	return buf;
}

static const char* _detail_help(int act)
{
	switch (act)
	{
	case GA_GET_CHEATS:    return _("Downloads the GoldHEN cheat file made for your exact game version. Turn cheats on in-game from GoldHEN's Cheat Menu.");
	case GA_VIEW_CHEATS:   return _("Shows every cheat inside the installed file.");
	case GA_TOGGLE_CHEATS: return _("Turned-off cheat files stay on the PS4 but GoldHEN ignores them.");
	case GA_ONLINE_SAVES:  return _("Saves shared on the Apollo database. Installing one backs up your current save to USB first and asks before replacing it.");
	case GA_HDD_SAVES:     return _("Resign, unlock, patch, back up or copy the saves of your games.");
	case GA_CHEAT_FOLDER:  return _("Opens /data/GoldHEN/cheats in the File Explorer.");
	}
	return "";
}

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

	// exact version first, preferring JSON (readable) over SHN and MC4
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

	if (!show_dialog(DIALOG_TYPE_YESNO, "%s\n%s (%s)\n\n%s: %s\n%s: %s\n\n%s", refs[exact].name, g->title_id, g->app_ver,
		_("File"), refs[exact].file, _("Format"), refs[exact].format,
		_("Install this cheat file? Cheats are applied in-game by GoldHEN. Stay offline while using cheats.")))
		return;

	if (nv_cheats_install(&refs[exact]))
	{
		nv_game_refresh_cheat_state(g);
		show_message("%s\n%s", _("Cheats installed. Start the game, then open GoldHEN's Cheat Menu to turn them on."), refs[exact].file);
	}
	else
		show_message(_("Download failed. Check the internet connection."));
}

static void _view_cheats(nv_game_t* g)
{
	char* text = nv_cheats_describe(g);
	if (!text)
	{
		show_message(_("Can't read the cheat file."));
		return;
	}

	code_entry_t* centry = calloc(1, sizeof(code_entry_t));
	centry->name = strdup(g->title_id);
	centry->codes = text;

	memset(&nv_game_entry, 0, sizeof(nv_game_entry));
	nv_game_entry.name = g->name;
	nv_game_entry.title_id = g->title_id;
	nv_game_entry.path = "";
	nv_game_entry.dir_name = "";
	nv_game_entry.type = FILE_TYPE_PS4;
	selected_entry = &nv_game_entry;
	selected_centry = centry;
	nv_set_menu(MENU_SAVE_DETAILS);
}

static void _online_saves(nv_game_t* g)
{
	static char path[256];
	static char name[128];
	static char tid[16];

	if (nv_online_entry.codes)
	{
		list_node_t* node;
		code_entry_t* code;
		for (node = list_head(nv_online_entry.codes); (code = list_get(node)); node = list_next(node))
			apollo_free_code_entry(code);
		list_free(nv_online_entry.codes);
	}

	memset(&nv_online_entry, 0, sizeof(nv_online_entry));
	snprintf(path, sizeof(path), "%sPS4/%s/", ONLINE_URL, g->title_id);
	snprintf(name, sizeof(name), "%s", g->name);
	snprintf(tid, sizeof(tid), "%s", g->title_id);
	nv_online_entry.name = name;
	nv_online_entry.title_id = tid;
	nv_online_entry.path = path;
	nv_online_entry.dir_name = "";
	nv_online_entry.flags = SAVE_FLAG_ONLINE | SAVE_FLAG_PS4;
	nv_online_entry.type = FILE_TYPE_ZIP;

	init_loading_screen(_("Looking for community saves..."));
	int n = ReadOnlineSaves(&nv_online_entry);
	stop_loading_screen();

	if (n <= 0)
	{
		show_message("%s\n%s (%s)\n\n%s", _("No community saves for this game yet."), g->name, g->title_id,
			_("You can share yours: export it to a zip in HDD Saves and upload it to github.com/bucanero/apollo-saves."));
		return;
	}

	selected_entry = &nv_online_entry;
	nv_set_menu(MENU_PATCHES);
}

static void _draw_detail(nv_game_t* g)
{
	float a = nv_screen_t();
	char buf[128];

	_wallpaper();
	nv_header(g->name, NULL, 1.0f);
	snprintf(buf, sizeof(buf), "%s  |  %s v%s  |  %s %s", g->title_id, _("installed version"), g->app_ver, _("base"), g->base_ver);
	nv_text(112, 122, buf, NV_FONT_SMALL, nv_alpha(NV_MUTED, a));

	int lx = 96, ly = 200, lw = 1100, lh = 760, row = 100;
	nv_panel(lx, ly, lw, lh, a);
	nv_highlight(2, lx + 18, ly + 24 + detail_sel * row, lw - 36, row - 10, a);

	for (int i = 0; i < detail_count; i++)
		nv_text(lx + 56, ly + 40 + i * row, _detail_label(g, detail_actions[i], buf, sizeof(buf)), NV_FONT_BODY, nv_alpha(NV_TEXT, a));

	int dx = lx + lw + 40, dw = SCREEN_WIDTH - dx - 96;
	nv_panel(dx, ly, dw, lh, a);

	if (menu_textures[icon_png_file_index].size)
		DrawTexture(&menu_textures[icon_png_file_index], dx + 40, ly + 40, 0, dw - 80, 300, nv_alpha(0xFFFFFFFF, a));

	// wrap the help text in short lines
	const char* help = _detail_help(detail_actions[detail_sel]);
	char line[96];
	int y = ly + 380, n = 0;
	const char* p = help;
	while (*p && y < ly + lh - 60)
	{
		int len = 0, last_space = -1;
		while (p[len] && len < 30) { if (p[len] == ' ') last_space = len; len++; }
		if (p[len] && last_space > 0) len = last_space;
		snprintf(line, sizeof(line), "%.*s", len, p);
		nv_text(dx + 40, y, line, NV_FONT_SMALL, nv_alpha(0xC9D2E4FF, a));
		p += len;
		while (*p == ' ') p++;
		y += 54;
		n++;
	}

	nv_fill_round(dx + 40, ly + lh - 120, dw - 80, 80, 18, nv_alpha(NV_WARN_SOFT, a));
	nv_text(dx + 64, ly + lh - 108, _("Stay offline (no PSN) when"), NV_FONT_TINY, nv_alpha(0xF1DDB0FF, a));
	nv_text(dx + 64, ly + lh - 72, _("using cheats or shared saves."), NV_FONT_TINY, nv_alpha(0xF1DDB0FF, a));
}

void nv_menu_game_detail(void)
{
	nv_game_t* g = nv_game(games_sel);

	if (!g)
	{
		nv_set_menu(MENU_NOVA_GAMES);
		return;
	}

	_detail_build(g);

	if (pad_up()) _move(&detail_sel, detail_count, -1);
	else if (pad_down()) _move(&detail_sel, detail_count, 1);
	else if (pad_circle())
	{
		nv_set_menu(MENU_NOVA_GAMES);
		return;
	}
	else if (pad_cross())
	{
		switch (detail_actions[detail_sel])
		{
		case GA_GET_CHEATS: _get_cheats(g); break;
		case GA_VIEW_CHEATS: _view_cheats(g); return;
		case GA_TOGGLE_CHEATS:
			if (nv_cheats_toggle(g))
				notify_popup(NOTIFICATION_ICON_DEFAULT, "%s: %s", g->name, g->cheat_state == 1 ? _("cheats on") : _("cheats off"));
			else
				show_message(_("Can't change the cheat file."));
			break;
		case GA_ONLINE_SAVES: _online_saves(g); return;
		case GA_HDD_SAVES: nv_set_menu(MENU_HDD_SAVES); return;
		case GA_CHEAT_FOLDER:
			nv_files_open(NV_GOLDHEN_CHEATS);
			nv_set_menu(MENU_NOVA_FILES);
			return;
		}
	}

	_draw_detail(g);
}

/* ===================================================================== */
/*  File Explorer                                                          */
/* ===================================================================== */

static int fx_focus = 1;        /* 0 = locations, 1 = file list */
static int fx_root_sel = 2;
static int fx_sel = 0;
static float fx_scroll = 0;
static int fx_opened = 0;
static nv_popup_t fx_popup;
static const char* fx_labels[24];

static void _fx_icon(int x, int y, const nv_file_t* f, float a)
{
	const char* tag = "FILE";
	uint32_t bg = 0x1B2438FF, fg = 0xC9D2E4FF;
	const char* dot = strrchr(f->name, '.');

	if (f->is_dir) { tag = "DIR"; bg = 0x2A1E46FF; fg = 0xC9B5FFFF; }
	else if (dot && !strcasecmp(dot, ".pkg")) { tag = "PKG"; bg = 0x1E2E52FF; fg = 0x9EC1FFFF; }
	else if (dot && (!strcasecmp(dot, ".zip") || !strcasecmp(dot, ".7z") || !strcasecmp(dot, ".rar"))) { tag = "ZIP"; bg = 0x12291FFF; fg = 0x8BE0B4FF; }
	else if (dot && (!strcasecmp(dot, ".png") || !strcasecmp(dot, ".jpg"))) { tag = "IMG"; bg = 0x3A2A0EFF; fg = 0xF5C46BFF; }
	else if (nv_is_video_file(f->name)) { tag = "VID"; bg = 0x4A1E2CFF; fg = 0xFF8FA6FF; }
	else if (nv_is_audio_file(f->name)) { tag = "MUS"; bg = 0x4A1E3DFF; fg = 0xFF9ACBFF; }

	nv_fill_round(x, y, 78, 52, 12, nv_alpha(bg, a));
	nv_text_center(x + 39, y + 8, tag, NV_FONT_TINY, nv_alpha(fg, a));
}

static void _fx_size(uint64_t n, char* out, size_t size)
{
	if (n >= (1ULL << 30)) snprintf(out, size, "%.2f GB", n / 1073741824.0);
	else if (n >= (1ULL << 20)) snprintf(out, size, "%.1f MB", n / 1048576.0);
	else if (n >= 1024) snprintf(out, size, "%.1f KB", n / 1024.0);
	else snprintf(out, size, "%llu B", (unsigned long long) n);
}

static void _draw_files(void)
{
	float a = nv_screen_t();
	int count = nv_files_count();
	char buf[160];

	_wallpaper();
	nv_header(_("File Explorer"), nv_files_cwd(), 1.0f);

	/* locations */
	int rx = 96, ry = 200, rw = 400, rh = 760;
	nv_panel(rx, ry, rw, rh, a);
	nv_text(rx + 36, ry + 26, _("Locations"), NV_FONT_TINY, nv_alpha(NV_FAINT, a));
	if (fx_focus == 0)
		nv_highlight(3, rx + 16, ry + 80 + fx_root_sel * 76, rw - 32, 66, a);
	for (int i = 0; i < nv_files_root_count(); i++)
	{
		int here = strncmp(nv_files_cwd(), nv_files_root_path(i), strlen(nv_files_root_path(i))) == 0 && strlen(nv_files_root_path(i)) > 1;
		nv_text(rx + 40, ry + 88 + i * 76, nv_files_root_name(i), NV_FONT_SMALL,
			nv_alpha((fx_focus == 0 && i == fx_root_sel) || here ? 0xFFFFFFFF : 0xB9C3D8FF, a));
	}

	/* files */
	int lx = rx + rw + 32, lw = SCREEN_WIDTH - lx - 96, row = 74;
	int visible = (rh - 120) / row;
	nv_panel(lx, ry, lw, rh, a);

	nv_text(lx + 140, ry + 22, _("Name"), NV_FONT_TINY, nv_alpha(NV_FAINT, a));
	nv_text_right(lx + lw - 330, ry + 22, _("Size"), NV_FONT_TINY, nv_alpha(NV_FAINT, a));
	nv_text_right(lx + lw - 40, ry + 22, _("Modified"), NV_FONT_TINY, nv_alpha(NV_FAINT, a));

	if (!count)
		nv_text(lx + 50, ry + 120, _("This folder is empty."), NV_FONT_BODY, nv_alpha(NV_MUTED, a));

	_scroll(&fx_scroll, fx_sel, visible);
	int first = (int) fx_scroll;
	float frac = fx_scroll - first;

	SDL_Rect clip = { lx, ry + 70, lw, rh - 90 };
	SDL_RenderSetClipRect(renderer, &clip);

	if (count && fx_focus == 1)
		nv_highlight(4, lx + 16, ry + 76 + (int)((fx_sel - fx_scroll) * row), lw - 32, row - 8, a);

	for (int i = first; i < count && i <= first + visible; i++)
	{
		nv_file_t* f = nv_files_get(i);
		int y = ry + 76 + (int)((i - first - frac) * row);

		if (f->marked)
			nv_fill_round(lx + 16, y, 10, row - 8, 5, nv_alpha(NV_WARN, a));

		_fx_icon(lx + 40, y + 6, f, a);
		nv_text_fit(lx + 140, y + 6, lw - 640, f->name, NV_FONT_SMALL, nv_alpha(NV_TEXT, a));

		if (!f->is_dir)
		{
			_fx_size(f->size, buf, sizeof(buf));
			nv_text_right(lx + lw - 330, y + 10, buf, NV_FONT_TINY, nv_alpha(NV_MUTED, a));
		}
		strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", localtime(&f->mtime));
		nv_text_right(lx + lw - 40, y + 10, buf, NV_FONT_TINY, nv_alpha(NV_MUTED, a));
	}

	SDL_RenderSetClipRect(renderer, NULL);

	if (nv_files_clipboard_count())
	{
		snprintf(buf, sizeof(buf), "%d %s %s", nv_files_clipboard_count(), _("item(s)"),
			nv_files_clipboard_cut() ? _("cut - R2 to move here") : _("copied - R2 to paste here"));
		nv_pill(lx + 30, ry + rh - 64, buf, 0xF5C46BFF, 0x3A2A0EFF, a);
	}

	if (fx_popup.open)
		_popup_draw(&fx_popup);
}

static void _fx_open_popup(void)
{
	nv_file_t* f = nv_files_get(fx_sel);
	int ids[24];
	int n = nv_files_actions(f ? fx_sel : -1, ids);

	_popup_open(&fx_popup, f ? f->name : nv_files_cwd());
	for (int i = 0; i < n && i < 24; i++)
	{
		fx_labels[i] = nv_files_action_name(ids[i]);
		_popup_add(&fx_popup, ids[i], fx_labels[i]);
	}
}

void nv_menu_files(void)
{
	if (!fx_opened)
	{
		nv_files_open(dir_exists(USB0_PATH) == SUCCESS ? USB0_PATH : "/data/");
		fx_opened = 1;
	}

	if (fx_popup.open)
	{
		int act = _popup_input(&fx_popup);
		if (act >= 0)
		{
			nv_files_run(act, fx_sel);
			if (fx_sel >= nv_files_count()) fx_sel = nv_files_count() ? nv_files_count() - 1 : 0;
		}
		_draw_files();
		return;
	}

	if (fx_focus == 0)
	{
		if (pad_up()) _move(&fx_root_sel, nv_files_root_count(), -1);
		else if (pad_down()) _move(&fx_root_sel, nv_files_root_count(), 1);
		else if (pad_right()) fx_focus = 1;
		else if (pad_cross())
		{
			nv_files_open(nv_files_root_path(fx_root_sel));
			fx_sel = 0;
			fx_scroll = 0;
			fx_focus = 1;
		}
		else if (pad_circle())
		{
			nv_set_menu(MENU_MAIN_SCREEN);
			return;
		}
	}
	else
	{
		if (_list_nav(&fx_sel, nv_files_count())) (void) 0;
		else if (pad_left()) fx_focus = 0;
		else if (pad_cross())
		{
			nv_file_t* f = nv_files_get(fx_sel);
			if (f && f->is_dir)
			{
				nv_files_enter(fx_sel);
				fx_sel = 0;
				fx_scroll = 0;
			}
			else if (f && nv_play_media(nv_files_cwd(), f->name))
				return;
			else
				_fx_open_popup();
		}
		else if (pad_tri())
			_fx_open_popup();
		else if (pad_square())
		{
			nv_files_mark(fx_sel);
			_move(&fx_sel, nv_files_count(), 1);
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_R2))
			nv_files_paste();
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_L2))
			nv_files_reload();
		else if (pad_circle())
		{
			if (strcmp(nv_files_cwd(), "/") == 0)
			{
				nv_set_menu(MENU_MAIN_SCREEN);
				return;
			}
			nv_files_up();
			fx_sel = 0;
			fx_scroll = 0;
		}
	}

	_draw_files();
}

/* ===================================================================== */
/*  Network & FTP                                                          */
/* ===================================================================== */

enum { NET_FTP_TOGGLE, NET_FTP_PORT, NET_REMOTE, NET_COUNT };

static int net_sel = 0;
static int net_port = 2122;
static int net_consent = 0;

/* remote FTP browser */
static char remote_url[512] = "ftp://192.168.1.10:21/";
static char* remote_names[512];
static int remote_count = 0;
static int remote_open = 0;
static int remote_sel = 0;
static float remote_scroll = 0;

static size_t _curl_mem(void* ptr, size_t size, size_t nmemb, void* user)
{
	char** buf = user;
	size_t add = size * nmemb, old = *buf ? strlen(*buf) : 0;
	char* p = realloc(*buf, old + add + 1);
	if (!p) return 0;
	memcpy(p + old, ptr, add);
	p[old + add] = 0;
	*buf = p;
	return add;
}

static int _remote_list(const char* url)
{
	CURL* curl = curl_easy_init();
	char* data = NULL;
	CURLcode res;

	if (!curl)
		return 0;

	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_DIRLISTONLY, 1L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &_curl_mem);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &data);
	res = curl_easy_perform(curl);
	curl_easy_cleanup(curl);

	if (res != CURLE_OK)
	{
		free(data);
		return 0;
	}

	for (int i = 0; i < remote_count; i++)
		free(remote_names[i]);
	remote_count = 0;

	remote_names[remote_count++] = strdup("..");
	for (char* line = data ? strtok(data, "\r\n") : NULL; line && remote_count < 512; line = strtok(NULL, "\r\n"))
		if (strcmp(line, ".") && strcmp(line, ".."))
			remote_names[remote_count++] = strdup(line);

	free(data);
	remote_sel = 0;
	remote_scroll = 0;
	return 1;
}

static void _remote_open_item(int i)
{
	char url[640], dst[256];

	if (i == 0)
	{
		size_t l = strlen(remote_url);
		if (l > 8)
		{
			remote_url[l - 1] = 0;
			char* p = strrchr(remote_url, '/');
			if (p && p > remote_url + 7) p[1] = 0;
			else strcat(remote_url, "/");
		}
		if (!_remote_list(remote_url)) show_message(_("Can't list this folder."));
		return;
	}

	// a folder lists, a file doesn't
	snprintf(url, sizeof(url), "%s%s/", remote_url, remote_names[i]);
	if (_remote_list(url))
	{
		snprintf(remote_url, sizeof(remote_url), "%s", url);
		return;
	}

	snprintf(dst, sizeof(dst), "%s", dir_exists(USB0_PATH) == SUCCESS ? USB0_PATH "NovaVault/" : APOLLO_PATH "downloads/");
	if (!show_dialog(DIALOG_TYPE_YESNO, "%s\n%s\n\n%s\n%s", _("Download this file?"), remote_names[i], _("Save to:"), dst))
		return;

	mkdirs(dst);
	strncat(dst, remote_names[i], sizeof(dst) - strlen(dst) - 1);
	if (ftp_download(remote_url, remote_names[i], dst, 1))
		show_message("%s\n%s", _("Downloaded to:"), dst);
	else
		show_message(_("Download failed."));
}

static void _draw_network(void)
{
	float a = nv_screen_t();
	char buf[160];

	_wallpaper();
	nv_header(_("Network & FTP"), _("Move files between your PS4 and a PC, phone or NAS"), 1.0f);

	int lx = 96, ly = 200, lw = 1000, lh = 760, row = 104;
	nv_panel(lx, ly, lw, lh, a);
	nv_highlight(5, lx + 18, ly + 24 + net_sel * row, lw - 36, row - 10, a);

	nv_text(lx + 56, ly + 42, _("FTP server"), NV_FONT_BODY, nv_alpha(NV_TEXT, a));
	nv_toggle(lx + lw - 140, ly + 52, nv_ftp_running(), a);

	snprintf(buf, sizeof(buf), "%s: %d", _("Port"), net_port);
	nv_text(lx + 56, ly + 42 + row, buf, NV_FONT_BODY, nv_alpha(NV_TEXT, a));
	nv_text(lx + 56, ly + 42 + row * 2, _("Browse a PC / NAS FTP server"), NV_FONT_BODY, nv_alpha(NV_TEXT, a));

	nv_fill_round(lx + 40, ly + lh - 250, lw - 80, 210, 20, nv_alpha(NV_WARN_SOFT, a));
	nv_text(lx + 70, ly + lh - 232, _("Safety"), NV_FONT_SMALL, nv_alpha(NV_WARN, a));
	nv_text(lx + 70, ly + lh - 180, _("Anyone on your Wi-Fi can open your PS4's files"), NV_FONT_TINY, nv_alpha(0xF1DDB0FF, a));
	nv_text(lx + 70, ly + lh - 140, _("while the server runs. It turns itself off after"), NV_FONT_TINY, nv_alpha(0xF1DDB0FF, a));
	nv_text(lx + 70, ly + lh - 100, _("15 idle minutes. Never use it on public Wi-Fi."), NV_FONT_TINY, nv_alpha(0xF1DDB0FF, a));

	/* status card */
	int dx = lx + lw + 40, dw = SCREEN_WIDTH - dx - 96;
	nv_panel(dx, ly, dw, lh, a);
	nv_fill_circle(dx + 60, ly + 70, 12, nv_alpha(nv_ftp_running() ? NV_OK : NV_FAINT, a));
	nv_text(dx + 90, ly + 40, nv_ftp_running() ? _("Server running") : _("Server off"), NV_FONT_TITLE, nv_alpha(NV_TEXT, a));

	if (nv_ftp_running())
	{
		snprintf(buf, sizeof(buf), "ftp://%s:%d", nv_local_ip(), nv_ftp_port());
		nv_text(dx + 50, ly + 150, _("Connect from your PC with:"), NV_FONT_SMALL, nv_alpha(NV_MUTED, a));
		nv_fill_round(dx + 40, ly + 210, dw - 80, 90, 18, nv_alpha(0x0B101BFF, a));
		nv_text_fit(dx + 66, ly + 226, dw - 130, buf, NV_FONT_BODY, nv_alpha(0x9EC1FFFF, a));

		snprintf(buf, sizeof(buf), "%d %s  |  %s %d %s", nv_ftp_clients(), _("connected"), _("off in"), nv_ftp_minutes_left(), _("min if idle"));
		nv_text(dx + 50, ly + 330, buf, NV_FONT_TINY, nv_alpha(NV_MUTED, a));
		nv_text_fit(dx + 50, ly + 380, dw - 100, nv_ftp_last_event(), NV_FONT_TINY, nv_alpha(NV_FAINT, a));

		nv_text(dx + 50, ly + 470, _("Works with FileZilla, WinSCP, Windows"), NV_FONT_TINY, nv_alpha(NV_MUTED, a));
		nv_text(dx + 50, ly + 512, _("Explorer, macOS Finder and phone FTP apps."), NV_FONT_TINY, nv_alpha(NV_MUTED, a));
		nv_text(dx + 50, ly + 554, _("Username and password: anything."), NV_FONT_TINY, nv_alpha(NV_MUTED, a));
	}
	else
	{
		snprintf(buf, sizeof(buf), "%s %s", _("PS4 address:"), nv_local_ip());
		nv_text(dx + 50, ly + 150, buf, NV_FONT_SMALL, nv_alpha(NV_MUTED, a));
		nv_text(dx + 50, ly + 220, _("Turn the server on to reach this PS4"), NV_FONT_TINY, nv_alpha(NV_MUTED, a));
		nv_text(dx + 50, ly + 262, _("from another device."), NV_FONT_TINY, nv_alpha(NV_MUTED, a));
		nv_text(dx + 50, ly + 330, _("GoldHEN has its own FTP on port 2121;"), NV_FONT_TINY, nv_alpha(NV_FAINT, a));
		nv_text(dx + 50, ly + 372, _("Nova uses 2122 so both can run."), NV_FONT_TINY, nv_alpha(NV_FAINT, a));
	}

	/* remote browser overlay */
	if (remote_open)
	{
		int ox = 160, oy = 120, ow = SCREEN_WIDTH - 320, oh = SCREEN_HEIGHT - 240, r = 70;
		int visible = (oh - 200) / r;

		nv_fill_rect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, 0x000000A0);
		nv_panel(ox, oy, ow, oh, 1.0f);
		nv_text_fit(ox + 44, oy + 30, ow - 88, remote_url, NV_FONT_SMALL, NV_MUTED);

		_scroll(&remote_scroll, remote_sel, visible);
		int first = (int) remote_scroll;
		SDL_Rect clip = { ox, oy + 100, ow, oh - 180 };
		SDL_RenderSetClipRect(renderer, &clip);
		nv_highlight(6, ox + 20, oy + 104 + (int)((remote_sel - remote_scroll) * r), ow - 40, r - 8, 1.0f);
		for (int i = first; i < remote_count && i <= first + visible; i++)
			nv_text_fit(ox + 56, oy + 110 + (int)((i - remote_scroll) * r), ow - 120, remote_names[i], NV_FONT_SMALL, NV_TEXT);
		SDL_RenderSetClipRect(renderer, NULL);

		nv_text(ox + 44, oy + oh - 70, "\x10 Open / Download    \x13 Close", NV_FONT_TINY, NV_MUTED);
	}
}

void nv_menu_network(void)
{
	if (remote_open)
	{
		if (_list_nav(&remote_sel, remote_count)) (void) 0;
		else if (pad_circle()) remote_open = 0;
		else if (pad_cross() && remote_count) _remote_open_item(remote_sel);
		_draw_network();
		return;
	}

	if (pad_up()) _move(&net_sel, NET_COUNT, -1);
	else if (pad_down()) _move(&net_sel, NET_COUNT, 1);
	else if (pad_circle())
	{
		nv_set_menu(MENU_MAIN_SCREEN);
		return;
	}
	else if (pad_cross())
	{
		if (net_sel == NET_FTP_TOGGLE)
		{
			if (nv_ftp_running())
				nv_ftp_stop();
			else if (net_consent || show_dialog(DIALOG_TYPE_YESNO, "%s\n\n%s",
				_("Start the FTP server?"),
				_("While it runs, anyone on your local network can read, change and delete files on this PS4. It switches off after 15 idle minutes.")))
			{
				net_consent = 1;
				if (!nv_ftp_start(net_port))
					show_message("%s %d.\n%s", _("Can't start the server on port"), net_port, _("Another app may be using it. Pick a different port."));
			}
		}
		else if (net_sel == NET_FTP_PORT)
		{
			char port[8];
			snprintf(port, sizeof(port), "%d", net_port);
			if (osk_dialog_get_text(_("FTP port (1024-65535)"), port, sizeof(port)))
			{
				int p = atoi(port);
				if (p >= 1024 && p <= 65535)
				{
					net_port = p;
					if (nv_ftp_running())
					{
						nv_ftp_stop();
						nv_ftp_start(net_port);
					}
				}
			}
		}
		else if (net_sel == NET_REMOTE)
		{
			if (osk_dialog_get_text(_("FTP address, e.g. ftp://192.168.1.10:21/"), remote_url, sizeof(remote_url)))
			{
				if (remote_url[strlen(remote_url) - 1] != '/')
					strncat(remote_url, "/", sizeof(remote_url) - strlen(remote_url) - 1);

				init_loading_screen(_("Connecting..."));
				int ok = _remote_list(remote_url);
				stop_loading_screen();
				if (ok)
					remote_open = 1;
				else
					show_message("%s\n%s", _("Can't connect to:"), remote_url);
			}
		}
	}

	_draw_network();
}

/* ===================================================================== */
/*  Stream                                                                 */
/* ===================================================================== */

static int stream_tab = 0;

static void _step(int x, int y, int n, const char* text, float a)
{
	char num[4];
	snprintf(num, sizeof(num), "%d", n);
	nv_fill_circle(x + 26, y + 26, 26, nv_alpha(NV_ACCENT_DEEP, a));
	nv_text_center(x + 26, y + 2, num, NV_FONT_SMALL, nv_alpha(0xFFFFFFFF, a));
	nv_text(x + 76, y, text, NV_FONT_SMALL, nv_alpha(NV_TEXT, a));
}

void nv_menu_stream(void)
{
	float a;
	char buf[128];

	if (pad_left() || pad_right()) stream_tab = !stream_tab;
	else if (pad_circle())
	{
		nv_set_menu(MENU_MAIN_SCREEN);
		return;
	}

	a = nv_screen_t();
	_wallpaper();
	nv_header(_("Stream"), _("Watch your PS4 on a PC or phone, or play media from your PC on the PS4"), 1.0f);

	int tx = 110, ty = 200;
	int w0 = nv_text_width(_("PS4 screen to PC / phone"), NV_FONT_SMALL) + 60;
	nv_fill_round(tx, ty, w0, 64, 32, nv_alpha(stream_tab == 0 ? 0xEEF2FAFF : 0x1B2438FF, a));
	nv_text(tx + 30, ty + 8, _("PS4 screen to PC / phone"), NV_FONT_SMALL, nv_alpha(stream_tab == 0 ? 0x0B101BFF : 0xC9D2E4FF, a));
	int w1 = nv_text_width(_("PC / NAS media on PS4"), NV_FONT_SMALL) + 60;
	nv_fill_round(tx + w0 + 16, ty, w1, 64, 32, nv_alpha(stream_tab == 1 ? 0xEEF2FAFF : 0x1B2438FF, a));
	nv_text(tx + w0 + 46, ty + 8, _("PC / NAS media on PS4"), NV_FONT_SMALL, nv_alpha(stream_tab == 1 ? 0x0B101BFF : 0xC9D2E4FF, a));

	int px = 96, py = 300, pw = SCREEN_WIDTH - 192, ph = 660;
	nv_panel(px, py, pw, ph, a);

	if (stream_tab == 0)
	{
		nv_text(px + 50, py + 36, _("Remote Play with GoldHEN + chiaki-ng"), NV_FONT_TITLE, nv_alpha(NV_TEXT, a));
		_step(px + 50, py + 140, 1, _("Open GoldHEN Settings on the PS4 and turn on Remote Play."), a);
		_step(px + 50, py + 220, 2, _("Install chiaki-ng on your PC, Mac, Android or Steam Deck (free, open source)."), a);
		snprintf(buf, sizeof(buf), "%s %s", _("In chiaki-ng add a console with this address:"), nv_local_ip());
		_step(px + 50, py + 300, 3, buf, a);
		_step(px + 50, py + 380, 4, _("PS4 Settings > Remote Play > Add Device shows a PIN. Type it in chiaki-ng."), a);
		_step(px + 50, py + 460, 5, _("Start streaming. Your controller works through the PC or phone."), a);
		nv_text(px + 50, py + ph - 90, _("Homebrew can't capture the screen by itself, so this uses Sony's own Remote Play."), NV_FONT_TINY, nv_alpha(NV_FAINT, a));
	}
	else
	{
		nv_text(px + 50, py + 36, _("Play videos and music from your PC or NAS"), NV_FONT_TITLE, nv_alpha(NV_TEXT, a));
		_step(px + 50, py + 140, 1, _("On the PC, share a folder as a media server (DLNA): Plex, Jellyfin or Windows Media Streaming."), a);
		_step(px + 50, py + 220, 2, _("Open the PS4 Media Player app. Your server shows up next to USB."), a);
		_step(px + 50, py + 300, 3, _("Or copy files to the PS4 with Nova's FTP server and play them from USB."), a);
		nv_text(px + 50, py + 420, _("A built-in Nova player is planned. It needs testing on a real console first."), NV_FONT_TINY, nv_alpha(NV_FAINT, a));
	}

	nv_text(px + 50, py + ph - 40 - 12, "", NV_FONT_TINY, 0);
}

/* ===================================================================== */
/*  System & Fan                                                           */
/* ===================================================================== */

enum { SYS_MODE, SYS_THRESHOLD, SYS_RESET, SYS_COUNT };

static int sys_sel = 0;

static void _gauge(int x, int y, int w, const char* label, int temp, float a)
{
	char buf[32];
	uint32_t c = temp < 0 ? NV_FAINT : temp >= 80 ? NV_DANGER : temp >= 70 ? NV_WARN : NV_OK;

	nv_fill_round(x, y, w, 220, 24, nv_alpha(0x0E1320C0, a));
	nv_text(x + 34, y + 24, label, NV_FONT_TINY, nv_alpha(NV_MUTED, a));
	if (temp < 0) snprintf(buf, sizeof(buf), "%s", _("N/A"));
	else snprintf(buf, sizeof(buf), "%d C", temp);
	nv_text(x + 34, y + 70, buf, NV_FONT_HERO, nv_alpha(NV_TEXT, a));
	nv_progress(x + 34, y + 172, w - 68, 14, temp < 0 ? 0 : (temp - 30) / 60.0f, nv_alpha(c, a));
}

void nv_menu_system(void)
{
	static const char* modes[] = { "Factory default", "Auto safety", "Manual" };
	float a;
	char buf[160];
	int mode = nv_fan_mode();
	int thr = nv_fan_get_threshold();

	if (pad_up()) _move(&sys_sel, SYS_COUNT, -1);
	else if (pad_down()) _move(&sys_sel, SYS_COUNT, 1);
	else if (pad_circle())
	{
		nv_set_menu(MENU_MAIN_SCREEN);
		return;
	}
	else if ((pad_left() || pad_right()) && sys_sel == SYS_MODE)
	{
		int m = (mode + (pad_right() ? 1 : 2)) % 3;
		if (m == 0)
			nv_fan_set_mode(0);
		else
		{
			int t = nv_cpu_temp();
			snprintf(buf, sizeof(buf), "%s: %d C", _("CPU now"), t);
			if (show_dialog(DIALOG_TYPE_YESNO, "%s: %s\n\n%s\n%s\n\n%s",
				_("Fan mode"), _(modes[m]), t > 0 ? buf : "",
				m == 1 ? _("Auto safety makes the fan spin up hard at 80 C and goes back to your setting below 70 C.") :
				         _("Manual sets the temperature where the fan speeds up. Lower = cooler but louder and more fan wear."),
				_("Raising it above the factory 79 C is blocked. Unplugging the PS4 resets it. Continue?")))
				nv_fan_set_mode(m);
		}
	}
	else if ((pad_left() || pad_right()) && sys_sel == SYS_THRESHOLD && mode != 0)
		nv_fan_set_threshold(thr + (pad_right() ? 1 : -1));
	else if (pad_cross() && sys_sel == SYS_RESET)
	{
		nv_fan_set_threshold(NV_FAN_DEFAULT);
		nv_fan_set_mode(0);
		show_message(_("Fan restored to the factory threshold (79 C)."));
	}

	mode = nv_fan_mode();
	thr = nv_fan_get_threshold();
	a = nv_screen_t();

	_wallpaper();
	nv_header(_("System & Fan"), _("Temperatures update live. Fan settings never go above the factory limit."), 1.0f);

	int gx = 96, gy = 200, gw = (SCREEN_WIDTH - 192 - 3 * 32) / 4;
	_gauge(gx, gy, gw, _("CPU temperature"), nv_cpu_temp(), a);
	_gauge(gx + gw + 32, gy, gw, _("SoC temperature"), nv_soc_temp(), a);

	uint64_t total = 0;
	int free_mb = nv_free_space_mb("/user", &total);
	nv_fill_round(gx + (gw + 32) * 2, gy, gw * 2 + 32, 220, 24, nv_alpha(0x0E1320C0, a));
	nv_text(gx + (gw + 32) * 2 + 34, gy + 24, _("Internal storage"), NV_FONT_TINY, nv_alpha(NV_MUTED, a));
	if (free_mb >= 0 && total)
	{
		snprintf(buf, sizeof(buf), "%.1f GB %s %.0f GB", free_mb / 1024.0, _("free of"), total / 1024.0);
		nv_text(gx + (gw + 32) * 2 + 34, gy + 78, buf, NV_FONT_TITLE, nv_alpha(NV_TEXT, a));
		nv_progress(gx + (gw + 32) * 2 + 34, gy + 172, gw * 2 - 36, 14, 1.0f - (float) free_mb / total, nv_alpha(NV_VIOLET, a));
	}

	int lx = 96, ly = 460, lw = 1100, lh = 500, row = 110;
	nv_panel(lx, ly, lw, lh, a);
	nv_highlight(7, lx + 18, ly + 24 + sys_sel * row, lw - 36, row - 10, a);

	nv_text(lx + 56, ly + 44, _("Fan mode"), NV_FONT_BODY, nv_alpha(NV_TEXT, a));
	snprintf(buf, sizeof(buf), "< %s >", _(modes[mode]));
	nv_text_right(lx + lw - 56, ly + 44, buf, NV_FONT_BODY, nv_alpha(0x9EC1FFFF, a));

	nv_text(lx + 56, ly + 44 + row, _("Speed up the fan at"), NV_FONT_BODY, nv_alpha(mode ? NV_TEXT : NV_FAINT, a));
	snprintf(buf, sizeof(buf), "< %d C >", thr);
	nv_text_right(lx + lw - 56, ly + 44 + row, buf, NV_FONT_BODY, nv_alpha(mode ? 0x9EC1FFFF : NV_FAINT, a));
	nv_progress(lx + 56, ly + 34 + row * 2 - 26, lw - 112, 10, (thr - NV_FAN_MIN) / (float)(NV_FAN_MAX - NV_FAN_MIN), nv_alpha(mode ? NV_ACCENT : 0x3A4560FF, a));

	nv_text(lx + 56, ly + 44 + row * 2, _("Restore factory fan setting"), NV_FONT_BODY, nv_alpha(NV_TEXT, a));

	int dx = lx + lw + 40, dw = SCREEN_WIDTH - dx - 96;
	nv_panel(dx, ly, dw, lh, a);
	nv_text(dx + 40, ly + 36, _("About fan control"), NV_FONT_SMALL, nv_alpha(NV_TEXT, a));
	nv_text(dx + 40, ly + 110, _("PS4 homebrew can only change the"), NV_FONT_TINY, nv_alpha(NV_MUTED, a));
	nv_text(dx + 40, ly + 150, _("temperature where the fan speeds up,"), NV_FONT_TINY, nv_alpha(NV_MUTED, a));
	nv_text(dx + 40, ly + 190, _("not the fan RPM directly."), NV_FONT_TINY, nv_alpha(NV_MUTED, a));
	nv_text(dx + 40, ly + 260, _("Lower value = cooler, louder."), NV_FONT_TINY, nv_alpha(NV_MUTED, a));
	snprintf(buf, sizeof(buf), "%s: %s  |  %s", _("Model"), sceKernelIsNeoMode() ? "PS4 Pro" : "PS4", _("FW") );
	static int fw = 0;
	char fwbuf[200];
	if (!fw) fw = get_firmware_version();
	snprintf(fwbuf, sizeof(fwbuf), "%s %x.%02x", buf, (fw >> 8) & 0xFF, fw & 0xFF);
	nv_text(dx + 40, ly + lh - 80, fwbuf, NV_FONT_TINY, nv_alpha(NV_FAINT, a));
}

/* ===================================================================== */
/*  Entering screens                                                       */
/* ===================================================================== */

/* ===================================================================== */
/*  Now Playing                                                            */
/* ===================================================================== */

static int mu_sel = 0;
static float mu_scroll = 0;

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

/* round play / pause / skip buttons */
static void _mu_button(int cx, int cy, int r, int kind, int big, float a)
{
	uint32_t fg = nv_alpha(big ? 0x0B0E1AFF : 0xFFFFFFFF, a);

	if (big)
		nv_fill_circle(cx, cy, r, nv_alpha(0xFFFFFFFF, a));
	else
		nv_fill_circle(cx, cy, r, nv_alpha(0xFFFFFF1C, a));

	SDL_Vertex v[3];
	memset(v, 0, sizeof(v));
	SDL_Color c = { (fg >> 24) & 0xFF, (fg >> 16) & 0xFF, (fg >> 8) & 0xFF, fg & 0xFF };
	for (int i = 0; i < 3; i++) v[i].color = c;

	int s = r / 2;
	switch (kind)
	{
	case 0: /* play */
		v[0].position.x = cx - s * 0.7f; v[0].position.y = cy - s;
		v[1].position.x = cx - s * 0.7f; v[1].position.y = cy + s;
		v[2].position.x = cx + s;        v[2].position.y = cy;
		SDL_RenderGeometry(renderer, NULL, v, 3, NULL, 0);
		break;
	case 1: /* pause */
		nv_fill_round(cx - s * 0.75f, cy - s, s * 0.5f, s * 2, 4, fg);
		nv_fill_round(cx + s * 0.25f, cy - s, s * 0.5f, s * 2, 4, fg);
		break;
	case 2: /* previous */
	case 3: /* next */
	{
		int d = (kind == 2) ? -1 : 1;
		for (int k = 0; k < 2; k++)
		{
			float ox = cx + d * (k ? s * 0.1f : -s * 0.9f);
			v[0].position.x = ox;              v[0].position.y = cy - s * 0.8f;
			v[1].position.x = ox;              v[1].position.y = cy + s * 0.8f;
			v[2].position.x = ox + d * s * 0.8f; v[2].position.y = cy;
			SDL_RenderGeometry(renderer, NULL, v, 3, NULL, 0);
		}
		nv_fill_rect(cx + d * s * 0.9f - (d > 0 ? 0 : 5), cy - s * 0.8f, 5, s * 1.6f, fg);
		break;
	}
	}
}

/* small "Now playing" card for Home; returns 1 if drawn */
int nv_draw_mini_player(int x, int y, int w, float a)
{
	char title[256], t1[24];

	if (!nv_music_active())
		return 0;

	_mu_title(nv_music_track(nv_music_current()), title, sizeof(title));
	nv_panel(x, y, w, 112, a);
	nv_fill_round_vgrad(x + 22, y + 18, 76, 76, 18, nv_alpha(0xFF6FAEFF, a), nv_alpha(0xFF2D55FF, a));
	nv_text_center(x + 60, y + 34, "\xE2\x99\xAB", NV_FONT_SMALL, nv_alpha(0xFFFFFFFF, a));
	nv_text_fit(x + 122, y + 16, w - 330, title, NV_FONT_SMALL, nv_alpha(NV_TEXT, a));
	_mu_time(nv_music_pos(), t1, sizeof(t1));
	nv_text(x + 122, y + 64, nv_music_paused() ? _("Paused") : t1, NV_FONT_TINY, nv_alpha(NV_MUTED, a));
	double len = nv_music_len();
	nv_progress(x + 260, y + 78, w - 470, 8, len > 0 ? (float)(nv_music_pos() / len) : 0, nv_alpha(0xFF6FAEFF, a));
	_mu_button(x + w - 70, y + 56, 34, nv_music_paused() ? 0 : 1, 1, a);
	nv_text_right(x + w - 120, y + 18, "\x11 " "Open", NV_FONT_TINY, nv_alpha(NV_FAINT, a));
	return 1;
}

static void _draw_music(void)
{
	float a = nv_screen_t();
	int cur = nv_music_current(), count = nv_music_count();
	char title[256], fmt[16], t1[24], t2[24], buf[300];

	_wallpaper();
	nv_header(_("Now Playing"), nv_music_folder(), 1.0f);

	/* ---- player card ---- */
	int px = 96, py = 200, pw = 760, ph = 760;
	nv_panel(px, py, pw, ph, a);

	int art = 400, ax = px + (pw - art) / 2, ay = py + 50;
	nv_shadow(ax, ay, art, art, 48, 0.6f * a);
	nv_fill_round_vgrad(ax, ay, art, art, 48, nv_alpha(0xFF6FAEFF, a), nv_alpha(0x8A1E5CFF, a));
	nv_fill_circle(ax + art / 2, ay + art / 2, 120, nv_alpha(0xFFFFFF22, a));
	nv_fill_circle(ax + art / 2, ay + art / 2, 34, nv_alpha(0xFFFFFFCC, a));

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

	int ty = ay + art + 34;
	nv_text_fit(px + 60, ty, pw - 120, title, NV_FONT_BODY, nv_alpha(NV_TEXT, a));
	if (cur >= 0)
		snprintf(buf, sizeof(buf), "%s %d / %d  \xC2\xB7  %s", _("Track"), cur + 1, count, fmt);
	else
		snprintf(buf, sizeof(buf), "%s", nv_music_error()[0] ? nv_music_error() : _("Pick a song on the right"));
	nv_text(px + 60, ty + 58, buf, NV_FONT_TINY, nv_alpha(NV_MUTED, a));

	double pos = nv_music_pos(), len = nv_music_len();
	nv_progress(px + 60, ty + 112, pw - 120, 10, len > 0 ? (float)(pos / len) : 0, nv_alpha(0xFFFFFFFF, a));
	_mu_time(pos, t1, sizeof(t1));
	if (len > 0) { _mu_time(len - pos, t2 + 1, sizeof(t2) - 1); t2[0] = '-'; }
	else snprintf(t2, sizeof(t2), "--:--");
	nv_text(px + 60, ty + 132, t1, NV_FONT_TINY, nv_alpha(NV_FAINT, a));
	nv_text_right(px + pw - 60, ty + 132, t2, NV_FONT_TINY, nv_alpha(NV_FAINT, a));

	int cy = py + ph - 74, cx = px + pw / 2;
	_mu_button(cx - 150, cy, 38, 2, 0, a);
	_mu_button(cx, cy, 52, (cur >= 0 && !nv_music_paused()) ? 1 : 0, 1, a);
	_mu_button(cx + 150, cy, 38, 3, 0, a);

	/* ---- queue ---- */
	int lx = px + pw + 32, lw = SCREEN_WIDTH - lx - 96, row = 74;
	int visible = (ph - 140) / row;
	nv_panel(lx, py, lw, ph, a);
	nv_text(lx + 40, py + 26, _("Songs in this folder"), NV_FONT_TINY, nv_alpha(NV_FAINT, a));
	nv_text_right(lx + lw - 40, py + 26, _("R3 pauses from any screen"), NV_FONT_TINY, nv_alpha(NV_FAINT, a));

	_scroll(&mu_scroll, mu_sel, visible);
	int first = (int) mu_scroll;
	float frac = mu_scroll - first;

	SDL_Rect clip = { lx, py + 76, lw, ph - 96 };
	SDL_RenderSetClipRect(renderer, &clip);

	if (count)
		nv_highlight(5, lx + 16, py + 82 + (int)((mu_sel - mu_scroll) * row), lw - 32, row - 8, a);

	for (int i = first; i < count && i <= first + visible; i++)
	{
		int y = py + 82 + (int)((i - first - frac) * row);
		int on = (i == cur);

		snprintf(buf, sizeof(buf), "%d", i + 1);
		if (on)
			nv_fill_circle(lx + 66, y + 33, 8, nv_alpha(0xFF6FAEFF, a));
		else
			nv_text_center(lx + 66, y + 12, buf, NV_FONT_TINY, nv_alpha(NV_FAINT, a));

		_mu_title(nv_music_track(i), title, sizeof(title));
		_mu_fmt(nv_music_track(i), fmt, sizeof(fmt));
		nv_text_fit(lx + 120, y + 8, lw - 300, title, NV_FONT_SMALL, nv_alpha(on ? 0xFF9ACBFF : NV_TEXT, a));
		nv_text_right(lx + lw - 44, y + 12, fmt, NV_FONT_TINY, nv_alpha(NV_MUTED, a));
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
	else if (pad_up())
		_move(&mu_sel, count, -1);
	else if (pad_down())
		_move(&mu_sel, count, 1);
	else if (pad_cross())
	{
		if (mu_sel == nv_music_current())
			nv_music_toggle();
		else
			nv_music_select(mu_sel);
	}
	else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_OPTIONS))
		nv_music_toggle();
	else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_L2) || pad_left())
		nv_music_seek(-10);
	else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_R2) || pad_right())
		nv_music_seek(10);
	else if (pad_square())
		nv_music_stop();
	else if (pad_circle())
	{
		nv_set_menu(last_menu_id[MENU_NOVA_MUSIC] == MENU_NOVA_MUSIC ? MENU_MAIN_SCREEN : last_menu_id[MENU_NOVA_MUSIC]);
		return;
	}

	_draw_music();
}

void nv_enter_menu(int id)
{
	nv_screen_enter();

	switch (id)
	{
	case MENU_NOVA_GAMES:
		games_icon_for = -1;
		break;

	case MENU_NOVA_GAME:
		detail_sel = 0;
		games_icon_for = -1;
		_load_game_icon(games_sel);
		break;

	case MENU_NOVA_FILES:
		if (fx_opened)
			nv_files_reload();
		break;

	case MENU_NOVA_MUSIC:
		mu_sel = nv_music_current() >= 0 ? nv_music_current() : 0;
		mu_scroll = mu_sel > 4 ? mu_sel - 4 : 0;
		break;
	}
}
