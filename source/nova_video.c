/*
 * Nova Vault - opens the video player (Orbis Mozi core) from the explorer.
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <libavutil/log.h>
#include <mini18n.h>

#include "saves.h"
#include "menu.h"
#include "mozi/plat.h"
#include "mozi/player.h"
#include "mozi/osd.h"
#include "nova.h"

void plat_release(void);
void nv_av_log(void* avcl, int level, const char* fmt, va_list vl);   /* nova_music.c */

static volatile int video_on = 0;

int nv_video_active(void)
{
	return video_on;
}

int nv_play_video(const char* path)
{
	PlayerStats stats;
	char why[256] = "";
	int was_playing = nv_music_active() && !nv_music_paused();

	if (was_playing)
		nv_music_pause();

	if (plat_init() != 0)
	{
		show_message(_("The video player could not start."));
		return -1;
	}

	video_on = 1;
	nv_crumb("video: %s", path);
	memset(&stats, 0, sizeof(stats));
	osd_log("playing %s", path);
	int rc = player_run(path, 0, &stats);
	osd_last_line(why, sizeof(why));
	plat_release();
	video_on = 0;
	/* the player installed its own FFmpeg logger; music uses the quiet one */
	av_log_set_callback(nv_av_log);
	nv_crumb("video: closed (%d)", rc);

	LOG("Video %s: rc=%d shown=%d dropped=%d (%s)", path, rc, stats.frames_shown, stats.frames_dropped, why);
	if (rc != 0)
		show_message("%s\n%s\n\n%s", _("This video can't be played:"), path, why);

	if (was_playing)
		nv_music_toggle();

	return rc;
}
