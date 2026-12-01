/*
 * Nova Vault - Apollo's save lists, save options, option pickers and the
 * code / details viewers, drawn in the v2 style (approved board I).
 * The menu logic stays in menu_main.c (Apollo's state machine).
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 * Based on Apollo Save Tool by Bucanero (GPL-3.0).
 */
#include <unistd.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>
#include <mini18n.h>

#include "saves.h"
#include "menu.h"
#include "settings.h"
#include "nova.h"
#include "menu_gui.h"
#include "libfont.h"

#define UTF8_CHAR_GROUP     "\xe2\x97\x86"
#define UTF8_CHAR_ITEM      "\xe2\x94\x97"

static float list_scroll = 0;
static int list_scroll_for = -1;

/* smooth scroll position for a list of 'count' rows with 'visible' rows on screen */
static float _scroll(int id, int sel, int visible, int count)
{
	if (list_scroll_for != id)
	{
		list_scroll_for = id;
		list_scroll = sel > visible / 2 ? sel - visible / 2 : 0;
		nv_row_sel_snap(9);
	}

	int target = (int) list_scroll;
	if (sel < target) target = sel;
	if (sel >= target + visible) target = sel - visible + 1;
	if (target > count - visible) target = count - visible;
	if (target < 0) target = 0;
	list_scroll = nv_spring(list_scroll, target, 18);
	return list_scroll;
}

static void _scrollbar(int x, int y, int h, int first, int visible, int count, float a)
{
	if (count <= visible) return;
	int th = h * visible / count;
	if (th < 40) th = 40;
	int ty = y + (h - th) * first / (count - visible > 0 ? count - visible : 1);
	nv_fill_round(x, y, 6, h, 3, nv_alpha(0xFFFFFF10, a));
	nv_fill_round(x, ty, 6, th, 3, nv_alpha(0xFFFFFF60, a));
}

static uint32_t _hue(const char* id)
{
	static const uint32_t hues[] = { 0x33507FFF, 0x7A2E24FF, 0x5B2A55FF, 0x33283FFF, 0x1F5A5AFF, 0x2F5233FF, 0x3D4A2AFF, 0x4A3A7AFF };
	unsigned h = 0;
	while (id && *id) h = h * 31 + (unsigned char) *id++;
	return hues[h % 8];
}

static void _initials_tile(const char* name, const char* id, int x, int y, int s, float a)
{
	char ini[4];
	int n = 0;
	for (const char* p = name; p && *p && n < 2; p++)
		if ((p == name || p[-1] == ' ') && ((*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z')))
			ini[n++] = (*p >= 'a' && *p <= 'z') ? *p - 32 : *p;
	ini[n] = 0;
	nv_fill_round_vgrad(x, y, s, s, s / 4, nv_alpha(_hue(id), a), nv_alpha(0x111827FF, a));
	nv_tx_c(x + s / 2, y + s / 2 - s * 22 / 100, ini, s * 34 / 100, 1, nv_alpha(0xFFFFFFFF, a));
}

/* ===================================================================== */
/*  Sheets: code options, patch view, save details                        */
/* ===================================================================== */

#define SHEET_X 600

static void _sheet(const char* title, const char* subtitle)
{
	float a = nv_screen_t();
	int x = SHEET_X + (int)((1 - a) * 80), y = NV_TOP, w = NV_MAIN_R - x, h = NV_BOTTOM - NV_TOP;

	nv_fill_rect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, nv_alpha(0x00000073, a));
	nv_shadow(x, y, w, h, NV_RADIUS, a);
	nv_fill_round(x, y, w, h, NV_RADIUS, nv_alpha(0x1B2036F5, a));
	nv_stroke_round(x, y, w, h, NV_RADIUS, 2, nv_alpha(NV_GLASS_LINE, a));
	nv_tx_fit(x + 39, y + 27, w - 78, title, NV_PX_H3, 1, nv_alpha(NV_TEXT, a));
	if (subtitle)
		nv_tx_fit(x + 39, y + 78, w - 78, subtitle, NV_PX_SMALL - 1, 0, nv_alpha(NV_MUTED, a));
	nv_fill_rect(x + 39, y + 126, w - 78, 2, nv_alpha(0xFFFFFF14, a));
}

static void DrawOptions(option_entry_t* option, u8 alpha, int y_inc, int selIndex)
{
	option_value_t* optval;
	float a = alpha / 255.0f * nv_screen_t();
	int x = SHEET_X, y = NV_TOP + 150, w = NV_MAIN_R - x, h = NV_BOTTOM - y - 30, rh = 63;
	(void) y_inc;

	if (!option->opts)
		return;

	int count = list_count(option->opts), visible = h / rh;
	float sc = _scroll(1000 + (int)(intptr_t) option % 1000, selIndex, visible, count);

	SDL_Rect clip = { x, y, w, h };
	SDL_RenderSetClipRect(renderer, &clip);
	nv_row_sel(10, x + 24, y + (int)((selIndex - sc) * rh), w - 48, rh - 6, 15, a);
	for (int c = (int) sc; c < count && c <= (int) sc + visible + 1; c++)
	{
		optval = list_get_item(option->opts, c);
		if (optval && optval->name)
			nv_tx_fit(x + 48, y + (int)((c - sc) * rh) + 15, w - 96, optval->name, NV_PX_SMALL + 1, c == selIndex, nv_alpha(NV_TEXT, a));
	}
	SDL_RenderSetClipRect(renderer, NULL);
	_scrollbar(NV_MAIN_R - 18, y, h, (int) sc, visible, count, a);
}

void Draw_CheatsMenu_Options_Ani_Exit(void) { }
void Draw_CheatsMenu_Options_Ani(void)      { nv_screen_enter(); }

void Draw_CheatsMenu_Options(void)
{
	Draw_CheatsMenu_Selection(menu_old_sel[MENU_PATCHES], 0xD0D0D0FF);
	_sheet(selected_centry->name, _("Pick an option"));
	DrawOptions(&selected_centry->options[option_index], 0xFF, 0, menu_sel);
}

int DrawCodes(code_entry_t* code, u8 alpha, int y_inc, int xOff, int selIndex)
{
	float a = alpha / 255.0f * nv_screen_t();
	int x = SHEET_X, y = NV_TOP + 150, w = NV_MAIN_R - x, h = NV_BOTTOM - y - 30, rh = 45;
	(void) y_inc;
	(void) xOff;

	if (!code->name || !code->codes)
		return 0;

	int len = strlen(code->codes), numOfLines = 0;
	for (int c = 0; c < len; c++)
		if (code->codes[c] == '\n') numOfLines++;
	if (len && code->codes[len - 1] != '\n') numOfLines++;
	if (!len || !numOfLines)
		return 0;

	char* split = strdup(code->codes);
	char** lines = calloc(numOfLines, sizeof(char*));
	if (!split || !lines)
	{
		free(split);
		free(lines);
		return 0;
	}

	int n = 0;
	lines[n++] = split;
	for (char* p = split; *p && n < numOfLines; p++)
		if (*p == '\n')
		{
			*p = 0;
			lines[n++] = p + 1;
		}
	for (char* p = lines[n - 1]; *p; p++)
		if (*p == '\n') *p = 0;

	if (code->file && (code->type == PATCH_BSD || code->type == PATCH_GAMEGENIE))
	{
		char buf[300];
		snprintf(buf, sizeof(buf), "%s %s", _("Target file:"), code->file);
		nv_tx_fit(x + 39, NV_BOTTOM - 66, w - 78, buf, NV_PX_TINY, 0, nv_alpha(NV_BLUE, a));
		h -= 54;
	}

	int visible = h / rh;
	float sc = _scroll(2000 + numOfLines, selIndex, visible, numOfLines);

	SDL_Rect clip = { x, y, w, h };
	SDL_RenderSetClipRect(renderer, &clip);
	nv_row_sel(11, x + 24, y + (int)((selIndex - sc) * rh), w - 48, rh - 3, 10, a * 0.8f);
	for (int c = (int) sc; c < n && c <= (int) sc + visible + 1; c++)
		nv_tx_fit(x + 48, y + (int)((c - sc) * rh) + 9, w - 96, lines[c], NV_PX_SMALL - 1, 0, nv_alpha(NV_TEXT2, a));
	SDL_RenderSetClipRect(renderer, NULL);
	_scrollbar(NV_MAIN_R - 18, y, h, (int) sc, visible, numOfLines, a);

	free(lines);
	free(split);
	return numOfLines;
}

void Draw_CheatsMenu_View_Ani_Exit(void) { }
void Draw_CheatsMenu_View_Ani(const char* title) { (void) title; nv_screen_enter(); }

void Draw_CheatsMenu_View(const char* title)
{
	Draw_CheatsMenu_Selection(menu_old_sel[MENU_PATCHES], 0xD0D0D0FF);
	_sheet(title, selected_centry->name);
	DrawCodes(selected_centry, 0xFF, 0, 0, menu_sel);
}

/* ===================================================================== */
/*  Save options (patches) of one save                                    */
/* ===================================================================== */

static void _list_shell(int section, const char* title, const char* subtitle, int lw, float a, int dy)
{
	nv_shell(section);
	nv_glass(NV_MAIN_X, NV_TOP + dy, lw, NV_BOTTOM - NV_TOP, NV_RADIUS, a);
	nv_tx_fit(NV_MAIN_X + 33, NV_TOP + dy + 27, lw - 66, title, NV_PX_H2, 1, nv_alpha(NV_TEXT, a));
	if (subtitle)
		nv_tx_fit(NV_MAIN_X + 33, NV_TOP + dy + 84, lw - 66, subtitle, NV_PX_TINY, 0, nv_alpha(NV_MUTED, a));
}

static void DrawCheatsList(int selIndex, save_entry_t* game, float a, int dy)
{
	list_node_t* node;
	code_entry_t* code;
	option_value_t* optval;
	int lw = 1140, x = NV_MAIN_X, y = NV_TOP + dy + 132, h = NV_BOTTOM - y - 78, rh = 69;
	int count = list_count(game->codes), visible = h / rh;
	char buf[300];

	float sc = _scroll(3000 + count, selIndex, visible, count);

	SDL_Rect clip = { x, y, lw, h };
	SDL_RenderSetClipRect(renderer, &clip);
	nv_row_sel(12, x + 15, y + (int)((selIndex - sc) * rh), lw - 30, rh - 6, 16, a);

	int first = (int) sc, i = 0;
	for (node = list_head(game->codes); (code = list_get(node)); node = list_next(node), i++)
	{
		if (i < first) continue;
		if (i > first + visible + 1) break;

		int ry = y + (int)((i - sc) * rh);
		int indent = (code->flags & APOLLO_CODE_FLAG_CHILD) ? 36 : 0;
		int is_group = (code->flags & APOLLO_CODE_FLAG_PARENT);

		if (code->activated)
		{
			nv_fill_circle(x + 54 + indent, ry + (rh - 6) / 2, 15, nv_alpha(NV_GREEN, a));
			nv_icon(NVI_CHECK, x + 54 + indent - 11, ry + (rh - 6) / 2 - 11, 22, nv_alpha(0xFFFFFFFF, a));
		}
		else
			nv_fill_circle(x + 54 + indent, ry + (rh - 6) / 2, is_group ? 6 : 5, nv_alpha(is_group ? NV_MUTED : 0xFFFFFF40, a));

		snprintf(buf, sizeof(buf), "%s", code->name ? code->name : "");
		int tx = x + 90 + indent;
		if (code->flags & APOLLO_CODE_FLAG_ALERT)
		{
			nv_icon(NVI_INFO, tx, ry + 18, 26, nv_alpha(NV_WARN, a));
			tx += 36;
		}

		int end = tx;
		if (is_group)
			end = nv_tx(tx, ry + 17, buf, NV_PX_SMALL, 1, nv_alpha(NV_MUTED, a));
		else
		{
			nv_tx_fit(tx, ry + 17, lw - (tx - x) - 60, buf, NV_PX_SMALL + 2, i == selIndex, nv_alpha(NV_TEXT, a));
			end = tx + nv_tx_w(buf, NV_PX_SMALL + 2, i == selIndex);
		}

		/* chosen option values */
		if (code->activated && code->options_count > 0 && code->options)
		{
			char opt[200] = "";
			for (int od = 0; od < code->options_count; od++)
			{
				optval = list_get_item(code->options[od].opts, code->options[od].sel);
				if (code->options[od].sel >= 0 && optval && optval->name)
					snprintf(opt + strlen(opt), sizeof(opt) - strlen(opt), "%s%s", od ? ", " : "", optval->name);
			}
			if (opt[0] && end + 30 < x + lw - 120)
				nv_badge(end + 18, ry + 15, opt, NV_BLUE, 0x9EC1FF1F, a);
		}
	}
	SDL_RenderSetClipRect(renderer, NULL);
	_scrollbar(x + lw - 18, y, h, first, visible, count, a);
}

void Draw_CheatsMenu_Selection_Ani(void) { nv_screen_enter(); }

void Draw_CheatsMenu_Selection(int menuSel, u32 rgba)
{
	float a = nv_screen_t();
	int dy = nv_screen_dy();
	char buf[200];
	int lw = 1140;

	_list_shell(nv_section_for_menu(MENU_PATCHES), selected_entry->name, NULL, lw, a, dy);
	snprintf(buf, sizeof(buf), "%s%s%s", selected_entry->title_id ? selected_entry->title_id : "",
		selected_entry->dir_name && selected_entry->dir_name[0] ? " \xC2\xB7 " : "", selected_entry->dir_name ? selected_entry->dir_name : "");
	nv_tx_fit(NV_MAIN_X + 33, NV_TOP + dy + 84, lw - 66, buf, NV_PX_TINY, 0, nv_alpha(NV_MUTED, a));

	DrawCheatsList(menuSel, selected_entry, a, dy);

	/* inspector */
	int x = NV_MAIN_X + lw + 24, w = NV_MAIN_R - x, y = NV_TOP + dy, h = NV_BOTTOM - NV_TOP;
	nv_glass(x, y, w, h, NV_RADIUS, a);

	int s = w - 66 > 330 ? 330 : w - 66;
	if (menu_textures[icon_png_file_index].size && menu_textures[icon_png_file_index].texture)
	{
		int iw = menu_textures[icon_png_file_index].width, ih = menu_textures[icon_png_file_index].height;
		int dw = s, dh = ih * s / (iw ? iw : 1);
		if (dh > 260) { dh = 260; dw = iw * 260 / (ih ? ih : 1); }
		nv_shadow(x + (w - dw) / 2, y + 33, dw, dh, 24, a);
		DrawTexture(&menu_textures[icon_png_file_index], x + (w - dw) / 2, y + 33, 0, dw, dh, nv_alpha(0xFFFFFFFF, a));
	}
	else
		_initials_tile(selected_entry->name, selected_entry->title_id, x + (w - 180) / 2, y + 60, 180, a);

	int ty = y + 330;
	nv_tx_wrap(x + 33, ty, w - 66, selected_entry->name, NV_PX_BODY, 1, nv_alpha(NV_TEXT, a), 33, 2);

	const char* kind = (selected_entry->flags & SAVE_FLAG_ONLINE) ? _("Community save") :
		(selected_entry->flags & SAVE_FLAG_HDD) ? _("Save on this PS4") :
		(selected_entry->type == FILE_TYPE_TRP) ? _("Trophy set") : _("Save on USB");
	int bx = x + 33;
	bx += nv_badge(bx, ty + 84, kind, NV_TEXT2, 0xFFFFFF1A, a) + 9;
	if (selected_entry->flags & SAVE_FLAG_LOCKED)
		bx += nv_badge(bx, ty + 84, _("Locked"), NV_DANGER_TEXT, 0xFF6B7A2E, a) + 9;
	if (selected_entry->flags & SAVE_FLAG_OWNER)
		nv_badge(bx, ty + 84, _("Yours"), NV_OK_TEXT, 0x34C7592E, a);

	nv_tx_wrap(x + 33, ty + 150, w - 66, (selected_entry->flags & SAVE_FLAG_ONLINE)
		? _("Pick a save and press \x10. Your current save is backed up to USB first and you are asked before it is replaced.")
		: _("Pick what to do and press \x10. Options marked with a dot ask for a value first. Changes are backed up when possible."),
		NV_PX_TINY, 0, nv_alpha(NV_MUTED, a), 28, 6);

	(void) rgba;
}

/* ===================================================================== */
/*  Save lists (This PS4, USB, Online, Trophies, Tools, memory cards)     */
/* ===================================================================== */

static const char* _list_title(int id)
{
	switch (id)
	{
	case MENU_HDD_SAVES:    return _("Saves on this PS4");
	case MENU_USB_SAVES:    return _("Saves on USB");
	case MENU_ONLINE_DB:    return _("Online saves");
	case MENU_TROPHIES:     return _("Trophies");
	case MENU_USER_BACKUP:  return _("Save tools");
	case MENU_PS1VMC_SAVES: return _("PS1 memory card");
	case MENU_PS2VMC_SAVES: return _("PS2 memory card");
	case MENU_DCVMC_SAVES:  return _("Dreamcast memory card");
	}
	return _("Saves");
}

static int _is_saves_tab(int id)
{
	return id == MENU_HDD_SAVES || id == MENU_USB_SAVES || id == MENU_USER_BACKUP;
}

void Draw_UserCheatsMenu_Ani(save_list_t* list) { (void) list; nv_screen_enter(); }

void Draw_UserCheatsMenu(save_list_t* list, int menuSel, u8 alpha)
{
	float a = nv_screen_t() * alpha / 255.0f;
	int dy = nv_screen_dy();
	char buf[200];
	int lw = 1140, count = list_count(list->list);
	(void) alpha;

	nv_shell(nv_section_for_menu(list->id));
	int x = NV_MAIN_X, y = NV_TOP + dy;
	nv_glass(x, y, lw, NV_BOTTOM - NV_TOP, NV_RADIUS, a);
	nv_tx(x + 33, y + 27, _list_title(list->id), NV_PX_H2, 1, nv_alpha(NV_TEXT, a));

	int ly = y + 132;
	if (_is_saves_tab(list->id))
	{
		static const char* tabs[3];
		tabs[0] = _("This PS4"); tabs[1] = _("USB"); tabs[2] = _("Tools");
		int t = list->id == MENU_HDD_SAVES ? 0 : list->id == MENU_USB_SAVES ? 1 : 2;
		int tw = nv_tabs(x + lw - 33 - 520, y + 24, tabs, 3, t, 0, a);
		(void) tw;
		nv_tx_r(x + lw - 33, y + 96, "L1 / R1", NV_PX_TINY - 1, 0, nv_alpha(NV_FAINT, a));
	}

	if (list->id == MENU_ONLINE_DB && online_filter_name(apollo_config.online_filter))
		snprintf(buf, sizeof(buf), "%d %s \xC2\xB7 %s \xC2\xB7 TOUCH %s", count, _("games"), online_filter_name(apollo_config.online_filter), _("filter"));
	else if (list->id == MENU_ONLINE_DB)
		snprintf(buf, sizeof(buf), "%d %s \xC2\xB7 TOUCH %s", count, _("games"), _("filter"));
	else
		snprintf(buf, sizeof(buf), "%d %s", count, _("items"));
	nv_tx(x + 33, y + 84, buf, NV_PX_TINY, 0, nv_alpha(NV_MUTED, a));

	int h = NV_BOTTOM - ly - 78, rh = 87, visible = h / rh;
	float sc = _scroll(list->id, menuSel, visible, count);

	SDL_Rect clip = { x, ly, lw, h };
	SDL_RenderSetClipRect(renderer, &clip);
	if (count)
		nv_row_sel(13, x + 15, ly + (int)((menuSel - sc) * rh), lw - 30, rh - 6, 18, a);

	list_node_t* node;
	save_entry_t* item;
	save_entry_t* selected = NULL;
	int i = 0, first = (int) sc;
	for (node = list_head(list->list); (item = list_get(node)); node = list_next(node), i++)
	{
		if (i == menuSel) selected = item;
		if (i < first || i > first + visible + 1) continue;

		int ry = ly + (int)((i - sc) * rh);
		if (item->type == FILE_TYPE_MENU)
			nv_tile(NVI_SETTINGS, x + 30, ry + 12, 60, 0xC3CAD6FF, 0x6B7280FF, a);
		else if (item->type == FILE_TYPE_TRP)
			nv_tile(NVI_TROPHIES, x + 30, ry + 12, 60, 0xFFD966FF, 0xE5A000FF, a);
		else
			_initials_tile(item->name, item->title_id, x + 30, ry + 12, 60, a);

		if (item->flags & SAVE_FLAG_SELECTED)
		{
			nv_fill_circle(x + 30 + 60, ry + 14, 13, nv_alpha(NV_WARN, a));
			nv_icon(NVI_CHECK, x + 30 + 60 - 9, ry + 14 - 9, 18, nv_alpha(NV_INK, a));
		}

		nv_tx_fit(x + 111, ry + 13, lw - 111 - 300, item->name ? item->name : "", NV_PX_SMALL + 2, 1, nv_alpha(NV_TEXT, a));
		if (item->type != FILE_TYPE_MENU)
		{
			snprintf(buf, sizeof(buf), "%s%s%s", item->title_id ? item->title_id : "",
				item->dir_name && item->dir_name[0] && strcmp(item->dir_name, item->title_id ? item->title_id : "") ? " \xC2\xB7 " : "",
				item->dir_name && strcmp(item->dir_name, item->title_id ? item->title_id : "") ? item->dir_name : "");
			nv_tx_fit(x + 111, ry + 49, lw - 111 - 300, buf, NV_PX_CAPS + 1, 0, nv_alpha(NV_MUTED, a));
		}

		/* tags */
		int bx = x + lw - 39;
		const char* plat = (item->flags & SAVE_FLAG_PS4) ? "PS4" : (item->flags & SAVE_FLAG_PS2) ? "PS2" :
			(item->flags & SAVE_FLAG_PS1) ? "PS1" : (item->flags & SAVE_FLAG_DC) ? "DC" : NULL;
		if (item->flags & SAVE_FLAG_LOCKED)
		{
			bx -= nv_tx_w(_("Locked"), NV_PX_CAPS + 1, 1) + 30;
			nv_badge(bx, ry + 24, _("Locked"), NV_DANGER_TEXT, 0xFF6B7A2E, a);
			bx -= 9;
		}
		if (item->flags & SAVE_FLAG_OWNER)
		{
			bx -= nv_tx_w(_("Yours"), NV_PX_CAPS + 1, 1) + 30;
			nv_badge(bx, ry + 24, _("Yours"), NV_OK_TEXT, 0x34C7592E, a);
			bx -= 9;
		}
		if (plat && item->type != FILE_TYPE_MENU)
		{
			bx -= nv_tx_w(plat, NV_PX_CAPS + 1, 1) + 30;
			nv_badge(bx, ry + 24, plat, NV_TEXT2, 0xFFFFFF1A, a);
		}
	}
	SDL_RenderSetClipRect(renderer, NULL);
	_scrollbar(x + lw - 18, ly, h, first, visible, count, a);

	/* inspector */
	int ix = x + lw + 24, iw = NV_MAIN_R - ix;
	nv_glass(ix, y, iw, NV_BOTTOM - NV_TOP, NV_RADIUS, a);
	if (!selected)
	{
		nv_empty(ix + iw / 2, y + 400, NVI_SAVES, _("Nothing here"), _("Press \x11 to look again."), a);
		return;
	}

	if (selected->type == FILE_TYPE_MENU)
		nv_tile(NVI_SETTINGS, ix + (iw - 180) / 2, y + 60, 180, 0xC3CAD6FF, 0x6B7280FF, a);
	else if (selected->type == FILE_TYPE_TRP)
		nv_tile(NVI_TROPHIES, ix + (iw - 180) / 2, y + 60, 180, 0xFFD966FF, 0xE5A000FF, a);
	else
		_initials_tile(selected->name, selected->title_id, ix + (iw - 180) / 2, y + 60, 180, a);

	int ty = y + 276;
	int lines = nv_tx_wrap(ix + 33, ty, iw - 66, selected->name ? selected->name : "", NV_PX_BODY, 1, nv_alpha(NV_TEXT, a), 33, 3);
	ty += lines * 33 + 12;
	if (selected->title_id && selected->type != FILE_TYPE_MENU)
	{
		nv_tx_fit(ix + 33, ty, iw - 66, selected->title_id, NV_PX_SMALL - 1, 0, nv_alpha(NV_MUTED, a));
		ty += 36;
	}

	const char* help;
	if (selected->type == FILE_TYPE_MENU)
		help = _("A tool that works on many saves at once. Press \x10 to open it.");
	else if (list->id == MENU_ONLINE_DB)
		help = _("Community saves shared on the Apollo database. Press \x10 to see them.");
	else if (list->id == MENU_TROPHIES)
		help = _("Back up, unlock or lock trophies of this set. Press \x10 to open it.");
	else if (selected->flags & SAVE_FLAG_LOCKED)
		help = _("This save is locked to another account. Open it and choose Resign to make it yours.");
	else
		help = _("Press \x10 to copy, resign, unlock, export or patch this save. \x12 shows its details.");
	nv_tx_wrap(ix + 33, ty + 12, iw - 66, help, NV_PX_TINY, 0, nv_alpha(NV_TEXT2, a), 28, 6);

	if (_is_saves_tab(list->id) || list->id == MENU_TROPHIES)
		nv_tx_wrap(ix + 33, NV_BOTTOM - 150, iw - 66, _("TOUCH selects several saves for the bulk tools. \x11 reloads the list."),
			NV_PX_TINY - 1, 0, nv_alpha(NV_FAINT, a), 26, 3);
}
