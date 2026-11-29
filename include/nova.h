/*
 * Nova Vault - UI kit and feature modules
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#ifndef NOVA_H
#define NOVA_H

#include <stdint.h>
#include <stddef.h>
#include <time.h>
#include "types.h"

/* ---------- Palette (RGBA, alpha in the low byte like the rest of Apollo) ---------- */
#define NV_BG            0x0B0F1AFF
#define NV_GLASS         0x141B2BD8   /* translucent panel */
#define NV_GLASS_HI      0x1B2540F0   /* selected row / raised card */
#define NV_GLASS_LO      0x0E1320C8
#define NV_BORDER        0x2B365480
#define NV_TEXT          0xEEF2FAFF
#define NV_MUTED         0x9AA6BFFF
#define NV_FAINT         0x6B7794FF
#define NV_ACCENT        0x4D8DFFFF
#define NV_ACCENT_DEEP   0x2E6BE6FF
#define NV_ACCENT_SOFT   0x4D8DFF40
#define NV_OK            0x3DD68CFF
#define NV_OK_SOFT       0x3DD68C30
#define NV_WARN          0xF5B544FF
#define NV_WARN_SOFT     0xF5B54430
#define NV_DANGER        0xFF6B7AFF
#define NV_DANGER_SOFT   0xFF6B7A30
#define NV_VIOLET        0xB79BFFFF

/* text sizes (glyph w, h) at 1920x1080 */
#define NV_FONT_HERO     78, 70
#define NV_FONT_TITLE    62, 56
#define NV_FONT_BODY     48, 44
#define NV_FONT_SMALL    40, 36
#define NV_FONT_TINY     34, 30

/* ---------- Animation ---------- */
void  nv_frame_begin(void);                       /* call once per frame */
float nv_dt(void);                                /* seconds since last frame */
float nv_spring(float current, float target, float stiffness);
float nv_ease_out(float t);                       /* cubic ease-out, t in 0..1 */
void  nv_screen_enter(void);                      /* start the enter animation of a screen */
float nv_screen_t(void);                          /* 0..1 progress of the enter animation */
uint32_t nv_alpha(uint32_t rgba, float a);        /* scale alpha by a (0..1) */

/* ---------- Drawing ---------- */
void nv_fill_rect(int x, int y, int w, int h, uint32_t rgba);
void nv_fill_round(int x, int y, int w, int h, int r, uint32_t rgba);
void nv_fill_round_vgrad(int x, int y, int w, int h, int r, uint32_t top, uint32_t bottom);
void nv_stroke_round(int x, int y, int w, int h, int r, int t, uint32_t rgba);
void nv_fill_circle(int cx, int cy, int r, uint32_t rgba);
void nv_fill_triangle(float x1, float y1, float x2, float y2, float x3, float y3, uint32_t rgba);
void nv_shadow(int x, int y, int w, int h, int r, float a);
void nv_panel(int x, int y, int w, int h, float a);          /* glass panel with soft shadow */
void nv_highlight(int key, int x, int y, int w, int h, float a); /* spring-animated selection pill */
void nv_progress(int x, int y, int w, int h, float frac, uint32_t rgba);
void nv_select_bar(int key, int x, int y, int w, int h, uint8_t alpha);
void nv_toggle(int x, int y, int on, float a);                /* 76x40 switch */

int  nv_text(int x, int y, const char* s, int sw, int sh, uint32_t rgba);
int  nv_text_right(int x, int y, const char* s, int sw, int sh, uint32_t rgba);
int  nv_text_center(int cx, int y, const char* s, int sw, int sh, uint32_t rgba);
int  nv_text_width(const char* s, int sw, int sh);
void nv_text_fit(int x, int y, int maxw, const char* s, int sw, int sh, uint32_t rgba);
int  nv_pill(int x, int y, const char* s, uint32_t fg, uint32_t bg, float a); /* returns width */
void nv_header(const char* title, const char* subtitle, float a);
void nv_icon_tile(int x, int y, int size, const char* label, uint32_t bg, float a);

/* ---------- Main dashboard ---------- */
void nv_draw_dashboard(int sel);
int  nv_dashboard_count(void);
int  nv_dashboard_target(int sel);                /* menu id of a sidebar item */

/* ---------- Installed games ---------- */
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

int  nv_games_scan(void);                         /* returns count */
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
	char file[96];         /* CUSA00411_01.27.json */
	char format[8];        /* json / shn / mc4 */
	char version[16];
	char name[96];
} nv_cheat_ref_t;

int  nv_cheats_lookup(const char* title_id, nv_cheat_ref_t* out, int max);  /* every version online */
int  nv_cheats_install(const nv_cheat_ref_t* ref);
int  nv_cheats_toggle(nv_game_t* g);
char* nv_cheats_describe(const nv_game_t* g);     /* malloc'd text listing the cheat names */

/* ---------- File explorer ---------- */
typedef struct
{
	char name[256];
	int  is_dir;
	uint64_t size;
	time_t mtime;
	uint32_t mode;
	int  marked;
} nv_file_t;

void nv_files_open(const char* path);
const char* nv_files_cwd(void);
int  nv_files_count(void);
nv_file_t* nv_files_get(int i);
void nv_files_reload(void);
int  nv_files_enter(int i);                       /* 1 if a folder was entered */
int  nv_files_up(void);
void nv_files_action_menu(int i);
int  nv_files_actions(int focus, int* out);        /* fills action ids, returns count */
const char* nv_files_action_name(int act);
void nv_files_run(int act, int focus);
void nv_files_mark(int i);
void nv_files_paste(void);
int  nv_files_clipboard_count(void);
int  nv_files_clipboard_cut(void);
const char* nv_files_root_name(int idx);
const char* nv_files_root_path(int idx);
int  nv_files_root_count(void);
int  nv_pkg_info(const char* path, char* title, char* title_id, char* content_id, char* version, char* category);
int  nv_pkg_install(const char* path);

/* ---------- Network ---------- */
int  nv_ftp_start(int port);
void nv_ftp_stop(void);
int  nv_ftp_running(void);
int  nv_ftp_port(void);
int  nv_ftp_clients(void);
const char* nv_ftp_last_event(void);
void nv_ftp_tick(void);                           /* auto-off timer */
int  nv_ftp_minutes_left(void);
const char* nv_local_ip(void);

/* ---------- System ---------- */
int  nv_cpu_temp(void);                           /* -1 when not available */
int  nv_soc_temp(void);
int  nv_fan_get_threshold(void);
int  nv_fan_set_threshold(int celsius);
int  nv_fan_mode(void);                           /* 0 = factory, 1 = auto safety, 2 = manual */
void nv_fan_set_mode(int mode);
void nv_fan_tick(void);                           /* auto safety controller */
int  nv_free_space_mb(const char* path, uint64_t* total_mb);

#define NV_FAN_DEFAULT   79
#define NV_FAN_MIN       45
#define NV_FAN_MAX       79

/* ---------- Media (nova_music.c, nova_video.c) ---------- */
int  nv_is_audio_file(const char* name);
int  nv_is_video_file(const char* name);
int  nv_play_video(const char* path);
int  nv_video_active(void);
int  nv_play_media(const char* folder, const char* name);   /* 1 if it was a video or song */
int  nv_music_play(const char* folder, const char* file);
void nv_music_toggle(void);
void nv_music_pause(void);
void nv_music_stop(void);
void nv_music_seek(double seconds);
void nv_music_next(void);
void nv_music_prev(void);
void nv_music_select(int i);
int  nv_music_active(void);
int  nv_music_paused(void);
int  nv_music_current(void);
int  nv_music_count(void);
const char* nv_music_track(int i);
const char* nv_music_folder(void);
const char* nv_music_error(void);
double nv_music_pos(void);
double nv_music_len(void);

/* ---------- Screens (menu_nova.c) ---------- */
void nv_menu_music(void);
int  nv_draw_mini_player(int x, int y, int w, float a);
void nv_menu_games(void);
void nv_menu_game_detail(void);
void nv_menu_files(void);
void nv_menu_network(void);
void nv_menu_stream(void);
void nv_menu_system(void);
void nv_enter_menu(int id);

#endif
