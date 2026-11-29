/*
 * Nova Vault - show or hide single cheats of a GoldHEN .json cheat file.
 * GoldHEN lists every entry of "mods" in its in-game Cheat Menu. Hiding a
 * cheat removes that entry from the file; the full original is kept in
 * /data/novavault/cheats/ so it can be shown again at any time.
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "saves.h"
#include "common.h"
#include "nova.h"

#define FULL_DIR "/data/novavault/cheats/"

typedef struct
{
	const char* start;     /* '{' */
	const char* end;       /* one past '}' */
	char name[96];
	char type[16];
} mod_span_t;

static const char* _skip_string(const char* p)
{
	/* p at opening quote */
	for (p++; *p; p++)
	{
		if (*p == '\\' && p[1]) { p++; continue; }
		if (*p == '"') return p + 1;
	}
	return p;
}

static void _string_value(const char* obj_start, const char* obj_end, const char* key, char* out, size_t size)
{
	char pat[32];
	snprintf(pat, sizeof(pat), "\"%s\"", key);
	out[0] = 0;

	/* only keys at depth 1 of the object */
	int depth = 0;
	for (const char* p = obj_start; p < obj_end; p++)
	{
		if (*p == '"')
		{
			if (depth == 1 && strncmp(p, pat, strlen(pat)) == 0)
			{
				const char* q = p + strlen(pat);
				while (q < obj_end && (*q == ' ' || *q == ':' || *q == '\t' || *q == '\r' || *q == '\n')) q++;
				if (*q == '"')
				{
					const char* e = _skip_string(q);
					int len = (int)(e - q - 2);
					if (len < 0) len = 0;
					if ((size_t) len >= size) len = size - 1;
					memcpy(out, q + 1, len);
					out[len] = 0;
					return;
				}
			}
			p = _skip_string(p) - 1;
			continue;
		}
		if (*p == '{' || *p == '[') depth++;
		else if (*p == '}' || *p == ']') depth--;
	}
}

/* finds the "mods" array; returns number of objects, fills spans and the array bounds */
static int _parse(const char* json, mod_span_t* spans, int max, const char** arr_open, const char** arr_close)
{
	const char* p = strstr(json, "\"mods\"");
	int n = 0;

	if (!p) return -1;
	p = strchr(p + 6, '[');
	if (!p) return -1;
	*arr_open = p;

	for (p++; *p && *p != ']'; )
	{
		if (*p == '{')
		{
			const char* s = p;
			int depth = 0;
			for (; *p; p++)
			{
				if (*p == '"') { p = _skip_string(p) - 1; continue; }
				if (*p == '{' || *p == '[') depth++;
				else if (*p == '}' || *p == ']')
				{
					if (--depth == 0) { p++; break; }
				}
			}
			if (n < max)
			{
				spans[n].start = s;
				spans[n].end = p;
				_string_value(s, p, "name", spans[n].name, sizeof(spans[n].name));
				_string_value(s, p, "type", spans[n].type, sizeof(spans[n].type));
				n++;
			}
			continue;
		}
		p++;
	}

	if (*p != ']') return -1;
	*arr_close = p;
	return n;
}

static void _full_path(const nv_game_t* g, char* out, size_t size)
{
	const char* base = strrchr(g->cheat_file, '/');
	snprintf(out, size, FULL_DIR "%s.full", base ? base + 1 : g->cheat_file);
	/* the disabled file keeps the same master copy */
	char* d = strstr(out, "-disabled");
	if (d) memmove(d, d + 9, strlen(d + 9) + 1);
}

int nv_mods_load(const nv_game_t* g, nv_mods_t* m)
{
	static mod_span_t full_spans[NV_MODS_MAX], cur_spans[NV_MODS_MAX];
	const char *ao, *ac;
	char fpath[256];

	memset(m, 0, sizeof(*m));
	if (!g->cheat_state || !strstr(g->cheat_file, ".json"))
		return 0;

	char* cur = readTextFile(g->cheat_file);
	if (!cur) return 0;

	_full_path(g, fpath, sizeof(fpath));
	char* full = readTextFile(fpath);
	const char* src = full ? full : cur;

	int nf = _parse(src, full_spans, NV_MODS_MAX, &ao, &ac);
	int nc = full ? _parse(cur, cur_spans, NV_MODS_MAX, &ao, &ac) : nf;

	if (nf < 0 || nc < 0)
	{
		free(cur);
		free(full);
		return 0;
	}

	m->editable = 1;
	m->count = nf;
	for (int i = 0; i < nf; i++)
	{
		snprintf(m->name[i], sizeof(m->name[i]), "%s", full_spans[i].name[0] ? full_spans[i].name : "Cheat");
		snprintf(m->type[i], sizeof(m->type[i]), "%s", full_spans[i].type);
		m->shown[i] = 1;
		if (full)
		{
			m->shown[i] = 0;
			for (int j = 0; j < nc; j++)
				if (strcmp(cur_spans[j].name, full_spans[i].name) == 0)
					m->shown[i] = 1;
		}
	}

	free(cur);
	free(full);
	return m->count;
}

int nv_mods_set_shown(const nv_game_t* g, nv_mods_t* m, int idx, int shown)
{
	static mod_span_t spans[NV_MODS_MAX];
	const char *ao, *ac;
	char fpath[256];

	if (!m->editable || idx < 0 || idx >= m->count)
		return 0;

	_full_path(g, fpath, sizeof(fpath));
	if (file_exists(fpath) != SUCCESS)
	{
		mkdirs(FULL_DIR);
		if (copy_file(g->cheat_file, fpath) != SUCCESS)
			return 0;
	}

	char* full = readTextFile(fpath);
	if (!full) return 0;

	int n = _parse(full, spans, NV_MODS_MAX, &ao, &ac);
	if (n != m->count)
	{
		free(full);
		return 0;
	}

	m->shown[idx] = shown;

	/* rebuild: head up to '[', the shown objects, then the tail from ']' */
	size_t cap = strlen(full) + 8 * (size_t) n + 32;
	char* out = malloc(cap);
	if (!out)
	{
		free(full);
		return 0;
	}

	size_t used = (size_t)(ao - full) + 1;
	memcpy(out, full, used);
	int first = 1;
	for (int i = 0; i < n; i++)
	{
		if (!m->shown[i]) continue;
		if (!first) { memcpy(out + used, ",\n    ", 6); used += 6; }
		else { memcpy(out + used, "\n    ", 5); used += 5; }
		size_t len = (size_t)(spans[i].end - spans[i].start);
		memcpy(out + used, spans[i].start, len);
		used += len;
		first = 0;
	}
	memcpy(out + used, "\n  ", 3);
	used += 3;
	size_t tail = strlen(ac);
	memcpy(out + used, ac, tail);
	used += tail;
	out[used] = 0;

	FILE* fp = fopen(g->cheat_file, "wb");
	int ok = 0;
	if (fp)
	{
		ok = (fwrite(out, 1, used, fp) == used);
		fclose(fp);
	}

	free(out);
	free(full);
	return ok;
}
