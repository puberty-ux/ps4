/*
 * Nova Vault - Share (approved board J) and System (approved board L).
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <mini18n.h>
#include <orbis/libkernel.h>
#include <orbis/UserService.h>

#include "saves.h"
#include "menu.h"
#include "settings.h"
#include "common.h"
#include "util.h"
#include "orbisPad.h"
#include "nova.h"

/* ===================================================================== */
/*  Share                                                                 */
/* ===================================================================== */

static int sh_sel = 0;          /* 0 browser, 1 ftp, 2 remote play */
static int sh_guide = 0;
static int sh_consent = 0;

static int _consent(void)
{
	if (sh_consent)
		return 1;
	sh_consent = show_dialog(DIALOG_TYPE_YESNO, "%s\n\n%s", _("Turn on sharing?"),
		_("While it is on, anyone on your Wi-Fi can open, change and delete files on this PS4. It turns itself off after 15 idle minutes. Don't use it on public Wi-Fi."));
	return sh_consent;
}

static void _card_head(int x, int y, int w, int icon, uint32_t c1, uint32_t c2, const char* title, const char* sub, int sw, int on, float a)
{
	nv_tile(icon, x + 30, y + 30, 66, c1, c2, a);
	nv_tx(x + 120, y + 32, title, NV_PX_BODY + 2, 1, nv_alpha(NV_TEXT, a));
	nv_tx_fit(x + 120, y + 70, w - 260, sub, NV_PX_TINY, 0, nv_alpha(NV_MUTED, a));
	if (sw)
		nv_switch(x + w - 30 - 69, y + 42, on, a);
}

static void _draw_guide(void)
{
	char buf[200];
	int w = 1100, h = 760, x = (SCREEN_WIDTH - w) / 2, y = (SCREEN_HEIGHT - h) / 2 + 20;

	nv_fill_rect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, 0x00000080);
	nv_shadow(x, y, w, h, NV_RADIUS, 1.0f);
	nv_fill_round(x, y, w, h, NV_RADIUS, 0x1E2338F8);
	nv_stroke_round(x, y, w, h, NV_RADIUS, 2, NV_GLASS_LINE);

	nv_tile(NVI_MONITOR, x + 40, y + 40, 72, 0x8C9BFFFF, 0x4253E6FF, 1.0f);
	nv_tx(x + 136, y + 44, _("Show your PS4 screen on a PC or phone"), NV_PX_H3, 1, NV_TEXT);
	nv_tx(x + 136, y + 92, _("Uses Sony's Remote Play with the free chiaki-ng app"), NV_PX_SMALL, 0, NV_MUTED);

	const char* steps[5];
	steps[0] = _("On the PS4: Settings > Remote Play Connection Settings > turn on Enable Remote Play.");
	steps[1] = _("Install chiaki-ng on your PC, Mac, Android phone or Steam Deck (chiaki-ng.github.io).");
	snprintf(buf, sizeof(buf), "%s %s", _("In chiaki-ng, add a console with this address:"), nv_local_ip());
	steps[2] = buf;
	steps[3] = _("PS4: Settings > Remote Play Connection Settings > Add Device shows a code. Type it in chiaki-ng.");
	steps[4] = _("Start streaming. Your PS4 controller or the phone screen controls the game.");

	int sy = y + 170;
	for (int i = 0; i < 5; i++)
	{
		char n[4];
		snprintf(n, sizeof(n), "%d", i + 1);
		nv_fill_circle(x + 70, sy + i * 100 + 22, 24, 0xFFFFFF1F);
		nv_tx_c(x + 70, sy + i * 100 + 8, n, NV_PX_SMALL, 1, NV_TEXT);
		nv_tx_wrap(x + 120, sy + i * 100, w - 170, steps[i], NV_PX_BODY - 1, 0, i == 2 ? NV_BLUE : NV_TEXT2, 32, 2);
	}

	nv_tx_wrap(x + 40, y + h - 90, w - 80, _("Homebrew apps can't record the screen themselves, so this is the reliable way. If your PS4 is jailbroken, GoldHEN's Remote Play fix may be needed for PSN-less consoles."),
		NV_PX_TINY, 0, NV_FAINT, 27, 2);
	nv_hints(x + w - 200, y + 44, "\x13 Close", 1.0f);
}

void nv_menu_share(void)
{
	char buf[200];

	if (sh_guide)
	{
		if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE) || orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS))
			sh_guide = 0;
	}
	else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_UP) || orbisPadGetButtonHold(ORBIS_PAD_BUTTON_LEFT))
		sh_sel = sh_sel == 0 ? 0 : (sh_sel == 2 ? 1 : 0);
	else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_DOWN))
		sh_sel = sh_sel < 2 ? sh_sel + 1 : 2;
	else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_RIGHT))
		sh_sel = sh_sel == 0 ? 1 : sh_sel;
	else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE))
	{
		nv_set_menu(MENU_MAIN_SCREEN);
		return;
	}
	else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS))
	{
		if (sh_sel == 0)
		{
			if (nv_web_running()) nv_web_stop();
			else if (_consent() && !nv_web_start(nv_cfg.web_port))
				show_message("%s %d.\n%s", _("Sharing could not start on port"), nv_cfg.web_port, _("Pick another port in Settings > Network & Share."));
		}
		else if (sh_sel == 1)
		{
			if (nv_ftp_running()) nv_ftp_stop();
			else if (_consent() && !nv_ftp_start(nv_cfg.ftp_port))
				show_message("%s %d.\n%s", _("FTP could not start on port"), nv_cfg.ftp_port, _("Pick another port in Settings > Network & Share."));
		}
		else
			sh_guide = 1;
	}

	float a = nv_screen_t();
	int dy = nv_screen_dy();
	nv_shell(SEC_SHARE);

	int x = NV_MAIN_X, y = NV_TOP + dy;
	nv_tx(x + 6, y + 6, _("Share"), NV_PX_H1, 1, nv_alpha(NV_TEXT, a));
	nv_tx(x + 6, y + 72, _("Reach your PS4 from a phone or PC on the same Wi-Fi."), NV_PX_SMALL + 1, 0, nv_alpha(NV_MUTED, a));

	/* browser card */
	int cy = y + 132, cw = 1020, ch = NV_BOTTOM - cy - (dy ? 0 : 0);
	nv_glass(x, cy, cw, ch, NV_RADIUS, a);
	if (sh_sel == 0)
		nv_stroke_round(x - 5, cy - 5, cw + 10, ch + 10, NV_RADIUS + 5, 4, nv_alpha(0xFFFFFFB0, a));
	_card_head(x, cy, cw, NVI_PHONE, 0x5BE38FFF, 0x18A957FF, _("Phone & PC browser"), _("No app needed, just open the address"), 1, nv_web_running(), a);

	int by = cy + 132;
	nv_fill_round(x + 30, by, cw - 60, 200, 24, nv_alpha(0x00000040, a));
	if (nv_web_running())
	{
		nv_tx(x + 60, by + 30, _("On your phone or PC, open:"), NV_PX_SMALL, 0, nv_alpha(NV_MUTED, a));
		snprintf(buf, sizeof(buf), "http://%s:%d", nv_local_ip(), nv_web_port());
		nv_tx(x + 60, by + 84, buf, NV_PX_H1, 1, nv_alpha(NV_BLUE, a));
	}
	else
	{
		nv_tx(x + 60, by + 44, _("Off"), NV_PX_H2, 1, nv_alpha(NV_TEXT, a));
		nv_tx(x + 60, by + 112, _("Press \x10 to turn it on. You'll see the address to open here."), NV_PX_SMALL, 0, nv_alpha(NV_MUTED, a));
	}

	const char* feats[6] = { _("Browse every folder"), _("Download saves & cheats"), _("Watch videos"), _("Play music"), _("Upload files"), _("Make folders") };
	int fx = x + 30, fy = by + 230;
	for (int i = 0; i < 6; i++)
	{
		int fw = nv_tx_w(feats[i], NV_PX_TINY, 1) + 66;
		if (fx + fw > x + cw - 30) { fx = x + 30; fy += 60; }
		nv_fill_round(fx, fy, fw, 48, 15, nv_alpha(0xFFFFFF12, a));
		nv_icon(NVI_CHECK, fx + 15, fy + 12, 24, nv_alpha(NV_OK, a));
		nv_tx(fx + 48, fy + 12, feats[i], NV_PX_TINY, 1, nv_alpha(NV_TEXT2, a));
		fx += fw + 12;
	}

	int ly = fy + 90;
	nv_caps(x + 30, ly, _("CONNECTED NOW"), a);
	if (nv_web_running())
	{
		snprintf(buf, sizeof(buf), "%d %s \xC2\xB7 %s", nv_web_clients(), nv_web_clients() == 1 ? _("device") : _("devices"), nv_web_last_event());
		nv_tx_fit(x + 30, ly + 36, cw - 60, buf, NV_PX_SMALL, 0, nv_alpha(NV_TEXT2, a));
		snprintf(buf, sizeof(buf), "%s %d %s", _("Turns off after"), nv_web_minutes_left(), _("idle minutes"));
		nv_tx(x + 30, ly + 72, buf, NV_PX_TINY, 0, nv_alpha(NV_FAINT, a));
	}
	else
		nv_tx(x + 30, ly + 36, _("Nobody - sharing is off"), NV_PX_SMALL, 0, nv_alpha(NV_FAINT, a));

	/* FTP card */
	int rx = x + cw + 24, rw = NV_MAIN_R - rx, rh = 390;
	nv_glass(rx, cy, rw, rh, NV_RADIUS, a);
	if (sh_sel == 1)
		nv_stroke_round(rx - 5, cy - 5, rw + 10, rh + 10, NV_RADIUS + 5, 4, nv_alpha(0xFFFFFFB0, a));
	_card_head(rx, cy, rw, NVI_DRIVE, 0x6CC6FFFF, 0x2D7FF9FF, _("FTP \xC2\xB7 full access"), _("Every file on the PS4, for PC apps"), 1, nv_ftp_running(), a);
	snprintf(buf, sizeof(buf), "ftp://%s:%d", nv_local_ip(), nv_cfg.ftp_port);
	nv_tx_fit(rx + 30, cy + 140, rw - 60, buf, NV_PX_BODY + 2, 1, nv_alpha(nv_ftp_running() ? NV_BLUE : NV_FAINT, a));
	nv_tx_wrap(rx + 30, cy + 196, rw - 60, _("FileZilla, Windows Explorer, macOS Finder or the iPhone Files app. Any name and password works. Turns off after 15 idle minutes."),
		NV_PX_TINY, 0, nv_alpha(NV_MUTED, a), 28, 4);
	if (nv_ftp_running())
	{
		snprintf(buf, sizeof(buf), "%d %s \xC2\xB7 %s", nv_ftp_clients(), _("connected"), nv_ftp_last_event());
		nv_tx_fit(rx + 30, cy + rh - 54, rw - 60, buf, NV_PX_TINY, 0, nv_alpha(NV_OK_TEXT, a));
	}

	/* live screen card */
	int ly2 = cy + rh + 24, lh2 = NV_BOTTOM - ly2;
	nv_glass(rx, ly2, rw, lh2, NV_RADIUS, a);
	if (sh_sel == 2)
		nv_stroke_round(rx - 5, ly2 - 5, rw + 10, lh2 + 10, NV_RADIUS + 5, 4, nv_alpha(0xFFFFFFB0, a));
	_card_head(rx, ly2, rw, NVI_MONITOR, 0x8C9BFFFF, 0x4253E6FF, _("Live PS4 screen"), _("Stream to a PC or phone with Remote Play"), 0, 0, a);
	nv_tx_wrap(rx + 30, ly2 + 132, rw - 60, _("Homebrew can't record the screen, so this uses Sony's Remote Play with the free chiaki-ng app. Nova walks you through it."),
		NV_PX_TINY, 0, nv_alpha(NV_MUTED, a), 28, 4);
	nv_button(rx + 30, ly2 + lh2 - 90, _("Set up Remote Play"), NVI_MONITOR, sh_sel == 2, a);

	if (sh_guide)
		_draw_guide();
}

/* ===================================================================== */
/*  System                                                                */
/* ===================================================================== */

static int sy_focus = 0;        /* 0 console buttons, 1 fan mode, 2 fan threshold */
static int sy_btn = 0;

static void _gauge(int x, int y, int w, int h, const char* name, const char* value, float frac, uint32_t color, const char* note, float a)
{
	nv_glass(x, y, w, h, 30, a);
	nv_tx(x + 27, y + 24, name, NV_PX_SMALL - 1, 0, nv_alpha(NV_MUTED, a));
	int r = 78, cx = x + 27 + r, cy = y + 84 + r;
	nv_ring(cx, cy, r, 15, frac, color, a);
	nv_tx_c(cx, cy - 26, value, NV_PX_H3 + 2, 1, nv_alpha(NV_TEXT, a));
	nv_tx_wrap(x + 27 + r * 2 + 30, y + 120, w - (27 + r * 2 + 30) - 24, note, NV_PX_TINY, 0, nv_alpha(NV_MUTED, a), 28, 4);
}

void nv_menu_system(void)
{
	static uint32_t last = 0;
	static int cpu = -1, soc = -1, free_mb = -1, usb_mb = -1;
	static uint64_t total = 0, usb_total = 0;
	char buf[200], v[32];
	int fan = nv_fan_supported();
	int mode = nv_fan_mode(), thr = nv_fan_get_threshold();

	if (!last || SDL_GetTicks() - last > 1000)
	{
		last = SDL_GetTicks();
		cpu = nv_cpu_temp();
		soc = nv_soc_temp();
		free_mb = nv_free_space_mb("/user", &total);
		usb_mb = (dir_exists(USB0_PATH) == SUCCESS) ? nv_free_space_mb(USB0_PATH, &usb_total) : -1;
	}

	if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE))
	{
		nv_set_menu(MENU_MAIN_SCREEN);
		return;
	}
	else if (sy_focus == 0)
	{
		if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_LEFT) && sy_btn > 0) sy_btn--;
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_RIGHT))
		{
			if (sy_btn < 1) sy_btn++;
			else if (fan) sy_focus = 1;
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS))
		{
			if (sy_btn == 0)
			{
				if (show_dialog(DIALOG_TYPE_YESNO, "%s\n\n%s", _("Rebuild the PS4 app database?"),
					_("Fixes missing or broken game icons on the home screen. The PS4 may restart its home screen afterwards.")))
				{
					OrbisUserServiceRegisteredUserIdList ids;
					int ok = 1;
					memset(&ids, 0, sizeof(ids));
					init_loading_screen(_("Rebuilding the app database..."));
					if (sceUserServiceGetRegisteredUserIdList(&ids) < 0)
						ok = 0;
					else
						for (int i = 0; i < ORBIS_USER_SERVICE_MAX_REGISTER_USERS; i++)
							if (ids.userId[i] != -1 && !appdb_rebuild("/system_data/priv/mms/app.db", ids.userId[i]))
								ok = 0;
					stop_loading_screen();
					show_message(ok ? _("Done. Restart the PS4 to see the changes.") : _("The app database could not be rebuilt."));
				}
			}
			else if (show_dialog(DIALOG_TYPE_YESNO, _("Clear Nova's cache? Downloaded icons and temporary files are removed.")))
			{
				clean_directory(APOLLO_LOCAL_CACHE, "");
				show_message(_("Cache cleared."));
			}
		}
	}
	else if (sy_focus == 1)
	{
		if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_LEFT) || orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_RIGHT))
		{
			int m = (mode + (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_RIGHT) ? 1 : 2)) % 3;
			if (m == 0)
				nv_fan_set_mode(0);
			else if (show_dialog(DIALOG_TYPE_YESNO, "%s\n\n%s",
				m == 1 ? _("Auto safety: the fan speeds up hard at 80\xC2\xB0" "C and goes back below 70\xC2\xB0" "C.")
				       : _("Manual: you pick the temperature where the fan speeds up. Lower = cooler but louder."),
				_("Never above the factory 79\xC2\xB0" "C. Unplugging the PS4 resets it. Continue?")))
				nv_fan_set_mode(m);
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_DOWN) && mode == 2) sy_focus = 2;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_UP)) sy_focus = 0;
	}
	else
	{
		if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_LEFT)) nv_fan_set_threshold(thr - 1);
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_RIGHT)) nv_fan_set_threshold(thr + 1);
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_UP)) sy_focus = 1;
	}
	if (!fan && sy_focus) sy_focus = 0;

	mode = nv_fan_mode();
	thr = nv_fan_get_threshold();

	float a = nv_screen_t();
	int dy = nv_screen_dy();
	nv_shell(SEC_SYSTEM);

	int x = NV_MAIN_X, y = NV_TOP + dy, w = NV_MAIN_R - x;
	nv_tx(x + 6, y + 6, _("System"), NV_PX_H1, 1, nv_alpha(NV_TEXT, a));
	nv_tx(x + 6, y + 72, _("Live readings from your PS4."), NV_PX_SMALL + 1, 0, nv_alpha(NV_MUTED, a));

	int gy = y + 132, gh = 300, gw = (w - 3 * 21) / 4;
	if (cpu > 0) snprintf(v, sizeof(v), "%d\xC2\xB0", cpu); else snprintf(v, sizeof(v), "--");
	_gauge(x, gy, gw, gh, _("CPU temperature"), v, cpu > 0 ? cpu / 100.0f : 0,
		cpu >= 80 ? NV_DANGER : cpu >= 70 ? NV_WARN : NV_OK, cpu < 0 ? _("Not available") : cpu >= 80 ? _("Hot") : cpu >= 70 ? _("Warm") : _("Normal"), a);
	if (soc > 0) snprintf(v, sizeof(v), "%d\xC2\xB0", soc); else snprintf(v, sizeof(v), "--");
	_gauge(x + gw + 21, gy, gw, gh, _("SoC temperature"), v, soc > 0 ? soc / 100.0f : 0,
		soc >= 85 ? NV_DANGER : soc >= 75 ? NV_WARN : NV_OK, soc < 0 ? _("Not available on this firmware") : _("Graphics and memory chip"), a);
	snprintf(v, sizeof(v), "%.0f", free_mb >= 0 ? free_mb / 1024.0 : 0);
	snprintf(buf, sizeof(buf), "%s %s %.0f GB", _("GB free"), _("of"), total / 1024.0);
	_gauge(x + (gw + 21) * 2, gy, gw, gh, _("Internal storage"), free_mb >= 0 ? v : "--", total ? 1.0f - (float) free_mb / total : 0, 0x7C9BFFFF, buf, a);
	if (usb_mb >= 0)
	{
		snprintf(v, sizeof(v), "%.0f", usb_mb / 1024.0);
		snprintf(buf, sizeof(buf), "%s %s %.0f GB", _("GB free"), _("of"), usb_total / 1024.0);
	}
	_gauge(x + (gw + 21) * 3, gy, gw, gh, "USB 0", usb_mb >= 0 ? v : "--", usb_total ? 1.0f - (float) usb_mb / usb_total : 0, 0x5BE38FFF,
		usb_mb >= 0 ? buf : _("Shown when a USB drive is plugged in"), a);

	/* console */
	int cy = gy + gh + 24, ch = NV_BOTTOM - cy, cw = fan ? (w - 24) / 2 : w;
	nv_glass(x, cy, cw, ch, NV_RADIUS, a);
	nv_tx(x + 33, cy + 27, _("Console"), NV_PX_BODY + 2, 1, nv_alpha(NV_TEXT, a));

	static int fw = 0;
	char user[64] = "";
	if (!fw) fw = get_firmware_version();
	sceUserServiceGetUserName(apollo_config.user_id, user, sizeof(user) - 1);

	const char* keys[5] = { _("Model"), _("Firmware"), _("GoldHEN"), _("Account"), _("IP address") };
	char fwbuf[32];
	snprintf(fwbuf, sizeof(fwbuf), "%x.%02x", (fw >> 8) & 0xFF, fw & 0xFF);
	const char* vals[5] = { sceKernelIsNeoMode() ? "PS4 Pro" : "PS4", fwbuf,
		dir_exists(NV_GOLDHEN_PATH) == SUCCESS ? _("Installed") : _("Not found"), user[0] ? user : "-", nv_local_ip() };
	for (int i = 0; i < 5; i++)
	{
		nv_tx(x + 33, cy + 90 + i * 45, keys[i], NV_PX_SMALL, 0, nv_alpha(NV_MUTED, a));
		nv_tx_fit(x + 280, cy + 90 + i * 45, cw - 310, vals[i], NV_PX_SMALL, 1, nv_alpha(NV_TEXT, a));
	}
	int bx = x + 33, by = cy + ch - 90;
	bx += nv_button(bx, by, _("Rebuild app database"), NVI_REFRESH, sy_focus == 0 && sy_btn == 0, a) + 15;
	nv_button(bx, by, _("Clear Nova cache"), NVI_TRASH, sy_focus == 0 && sy_btn == 1, a);

	/* fan: only when this PS4 lets Nova change it */
	if (fan)
	{
		static const char* modes[3];
		modes[0] = _("Factory"); modes[1] = _("Auto safety"); modes[2] = _("Manual");
		int fx = x + cw + 24, fwid = w - cw - 24;

		nv_glass(fx, cy, fwid, ch, NV_RADIUS, a);
		nv_tile(NVI_FAN, fx + 33, cy + 27, 54, 0x9AA6BCFF, 0x4A5568FF, a);
		nv_tx(fx + 108, cy + 27, _("Fan"), NV_PX_BODY + 2, 1, nv_alpha(NV_TEXT, a));
		nv_tx(fx + 108, cy + 63, _("Changes when the fan speeds up"), NV_PX_TINY, 0, nv_alpha(NV_MUTED, a));

		nv_tabs(fx + 33, cy + 114, modes, 3, mode, sy_focus == 1, a);

		nv_tx(fx + 33, cy + 210, _("Speed up at"), NV_PX_SMALL, 0, nv_alpha(mode == 2 ? NV_TEXT : NV_FAINT, a));
		snprintf(buf, sizeof(buf), "%d\xC2\xB0" "C", mode == 0 ? NV_FAN_DEFAULT : thr);
		nv_tx_r(fx + fwid - 33, cy + 204, buf, NV_PX_H3, 1, nv_alpha(mode == 2 ? NV_TEXT : NV_FAINT, a));
		float frac = ((mode == 0 ? NV_FAN_DEFAULT : thr) - NV_FAN_MIN) / (float)(NV_FAN_MAX - NV_FAN_MIN);
		int sx = fx + 33, sw = fwid - 66, syy = cy + 270;
		nv_progress(sx, syy, sw, 10, frac, nv_alpha(mode == 2 ? 0xFFFFFFFF : 0xFFFFFF40, a));
		nv_fill_circle(sx + (int)(sw * frac), syy + 5, sy_focus == 2 ? 18 : 14, nv_alpha(0xFFFFFFFF, a));

		nv_tx_wrap(fx + 33, cy + 312, fwid - 66, _("Lower = cooler but louder. Never above the factory 79\xC2\xB0" "C. Unplugging the PS4 goes back to factory."),
			NV_PX_TINY, 0, nv_alpha(NV_MUTED, a), 28, 3);
		if (mode == 1)
			nv_tx_wrap(fx + 33, cy + 312 + 90, fwid - 66, _("Auto safety is on: above 80\xC2\xB0" "C the fan goes to full speed."), NV_PX_TINY, 1, nv_alpha(NV_OK_TEXT, a), 28, 2);
	}

	nv_hints(x + 6, NV_BOTTOM + 6 - 2, "", a);
}
