/*
 * Nova Vault - Settings (approved board K): categories on the left, the
 * options of the selected category on the right. Every Apollo option plus
 * the Nova ones. Input stays in menu_main.c (doOptionsMenu).
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <unistd.h>
#include <string.h>
#include <stdio.h>
#include <mini18n.h>

#include "saves.h"
#include "menu.h"
#include "settings.h"
#include "nova.h"
#include "orbisPad.h"

static const struct { const char* name; int icon; uint32_t c1, c2; } cats[] = {
	{ "General",          NVI_SETTINGS, 0xC3CAD6FF, 0x6B7280FF },
	{ "Saves & account",  NVI_SAVES,    0x43E3C8FF, 0x0E9F9AFF },
	{ "Media",            NVI_VIDEO,    0xFF7A93FF, 0xE0245EFF },
	{ "Network & Share",  NVI_SHARE,    0x5BE38FFF, 0x18A957FF },
	{ "Online databases", NVI_ONLINE,   0x8C9BFFFF, 0x4253E6FF },
	{ "Advanced",         NVI_SYSTEM,   0x9AA6BCFF, 0x4A5568FF },
	{ "About",            NVI_INFO,     0xB48CFFFF, 0x6A3CFFFF },
};
#define CAT_COUNT ((int)(sizeof(cats) / sizeof(cats[0])))

static int _cat_of(int idx)
{
	int c = 0;
	for (int i = 0; i <= idx && menu_options[i].name; i++)
		if (menu_options[i].spacer)
			c = menu_options[i].spacer - 1;
	return c;
}

static int _cat_first(int cat)
{
	for (int i = 0; menu_options[i].name; i++)
		if (menu_options[i].spacer == cat + 1)
			return i;
	return 0;
}

/* L1 / R1 jump between categories */
int nv_settings_jump(int sel, int dir)
{
	int c = _cat_of(sel) + dir;
	if (c < 0) c = CAT_COUNT - 1;
	if (c >= CAT_COUNT) c = 0;
	return _cat_first(c);
}

void Draw_OptionsMenu_Ani(void)
{
	nv_screen_enter();
}

extern int nv_settings_focus;

void Draw_OptionsMenu(void)
{
	static int last_cat = -1;
	float a = nv_screen_t();
	int dy = nv_screen_dy();
	char buf[160];
	int cur = _cat_of(menu_sel);
	if (cur != last_cat)
	{
		last_cat = cur;
		nv_list_enter();
	}

	nv_shell(SEC_SETTINGS);

	/* categories */
	int x = NV_MAIN_X, y = NV_TOP + dy, w = 450, h = NV_BOTTOM - NV_TOP;
	nv_glass(x, y, w, h, NV_RADIUS, a);
	nv_tx(x + 30, y + 27, _("Settings"), NV_PX_H2, 1, nv_alpha(NV_TEXT, a));
	int ry = y + 120, rh = 75;
	if (nv_settings_focus == 0)
		nv_row_sel(15, x + 15, ry + cur * rh, w - 30, rh - 6, 18, a);
	else
		nv_fill_round(x + 15, ry + cur * rh, w - 30, rh - 6, 18, nv_alpha(0xFFFFFF14, a));
	for (int i = 0; i < CAT_COUNT; i++)
	{
		int ts = (i == cur && nv_settings_focus == 0) ? 52 : 48;
		nv_tile(cats[i].icon, x + 30 - (ts - 48) / 2, ry + i * rh + 10 - (ts - 48) / 2, ts, cats[i].c1, cats[i].c2, a);
		nv_tx(x + 96, ry + i * rh + 20, _(cats[i].name), NV_PX_SMALL + 1, i == cur, nv_alpha(i == cur ? 0xFFFFFFFF : NV_TEXT2, a));
	}
	nv_tx(x + 30, y + h - 54, "L1 / R1  " "\xC2\xB7" "  category", NV_PX_TINY - 1, 0, nv_alpha(NV_FAINT, a));

	/* options of the category */
	int px = x + w + 24, pw = NV_MAIN_R - px;
	nv_glass(px, y, pw, h, NV_RADIUS, a);
	nv_tx(px + 39, y + 27, _(cats[cur].name), NV_PX_H3 + 2, 1, nv_alpha(NV_TEXT, a));

	int oy = y + 120, oh = 105, n = 0;
	for (int i = _cat_first(cur); menu_options[i].name && _cat_of(i) == cur; i++, n++)
	{
		float st = nv_stagger(n);
		int yy = oy + n * oh + (int)((1 - st) * 24);
		int on = (i == menu_sel) && nv_settings_focus == 1;
		a = nv_screen_t() * st;

		nv_fill_round(px + 24, yy, pw - 48, oh - 12, 21, nv_alpha(NV_ROW, a));
		if (on)
			nv_row_sel(14, px + 24, oy + n * oh, pw - 48, oh - 12, 21, a);

		nv_tx(px + 54, yy + 15, menu_options[i].name, NV_PX_BODY - 1, 1, nv_alpha(NV_TEXT, a));
		if (menu_options[i].help)
			nv_tx_fit(px + 54, yy + 53, pw - 560, _(menu_options[i].help), NV_PX_TINY - 1, 0, nv_alpha(NV_MUTED, a));

		int rx = px + pw - 54;
		switch (menu_options[i].type)
		{
		case APP_OPTION_BOOL:
			nv_switch(rx - 69, yy + (oh - 12 - 42) / 2, *menu_options[i].value == 1, a);
			break;

		case APP_OPTION_LIST:
			snprintf(buf, sizeof(buf), "%s", menu_options[i].options[*menu_options[i].value]);
			nv_icon(NVI_CHEVRON, rx - 27, yy + 30, 27, nv_alpha(NV_MUTED, a));
			nv_tx_r(rx - 36, yy + 29, buf, NV_PX_SMALL, 1, nv_alpha(on ? 0xFFFFFFFF : NV_TEXT2, a));
			nv_icon(NVI_BACK, rx - 36 - nv_tx_w(buf, NV_PX_SMALL, 1) - 36, yy + 30, 27, nv_alpha(NV_MUTED, a));
			break;

		case APP_OPTION_INC:
			snprintf(buf, sizeof(buf), "%d", *menu_options[i].value);
			nv_tx_r(rx, yy + 29, buf, NV_PX_SMALL, 1, nv_alpha(NV_TEXT2, a));
			break;

		case APP_OPTION_CALL:
			if (menu_options[i].callback && menu_options[i].type == APP_OPTION_CALL)
			{
				const char* v = NULL;
				if (!strcmp(menu_options[i].name, _("FTP port"))) { snprintf(buf, sizeof(buf), "%d", nv_cfg.ftp_port); v = buf; }
				else if (!strcmp(menu_options[i].name, _("Browser sharing port"))) { snprintf(buf, sizeof(buf), "%d", nv_cfg.web_port); v = buf; }
				if (v) nv_tx_r(rx - 40, yy + 29, v, NV_PX_SMALL, 1, nv_alpha(NV_TEXT2, a));
			}
			nv_icon(NVI_CHEVRON, rx - 27, yy + 30, 27, nv_alpha(NV_MUTED, a));
			break;

		default:
			break;
		}
	}

	a = nv_screen_t();
	if (cur == CAT_COUNT - 1)
	{
		int ty = oy + n * oh + 30;
		nv_tx(px + 54, ty, "Nova Vault " APOLLO_VERSION, NV_PX_BODY, 1, nv_alpha(NV_TEXT, a));
		nv_tx_wrap(px + 54, ty + 42, pw - 108,
			_("Save engine: Apollo Save Tool by Bucanero (GPL-3.0). Cheats: GoldHEN cheat repository. Video player: Orbis Mozi by goph-R (MIT) with FFmpeg. Font: Inter (OFL). Nova Vault is free software under GPL-3.0."),
			NV_PX_TINY, 0, nv_alpha(NV_MUTED, a), 28, 5);
	}

	if (nv_settings_focus == 0)
		nv_hints(px + 39, NV_BOTTOM - 48, "\x10 Open    \xE2\x86\x91 \xE2\x86\x93 Category    \x13 Home", 1.0f);
	else
		nv_hints(px + 39, NV_BOTTOM - 48, "\x10 Change    \xE2\x86\x90 \xE2\x86\x92 Value    L1 / R1 Category    \x13 Categories", 1.0f);
}
