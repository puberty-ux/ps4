/*
 * Nova Vault - v2 UI kit, screens and feature modules
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#ifndef NOVA_H
#define NOVA_H

#include <stdint.h>
#include <stddef.h>
#include <time.h>
#include "types.h"
#include "nova_icons.h"

/* ===================================================================== */
/*  Design tokens (approved v2 boards, 1280x720 design x 1.5)             */
/* ===================================================================== */

#define NV_PI            3.14159265f

/* colours, RGBA with alpha in the low byte */
#define NV_WALL          0x0B0E1AFF
#define NV_GLASS         0x1C20348C   /* rgba(28,32,52,0.55) */
#define NV_GLASS_SOLID   0x161A2CF0
#define NV_GLASS_LINE    0xFFFFFF1A   /* 10 % white border */
#define NV_TEXT          0xF2F4F8FF
#define NV_TEXT2         0xD5DAE6FF
#define NV_MUTED         0xA9B1C6FF
#define NV_FAINT         0x7C859CFF
#define NV_BLUE          0x9EC1FFFF
#define NV_SEL           0xFFFFFF29   /* selected row */
#define NV_SEL_LINE      0xFFFFFF38
#define NV_ROW           0xFFFFFF0D   /* resting row */
#define NV_GREEN         0x34C759FF
#define NV_OK            0x4ADE80FF
#define NV_OK_TEXT       0x8BE0A8FF
#define NV_WARN          0xFFB547FF
#define NV_WARN_TEXT     0xFFD08AFF
#define NV_DANGER        0xFF6B7AFF
#define NV_DANGER_TEXT   0xFF9AA5FF
#define NV_FINDER        0x2F6FEBFF   /* Finder selection */
#define NV_INK           0x0B0E1AFF   /* text on white */

/* type scale, pixel em sizes */
#define NV_PX_HERO       60
#define NV_PX_H1         48
#define NV_PX_H2         40
#define NV_PX_H3         32
#define NV_PX_BODY       24
#define NV_PX_SMALL      21
#define NV_PX_TINY       19
#define NV_PX_CAPS       17

/* layout */
#define NV_BAR_H         60
#define NV_TOP           84
#define NV_BOTTOM        1050
#define NV_MARGIN        30
#define NV_RAIL_W        96
#define NV_MAIN_X        156          /* content left edge next to the rail */
#define NV_MAIN_R        1890
#define NV_RADIUS        33

/* ===================================================================== */
/*  Animation                                                             */
/* ===================================================================== */

void  nv_frame_begin(void);
float nv_dt(void);
float nv_spring(float current, float target, float stiffness);
float nv_ease_out(float t);
void  nv_screen_enter(void);
float nv_screen_t(void);                       /* 0..1 enter progress */
int   nv_screen_dy(void);                      /* slide offset for the enter animation */
uint32_t nv_alpha(uint32_t rgba, float a);
uint32_t nv_mix(uint32_t a, uint32_t b, float t);
void  nv_list_enter(void);                     /* restart the row entrance animation */
float nv_stagger(int i);                       /* 0..1 entrance of row i */
void  nv_press(void);                          /* flash the selection (call on X) */
float nv_press_t(void);
float nv_time(void);                           /* seconds, for looping animations */
extern int nv_live_wallpaper;
void  nv_toast(const char* fmt, ...);          /* short message at the bottom */
void  nv_toast_draw(void);

/* ===================================================================== */
/*  Drawing                                                               */
/* ===================================================================== */

void nv_fill_rect(int x, int y, int w, int h, uint32_t rgba);
void nv_fill_round(int x, int y, int w, int h, int r, uint32_t rgba);
void nv_fill_round_vgrad(int x, int y, int w, int h, int r, uint32_t top, uint32_t bottom);
void nv_stroke_round(int x, int y, int w, int h, int r, int t, uint32_t rgba);
void nv_fill_circle(int cx, int cy, int r, uint32_t rgba);
void nv_fill_triangle(float x1, float y1, float x2, float y2, float x3, float y3, uint32_t rgba);
void nv_shadow(int x, int y, int w, int h, int r, float a);
void nv_glass(int x, int y, int w, int h, int r, float a);    /* glass panel */
void nv_panel(int x, int y, int w, int h, float a);           /* glass panel, radius 33 */
void nv_progress(int x, int y, int w, int h, float frac, uint32_t rgba);
void nv_ring(int cx, int cy, int r, int thick, float frac, uint32_t rgba, float a);
void nv_switch(int x, int y, int on, float a);                 /* 69 x 42 */
void nv_row_sel(int key, int x, int y, int w, int h, int r, float a);  /* gliding selection */
void nv_row_sel_snap(int key);
void nv_wallpaper(void);

/* text: (x, y) is the top-left of the line, px the em size, bold 0/1 */
int  nv_tx(int x, int y, const char* s, int px, int bold, uint32_t rgba);
int  nv_tx_w(const char* s, int px, int bold);
int  nv_tx_r(int right, int y, const char* s, int px, int bold, uint32_t rgba);
int  nv_tx_c(int cx, int y, const char* s, int px, int bold, uint32_t rgba);
void nv_tx_fit(int x, int y, int maxw, const char* s, int px, int bold, uint32_t rgba);
int  nv_tx_wrap(int x, int y, int maxw, const char* s, int px, int bold, uint32_t rgba, int line_h, int max_lines);

/* icons from the glyph sheets */
void nv_icon(int id, int x, int y, int size, uint32_t rgba);
void nv_tile(int id, int x, int y, int size, uint32_t c1, uint32_t c2, float a);
void nv_ui_load(void);                         /* loads the glyph sheets */

/* controls */
int  nv_button_w(const char* label, int icon);
int  nv_button(int x, int y, const char* label, int icon, int focused, float a);
int  nv_button_danger(int x, int y, const char* label, int icon, int focused, float a);
int  nv_tabs(int x, int y, const char* const* names, int n, int sel, int focused, float a);
int  nv_badge(int x, int y, const char* s, uint32_t fg, uint32_t bg, float a);
void nv_caps(int x, int y, const char* s, float a);
void nv_hints(int x, int y, const char* s, float a);  /* "\x10 Open  \x13 Back" style */
void nv_empty(int cx, int cy, int icon, const char* title, const char* text, float a);

/* ===================================================================== */
/*  App shell                                                             */
/* ===================================================================== */

enum nv_section_id
{
	SEC_HOME, SEC_GAMES, SEC_CHEATS, SEC_SAVES, SEC_FILES, SEC_LIBRARY, SEC_STORE,
	SEC_SHARE, SEC_ONLINE, SEC_SYSTEM, SEC_HEALTH, SEC_TROPHIES, SEC_SETTINGS, SEC_COUNT
};

typedef struct
{
	const char* name;
	const char* desc;
	int icon;
	uint32_t c1, c2;
} nv_section_t;

const nv_section_t* nv_section(int i);
void nv_open_section(int i);
void nv_menubar(float a);
void nv_rail(int active, float a);
void nv_shell(int active);                     /* wallpaper + menu bar + rail */
int  nv_section_for_menu(int menu_id);

/* context menu (macOS style) */
#define NV_MENU_MAX      128
#define NV_MENU_VISIBLE  11
typedef struct
{
	int open;
	int sel;
	int count;
	char title[128];
	int ids[NV_MENU_MAX];
	int icons[NV_MENU_MAX];
	int danger[NV_MENU_MAX];
	char labels[NV_MENU_MAX][64];
	float t;
	float scroll;                                /* first visible row (long lists scroll) */
} nv_menu_t;

void nv_menu_open(nv_menu_t* m, const char* title);
void nv_menu_add(nv_menu_t* m, int id, int icon, const char* label, int danger);
int  nv_menu_input(nv_menu_t* m);              /* id when picked, -1 nothing, -2 closed */
void nv_menu_draw(nv_menu_t* m, int x, int y);

/* a blocking list picker drawn in the v2 style; returns index or -1 */
int  nv_pick(const char* title, const char* const* items, int n, int sel);

/* ===================================================================== */
/*  Health: drives, diagnostics, game integrity (nova_health.c)           */
/* ===================================================================== */

#define NV_DRIVES 3
enum { NV_HEALTH_GOOD, NV_HEALTH_CAUTION, NV_HEALTH_BAD, NV_HEALTH_UNKNOWN };
enum { NV_TEST_NONE, NV_TEST_RUNNING, NV_TEST_DONE, NV_TEST_CANCELLED, NV_TEST_FAILED };
enum { NV_TEST_READ = 1, NV_TEST_WRITE = 2 };

typedef struct
{
	char name[32], mount[32];
	int present;
	uint64_t total, free, files_total, files_free;
	uint64_t reads, writes;           /* since the drive was mounted (PS4 start / plug-in) */
	char fstype[16], device[88];
	int read_only;
	/* tests */
	int test_state, test_kind, test_errors, verify_bad;
	uint64_t test_bytes, test_total;
	double read_mbs, write_mbs;
	char test_note[160];
} nv_drive_t;

void     nv_drives_refresh(void);
int      nv_drive_get(int i, nv_drive_t* out);
int      nv_drive_status(const nv_drive_t* d, char* why, size_t size);
int      nv_drive_test(int i, int kind);
void     nv_drive_test_cancel(void);
int      nv_drive_testing(void);            /* drive index or -1 */
uint64_t nv_uptime_seconds(void);

enum { NV_DIAG_SECURITY, NV_DIAG_HARDWARE, NV_DIAG_SOFTWARE };
enum { NV_LEVEL_OK, NV_LEVEL_INFO, NV_LEVEL_WARN, NV_LEVEL_PROBLEM };
enum { NV_FIX_NONE, NV_FIX_STOP_WEB, NV_FIX_STOP_FTP, NV_FIX_PLUGIN, NV_FIX_CLEAR_CRASH };

typedef struct
{
	int group, level, fix;
	char title[96];
	char detail[220];
	char advice[220];
} nv_check_t;

int nv_diag_run(nv_check_t* out, int max);
int nv_diag_fix(int fix);

enum { NV_GI_UNCHECKED, NV_GI_CHECKING, NV_GI_INTACT, NV_GI_NOPKG, NV_GI_MISSING, NV_GI_INCOMPLETE, NV_GI_SUSPICIOUS, NV_GI_DAMAGED };

typedef struct
{
	char tid[16], name[128], ver[16];
	int state;
	uint64_t pkg_size;
	char details[600];
	int deep;                         /* 0 not run, 1 all match, 2 problem, 3 no checksums */
	char deep_report[400];
} nv_integrity_t;

int   nv_integrity_scan(void);
int   nv_integrity_deep(int i);
void  nv_integrity_cancel(void);
int   nv_integrity_busy(void);          /* 0 idle, 1 quick scan, 2 deep check */
int   nv_integrity_count(void);
int   nv_integrity_get(int i, nv_integrity_t* out);
int   nv_integrity_deep_index(void);
float nv_integrity_deep_progress(void);
void  nv_integrity_counts(int* intact, int* problems, int* unchecked);

/* crash logger (nova_crash.c) */
void nv_crash_init(void);
void nv_crumb(const char* fmt, ...);           /* "what the app is doing now", kept for crash reports */
int  nv_crash_pending(void);                   /* last run crashed (shown once) */
void nv_crash_last(char* out, size_t size);
int  nv_crash_clear(void);

/* ===================================================================== */
/*  Screens                                                               */
/* ===================================================================== */

void nv_home_input(void);
void nv_home_draw(void);
void nv_menu_games(void);
void nv_menu_files(void);
void nv_menu_library(void);
void nv_menu_music(void);
void nv_menu_share(void);
void nv_menu_system(void);
void nv_menu_health(void);
void nv_enter_menu(int id);
void nv_set_menu(int id);
int  nv_draw_mini_player(int x, int y, int w, int h, float a);
void nv_games_open(int tab);                   /* 0 cheats, 1 saves, 2 info */

/* ===================================================================== */
/*  Installed games                                                       */
/* ===================================================================== */

typedef struct
{
	char title_id[16];
	char name[128];
	char app_ver[16];      /* installed version used for cheat matching, e.g. 01.27 */
	char base_ver[16];
	int  save_count;       /* save folders on the HDD for the current user */
	int  cheat_state;      /* 0 none, 1 enabled file, 2 disabled file */
	char cheat_file[256];
} nv_game_t;

int  nv_games_scan(void);
int  nv_games_count(void);
nv_game_t* nv_game(int i);
void nv_game_refresh_cheat_state(nv_game_t* g);
int  nv_game_icon_path(const nv_game_t* g, char* out, size_t size);

/* ---------- GoldHEN cheats ---------- */
#define NV_GOLDHEN_PATH        "/data/GoldHEN/"
#define NV_GOLDHEN_CHEATS      NV_GOLDHEN_PATH "cheats/"
#define NV_GOLDHEN_PLUGINS_INI NV_GOLDHEN_PATH "plugins.ini"
#define NV_CHEATS_URL          "https://goldhen.github.io/GoldHEN_Cheat_Repository/"

typedef struct
{
	char file[96];
	char format[8];
	char version[16];
	char name[96];
} nv_cheat_ref_t;

int  nv_cheats_lookup(const char* title_id, nv_cheat_ref_t* out, int max);
int  nv_cheats_install(const nv_cheat_ref_t* ref);
int  nv_cheats_toggle(nv_game_t* g);
char* nv_cheats_describe(const nv_game_t* g);

/* per-cheat control inside a GoldHEN .json file (nova_cheatmods.c) */
#define NV_MODS_MAX 128
typedef struct
{
	int  count;
	int  editable;                   /* json files only */
	char name[NV_MODS_MAX][96];
	char type[NV_MODS_MAX][16];
	int  shown[NV_MODS_MAX];         /* 1 = appears in GoldHEN's cheat menu */
} nv_mods_t;

int  nv_mods_load(const nv_game_t* g, nv_mods_t* m);
int  nv_mods_set_shown(const nv_game_t* g, nv_mods_t* m, int idx, int shown);

/* ===================================================================== */
/*  File explorer                                                         */
/* ===================================================================== */

typedef struct
{
	char name[256];
	int  is_dir;
	uint64_t size;
	time_t mtime;
	uint32_t mode;
	int  marked;
} nv_file_t;

enum nv_file_action
{
	ACT_OPEN, ACT_PLAY, ACT_COPY, ACT_CUT, ACT_PASTE, ACT_RENAME, ACT_DELETE, ACT_NEWDIR,
	ACT_ZIP, ACT_EXTRACT, ACT_DETAILS, ACT_PKG, ACT_LIBRARY, ACT_SHARE, ACT_QUEUE, ACT_COUNT
};

void nv_files_open(const char* path);
const char* nv_files_cwd(void);
int  nv_files_count(void);
nv_file_t* nv_files_get(int i);
void nv_files_reload(void);
int  nv_files_enter(int i);
int  nv_files_up(void);
int  nv_files_actions(int focus, int* out);
const char* nv_files_action_name(int act);
int  nv_files_action_icon(int act);
void nv_files_run(int act, int focus);
void nv_files_mark(int i);
int  nv_files_marked_count(void);
void nv_files_paste(void);
int  nv_files_clipboard_count(void);
int  nv_files_clipboard_cut(void);
const char* nv_files_root_name(int idx);
const char* nv_files_root_path(int idx);
int  nv_files_root_icon(int idx);
int  nv_files_root_count(void);
const char* nv_file_kind(const nv_file_t* f);
int  nv_file_icon(const nv_file_t* f, uint32_t* c1, uint32_t* c2);
void nv_human_size(uint64_t n, char* out, size_t size);
int  nv_pkg_info(const char* path, char* title, char* title_id, char* content_id, char* version, char* category);
int  nv_pkg_install(const char* path);
int  nv_path_protected(const char* path);      /* system folders Nova never deletes, moves or renames */

/* ===================================================================== */
/*  Media                                                                 */
/* ===================================================================== */

int  nv_is_audio_file(const char* name);
int  nv_is_video_file(const char* name);
int  nv_play_video(const char* path);
int  nv_video_active(void);
int  nv_play_media(const char* folder, const char* name);

int  nv_music_play(const char* folder, const char* file);
int  nv_music_play_list(const char* title, char* const* paths, int count, int start);
void nv_music_toggle(void);
void nv_music_pause(void);
void nv_music_stop(void);
void nv_music_seek(double seconds);
void nv_music_next(void);
void nv_music_prev(void);
void nv_music_select(int i);
void nv_music_set_shuffle(int on);
int  nv_music_shuffle(void);
int  nv_music_active(void);
int  nv_music_paused(void);
int  nv_music_current(void);
int  nv_music_count(void);
const char* nv_music_track(int i);             /* file name */
const char* nv_music_path(int i);              /* full path */
const char* nv_music_folder(void);             /* where it plays from */
const char* nv_music_error(void);
double nv_music_pos(void);
double nv_music_len(void);
void nv_music_tick(void);                      /* hand-over with the in-game plugin */

/* queue / playlist */
enum { NV_REPEAT_OFF, NV_REPEAT_ALL, NV_REPEAT_ONE };
int  nv_music_enqueue(const char* path, int play_next);   /* 1 added, 2 started playing, 0 failed */
int  nv_music_remove(int i);
int  nv_music_move(int i, int dir);            /* dir -1 up, +1 down; returns the new index */
void nv_music_clear(void);
int  nv_music_repeat(void);
void nv_music_set_repeat(int mode);
int  nv_music_volume(void);                    /* 0..100 */
void nv_music_set_volume(int v);
int  nv_music_save_queue(const char* name);    /* as a Library music folder; returns songs saved */

/* global music keys (main loop) and the small volume / track HUD */
void nv_music_keys(void);
void nv_music_hud(const char* text, int show_volume);
void nv_music_hud_draw(void);
int  nv_game_music_enable(int on);             /* installs / removes the GoldHEN plugin */
int  nv_game_music_installed(void);

/* Library: your own folders of songs and videos (nova_library.c) */
#define NV_LIB_PATH      "/data/novavault/library/"
#define NV_LIB_MAX_ITEMS 512

enum { LIB_MUSIC, LIB_VIDEOS, LIB_KINDS };

int  nv_lib_count(int kind);
const char* nv_lib_name(int kind, int i);
int  nv_lib_item_count(int kind, int i);
int  nv_lib_reload(int kind);
int  nv_lib_create(int kind, const char* name);
int  nv_lib_rename(int kind, int i, const char* name);
int  nv_lib_delete(int kind, int i);
int  nv_lib_add(int kind, int i, const char* path);
int  nv_lib_add_many(int kind, int i, char* const* paths, int n);   /* returns how many were new */
int  nv_lib_remove(int kind, int i, int item);
int  nv_lib_load(int kind, int i, char*** paths);   /* returns count, free with nv_lib_free */
void nv_lib_free(char** paths, int count);
int  nv_lib_save_copies(int kind, int i);           /* copy files into the PS4 */
int  nv_lib_kind_for(const char* file);              /* LIB_MUSIC / LIB_VIDEOS / -1 */
int  nv_lib_add_dialog(const char* path);            /* asks which folder */
void nv_lib_scan(void);                               /* finds all songs and videos (background) */
int  nv_lib_scanning(void);
int  nv_lib_scanned(void);
int  nv_lib_all_count(int kind);
int  nv_lib_all_load(int kind, char*** paths);
int  nv_lib_add_folder(int kind, int i, const char* dir);
void nv_files_pick_begin(int kind, int folder);       /* Files in "add to Library folder" mode */

/* ===================================================================== */
/*  Network                                                               */
/* ===================================================================== */

int  nv_ftp_start(int port);
void nv_ftp_stop(void);
int  nv_ftp_running(void);
int  nv_ftp_port(void);
int  nv_ftp_clients(void);
const char* nv_ftp_last_event(void);
void nv_ftp_tick(void);
int  nv_ftp_minutes_left(void);
const char* nv_local_ip(void);                 /* UI thread */
void nv_local_ip_r(char* out, size_t size);    /* any thread */
void nv_socket_safe(int fd);                   /* no SIGPIPE, send/recv time-outs */

/* phone & PC browser sharing (nova_web.c) */
int  nv_web_start(int port);
void nv_web_stop(void);
int  nv_web_running(void);
int  nv_web_port(void);
int  nv_web_clients(void);
const char* nv_web_last_event(void);
void nv_web_tick(void);
int  nv_web_minutes_left(void);

/* Nova settings */
typedef struct
{
	int ftp_port;
	int web_port;
	int bg_music;          /* keep music playing when leaving Now Playing */
	int skip_seconds;
	int live_bg;           /* moving background */
	int game_music;        /* "Music in games" GoldHEN plugin */
	int game_volume;       /* music volume inside games, % */
	int music_volume;      /* music volume in Nova Vault, % */
	int music_repeat;      /* NV_REPEAT_* */
	char last_game[16];
} nv_config_t;

extern nv_config_t nv_cfg;
void nv_config_load(void);
void nv_config_save(void);

/* ===================================================================== */
/*  System                                                                */
/* ===================================================================== */

int  nv_cpu_temp(void);
int  nv_soc_temp(void);
int  nv_fan_supported(void);
int  nv_fan_get_threshold(void);
int  nv_fan_set_threshold(int celsius);
int  nv_fan_mode(void);
void nv_fan_set_mode(int mode);
void nv_fan_tick(void);
int  nv_free_space_mb(const char* path, uint64_t* total_mb);

#define NV_FAN_DEFAULT   79
#define NV_FAN_MIN       45
#define NV_FAN_MAX       79

/* ===================================================================== */
/*  Store: downloads, homebrew, game updates (nova_dl.c, nova_store.c)    */
/* ===================================================================== */

#define NV_DL_PIECES 64
enum { DL_QUEUED, DL_RUNNING, DL_PAUSED, DL_DONE, DL_FAILED, DL_CANCELLED, DL_INSTALLED };
enum { DL_KIND_FILE, DL_KIND_PKG, DL_KIND_GOLDHEN_PATCHES };

typedef struct
{
	int id;
	char title[160];
	char tid[16];
	char dest[512];
	char* urls[NV_DL_PIECES];
	uint64_t sizes[NV_DL_PIECES];
	int n_urls;
	volatile uint64_t total, done;
	volatile double speed;          /* bytes per second */
	volatile int state;
	int kind;
	int install;                    /* install / unpack when finished */
	char err[128];
	int seen_state;                 /* state the main thread last reacted to (nv_dl_tick) */
} nv_dl_t;

void nv_dl_init(void);
int  nv_dl_add(const char* title, const char* tid, const char* dest, char* const* urls, const uint64_t* sizes, int n, int kind, int install);
int  nv_dl_count(void);
nv_dl_t* nv_dl_get(int i);              /* newest first */
int  nv_dl_active(void);
int  nv_dl_pending(void);
void nv_dl_pause(nv_dl_t* j);
void nv_dl_resume(nv_dl_t* j);
void nv_dl_cancel(nv_dl_t* j);
void nv_dl_remove(nv_dl_t* j, int delete_file);
int  nv_dl_finish(nv_dl_t* j);          /* install / unpack now */
void nv_dl_tick(void);

enum { APP_OTHER, APP_GAME, APP_EMULATOR, APP_UTILITY, APP_MEDIA, APP_PLUGIN, APP_CATS };

typedef struct
{
	char tid[16];
	char name[96];
	char author[64];
	char* desc;
	char category[32];
	int  cat;
	char image[256];
	char package[256];
	char version[16];
	char size[24];
	char fw[16];
	char updated[16];
	long long downloads;
} nv_app_t;

void nv_store_load(int force);
int  nv_store_state(void);              /* 0 idle, 1 loading, 2 ready, 3 failed */
int  nv_store_count(void);
nv_app_t* nv_store_app(int i);
void nv_store_package_url(const nv_app_t* a, char* out, size_t size);
struct t_png_texture* nv_store_cover(nv_app_t* a);

enum { UPD_CHECKING, UPD_NONE, UPD_CURRENT, UPD_AVAILABLE };

typedef struct
{
	char tid[16];
	char name[128];
	char installed[16];
	char latest[16];
	char manifest[512];
	uint64_t size;
	volatile int state;
} nv_update_t;

void nv_updates_check(void);
int  nv_updates_busy(void);
int  nv_updates_count(void);
nv_update_t* nv_update(int i);
int  nv_updates_available(void);
int  nv_update_download(nv_update_t* u);

int  nv_patches_download(void);
int  nv_patches_installed(void);
int  nv_patches_for(const char* tid, char names[][96], char vers[][16], int max);

void nv_menu_store(void);
void nv_store_enter(void);

#endif
