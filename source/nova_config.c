/*
 * Nova Vault - small settings file for the Nova parts of the app
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "saves.h"
#include "common.h"
#include "nova.h"

#define NV_CFG_PATH APOLLO_PATH "nova.cfg"

nv_config_t nv_cfg = {
	.ftp_port = 2122,
	.web_port = 8080,
	.bg_music = 1,
	.skip_seconds = 10,
	.live_bg = 1,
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
		else if (!strcmp(line, "last_game")) snprintf(nv_cfg.last_game, sizeof(nv_cfg.last_game), "%s", v);
	}
	fclose(f);

	if (nv_cfg.ftp_port < 1024 || nv_cfg.ftp_port > 65535) nv_cfg.ftp_port = 2122;
	if (nv_cfg.web_port < 1024 || nv_cfg.web_port > 65535) nv_cfg.web_port = 8080;
	if (nv_cfg.skip_seconds < 5 || nv_cfg.skip_seconds > 60) nv_cfg.skip_seconds = 10;
}

void nv_config_save(void)
{
	FILE* f = fopen(NV_CFG_PATH, "w");
	if (!f) return;
	fprintf(f, "ftp_port=%d\nweb_port=%d\nbg_music=%d\nskip_seconds=%d\nlive_bg=%d\nlast_game=%s\n",
		nv_cfg.ftp_port, nv_cfg.web_port, nv_cfg.bg_music, nv_cfg.skip_seconds, nv_cfg.live_bg, nv_cfg.last_game);
	fclose(f);
}
