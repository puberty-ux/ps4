/*
 * Nova Vault - small settings file for the Nova parts of the app
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "saves.h"
#include "common.h"
#include "util.h"
#include "nova.h"

#define NV_CFG_PATH APOLLO_PATH "nova.cfg"

nv_config_t nv_cfg = {
	.ftp_port = 2122,
	.web_port = 8080,
	.bg_music = 1,
	.skip_seconds = 10,
	.live_bg = 1,
	.game_music = 0,
	.game_volume = 70,
	.music_volume = 80,
	.music_repeat = 0,
	.last_game = "",
};

void nv_config_load(void)
{
	char line[128];
	FILE* f;

	mkdirs(APOLLO_PATH "downloads/");
	mkdirs(NV_LIB_PATH "music/");
	mkdirs(NV_LIB_PATH "videos/");

	if ((f = fopen(NV_CFG_PATH, "r")) == NULL)
		return;

	while (fgets(line, sizeof(line), f))
	{
		char* v = strchr(line, '=');
		if (!v) continue;
		*v++ = 0;
		v[strcspn(v, "\r\n")] = 0;

		if (!strcmp(line, "ftp_port")) nv_cfg.ftp_port = atoi(v);
		else if (!strcmp(line, "web_port")) nv_cfg.web_port = atoi(v);
		else if (!strcmp(line, "bg_music")) nv_cfg.bg_music = atoi(v);
		else if (!strcmp(line, "skip_seconds")) nv_cfg.skip_seconds = atoi(v);
		else if (!strcmp(line, "live_bg")) nv_cfg.live_bg = atoi(v);
		else if (!strcmp(line, "game_music")) nv_cfg.game_music = atoi(v);
		else if (!strcmp(line, "game_volume")) nv_cfg.game_volume = atoi(v);
		else if (!strcmp(line, "music_volume")) nv_cfg.music_volume = atoi(v);
		else if (!strcmp(line, "music_repeat")) nv_cfg.music_repeat = atoi(v);
		else if (!strcmp(line, "last_game")) snprintf(nv_cfg.last_game, sizeof(nv_cfg.last_game), "%s", v);
	}
	fclose(f);

	if (nv_cfg.ftp_port < 1024 || nv_cfg.ftp_port > 65535) nv_cfg.ftp_port = 2122;
	if (nv_cfg.web_port < 1024 || nv_cfg.web_port > 65535) nv_cfg.web_port = 8080;
	if (nv_cfg.game_volume < 10 || nv_cfg.game_volume > 100) nv_cfg.game_volume = 70;
	if (nv_cfg.skip_seconds < 5 || nv_cfg.skip_seconds > 60) nv_cfg.skip_seconds = 10;
	if (nv_cfg.music_volume < 0 || nv_cfg.music_volume > 100) nv_cfg.music_volume = 80;
	if (nv_cfg.music_repeat < 0 || nv_cfg.music_repeat > 2) nv_cfg.music_repeat = 0;
}

void nv_config_save(void)
{
	FILE* f = fopen(NV_CFG_PATH, "w");
	if (!f) return;
	fprintf(f, "ftp_port=%d\nweb_port=%d\nbg_music=%d\nskip_seconds=%d\nlive_bg=%d\ngame_music=%d\ngame_volume=%d\nmusic_volume=%d\nmusic_repeat=%d\nlast_game=%s\n",
		nv_cfg.ftp_port, nv_cfg.web_port, nv_cfg.bg_music, nv_cfg.skip_seconds, nv_cfg.live_bg, nv_cfg.game_music, nv_cfg.game_volume,
		nv_cfg.music_volume, nv_cfg.music_repeat, nv_cfg.last_game);
	fclose(f);
}


/* ---------- "Music in games": the GoldHEN plugin ---------- */

#define BGM_PRX_SRC  APOLLO_APP_PATH "misc/nova_bgm.prx"
#define BGM_PRX_DST  "/data/GoldHEN/plugins/nova_bgm.prx"
#define PLUGINS_INI  "/data/GoldHEN/plugins.ini"

int nv_game_music_installed(void)
{
	char* ini = readTextFile(PLUGINS_INI);
	int found = ini && strstr(ini, BGM_PRX_DST) != NULL;
	free(ini);
	return found && file_exists(BGM_PRX_DST) == SUCCESS;
}

/* adds or removes our line in the [default] section of plugins.ini */
static int _ini_set(int on)
{
	char* ini = readTextFile(PLUGINS_INI);
	size_t len = ini ? strlen(ini) : 0;
	char* out = malloc(len + 256);
	size_t o = 0;
	int in_default = 0, added = 0;

	if (!out) { free(ini); return 0; }

	if (ini)
	{
		char* save = NULL;
		for (char* line = strtok_r(ini, "\n", &save); line; line = strtok_r(NULL, "\n", &save))
		{
			char clean[512];
			snprintf(clean, sizeof(clean), "%s", line);
			clean[strcspn(clean, "\r")] = 0;

			if (strstr(clean, BGM_PRX_DST))
				continue;                       /* dropped; re-added below when on */

			if (clean[0] == '[')
			{
				if (in_default && on && !added)
				{
					o += sprintf(out + o, "%s\n", BGM_PRX_DST);
					added = 1;
				}
				in_default = !strncmp(clean, "[default]", 9);
			}
			o += sprintf(out + o, "%s\n", clean);
			if (in_default && on && !added && !strncmp(clean, "[default]", 9))
			{
				o += sprintf(out + o, "%s\n", BGM_PRX_DST);
				added = 1;
			}
		}
		free(ini);
	}

	if (on && !added)
		o += sprintf(out + o, "[default]\n%s\n", BGM_PRX_DST);

	FILE* f = fopen(PLUGINS_INI, "w");
	int ok = 0;
	if (f)
	{
		ok = fwrite(out, 1, o, f) == o;
		fclose(f);
	}
	free(out);
	return ok;
}

int nv_game_music_enable(int on)
{
	if (on)
	{
		mkdirs("/data/GoldHEN/plugins/");
		if (copy_file(BGM_PRX_SRC, BGM_PRX_DST) != SUCCESS)
			return 0;
	}
	if (!_ini_set(on))
		return 0;

	nv_cfg.game_music = on;
	nv_config_save();
	return 1;
}
