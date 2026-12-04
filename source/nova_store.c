/*
 * Nova Vault - Store data:
 *  - homebrew apps from the PS4 Homebrew Store database (api.pkg-zone.com)
 *  - official game updates from Sony's update server, for the games you
 *    have installed
 *  - GoldHEN game patches (60 FPS, resolution ... ) from the GoldHEN
 *    patch repository
 * Everything that touches the network runs in background threads.
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <pthread.h>
#include <time.h>
#include <sys/stat.h>
#include <curl/curl.h>
#include <sqlite3.h>
#include <mbedtls/md.h>
#include <SDL2/SDL.h>
#include <mini18n.h>

#include "saves.h"
#include "menu.h"
#include "common.h"
#include "util.h"
#include "settings.h"
#include "nova.h"

#define STORE_URL        "https://api.pkg-zone.com"
#define STORE_DB         APOLLO_PATH "cache/store.db"
#define COVER_DIR        APOLLO_PATH "cache/covers/"
#define PATCHES_URL      "https://goldhen.github.io/GoldHEN_Patch_Repository/patch1.zip"
#define PATCHES_DIR      NV_GOLDHEN_PATH "patches/json/"
#define UPDATE_KEY       "AD62E37F905E06BC19593142281C112CEC0E7EC3E97EFDCAEFCDBAAFA6378D84"

void* open_sqlite_db(const char* db_path);

/* ===================================================================== */
/*  Small HTTP helpers (own handle, safe in threads)                      */
/* ===================================================================== */

typedef struct { char* p; size_t n; } mem_t;

static size_t _mem_write(void* ptr, size_t size, size_t nmemb, void* user)
{
	mem_t* m = user;
	size_t add = size * nmemb;
	char* g = realloc(m->p, m->n + add + 1);
	if (!g) return 0;
	m->p = g;
	memcpy(m->p + m->n, ptr, add);
	m->n += add;
	m->p[m->n] = 0;
	return add;
}

static CURL* _curl(const char* url)
{
	CURL* c = curl_easy_init();
	if (!c) return NULL;
	curl_easy_setopt(c, CURLOPT_URL, url);
	curl_easy_setopt(c, CURLOPT_USERAGENT, "StoreHAX/GL-0x9000000");
	curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
	curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 0L);
	curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(c, CURLOPT_FAILONERROR, 1L);
	curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
	curl_easy_setopt(c, CURLOPT_TIMEOUT, 60L);
	return c;
}

static char* _get_text(const char* url)
{
	mem_t m = { NULL, 0 };
	CURL* c = _curl(url);
	if (!c) return NULL;
	curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, _mem_write);
	curl_easy_setopt(c, CURLOPT_WRITEDATA, &m);
	CURLcode rc = curl_easy_perform(c);
	curl_easy_cleanup(c);
	if (rc != CURLE_OK)
	{
		free(m.p);
		return NULL;
	}
	return m.p;
}

static int _get_file(const char* url, const char* path)
{
	char tmp[512];
	snprintf(tmp, sizeof(tmp), "%s.part", path);
	mkdirs(path);

	FILE* f = fopen(tmp, "wb");
	if (!f) return 0;
	CURL* c = _curl(url);
	if (!c) { fclose(f); return 0; }
	curl_easy_setopt(c, CURLOPT_TIMEOUT, 180L);
	curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, fwrite);
	curl_easy_setopt(c, CURLOPT_WRITEDATA, f);
	CURLcode rc = curl_easy_perform(c);
	curl_easy_cleanup(c);
	fclose(f);

	if (rc != CURLE_OK)
	{
		unlink(tmp);
		return 0;
	}
	unlink(path);
	return rename(tmp, path) == 0;
}

/* value of attribute 'name' inside the tag that starts at 'tag' */
static int _attr(const char* tag, const char* name, char* out, size_t size)
{
	char pat[48];
	const char* end = strchr(tag, '>');
	snprintf(pat, sizeof(pat), " %s=\"", name);
	const char* p = strstr(tag, pat);
	out[0] = 0;
	if (!p || (end && p > end)) return 0;
	p += strlen(pat);
	const char* q = strchr(p, '"');
	if (!q) return 0;
	size_t n = (size_t)(q - p) < size - 1 ? (size_t)(q - p) : size - 1;
	memcpy(out, p, n);
	out[n] = 0;
	return 1;
}

/* string or number after "key": in a JSON object, starting at p */
static int _json(const char* p, const char* end, const char* key, char* out, size_t size)
{
	char pat[48];
	snprintf(pat, sizeof(pat), "\"%s\"", key);
	const char* k = strstr(p, pat);
	out[0] = 0;
	if (!k || (end && k >= end)) return 0;
	k += strlen(pat);
	while (*k == ' ' || *k == ':' || *k == '\t' || *k == '\n' || *k == '\r') k++;
	size_t n = 0;
	if (*k == '"')
	{
		for (k++; *k && *k != '"' && n < size - 1; k++)
		{
			if (*k == '\\' && k[1]) k++;
			out[n++] = *k;
		}
	}
	else
		while (*k && *k != ',' && *k != '}' && *k != ']' && *k != ' ' && n < size - 1)
			out[n++] = *k++;
	out[n] = 0;
	return 1;
}

/* ===================================================================== */
/*  Homebrew catalog                                                      */
/* ===================================================================== */

static nv_app_t* apps = NULL;
static int app_n = 0;
static volatile int cat_state = 0;    /* 0 idle, 1 loading, 2 ready, 3 failed, 4 downloaded (read it on the main thread) */
static pthread_mutex_t cat_lock = PTHREAD_MUTEX_INITIALIZER;

static char* _col(sqlite3_stmt* st, int i)
{
	const unsigned char* t = sqlite3_column_text(st, i);
	return strdup(t ? (const char*) t : "");
}

static void _copy(char* dst, size_t size, sqlite3_stmt* st, int i)
{
	const unsigned char* t = sqlite3_column_text(st, i);
	snprintf(dst, size, "%s", t ? (const char*) t : "");
}

static int _classify(const char* raw)
{
	char low[32];
	int i = 0;
	for (; raw[i] && i < 31; i++) low[i] = (raw[i] >= 'A' && raw[i] <= 'Z') ? raw[i] + 32 : raw[i];
	low[i] = 0;
	if (strstr(low, "emu")) return APP_EMULATOR;
	if (strstr(low, "game")) return APP_GAME;
	if (strstr(low, "util") || strstr(low, "tool")) return APP_UTILITY;
	if (strstr(low, "media") || strstr(low, "music") || strstr(low, "video")) return APP_MEDIA;
	if (strstr(low, "plugin")) return APP_PLUGIN;
	return APP_OTHER;
}

static int _load_db(void)
{
	sqlite3* db = open_sqlite_db(STORE_DB);
	sqlite3_stmt* st = NULL;
	nv_app_t* list = NULL;
	int n = 0, cap = 0;

	if (!db) return 0;
	const char* q2 = "SELECT id, name, Author, desc, desc_1, desc_2, apptype, image, package, version, Size, pv, releaseddate, number_downloads,"
		" ps5_version, ps5_Size FROM homebrews ORDER BY releaseddate DESC, pid DESC";
	const char* q1 = "SELECT id, name, Author, desc, desc_1, desc_2, apptype, image, package, version, Size, pv, releaseddate, number_downloads,"
		" NULL, NULL FROM homebrews ORDER BY releaseddate DESC, pid DESC";
	if (sqlite3_prepare_v2(db, q2, -1, &st, NULL) != SQLITE_OK && sqlite3_prepare_v2(db, q1, -1, &st, NULL) != SQLITE_OK)
	{
		LOG("store.db query: %s", sqlite3_errmsg(db));
		sqlite3_close(db);
		return 0;
	}

	while (sqlite3_step(st) == SQLITE_ROW)
	{
		char ps5v[16], ps5s[24], v[16], sz[24];
		_copy(ps5v, sizeof(ps5v), st, 14);
		_copy(ps5s, sizeof(ps5s), st, 15);
		_copy(v, sizeof(v), st, 9);
		_copy(sz, sizeof(sz), st, 10);
		/* PS5-only entries repeat the PS5 build in the main columns */
		if (ps5v[0] && !strcmp(v, ps5v) && !strcmp(sz, ps5s))
			continue;

		if (n == cap)
		{
			cap = cap ? cap * 2 : 256;
			nv_app_t* g = realloc(list, cap * sizeof(nv_app_t));
			if (!g) break;
			list = g;
		}
		nv_app_t* a = &list[n];
		memset(a, 0, sizeof(*a));
		_copy(a->tid, sizeof(a->tid), st, 0);
		if (!a->tid[0]) continue;
		_copy(a->name, sizeof(a->name), st, 1);
		_copy(a->author, sizeof(a->author), st, 2);
		if (!strcmp(a->author, "-//-")) a->author[0] = 0;
		char *d0 = _col(st, 3), *d1 = _col(st, 4), *d2 = _col(st, 5);
		size_t dn = strlen(d0) + strlen(d1) + strlen(d2) + 4;
		a->desc = malloc(dn);
		if (a->desc) snprintf(a->desc, dn, "%s%s%s%s%s", d0, d1[0] ? "\n" : "", d1, d2[0] ? "\n" : "", d2);
		free(d0); free(d1); free(d2);
		_copy(a->category, sizeof(a->category), st, 6);
		a->cat = _classify(a->category);
		_copy(a->image, sizeof(a->image), st, 7);
		_copy(a->package, sizeof(a->package), st, 8);
		snprintf(a->version, sizeof(a->version), "%s", v);
		snprintf(a->size, sizeof(a->size), "%s", sz);
		_copy(a->fw, sizeof(a->fw), st, 11);
		_copy(a->updated, sizeof(a->updated), st, 12);
		a->downloads = sqlite3_column_int64(st, 13);
		n++;
	}
	sqlite3_finalize(st);
	sqlite3_close(db);

	pthread_mutex_lock(&cat_lock);
	for (int i = 0; i < app_n; i++) free(apps[i].desc);
	free(apps);
	apps = list;
	app_n = n;
	pthread_mutex_unlock(&cat_lock);

	LOG("Store: %d apps", n);
	return n > 0;
}

static void* _catalog_thread(void* arg)
{
	int force = (int)(intptr_t) arg;
	struct stat st;
	int fresh = stat(STORE_DB, &st) == 0 && time(NULL) - st.st_mtime < 6 * 3600;

	if (force || !fresh)
	{
		if (!_get_file(STORE_URL "/store.db", STORE_DB) && stat(STORE_DB, &st) != 0)
		{
			cat_state = 3;
			return NULL;
		}
	}

	/* the database is read on the main thread (_finish_load): Apollo's sqlite
	 * helper registers its memory VFS on every open and the main thread opens
	 * save / app databases too, so two threads must not use it at once */
	cat_state = 4;
	return NULL;
}

static void _finish_load(void)
{
	if (cat_state == 4)
		cat_state = _load_db() ? 2 : 3;
}

void nv_store_load(int force)
{
	pthread_t t;
	_finish_load();
	if (cat_state == 1 || cat_state == 4) return;
	if (cat_state == 2 && !force) return;
	cat_state = 1;
	if (pthread_create(&t, NULL, &_catalog_thread, (void*)(intptr_t) force) == 0)
		pthread_detach(t);
	else
		cat_state = 3;
}

int nv_store_state(void)        { _finish_load(); return cat_state == 4 ? 1 : cat_state; }
int nv_store_count(void)        { _finish_load(); return cat_state == 2 ? app_n : 0; }
nv_app_t* nv_store_app(int i)   { return (cat_state == 2 && i >= 0 && i < app_n) ? &apps[i] : NULL; }

/* full download link of an app */
void nv_store_package_url(const nv_app_t* a, char* out, size_t size)
{
	if (!strncmp(a->package, "http", 4))
		snprintf(out, size, "%s", a->package);
	else
		snprintf(out, size, "%s/%s", STORE_URL, a->package[0] == '/' ? a->package + 1 : a->package);
}

/* ---------- covers (one at a time, in the background) ---------- */

static char cover_want[16] = "";
static char cover_ready[16] = "";
static volatile int cover_busy = 0;
static png_texture cover_tex;
static char cover_tex_tid[16] = "";

int nv_load_texture(const char* path, png_texture* out);

/* the thread gets its own copy: the catalog can be reloaded (and the app
 * list freed) while a cover is still downloading */
typedef struct { char tid[16]; char image[sizeof(((nv_app_t*) 0)->image)]; } cover_job_t;

static void* _cover_thread(void* arg)
{
	cover_job_t* a = arg;
	char path[256], url[512];

	snprintf(path, sizeof(path), COVER_DIR "%s.png", a->tid);
	if (file_exists(path) != SUCCESS)
	{
		if (!strncmp(a->image, "http", 4)) snprintf(url, sizeof(url), "%s", a->image);
		else snprintf(url, sizeof(url), "%s/%s", STORE_URL, a->image[0] == '/' ? a->image + 1 : a->image);
		_get_file(url, path);
	}
	pthread_mutex_lock(&cat_lock);
	snprintf(cover_ready, sizeof(cover_ready), "%s", a->tid);
	pthread_mutex_unlock(&cat_lock);
	free(a);
	cover_busy = 0;
	return NULL;
}

struct t_png_texture* nv_store_cover(nv_app_t* a)
{
	char path[256];

	if (!a) return NULL;
	if (!strcmp(cover_tex_tid, a->tid))
		return cover_tex.texture ? &cover_tex : NULL;

	/* the file is ready: make the texture on this (the render) thread */
	pthread_mutex_lock(&cat_lock);
	int ready = !strcmp(cover_ready, a->tid);
	pthread_mutex_unlock(&cat_lock);
	if (ready)
	{
		if (cover_tex.texture) SDL_DestroyTexture(cover_tex.texture);
		memset(&cover_tex, 0, sizeof(cover_tex));
		snprintf(cover_tex_tid, sizeof(cover_tex_tid), "%s", a->tid);
		snprintf(path, sizeof(path), COVER_DIR "%s.png", a->tid);
		nv_load_texture(path, &cover_tex);
		return cover_tex.texture ? &cover_tex : NULL;
	}

	if (!cover_busy && strcmp(cover_want, a->tid) && a->image[0])
	{
		pthread_t t;
		cover_job_t* job = calloc(1, sizeof(cover_job_t));
		if (!job)
			return NULL;
		snprintf(job->tid, sizeof(job->tid), "%s", a->tid);
		snprintf(job->image, sizeof(job->image), "%s", a->image);
		snprintf(cover_want, sizeof(cover_want), "%s", a->tid);
		cover_busy = 1;
		if (pthread_create(&t, NULL, &_cover_thread, job) == 0)
			pthread_detach(t);
		else
		{
			cover_busy = 0;
			free(job);
		}
	}
	return NULL;
}

/* ===================================================================== */
/*  Official game updates                                                 */
/* ===================================================================== */

static nv_update_t* upd = NULL;
static int upd_n = 0;
static volatile int upd_busy = 0;

static void _update_url(const char* tid, char* out, size_t size)
{
	unsigned char key[32], mac[32];
	char msg[32], hex[65];

	const char* hexkey = UPDATE_KEY;
	for (int i = 0; i < 32; i++)
	{
		unsigned v;
		sscanf(hexkey + i * 2, "%2x", &v);
		key[i] = (unsigned char) v;
	}
	snprintf(msg, sizeof(msg), "np_%s", tid);
	mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), key, 32, (const unsigned char*) msg, strlen(msg), mac);
	for (int i = 0; i < 32; i++)
		snprintf(hex + i * 2, 3, "%02x", mac[i]);

	snprintf(out, size, "https://gs-sec.ww.np.dl.playstation.net/plo/np/%s/%s/%s-ver.xml", tid, hex, tid);
}

static void _check_one(nv_update_t* u)
{
	char url[256];

	_update_url(u->tid, url, sizeof(url));
	char* xml = _get_text(url);
	if (!xml)
	{
		u->state = UPD_NONE;        /* no update was ever released (404) */
		return;
	}

	/* the last <package> is the newest version */
	const char* pkg = NULL;
	for (const char* p = strstr(xml, "<package "); p; p = strstr(p + 1, "<package "))
		pkg = p;

	if (!pkg)
	{
		u->state = UPD_NONE;
		free(xml);
		return;
	}

	char size[32];
	_attr(pkg, "version", u->latest, sizeof(u->latest));
	_attr(pkg, "size", size, sizeof(size));
	_attr(pkg, "manifest_url", u->manifest, sizeof(u->manifest));
	if (!u->manifest[0])
		_attr(pkg, "url", u->manifest, sizeof(u->manifest));
	u->size = strtoull(size, NULL, 10);
	free(xml);

	u->state = (u->latest[0] && strcmp(u->latest, u->installed) > 0) ? UPD_AVAILABLE : UPD_CURRENT;
}

static void* _updates_thread(void* arg)
{
	(void) arg;
	for (int i = 0; i < upd_n; i++)
		if (upd[i].state == UPD_CHECKING)
			_check_one(&upd[i]);
	upd_busy = 0;
	return NULL;
}

void nv_updates_check(void)
{
	pthread_t t;

	if (upd_busy) return;

	/* (re)build the list from the installed games */
	int n = nv_games_count();
	nv_update_t* list = calloc(n ? n : 1, sizeof(nv_update_t));
	if (!list) return;
	for (int i = 0; i < n; i++)
	{
		nv_game_t* g = nv_game(i);
		snprintf(list[i].tid, sizeof(list[i].tid), "%s", g->title_id);
		snprintf(list[i].name, sizeof(list[i].name), "%s", g->name);
		snprintf(list[i].installed, sizeof(list[i].installed), "%s", g->app_ver);
		list[i].state = UPD_CHECKING;
	}
	free(upd);
	upd = list;
	upd_n = n;

	upd_busy = 1;
	if (pthread_create(&t, NULL, &_updates_thread, NULL) == 0)
		pthread_detach(t);
	else
		upd_busy = 0;
}

int nv_updates_busy(void)            { return upd_busy; }
int nv_updates_count(void)           { return upd_n; }
nv_update_t* nv_update(int i)        { return (i >= 0 && i < upd_n) ? &upd[i] : NULL; }

int nv_updates_available(void)
{
	int n = 0;
	for (int i = 0; i < upd_n; i++)
		n += upd[i].state == UPD_AVAILABLE;
	return n;
}

/* reads the update's piece list and queues the download (blocking, short) */
int nv_update_download(nv_update_t* u)
{
	char dest[512], json_url[600];
	char* urls[NV_DL_PIECES];
	uint64_t sizes[NV_DL_PIECES];
	int n = 0;

	if (!u->manifest[0])
		return 0;

	snprintf(dest, sizeof(dest), APOLLO_PATH "downloads/%s-update-%s.pkg", u->tid, u->latest);

	/* a direct .pkg link */
	if (strstr(u->manifest, ".pkg") && !strstr(u->manifest, ".json"))
	{
		urls[0] = u->manifest;
		sizes[0] = u->size;
		char title[160];
		snprintf(title, sizeof(title), "%s %s %s", u->name, _("update"), u->latest);
		return nv_dl_add(title, u->tid, dest, urls, sizes, 1, DL_KIND_PKG, 1) > 0;
	}

	snprintf(json_url, sizeof(json_url), "%s", u->manifest);
	init_loading_screen(_("Getting the update's file list..."));
	char* js = _get_text(json_url);
	stop_loading_screen();
	if (!js)
		return 0;

	/* "pieces": [ { "url": "...", "fileOffset": 0, "fileSize": 123, ... }, ... ] in order */
	const char* p = strstr(js, "\"pieces\"");
	while (p && n < NV_DL_PIECES)
	{
		const char* obj = strchr(p, '{');
		if (!obj) break;
		const char* end = strchr(obj, '}');
		if (!end) break;
		char url[512], fs[32];
		if (_json(obj, end, "url", url, sizeof(url)) && url[0])
		{
			_json(obj, end, "fileSize", fs, sizeof(fs));
			if ((urls[n] = strdup(url)) != NULL)
			{
				sizes[n] = strtoull(fs, NULL, 10);
				n++;
			}
		}
		p = end + 1;
		while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++;
		if (*p != ',') break;
	}
	free(js);

	if (!n)
		return 0;

	char title[160];
	snprintf(title, sizeof(title), "%s %s %s", u->name, _("update"), u->latest);
	int id = nv_dl_add(title, u->tid, dest, urls, sizes, n, DL_KIND_PKG, 1);
	for (int i = 0; i < n; i++) free(urls[i]);
	return id > 0;
}

/* ===================================================================== */
/*  GoldHEN game patches                                                  */
/* ===================================================================== */

int nv_patches_download(void)
{
	char* urls[1] = { PATCHES_URL };
	return nv_dl_add(_("GoldHEN game patches"), "", APOLLO_PATH "downloads/goldhen_patches.zip", urls, NULL, 1, DL_KIND_GOLDHEN_PATCHES, 0) > 0;
}

int nv_patches_installed(void)
{
	return dir_exists(PATCHES_DIR) == SUCCESS;
}

/* names of the patches GoldHEN has for a game (and for which version) */
int nv_patches_for(const char* tid, char names[][96], char vers[][16], int max)
{
	char path[256];
	int n = 0;

	snprintf(path, sizeof(path), PATCHES_DIR "%s.json", tid);
	char* js = readTextFile(path);
	if (!js) return 0;

	for (const char* p = strstr(js, "\"name\""); p && n < max; p = strstr(p + 6, "\"name\""))
	{
		/* each patch object holds a name and an app_ver */
		const char* end = strchr(p, '}');
		_json(p, end, "name", names[n], 96);
		const char* back = p;
		while (back > js && *back != '{') back--;
		if (!_json(back, end, "app_ver", vers[n], 16))
			vers[n][0] = 0;
		int dup = 0;
		for (int k = 0; k < n; k++)
			if (!strcmp(names[k], names[n]) && !strcmp(vers[k], vers[n])) dup = 1;
		if (names[n][0] && !dup) n++;
	}
	free(js);
	return n;
}
