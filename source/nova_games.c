/*
 * Nova Vault - installed games, exact game versions and GoldHEN cheats
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 *
 * Game version: the larger of APP_VER and VERSION in app.db, the same rule
 * PS4 Cheats Manager uses, so a patched game reports its patch version.
 * GoldHEN cheat files are named TITLEID_VERSION.ext, so they are matched to
 * that exact version. Disabled cheat files get a "-disabled" suffix, which
 * GoldHEN ignores (same convention as PS4 Cheats Manager).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <time.h>
#include <sys/stat.h>
#include <sqlite3.h>
#include <mini18n.h>

#include "saves.h"
#include "common.h"
#include "sfo.h"
#include "settings.h"
#include "nova.h"

#define MAX_GAMES 512

static nv_game_t* games = NULL;
static int games_count = 0;

static const char* cheat_formats[] = { "json", "shn", "mc4" };

static int _is_title_id(const char* s)
{
	if (strlen(s) != 9)
		return 0;

	for (int i = 0; i < 4; i++)
		if (s[i] < 'A' || s[i] > 'Z') return 0;
	for (int i = 4; i < 9; i++)
		if (s[i] < '0' || s[i] > '9') return 0;

	return 1;
}

static int _count_saves(const char* title_id)
{
	char path[256];
	struct dirent* d;
	DIR* dir;
	int n = 0;

	snprintf(path, sizeof(path), SAVES_PATH_HDD "%s/", apollo_config.user_id, title_id);
	if ((dir = opendir(path)) == NULL)
		return 0;

	while ((d = readdir(dir)) != NULL)
	{
		size_t len = strlen(d->d_name);
		if (len > 4 && strcmp(d->d_name + len - 4, ".bin") == 0)
			n++;
	}

	closedir(dir);
	return n;
}

static void _appdb_value(sqlite3* db, const char* title_id, const char* key, char* out, size_t size)
{
	sqlite3_stmt* res;
	char* query;

	out[0] = 0;
	if (!db)
		return;

	query = sqlite3_mprintf("SELECT val FROM tbl_appinfo WHERE titleId = %Q AND key = %Q", title_id, key);
	if (sqlite3_prepare_v2(db, query, -1, &res, NULL) == SQLITE_OK)
	{
		if (sqlite3_step(res) == SQLITE_ROW && sqlite3_column_text(res, 0))
			snprintf(out, size, "%s", (const char*) sqlite3_column_text(res, 0));
		sqlite3_finalize(res);
	}
	sqlite3_free(query);
}

static void _sfo_value(const char* title_id, const char* key, char* out, size_t size)
{
	char path[256];
	sfo_context_t* sfo = sfo_alloc();
	char* val;

	snprintf(path, sizeof(path), "/system_data/priv/appmeta/%s/param.sfo", title_id);
	if (sfo_read(sfo, path) == 0 && (val = (char*) sfo_get_param_value(sfo, key)) != NULL)
		snprintf(out, size, "%s", val);

	sfo_free(sfo);
}

static int _game_cmp(const void* a, const void* b)
{
	return strcasecmp(((const nv_game_t*) a)->name, ((const nv_game_t*) b)->name);
}

int nv_games_scan(void)
{
	struct dirent* d;
	DIR* dir;
	sqlite3* db;
	char cat[16];

	if (!games)
		games = calloc(MAX_GAMES, sizeof(nv_game_t));
	if (!games)
		return 0;

	games_count = 0;
	if ((dir = opendir("/user/app")) == NULL)
		return 0;

	db = open_sqlite_db(APP_DB_PATH_HDD);

	while ((d = readdir(dir)) != NULL && games_count < MAX_GAMES)
	{
		if (!_is_title_id(d->d_name))
			continue;

		nv_game_t* g = &games[games_count];
		memset(g, 0, sizeof(*g));
		snprintf(g->title_id, sizeof(g->title_id), "%s", d->d_name);

		_appdb_value(db, g->title_id, "CATEGORY", cat, sizeof(cat));
		if (cat[0] == 0)
			_sfo_value(g->title_id, "CATEGORY", cat, sizeof(cat));
		// keep games ("gd") and skip system/media apps ("gde" is used by homebrew too, keep those)
		if (cat[0] && cat[0] != 'g')
			continue;

		_appdb_value(db, g->title_id, "TITLE", g->name, sizeof(g->name));
		if (!g->name[0])
			_sfo_value(g->title_id, "TITLE", g->name, sizeof(g->name));
		if (!g->name[0])
			snprintf(g->name, sizeof(g->name), "%s", g->title_id);

		char app_ver[16] = "", version[16] = "";
		_appdb_value(db, g->title_id, "APP_VER", app_ver, sizeof(app_ver));
		_appdb_value(db, g->title_id, "VERSION", version, sizeof(version));
		if (!app_ver[0]) _sfo_value(g->title_id, "APP_VER", app_ver, sizeof(app_ver));
		if (!version[0]) _sfo_value(g->title_id, "VERSION", version, sizeof(version));

		snprintf(g->base_ver, sizeof(g->base_ver), "%s", version[0] ? version : app_ver);
		snprintf(g->app_ver, sizeof(g->app_ver), "%s", (strcmp(app_ver, version) >= 0) ? app_ver : version);
		if (!g->app_ver[0])
			snprintf(g->app_ver, sizeof(g->app_ver), "01.00");

		g->save_count = _count_saves(g->title_id);
		nv_game_refresh_cheat_state(g);
		games_count++;
	}

	closedir(dir);
	if (db)
		sqlite3_close(db);

	qsort(games, games_count, sizeof(nv_game_t), &_game_cmp);
	LOG("Nova: %d installed games", games_count);
	return games_count;
}

int nv_games_count(void)
{
	return games_count;
}

nv_game_t* nv_game(int i)
{
	if (i < 0 || i >= games_count)
		return NULL;
	return &games[i];
}

int nv_game_icon_path(const nv_game_t* g, char* out, size_t size)
{
	snprintf(out, size, "/user/appmeta/%s/icon0.png", g->title_id);
	if (file_exists(out) == SUCCESS)
		return 1;

	snprintf(out, size, "/system_data/priv/appmeta/%s/icon0.png", g->title_id);
	return (file_exists(out) == SUCCESS);
}

void nv_game_refresh_cheat_state(nv_game_t* g)
{
	char path[256];

	g->cheat_state = 0;
	g->cheat_file[0] = 0;

	for (int i = 0; i < 3; i++)
	{
		snprintf(path, sizeof(path), NV_GOLDHEN_CHEATS "%s/%s_%s.%s", cheat_formats[i], g->title_id, g->app_ver, cheat_formats[i]);
		if (file_exists(path) == SUCCESS)
		{
			g->cheat_state = 1;
			snprintf(g->cheat_file, sizeof(g->cheat_file), "%s", path);
			return;
		}

		strncat(path, "-disabled", sizeof(path) - strlen(path) - 1);
		if (file_exists(path) == SUCCESS)
		{
			g->cheat_state = 2;
			snprintf(g->cheat_file, sizeof(g->cheat_file), "%s", path);
			return;
		}
	}
}

/* --------------------------------------------------------------------- */
/*  Online cheat index (json.txt / shn.txt / mc4.txt)                    */
/* --------------------------------------------------------------------- */

static char* _load_index(const char* fmt)
{
	char path[256], fname[32];
	struct stat st;

	snprintf(path, sizeof(path), APOLLO_LOCAL_CACHE "goldhen_%s.txt", fmt);
	snprintf(fname, sizeof(fname), "%s.txt", fmt);

	if (stat(path, &st) != 0 || st.st_size == 0 || (st.st_mtime + ONLINE_CACHE_TIMEOUT) < time(NULL))
		http_download(NV_CHEATS_URL, fname, path, 0);

	return readTextFile(path);
}

int nv_cheats_lookup(const char* title_id, nv_cheat_ref_t* out, int max)
{
	int n = 0;
	size_t idlen = strlen(title_id);

	for (int f = 0; f < 3 && n < max; f++)
	{
		char* data = _load_index(cheat_formats[f]);
		if (!data)
			continue;

		char* save = NULL;
		for (char* line = strtok_r(data, "\r\n", &save); line && n < max; line = strtok_r(NULL, "\r\n", &save))
		{
			char* eq = strchr(line, '=');
			if (!eq || strncmp(line, title_id, idlen) != 0 || line[idlen] != '_')
				continue;

			*eq++ = 0;
			nv_cheat_ref_t* r = &out[n];
			memset(r, 0, sizeof(*r));
			snprintf(r->file, sizeof(r->file), "%s", line);
			snprintf(r->format, sizeof(r->format), "%s", cheat_formats[f]);
			snprintf(r->name, sizeof(r->name), "%s", eq);

			// CUSA00411_01.27.json -> 01.27 (process-specific files keep their suffix)
			const char* v = line + idlen + 1;
			size_t vl = 0;
			while (v[vl] && v[vl] != '_' && !(v[vl] == '.' && strncmp(v + vl + 1, cheat_formats[f], strlen(cheat_formats[f])) == 0))
				vl++;
			if (vl >= sizeof(r->version)) vl = sizeof(r->version) - 1;
			memcpy(r->version, v, vl);
			r->version[vl] = 0;
			n++;
		}

		free(data);
	}

	return n;
}

int nv_cheats_install(const nv_cheat_ref_t* ref)
{
	char url[256], dst[256], other[256];
	char base[96];

	// "Only one file format per titleid and version is supported" by GoldHEN:
	// set aside any other format of the same game version first.
	snprintf(base, sizeof(base), "%s", ref->file);
	char* dot = strrchr(base, '.');
	if (dot) *dot = 0;
	if (strcmp(ref->format, "mc4") == 0 && (dot = strrchr(base, '.')) != NULL && strcmp(dot, ".mc4") == 0)
		*dot = 0;

	for (int i = 0; i < 3; i++)
	{
		if (strcmp(cheat_formats[i], ref->format) == 0)
			continue;

		snprintf(other, sizeof(other), NV_GOLDHEN_CHEATS "%s/%s.%s", cheat_formats[i], base, cheat_formats[i]);
		if (file_exists(other) == SUCCESS)
		{
			char off[280];
			snprintf(off, sizeof(off), "%s-disabled", other);
			rename(other, off);
		}
	}

	snprintf(url, sizeof(url), NV_CHEATS_URL "%s/", ref->format);
	snprintf(dst, sizeof(dst), NV_GOLDHEN_CHEATS "%s/", ref->format);
	mkdirs(dst);
	strncat(dst, ref->file, sizeof(dst) - strlen(dst) - 1);

	if (!http_download(url, ref->file, dst, 1))
		return 0;

	// a previously disabled copy would shadow the fresh one in our state view
	snprintf(other, sizeof(other), "%s-disabled", dst);
	unlink_secure(other);

	return 1;
}

int nv_cheats_toggle(nv_game_t* g)
{
	char path[256];

	if (!g->cheat_state)
		return 0;

	snprintf(path, sizeof(path), "%s", g->cheat_file);
	if (g->cheat_state == 1)
		strncat(path, "-disabled", sizeof(path) - strlen(path) - 1);
	else
	{
		char* p = strstr(path, "-disabled");
		if (p) *p = 0;
	}

	if (rename(g->cheat_file, path) != 0)
		return 0;

	nv_game_refresh_cheat_state(g);
	return 1;
}

/* list the cheat names found in a JSON or SHN cheat file */
char* nv_cheats_describe(const nv_game_t* g)
{
	char* data;
	char* out;
	size_t cap = 8192, used = 0;
	int count = 0;

	if (!g->cheat_state || (data = readTextFile(g->cheat_file)) == NULL)
		return NULL;

	out = calloc(1, cap);
	if (!out)
	{
		free(data);
		return NULL;
	}

	used += snprintf(out, cap, "%s\n%s %s  |  %s\n%s: %s\n\n", g->name, _("Title ID"), g->title_id, g->app_ver,
		_("File"), g->cheat_file);

	if (strstr(g->cheat_file, ".json"))
	{
		// skip the game's own "name", then list every mod name
		char* mods = strstr(data, "\"mods\"");
		for (char* p = mods; p && (p = strstr(p, "\"name\"")) != NULL; p += 6)
		{
			char* q = strchr(p + 6, '"');
			char* e = q ? strchr(q + 1, '"') : NULL;
			if (!q || !e) break;
			used += snprintf(out + used, cap - used, " - %.*s\n", (int)(e - q - 1), q + 1);
			count++;
			if (used >= cap - 128) break;
		}
	}
	else if (strstr(g->cheat_file, ".shn"))
	{
		for (char* p = data; (p = strstr(p, "<Cheat ")) != NULL; p += 7)
		{
			char* q = strstr(p, "Text=\"");
			char* e = q ? strchr(q + 6, '"') : NULL;
			if (!q || !e) break;
			used += snprintf(out + used, cap - used, " - %.*s\n", (int)(e - q - 6), q + 6);
			count++;
			if (used >= cap - 128) break;
		}
	}
	else
		used += snprintf(out + used, cap - used, "%s\n", _("MC4 files are encoded: GoldHEN shows the list in its in-game Cheat Menu."));

	snprintf(out + used, cap - used, "\n%d %s\n%s", count, _("cheats"),
		_("Turn them on in the game with GoldHEN's Cheat Menu (hold Share / Options in-game)."));

	free(data);
	return out;
}
