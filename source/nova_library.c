/*
 * Nova Vault - Library: your own folders of songs and videos.
 * A folder is a playlist file (one path per line, M3U style) so songs and
 * videos can stay where they are (USB, /data ...). "Save copies to this PS4"
 * copies the files into /data/novavault/library/<music|videos>/<folder>/ so
 * they keep working without the USB drive.
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <unistd.h>
#include <sys/stat.h>
#include <mini18n.h>

#include "saves.h"
#include "menu.h"
#include "common.h"
#include "util.h"
#include "nova.h"

#define LIB_MAX 128

static const char* kind_dir[LIB_KINDS] = { "music", "videos" };

static char* names[LIB_KINDS][LIB_MAX];
static int   counts[LIB_KINDS][LIB_MAX];
static int   n_lists[LIB_KINDS];
static int   loaded[LIB_KINDS];

int nv_lib_last_kind = 0, nv_lib_last_index = 0;

static void _list_path(int kind, const char* name, char* out, size_t size)
{
	snprintf(out, size, NV_LIB_PATH ".lists/%s/%s.m3u", kind_dir[kind], name);
}

static void _copies_path(int kind, const char* name, char* out, size_t size)
{
	snprintf(out, size, NV_LIB_PATH "%s/%s/", kind_dir[kind], name);
}

static int _cmp(const void* a, const void* b)
{
	return strcasecmp(*(char* const*) a, *(char* const*) b);
}

static int _count_lines(const char* path)
{
	FILE* fp = fopen(path, "r");
	char line[1100];
	int n = 0;

	if (!fp) return 0;
	while (fgets(line, sizeof(line), fp))
		if (line[0] && line[0] != '#' && line[0] != '\n' && line[0] != '\r')
			n++;
	fclose(fp);
	return n;
}

int nv_lib_reload(int kind)
{
	char dir[256], path[512];
	struct dirent* d;
	DIR* dp;

	for (int i = 0; i < n_lists[kind]; i++)
		free(names[kind][i]);
	n_lists[kind] = 0;

	snprintf(dir, sizeof(dir), NV_LIB_PATH ".lists/%s/", kind_dir[kind]);
	mkdirs(dir);

	if ((dp = opendir(dir)) != NULL)
	{
		while ((d = readdir(dp)) != NULL && n_lists[kind] < LIB_MAX)
		{
			size_t l = strlen(d->d_name);
			if (d->d_name[0] == '.' || l < 5 || strcasecmp(d->d_name + l - 4, ".m3u"))
				continue;
			char* nm = malloc(l - 3);
			if (!nm) break;
			memcpy(nm, d->d_name, l - 4);
			nm[l - 4] = 0;
			names[kind][n_lists[kind]++] = nm;
		}
		closedir(dp);
	}

	qsort(names[kind], n_lists[kind], sizeof(char*), &_cmp);
	for (int i = 0; i < n_lists[kind]; i++)
	{
		_list_path(kind, names[kind][i], path, sizeof(path));
		counts[kind][i] = _count_lines(path);
	}

	loaded[kind] = 1;
	return n_lists[kind];
}

static void _ensure(int kind)
{
	if (!loaded[kind])
		nv_lib_reload(kind);
}

int nv_lib_count(int kind)                 { _ensure(kind); return n_lists[kind]; }
const char* nv_lib_name(int kind, int i)   { _ensure(kind); return (i >= 0 && i < n_lists[kind]) ? names[kind][i] : ""; }
int nv_lib_items(int kind, int i)          { _ensure(kind); return (i >= 0 && i < n_lists[kind]) ? counts[kind][i] : 0; }

int nv_lib_find(int kind, const char* name)
{
	_ensure(kind);
	for (int i = 0; i < n_lists[kind]; i++)
		if (strcasecmp(names[kind][i], name) == 0)
			return i;
	return -1;
}

static int _valid_name(const char* name)
{
	if (!name[0] || name[0] == '.') return 0;
	for (const char* p = name; *p; p++)
		if (*p == '/' || *p == '\\' || *p == ':' || *p == '*' || *p == '?' || *p == '"' || *p == '<' || *p == '>' || *p == '|')
			return 0;
	return 1;
}

int nv_lib_create(int kind, const char* name)
{
	char path[512];

	if (!_valid_name(name))
		return -1;
	if (nv_lib_find(kind, name) >= 0)
		return nv_lib_find(kind, name);

	_list_path(kind, name, path, sizeof(path));
	FILE* fp = fopen(path, "w");
	if (!fp) return -1;
	fprintf(fp, "#EXTM3U\n");
	fclose(fp);

	nv_lib_reload(kind);
	return nv_lib_find(kind, name);
}

int nv_lib_rename(int kind, int i, const char* name)
{
	char a[512], b[512];

	if (i < 0 || i >= nv_lib_count(kind) || !_valid_name(name) || nv_lib_find(kind, name) >= 0)
		return 0;

	_list_path(kind, names[kind][i], a, sizeof(a));
	_list_path(kind, name, b, sizeof(b));
	if (rename(a, b) != 0)
		return 0;

	/* move saved copies along and fix the paths in the list */
	_copies_path(kind, names[kind][i], a, sizeof(a));
	_copies_path(kind, name, b, sizeof(b));
	if (dir_exists(a) == SUCCESS)
	{
		a[strlen(a) - 1] = 0;
		b[strlen(b) - 1] = 0;
		rename(a, b);
		strcat(a, "/");
		strcat(b, "/");

		char lp[512];
		_list_path(kind, name, lp, sizeof(lp));
		char* text = readTextFile(lp);
		if (text)
		{
			FILE* fp = fopen(lp, "w");
			if (fp)
			{
				for (char* line = strtok(text, "\r\n"); line; line = strtok(NULL, "\r\n"))
				{
					if (strncmp(line, a, strlen(a)) == 0)
						fprintf(fp, "%s%s\n", b, line + strlen(a));
					else
						fprintf(fp, "%s\n", line);
				}
				fclose(fp);
			}
			free(text);
		}
	}

	nv_lib_reload(kind);
	return 1;
}

int nv_lib_delete(int kind, int i)
{
	char path[512];

	if (i < 0 || i >= nv_lib_count(kind))
		return 0;

	_list_path(kind, names[kind][i], path, sizeof(path));
	int ok = (unlink(path) == 0);
	nv_lib_reload(kind);
	return ok;
}

int nv_lib_load(int kind, int i, char*** out)
{
	char path[512];
	int n = 0, cap = 64;

	*out = NULL;
	if (i < 0 || i >= nv_lib_count(kind))
		return 0;

	_list_path(kind, names[kind][i], path, sizeof(path));
	char* text = readTextFile(path);
	if (!text)
		return 0;

	char** list = calloc(cap, sizeof(char*));
	for (char* line = strtok(text, "\r\n"); line && list && n < NV_LIB_MAX_ITEMS; line = strtok(NULL, "\r\n"))
	{
		if (!line[0] || line[0] == '#')
			continue;
		if (n == cap)
		{
			cap *= 2;
			char** grown = realloc(list, cap * sizeof(char*));
			if (!grown) break;
			list = grown;
		}
		list[n++] = strdup(line);
	}
	free(text);

	*out = list;
	return n;
}

void nv_lib_free(char** paths, int count)
{
	for (int i = 0; i < count; i++)
		free(paths[i]);
	free(paths);
}

static int _write_list(int kind, int i, char** paths, int n)
{
	char path[512];
	_list_path(kind, names[kind][i], path, sizeof(path));

	FILE* fp = fopen(path, "w");
	if (!fp) return 0;
	fprintf(fp, "#EXTM3U\n");
	for (int k = 0; k < n; k++)
		if (paths[k])
			fprintf(fp, "%s\n", paths[k]);
	fclose(fp);
	counts[kind][i] = n;
	return 1;
}

int nv_lib_add(int kind, int i, const char* file)
{
	char** paths;
	int n = nv_lib_load(kind, i, &paths);

	for (int k = 0; k < n; k++)
		if (strcmp(paths[k], file) == 0)
		{
			nv_lib_free(paths, n);
			return 1;    /* already in */
		}
	nv_lib_free(paths, n);

	char path[512];
	_list_path(kind, names[kind][i], path, sizeof(path));
	FILE* fp = fopen(path, "a");
	if (!fp) return 0;
	fprintf(fp, "%s\n", file);
	fclose(fp);
	counts[kind][i]++;
	return 1;
}

int nv_lib_remove(int kind, int i, int item)
{
	char** paths;
	int n = nv_lib_load(kind, i, &paths);

	if (item < 0 || item >= n)
	{
		nv_lib_free(paths, n);
		return 0;
	}

	free(paths[item]);
	paths[item] = NULL;
	int ok = _write_list(kind, i, paths, n);
	counts[kind][i] = n - 1;
	nv_lib_free(paths, n);
	return ok;
}

int nv_lib_save_copies(int kind, int i)
{
	char dir[512], dst[1024];
	char** paths;
	int n = nv_lib_load(kind, i, &paths), copied = 0, failed = 0;

	if (!n)
	{
		nv_lib_free(paths, n);
		return 0;
	}

	_copies_path(kind, names[kind][i], dir, sizeof(dir));
	mkdirs(dir);

	init_progress_bar(_("Saving copies to this PS4..."));
	for (int k = 0; k < n; k++)
	{
		const char* base = strrchr(paths[k], '/');
		base = base ? base + 1 : paths[k];

		update_progress_bar(k, n, base);
		if (strncmp(paths[k], dir, strlen(dir)) == 0)
			continue;   /* already a saved copy */

		snprintf(dst, sizeof(dst), "%s%s", dir, base);
		if (file_exists(dst) == SUCCESS || copy_file(paths[k], dst) == SUCCESS)
		{
			free(paths[k]);
			paths[k] = strdup(dst);
			copied++;
		}
		else
			failed++;
	}
	end_progress_bar();

	_write_list(kind, i, paths, n);
	nv_lib_free(paths, n);

	if (failed)
		show_message("%d %s\n%d %s", copied, _("files saved to this PS4."), failed, _("could not be copied (is the USB drive plugged in?)."));
	return copied;
}

int nv_lib_kind_for(const char* file)
{
	if (nv_is_audio_file(file)) return LIB_MUSIC;
	if (nv_is_video_file(file)) return LIB_VIDEOS;
	return -1;
}

/* asks which folder to add the file to (or makes a new one) */
int nv_lib_add_dialog(const char* path)
{
	int kind = nv_lib_kind_for(path);
	const char* items[LIB_MAX + 1];
	char name[64];

	if (kind < 0)
		return 0;

	int n = nv_lib_count(kind);
	items[0] = kind == LIB_MUSIC ? _("+  New music folder") : _("+  New video folder");
	for (int i = 0; i < n; i++)
		items[i + 1] = names[kind][i];

	int pick = nv_pick(kind == LIB_MUSIC ? _("Add to which music folder?") : _("Add to which video folder?"), items, n + 1, n ? 1 : 0);
	if (pick < 0)
		return 0;

	int idx = pick - 1;
	if (pick == 0)
	{
		snprintf(name, sizeof(name), "%s", kind == LIB_MUSIC ? _("My music") : _("My videos"));
		if (!osk_dialog_get_text(_("Folder name"), name, sizeof(name)))
			return 0;
		idx = nv_lib_create(kind, name);
		if (idx < 0)
		{
			show_message(_("That name can't be used for a folder."));
			return 0;
		}
	}

	if (!nv_lib_add(kind, idx, path))
	{
		show_message(_("Could not add it to the folder."));
		return 0;
	}

	nv_lib_last_kind = kind;
	nv_lib_last_index = idx;
	notify_popup(NOTIFICATION_ICON_DEFAULT, "%s %s", _("Added to"), names[kind][idx]);
	return 1;
}
