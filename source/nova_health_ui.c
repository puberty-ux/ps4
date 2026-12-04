/*
 * Nova Vault - Health screen: Drive / Diagnostics / Games tabs.
 * Left: the list (drives, checks, games). Right: details and buttons.
 *   L1 / R1  switch tabs      X  open / run     O  back
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mini18n.h>

#include "saves.h"
#include "menu.h"
#include "settings.h"
#include "common.h"
#include "orbisPad.h"
#include "util.h"
#include "nova.h"

void nv_games_ensure(void);

enum { T_DRIVE, T_DIAG, T_GAMES, T_COUNT };

static int tab = T_DRIVE;
static int focus = 0;             /* 0 list, 1 buttons */
static int sel[T_COUNT];
static float scroll[T_COUNT];
static int btn = 0;

#define MAX_CHECKS 40
static nv_check_t checks[MAX_CHECKS];
static int check_n = 0, checks_run = 0;
static int scanned_games = 0;

static uint32_t _health_color(int h)
{
	return h == NV_HEALTH_GOOD ? NV_OK : h == NV_HEALTH_CAUTION ? NV_WARN : h == NV_HEALTH_BAD ? NV_DANGER : NV_FAINT;
}

static const char* _health_name(int h)
{
	return h == NV_HEALTH_GOOD ? _("Good") : h == NV_HEALTH_CAUTION ? _("Caution") : h == NV_HEALTH_BAD ? _("Bad") : _("Unknown");
}

static uint32_t _level_color(int l)
{
	return l == NV_LEVEL_OK ? NV_OK : l == NV_LEVEL_INFO ? NV_BLUE : l == NV_LEVEL_WARN ? NV_WARN : NV_DANGER;
}

static const char* _level_name(int l)
{
	return l == NV_LEVEL_OK ? _("OK") : l == NV_LEVEL_INFO ? _("Info") : l == NV_LEVEL_WARN ? _("Warning") : _("Problem");
}

static uint32_t _gi_color(int s)
{
	switch (s)
	{
	case NV_GI_INTACT:     return NV_OK;
	case NV_GI_INCOMPLETE: return NV_WARN;
	case NV_GI_SUSPICIOUS: return NV_WARN;
	case NV_GI_DAMAGED:    return NV_DANGER;
	case NV_GI_CHECKING:   return NV_BLUE;
	}
	return NV_FAINT;
}

static const char* _gi_name(int s)
{
	switch (s)
	{
	case NV_GI_CHECKING:   return _("Checking...");
	case NV_GI_INTACT:     return _("Intact");
	case NV_GI_NOPKG:      return _("No package");
	case NV_GI_MISSING:    return _("Missing");
	case NV_GI_INCOMPLETE: return _("Incomplete");
	case NV_GI_SUSPICIOUS: return _("Suspicious");
	case NV_GI_DAMAGED:    return _("Damaged");
	}
	return _("Not checked");
}

static int _count(void)
{
	switch (tab)
	{
	case T_DRIVE: return NV_DRIVES;
	case T_DIAG:  return check_n;
	case T_GAMES: return nv_integrity_count();
	}
	return 0;
}

static void _run_checks(void)
{
	init_loading_screen(_("Checking the system..."));
	check_n = nv_diag_run(checks, MAX_CHECKS);
	stop_loading_screen();
	checks_run = 1;
	if (sel[T_DIAG] >= check_n) sel[T_DIAG] = 0;
}

static void _enter_tab(int t)
{
	tab = t;
	focus = 0;
	btn = 0;
	nv_list_enter();
	nv_row_sel_snap(40);
	if (tab == T_DRIVE)
		nv_drives_refresh();
	else if (tab == T_DIAG && !checks_run)
		_run_checks();
	else if (tab == T_GAMES && !scanned_games)
	{
		nv_games_ensure();
		nv_integrity_scan();
		scanned_games = 1;
	}
}

void nv_health_enter(void)
{
	_enter_tab(tab);
}

/* ---------- buttons of the current tab ---------- */

enum { B_READ, B_WRITE, B_STOP_TEST, B_FIX, B_RERUN, B_SCAN, B_DEEP, B_STOP_GI, B_REPORT };

static int _buttons(int* ids, const char** labels, int* icons, int* danger)
{
	int n = 0;
	#define BTN(i, l, ic, d) { ids[n] = i; labels[n] = l; icons[n] = ic; danger[n] = d; n++; }
	if (tab == T_DRIVE)
	{
		nv_drive_t d;
		nv_drive_get(sel[T_DRIVE], &d);
		if (nv_drive_testing() >= 0)
			BTN(B_STOP_TEST, _("Stop test"), NVI_CLOSE, 1)
		else if (d.present)
		{
			BTN(B_READ, _("Quick read test"), NVI_SEARCH, 0);
			BTN(B_WRITE, _("Write & verify test"), NVI_CHECK, 0);
		}
	}
	else if (tab == T_DIAG)
	{
		if (sel[T_DIAG] < check_n && checks[sel[T_DIAG]].fix)
			BTN(B_FIX, _("Fix"), NVI_CHECK, 0);
		if (sel[T_DIAG] < check_n && checks[sel[T_DIAG]].fix == NV_FIX_CLEAR_CRASH)
			BTN(B_REPORT, _("Show report"), NVI_TEXT, 0);
		BTN(B_RERUN, _("Run checks again"), NVI_REFRESH, 0);
	}
	else
	{
		if (nv_integrity_busy())
			BTN(B_STOP_GI, _("Stop"), NVI_CLOSE, 1)
		else
		{
			if (nv_integrity_count())
				BTN(B_DEEP, _("Deep check this game"), NVI_SEARCH, 0);
			BTN(B_SCAN, _("Check all games again"), NVI_REFRESH, 0);
		}
	}
	#undef BTN
	return n;
}

static void _press(int id)
{
	nv_press();
	switch (id)
	{
	case B_READ:
	case B_WRITE:
		if (id == B_WRITE && !show_dialog(DIALOG_TYPE_YESNO, "%s\n\n%s", _("Write 128 MB of test data to this drive, read it back and delete it?"),
			_("Nothing of yours is changed. It needs 256 MB free.")))
			break;
		if (!nv_drive_test(sel[T_DRIVE], id == B_READ ? NV_TEST_READ : NV_TEST_WRITE))
			show_message(_("The test couldn't start (drive missing, busy or too full)."));
		break;

	case B_STOP_TEST:
		nv_drive_test_cancel();
		break;

	case B_FIX:
		if (sel[T_DIAG] < check_n)
		{
			int ok = nv_diag_fix(checks[sel[T_DIAG]].fix);
			nv_toast("%s", ok ? _("Fixed") : _("That didn't work"));
			_run_checks();
		}
		break;

	case B_REPORT:
	{
		static char report[3000];
		nv_crash_last(report, sizeof(report));
		show_message("%s", report[0] ? report : _("No crash report."));
		break;
	}

	case B_RERUN:
		_run_checks();
		break;

	case B_SCAN:
		nv_games_ensure();
		nv_integrity_scan();
		break;

	case B_DEEP:
		if (show_dialog(DIALOG_TYPE_YESNO, "%s\n\n%s", _("Read the whole game and update and compare every checksum?"),
			_("This takes about a minute for every 5 GB. You can keep using Nova Vault, or stop it at any time.")))
			nv_integrity_deep(sel[T_GAMES]);
		break;

	case B_STOP_GI:
		nv_integrity_cancel();
		break;
	}
}

/* ---------- drawing ---------- */

static void _kv(int x, int y, int w, const char* k, const char* v, uint32_t vc, float a)
{
	nv_tx(x, y, k, NV_PX_SMALL - 1, 0, nv_alpha(NV_MUTED, a));
	nv_tx_fit(x + 300, y, w - 300, v, NV_PX_SMALL - 1, 1, nv_alpha(vc, a));
}

static void _uptime(char* out, size_t size)
{
	uint64_t s = nv_uptime_seconds();
	if (!s)
		snprintf(out, size, "%s", _("Not available"));
	else if (s >= 86400)
		snprintf(out, size, "%llu %s %llu %s", (unsigned long long)(s / 86400), _("days"), (unsigned long long)((s / 3600) % 24), _("hours"));
	else
		snprintf(out, size, "%llu h %02llu min", (unsigned long long)(s / 3600), (unsigned long long)((s / 60) % 60));
}

static void _draw_drive_detail(int x, int y, int w, int h, float a)
{
	nv_drive_t d;
	char why[200], b1[32], b2[32], buf[200];

	nv_drive_get(sel[T_DRIVE], &d);
	int st = nv_drive_status(&d, why, sizeof(why));
	uint32_t c = _health_color(st);

	/* the big status box, like CrystalDiskInfo's */
	nv_fill_round(x + 33, y + 30, 270, 150, 24, nv_alpha((c & 0xFFFFFF00) | 0x33, a));
	nv_stroke_round(x + 33, y + 30, 270, 150, 24, 3, nv_alpha(c, a));
	nv_tx_c(x + 33 + 135, y + 46, _("Health status"), NV_PX_TINY, 0, nv_alpha(NV_TEXT2, a));
	nv_tx_c(x + 33 + 135, y + 86, _health_name(st), NV_PX_H2, 1, nv_alpha(NV_TEXT, a));

	nv_tx_fit(x + 330, y + 36, w - 363, d.name, NV_PX_H2, 1, nv_alpha(NV_TEXT, a));
	nv_tx_wrap(x + 330, y + 96, w - 363, why, NV_PX_SMALL, 0, nv_alpha(NV_TEXT2, a), 30, 3);

	int ky = y + 210, kw = (w - 99) / 2, kx2 = x + 33 + kw + 33;
	if (d.present)
	{
		nv_human_size(d.total - d.free, b1, sizeof(b1));
		nv_human_size(d.total, b2, sizeof(b2));
		snprintf(buf, sizeof(buf), "%s / %s", b1, b2);
		_kv(x + 33, ky, kw, _("Used"), buf, NV_TEXT, a);
		nv_progress(x + 33, ky + 34, kw, 8, d.total ? (float)(d.total - d.free) / d.total : 0, nv_alpha(c, a));
		nv_human_size(d.free, b1, sizeof(b1));
		_kv(kx2, ky, kw, _("Free"), b1, NV_TEXT, a);
		_kv(x + 33, ky + 60, kw, _("File system"), d.fstype[0] ? d.fstype : "-", NV_TEXT, a);
		_kv(kx2, ky + 60, kw, _("Mode"), d.read_only ? _("Read-only") : _("Read & write"), d.read_only ? NV_DANGER_TEXT : NV_TEXT, a);
		snprintf(buf, sizeof(buf), "%llu", (unsigned long long) d.reads);
		_kv(x + 33, ky + 100, kw, _("Reads since start"), buf, NV_TEXT, a);
		snprintf(buf, sizeof(buf), "%llu", (unsigned long long) d.writes);
		_kv(kx2, ky + 100, kw, _("Writes since start"), buf, NV_TEXT, a);
		_kv(x + 33, ky + 140, w - 66, _("Device"), d.device[0] ? d.device : "-", NV_TEXT2, a);
	}
	_uptime(buf, sizeof(buf));
	_kv(x + 33, ky + 180, kw, _("PS4 on for"), buf, NV_TEXT, a);
	int cpu = nv_cpu_temp();
	if (cpu > 0) snprintf(buf, sizeof(buf), "%d\xC2\xB0" "C (%s)", cpu, _("chip, not the drive"));
	else snprintf(buf, sizeof(buf), "%s", _("Not available"));
	_kv(kx2, ky + 180, kw, _("Console temperature"), buf, NV_TEXT, a);

	/* what the PS4 doesn't let apps read */
	int ny = ky + 232;
	nv_fill_rect(x + 33, ny - 12, w - 66, 2, nv_alpha(0xFFFFFF14, a));
	nv_caps(x + 33, ny, _("NOT AVAILABLE ON PS4"), a);
	nv_tx_wrap(x + 33, ny + 30, w - 66, _("SMART health \xC2\xB7 Remaining life \xC2\xB7 Power-on hours \xC2\xB7 Drive temperature. "
		"The PS4 doesn't pass these drive commands to apps, so Nova measures what it can with the tests below."),
		NV_PX_TINY, 0, nv_alpha(NV_FAINT, a), 27, 3);

	/* tests */
	int ty = ny + 120;
	nv_caps(x + 33, ty, _("TESTS"), a);
	if (d.test_state == NV_TEST_RUNNING)
	{
		nv_human_size(d.test_bytes, b1, sizeof(b1));
		snprintf(buf, sizeof(buf), "%s %s...", d.test_kind == NV_TEST_READ ? _("Reading") : _("Writing and reading back"), b1);
		nv_tx(x + 33, ty + 32, buf, NV_PX_SMALL, 1, nv_alpha(NV_TEXT, a));
		nv_progress(x + 33, ty + 72, w - 66, 10, d.test_total ? (float) d.test_bytes / d.test_total : 0, nv_alpha(NV_BLUE, a));
	}
	else if (d.test_state != NV_TEST_NONE)
	{
		if (d.read_mbs > 0) snprintf(b1, sizeof(b1), "%.0f MB/s", d.read_mbs); else snprintf(b1, sizeof(b1), "-");
		if (d.write_mbs > 0) snprintf(b2, sizeof(b2), "%.0f MB/s", d.write_mbs); else snprintf(b2, sizeof(b2), "-");
		_kv(x + 33, ty + 32, kw, _("Read speed"), b1, NV_TEXT, a);
		_kv(kx2, ty + 32, kw, _("Write speed"), b2, NV_TEXT, a);
		snprintf(buf, sizeof(buf), "%d", d.test_errors + d.verify_bad);
		_kv(x + 33, ty + 72, kw, _("Errors"), buf, (d.test_errors || d.verify_bad) ? NV_DANGER_TEXT : NV_OK_TEXT, a);
		nv_tx_fit(x + 33, ty + 112, w - 66, d.test_note, NV_PX_TINY, 0, nv_alpha(NV_MUTED, a));
	}
	else
		nv_tx_wrap(x + 33, ty + 32, w - 66, _("Quick read test: reads up to 1 GB spread over the drive and reports unreadable areas. "
			"Write & verify: writes 128 MB, reads it back, compares and deletes it."), NV_PX_TINY, 0, nv_alpha(NV_MUTED, a), 27, 3);
}

static void _draw_diag_detail(int x, int y, int w, int h, float a)
{
	if (!check_n)
	{
		nv_empty(x + w / 2, y + h / 2 - 60, NVI_HEALTH, _("No checks yet"), _("Press \x10 on Run checks again."), a);
		return;
	}
	nv_check_t* c = &checks[sel[T_DIAG]];
	static const char* groups[3];
	groups[0] = _("SECURITY"); groups[1] = _("HARDWARE"); groups[2] = _("SOFTWARE");

	nv_caps(x + 33, y + 33, groups[c->group % 3], a);
	nv_badge(x + 33, y + 66, _level_name(c->level), NV_INK, _level_color(c->level), a);
	nv_tx_wrap(x + 33, y + 120, w - 66, c->title, NV_PX_H3, 1, nv_alpha(NV_TEXT, a), 44, 2);
	int ty = y + 220;
	if (c->detail[0])
	{
		/* nv_tx_wrap returns how many lines it used */
		ty += nv_tx_wrap(x + 33, ty, w - 66, c->detail, NV_PX_SMALL, 0, nv_alpha(NV_TEXT2, a), 32, 6) * 32 + 24;
	}
	if (c->advice[0])
	{
		nv_caps(x + 33, ty, _("WHAT TO DO"), a);
		nv_tx_wrap(x + 33, ty + 32, w - 66, c->advice, NV_PX_SMALL, 0, nv_alpha(NV_TEXT, a), 32, 5);
	}
}

static void _draw_game_detail(int x, int y, int w, int h, float a)
{
	nv_integrity_t g;
	char buf[200];

	if (!nv_integrity_get(sel[T_GAMES], &g))
	{
		nv_empty(x + w / 2, y + h / 2 - 60, NVI_GAMES, nv_integrity_busy() ? _("Checking...") : _("No games found"),
			_("Installed games are listed here with the state of their files."), a);
		return;
	}

	nv_tx_fit(x + 33, y + 30, w - 66, g.name, NV_PX_H2, 1, nv_alpha(NV_TEXT, a));
	snprintf(buf, sizeof(buf), "%s  \xC2\xB7  v%s", g.tid, g.ver);
	nv_tx(x + 33, y + 88, buf, NV_PX_SMALL, 0, nv_alpha(NV_MUTED, a));
	nv_badge(x + 33, y + 132, _gi_name(g.state), NV_INK, _gi_color(g.state), a);

	int ty = y + 192;
	nv_caps(x + 33, ty, _("QUICK CHECK"), a);
	ty += 32 + nv_tx_wrap(x + 33, ty + 32, w - 66, g.details[0] ? g.details : _("Not checked yet."), NV_PX_SMALL - 1, 0, nv_alpha(NV_TEXT2, a), 30, 9) * 30 + 20;

	nv_caps(x + 33, ty, _("DEEP CHECK"), a);
	if (nv_integrity_deep_index() == sel[T_GAMES])
	{
		float p = nv_integrity_deep_progress();
		snprintf(buf, sizeof(buf), "%s %d%%", _("Reading and comparing checksums..."), (int)(p * 100));
		nv_tx(x + 33, ty + 32, buf, NV_PX_SMALL, 1, nv_alpha(NV_TEXT, a));
		nv_progress(x + 33, ty + 72, w - 66, 10, p, nv_alpha(NV_BLUE, a));
	}
	else
		nv_tx_wrap(x + 33, ty + 32, w - 66, g.deep ? g.deep_report : _("Not run. It reads every byte and compares the checksums stored in the package."),
			NV_PX_SMALL - 1, 0, nv_alpha(g.deep == 2 ? NV_DANGER_TEXT : g.deep == 1 ? NV_OK_TEXT : NV_MUTED, a), 30, 5);
}

static void _draw(void)
{
	float a = nv_screen_t();
	int dy = nv_screen_dy();
	char buf[200];
	static const char* tabs[T_COUNT];
	tabs[0] = _("Drive"); tabs[1] = _("Diagnostics"); tabs[2] = _("Games");

	nv_shell(SEC_HEALTH);

	/* left list */
	int x = NV_MAIN_X, y = NV_TOP + dy, w = 600, h = NV_BOTTOM - NV_TOP;
	nv_glass(x, y, w, h, NV_RADIUS, a);
	nv_tx(x + 30, y + 27, _("Health"), NV_PX_H2, 1, nv_alpha(NV_TEXT, a));
	nv_tabs(x + 30, y + 96, tabs, T_COUNT, tab, 0, a);
	nv_tx_r(x + w - 30, y + 114, "L1 / R1", NV_PX_TINY - 1, 0, nv_alpha(NV_FAINT, a));

	/* a one-line summary under the tabs */
	if (tab == T_DIAG)
	{
		int p = 0, wn = 0;
		for (int i = 0; i < check_n; i++) { p += checks[i].level == NV_LEVEL_PROBLEM; wn += checks[i].level == NV_LEVEL_WARN; }
		snprintf(buf, sizeof(buf), "%d %s \xC2\xB7 %d %s \xC2\xB7 %d %s", p, _("problems"), wn, _("warnings"), check_n, _("checks"));
	}
	else if (tab == T_GAMES)
	{
		int ok, bad, un;
		nv_integrity_counts(&ok, &bad, &un);
		snprintf(buf, sizeof(buf), "%d %s \xC2\xB7 %d %s%s", ok, _("intact"), bad, _("with problems"), nv_integrity_busy() == 1 ? _(" \xC2\xB7 checking...") : "");
	}
	else
		snprintf(buf, sizeof(buf), "%s", _("Internal storage and USB drives"));
	nv_tx_fit(x + 33, y + 168, w - 66, buf, NV_PX_TINY, 0, nv_alpha(NV_MUTED, a));

	int n = _count(), rh = 81, ly = y + 210, lh = h - 210 - 18, visible = lh / rh;
	int* s = &sel[tab];
	float* sc = &scroll[tab];
	if (*s >= n) *s = n ? n - 1 : 0;
	int target = (int) *sc;
	if (*s < target) target = *s;
	if (*s >= target + visible) target = *s - visible + 1;
	*sc = nv_spring(*sc, target, 20);

	SDL_Rect clip = { x, ly, w, lh };
	SDL_RenderSetClipRect(renderer, &clip);
	if (n)
	{
		if (focus == 0)
			nv_row_sel(40, x + 15, ly + (int)((*s - *sc) * rh), w - 30, rh - 6, 18, a);
		else
			nv_fill_round(x + 15, ly + (int)((*s - *sc) * rh), w - 30, rh - 6, 18, nv_alpha(0xFFFFFF14, a));
	}
	for (int i = (int) *sc; i < n && i <= (int) *sc + visible + 1; i++)
	{
		float st = nv_stagger(i - (int) *sc);
		float ra = a * st;
		int ry = ly + (int)((i - *sc) * rh) + (int)((1 - st) * 18);

		if (tab == T_DRIVE)
		{
			nv_drive_t d;
			char why[160], fr[32];
			nv_drive_get(i, &d);
			int hs = nv_drive_status(&d, why, sizeof(why));
			nv_tile(NVI_DRIVE, x + 30, ry + 12, 54, d.present ? 0x9AA6BCFF : 0x4A5568FF, 0x4A5568FF, ra);
			nv_tx(x + 102, ry + 12, d.name, NV_PX_SMALL + 1, 1, nv_alpha(d.present ? NV_TEXT : NV_FAINT, ra));
			if (d.present)
			{
				nv_human_size(d.free, fr, sizeof(fr));
				snprintf(buf, sizeof(buf), "%s %s", fr, _("free"));
			}
			else
				snprintf(buf, sizeof(buf), "%s", _("Not connected"));
			nv_tx(x + 102, ry + 46, buf, NV_PX_CAPS + 1, 0, nv_alpha(NV_MUTED, ra));
			nv_fill_circle(x + w - 60, ry + 37, 9, nv_alpha(_health_color(hs), ra));
		}
		else if (tab == T_DIAG)
		{
			nv_check_t* c = &checks[i];
			nv_fill_circle(x + 48, ry + 37, 9, nv_alpha(_level_color(c->level), ra));
			nv_tx_fit(x + 78, ry + 12, w - 126, c->title, NV_PX_SMALL, i == *s, nv_alpha(NV_TEXT, ra));
			static const char* g3[3];
			g3[0] = _("Security"); g3[1] = _("Hardware"); g3[2] = _("Software");
			snprintf(buf, sizeof(buf), "%s \xC2\xB7 %s", g3[c->group % 3], _level_name(c->level));
			nv_tx(x + 78, ry + 46, buf, NV_PX_CAPS + 1, 0, nv_alpha(NV_MUTED, ra));
		}
		else
		{
			nv_integrity_t g;
			if (!nv_integrity_get(i, &g)) continue;
			nv_tx_fit(x + 33, ry + 12, w - 220, g.name, NV_PX_SMALL, i == *s, nv_alpha(NV_TEXT, ra));
			nv_tx(x + 33, ry + 46, g.tid, NV_PX_CAPS + 1, 0, nv_alpha(NV_MUTED, ra));
			const char* name = _gi_name(g.state);
			int bw = nv_tx_w(name, NV_PX_CAPS + 1, 1) + 30;
			nv_badge(x + w - 33 - bw, ry + 20, name, NV_INK, _gi_color(g.state), ra);
		}
	}
	SDL_RenderSetClipRect(renderer, NULL);
	if (!n && tab == T_GAMES)
		nv_tx_c(x + w / 2, ly + 60, nv_integrity_busy() ? _("Looking at your games...") : _("No installed games found"), NV_PX_SMALL, 0, nv_alpha(NV_MUTED, a));

	/* right side */
	int dx = x + w + 24, dw = NV_MAIN_R - dx;
	nv_glass(dx, y, dw, h, NV_RADIUS, a);
	int bh = 140;     /* buttons and hints area */
	if (tab == T_DRIVE) _draw_drive_detail(dx, y, dw, h - bh, a);
	else if (tab == T_DIAG) _draw_diag_detail(dx, y, dw, h - bh, a);
	else _draw_game_detail(dx, y, dw, h - bh, a);

	int ids[6], icons[6], danger[6];
	const char* labels[6];
	int nb = _buttons(ids, labels, icons, danger);
	if (btn >= nb) btn = nb ? nb - 1 : 0;
	int bx = dx + 33, by = y + h - 126;
	for (int i = 0; i < nb; i++)
		bx += (danger[i] ? nv_button_danger : nv_button)(bx, by, labels[i], icons[i], focus == 1 && btn == i, a) + 15;

	nv_hints(dx + 33, NV_BOTTOM - 48, focus == 0 ? "\xE2\x86\x91 \xE2\x86\x93 Move    \xE2\x86\x92 Buttons    L1 / R1 Tabs    \x13 Home"
		: "\x10 Do it    \xE2\x86\x90 \xE2\x86\x92 Buttons    \x13 List", 1.0f);
}

void nv_menu_health(void)
{
	static uint32_t last_refresh = 0;
	int n = _count();

	/* drive numbers move while a test runs or a USB drive is plugged in */
	if (tab == T_DRIVE && SDL_GetTicks() - last_refresh > 2000)
	{
		last_refresh = SDL_GetTicks();
		nv_drives_refresh();
	}

	if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_L1))
		_enter_tab((tab + T_COUNT - 1) % T_COUNT);
	else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_R1))
		_enter_tab((tab + 1) % T_COUNT);
	else if (focus == 0)
	{
		if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_UP) && n) sel[tab] = (sel[tab] + n - 1) % n;
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_DOWN) && n) sel[tab] = (sel[tab] + 1) % n;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_RIGHT) || orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS))
		{
			focus = 1;
			btn = 0;
		}
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE))
		{
			nv_set_menu(MENU_MAIN_SCREEN);
			return;
		}
	}
	else
	{
		int ids[6], icons[6], danger[6];
		const char* labels[6];
		int nb = _buttons(ids, labels, icons, danger);

		if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_LEFT))
		{
			if (btn > 0) btn--;
			else focus = 0;
		}
		else if (orbisPadGetButtonHold(ORBIS_PAD_BUTTON_RIGHT) && btn < nb - 1) btn++;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CIRCLE) || orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_UP)) focus = 0;
		else if (orbisPadGetButtonPressed(ORBIS_PAD_BUTTON_CROSS) && nb && btn < nb)
		{
			_press(ids[btn]);
			if (menu_id != MENU_NOVA_HEALTH) return;
		}
	}

	_draw();
}
