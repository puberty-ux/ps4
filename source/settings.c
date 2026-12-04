#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <stdbool.h>
#include <orbis/libkernel.h>
#include <orbis/SaveData.h>
#include <orbis/UserService.h>
#include <mini18n.h>

#include "types.h"
#include "menu.h"
#include "saves.h"
#include "common.h"
#include "nova.h"
#include <stdlib.h>

#define _i18n(str) (str)
#define ORBIS_USER_SERVICE_USER_ID_INVALID	-1

static const char * db_opt[] = {_i18n("Online DB"), _i18n("FTP Server"), NULL};
static const char * sort_opt[] = {_i18n("Disabled"), _i18n("by Name"), _i18n("by Title ID"), _i18n("by Type"), NULL};
static const char * usb_src[] = {"USB 0", "USB 1", "USB 2", "USB 3", "USB 4", "USB 5", "USB 6", "USB 7", _i18n("Fake USB"), _i18n("Auto-detect"), NULL};

static void usb_callback(int sel);
static void log_callback(int sel);
static void sort_callback(int sel);
static void ani_callback(int sel);
static void db_url_callback(int sel);
static void clearcache_callback(int sel);
static void upd_appdata_callback(int sel);
static void server_callback(int sel);
static void ftp_url_callback(int sel);

static const char * skip_opt[] = {"5 s", "10 s", "15 s", "30 s", NULL};
static uint8_t nv_bg_music = 1, nv_skip = 1, nv_live_bg = 1, nv_game_music = 0, nv_game_vol = 3;
static const char * game_vol_opt[] = {"40%", "50%", "60%", "70%", "80%", "100%", NULL};

static void nv_game_music_callback(int sel);
static void nv_game_vol_callback(int sel);

static void nv_live_callback(int sel);

static void nv_bg_callback(int sel);
static void nv_live_callback(int sel)
{
	nv_live_bg = !sel;
	nv_live_wallpaper = nv_live_bg;
	nv_cfg.live_bg = nv_live_bg;
	nv_config_save();
}

static void nv_game_music_callback(int sel)
{
	int on = !sel;

	if (on && !show_dialog(DIALOG_TYPE_YESNO, "%s\n\n%s\n\n%s",
		_("Keep music playing in games?"),
		_("Nova installs a small GoldHEN plugin that continues your music inside games: L3 + R3 pauses or plays, holding both for a second skips to the next song. MP3, FLAC, WAV and OGG work in games."),
		_("Turn on plugins in GoldHEN's settings if they are off. It never runs online, but some games may not like extra plugins: turn this off if a game acts up.")))
		return;

	if (!nv_game_music_enable(on))
	{
		show_message(_("Could not change GoldHEN's plugins.ini. Is GoldHEN installed?"));
		return;
	}
	nv_game_music = on;
	if (on)
		show_message("%s\n\n%s", _("Music in games is on."), _("Play music in Nova, then press the PS button and start a game. It continues from the same song."));
}

static void nv_game_vol_callback(int sel)
{
	static const int vols[] = { 40, 50, 60, 70, 80, 100 };
	nv_cfg.game_volume = vols[sel % 6];
	nv_config_save();
}

static void nv_skip_callback(int sel);
static void nv_ftp_port_callback(int sel);
static void nv_web_port_callback(int sel);
static void nv_about_callback(int sel);

menu_option_t menu_options[] = {
	/* 1 General */
	{ .name = _i18n("Animations"), .type = APP_OPTION_BOOL, .spacer = 1,
		.value = &apollo_config.doAni, .callback = ani_callback,
		.help = _i18n("Smooth slides and fades between screens") },
	{ .name = _i18n("Moving background"), .type = APP_OPTION_BOOL,
		.value = &nv_live_bg, .callback = nv_live_callback,
		.help = _i18n("Drifting colour glows and twinkling stars behind everything") },
	{ .name = _i18n("Menu music"), .type = APP_OPTION_BOOL,
		.value = &apollo_config.music, .callback = music_callback,
		.help = _i18n("Quiet chiptune behind the menus. Stops while your own music plays") },
	{ .name = _i18n("Sort lists by"), .options = sort_opt, .type = APP_OPTION_LIST,
		.value = &apollo_config.doSort, .callback = sort_callback,
		.help = _i18n("Order of games and saves") },
	{ .name = _i18n("Check for updates"), .type = APP_OPTION_BOOL,
		.value = &apollo_config.update, .callback = update_callback,
		.help = _i18n("Looks for a new Nova Vault on github.com/puberty-ux/ps4 at start") },
	/* 2 Saves */
	{ .name = _i18n("USB saves source"), .options = usb_src, .type = APP_OPTION_LIST, .spacer = 2,
		.value = &apollo_config.usb_dev, .callback = usb_callback,
		.help = _i18n("Which USB drive Saves > USB reads") },
	/* 3 Media */
	{ .name = _i18n("Keep music playing"), .type = APP_OPTION_BOOL, .spacer = 3,
		.value = &nv_bg_music, .callback = nv_bg_callback,
		.help = _i18n("Music goes on when you leave Now Playing. Mini player on Home") },
	{ .name = _i18n("Music in games"), .type = APP_OPTION_BOOL,
		.value = &nv_game_music, .callback = nv_game_music_callback,
		.help = _i18n("Keeps your music playing when you start a game (GoldHEN plugin). L3+R3 pauses, hold for next song") },
	{ .name = _i18n("Music volume in games"), .options = game_vol_opt, .type = APP_OPTION_LIST,
		.value = &nv_game_vol, .callback = nv_game_vol_callback,
		.help = _i18n("How loud your music is next to the game's own sound") },
	{ .name = _i18n("Skip length"), .options = skip_opt, .type = APP_OPTION_LIST,
		.value = &nv_skip, .callback = nv_skip_callback,
		.help = _i18n("Left and right on the D-pad in Now Playing") },
	/* 4 Network & Share */
	{ .name = _i18n("FTP port"), .type = APP_OPTION_CALL, .spacer = 4,
		.value = NULL, .callback = nv_ftp_port_callback,
		.help = _i18n("GoldHEN's own FTP uses 2121, so Nova uses 2122") },
	{ .name = _i18n("Browser sharing port"), .type = APP_OPTION_CALL,
		.value = NULL, .callback = nv_web_port_callback,
		.help = _i18n("Phone & PC browser address port") },
	/* 5 Online databases */
	{ .name = _i18n("Online saves server"), .options = db_opt, .type = APP_OPTION_LIST, .spacer = 5,
		.value = &apollo_config.online_opt, .callback = server_callback,
		.help = _i18n("Apollo's community database, or your own FTP server") },
	{ .name = _i18n("Change online database URL"), .type = APP_OPTION_CALL,
		.value = NULL, .callback = db_url_callback,
		.help = _i18n("Default: Apollo community saves") },
	{ .name = _i18n("Your FTP server URL"), .type = APP_OPTION_CALL,
		.value = NULL, .callback = ftp_url_callback,
		.help = _i18n("Used when the online saves server is FTP") },
	{ .name = _i18n("Update save patches"), .type = APP_OPTION_CALL,
		.value = NULL, .callback = upd_appdata_callback,
		.help = _i18n("Downloads the newest Apollo save patches") },
	/* 6 Advanced */
	{ .name = _i18n("Clear local cache"), .type = APP_OPTION_CALL, .spacer = 6,
		.value = NULL, .callback = clearcache_callback,
		.help = _i18n("Removes downloaded icons and temporary files") },
	{ .name = _i18n("Debug log"), .type = APP_OPTION_BOOL,
		.value = &apollo_config.dbglog, .callback = log_callback,
		.help = _i18n("Writes a log file to help find problems") },
	/* 7 About */
	{ .name = _i18n("About Nova Vault"), .type = APP_OPTION_CALL, .spacer = 7,
		.value = NULL, .callback = nv_about_callback,
		.help = _i18n("Version, credits and licenses") },
	{ .name = NULL }
};

static void nv_bg_callback(int sel)
{
	nv_bg_music = !sel;
	nv_cfg.bg_music = nv_bg_music;
	nv_config_save();
}

static void nv_skip_callback(int sel)
{
	static const int secs[] = { 5, 10, 15, 30 };
	nv_cfg.skip_seconds = secs[sel & 3];
	nv_config_save();
}

static void _port_dialog(const char* title, int* port)
{
	char buf[8];
	snprintf(buf, sizeof(buf), "%d", *port);
	if (osk_dialog_get_text(title, buf, sizeof(buf)))
	{
		int p = atoi(buf);
		if (p >= 1024 && p <= 65535)
		{
			*port = p;
			nv_config_save();
		}
		else
			show_message(_("Pick a port between 1024 and 65535."));
	}
}

static void nv_ftp_port_callback(int sel)
{
	(void) sel;
	_port_dialog(_("FTP port"), &nv_cfg.ftp_port);
}

static void nv_web_port_callback(int sel)
{
	(void) sel;
	_port_dialog(_("Browser sharing port"), &nv_cfg.web_port);
}

static void nv_about_callback(int sel)
{
	(void) sel;
	save_app_settings(&apollo_config);
	nv_set_menu(MENU_CREDITS);
}

/* mirrors nv_cfg into the option values (called once at start) */
void nv_settings_sync(void)
{
	nv_bg_music = nv_cfg.bg_music ? 1 : 0;
	nv_live_bg = nv_cfg.live_bg ? 1 : 0;
	nv_game_music = nv_cfg.game_music ? 1 : 0;
	nv_game_vol = nv_cfg.game_volume <= 40 ? 0 : nv_cfg.game_volume <= 50 ? 1 : nv_cfg.game_volume <= 60 ? 2 :
		nv_cfg.game_volume <= 70 ? 3 : nv_cfg.game_volume <= 80 ? 4 : 5;
	/* keep the installed plugin in step with this version of Nova */
	if (nv_cfg.game_music)
		nv_game_music_enable(1);
	nv_live_wallpaper = nv_live_bg;
	nv_skip = nv_cfg.skip_seconds <= 5 ? 0 : nv_cfg.skip_seconds <= 10 ? 1 : nv_cfg.skip_seconds <= 15 ? 2 : 3;
}


void music_callback(int sel)
{
	apollo_config.music = !sel;
}

static void sort_callback(int sel)
{
	apollo_config.doSort = sel;
}

static void ani_callback(int sel)
{
	apollo_config.doAni = !sel;
}

static void usb_callback(int sel)
{
	apollo_config.usb_dev = sel;
}

static void server_callback(int sel)
{
	apollo_config.online_opt = sel;
	clean_directory(APOLLO_LOCAL_CACHE, ".txt");
}

static void db_url_callback(int sel)
{
	if (!osk_dialog_get_text(_("Enter the Online Database URL"), apollo_config.save_db, sizeof(apollo_config.save_db)))
		return;

	if (apollo_config.save_db[strlen(apollo_config.save_db)-1] != '/')
		strcat(apollo_config.save_db, "/");

	show_message("%s\n%s", _("Online database URL changed to:"), apollo_config.save_db);
}

static void ftp_url_callback(int sel)
{
	int ret;
	char *data;
	char tmp[512];

	strncpy(tmp, apollo_config.ftp_url[0] ? apollo_config.ftp_url : "ftp://user:pass@192.168.0.10:21/folder/", sizeof(tmp));
	if (!osk_dialog_get_text(_("Enter the FTP server URL"), tmp, sizeof(tmp)))
		return;

	strncpy(apollo_config.ftp_url, tmp, sizeof(apollo_config.ftp_url));

	if (apollo_config.ftp_url[strlen(apollo_config.ftp_url)-1] != '/')
		strcat(apollo_config.ftp_url, "/");

	// test the connection
	ftp_init();
	init_loading_screen(_("Testing connection..."));
	ret = ftp_download(apollo_config.ftp_url, "apollo.txt", APOLLO_LOCAL_CACHE "users.ftp", 0);
	data = ret ? readTextFile(APOLLO_LOCAL_CACHE "users.ftp") : strdup("");

	snprintf(tmp, sizeof(tmp), "%016lX", apollo_config.account_id);
	if (strstr(data, tmp) == NULL)
	{
		LOG("Updating users index...");
		FILE* fp = fopen(APOLLO_LOCAL_CACHE "users.ftp", "w");
		if (fp)
		{
			fprintf(fp, "; " APP_NAME " (" APOLLO_PLATFORM ") v" APOLLO_VERSION "\r\n%s\r\n", tmp);
			fclose(fp);
		}

		ret = ftp_upload(APOLLO_LOCAL_CACHE "users.ftp", apollo_config.ftp_url, "apollo.txt", 0);
	}
	free(data);
	stop_loading_screen();
	ftp_end();

	if (ret)
	{
		server_callback(1);
		show_message("%s\n%s", _("FTP server URL changed to:"), apollo_config.ftp_url);
	}
	else
		show_message("%s\n%s\n\n%s", _("Error! Couldn't connect to FTP server"), apollo_config.ftp_url, _("Check debug logs for more information"));
}

static void clearcache_callback(int sel)
{
	LOG("Cleaning folder '%s'...", APOLLO_LOCAL_CACHE);
	clean_directory(APOLLO_LOCAL_CACHE, "");

	show_message("%s\n%s", _("Local cache folder cleaned:"), APOLLO_LOCAL_CACHE);
}

static void upd_appdata_callback(int sel)
{
	int i;

	if (!http_download(ONLINE_PATCH_URL, "apollo-ps4-update.zip", APOLLO_LOCAL_CACHE "appdata.zip", 1))
		show_message(_("Error! Can't download data update file!"));

	if ((i = extract_zip(APOLLO_LOCAL_CACHE "appdata.zip", APOLLO_DATA_PATH)) > 0)
		show_message(_("Successfully updated %d save patch files!"), i);
	else
		show_message(_("Error! Can't extract data update file!"));

	unlink_secure(APOLLO_LOCAL_CACHE "appdata.zip");
}

void update_callback(int sel)
{
    apollo_config.update = !sel;

    if (!apollo_config.update)
        return;

	LOG("checking latest " APP_NAME " version at %s", APOLLO_UPDATE_URL);

	if (!http_download(APOLLO_UPDATE_URL, NULL, APOLLO_LOCAL_CACHE "ver.check", 0))
	{
		LOG("http request to %s failed", APOLLO_UPDATE_URL);
		return;
	}

	char *buffer = readTextFile(APOLLO_LOCAL_CACHE "ver.check");
	if (!buffer)
		return;

	LOG("received %ld bytes", strlen(buffer));

	static const char find[] = "\"name\":\"" APP_NAME " v";
	const char* start = strstr(buffer, find);
	if (!start)
	{
		LOG("no name found");
		goto end_update;
	}

	LOG("found name");
	start += sizeof(find) - 1;

	char* end = strchr(start, '"');
	if (!end)
	{
		LOG("no end of name found");
		goto end_update;
	}
	*end = 0;
	LOG("latest version is %s", start);

	if (strcasecmp(APOLLO_VERSION, start) == 0)
	{
		LOG("no need to update");
		goto end_update;
	}

	start = strstr(end+1, "\"browser_download_url\":\"");
	if (!start)
		goto end_update;

	start += 24;
	end = strchr(start, '"');
	if (!end)
	{
		LOG("no download URL found");
		goto end_update;
	}

	*end = 0;
	LOG("download URL is %s", start);

	if (show_dialog(DIALOG_TYPE_YESNO, _("New version available! Download update?")))
	{
		char* pkg_path = (dir_exists("/data/pkg") == SUCCESS) ? "/data/pkg/nova-vault.pkg" : "/data/nova-vault.pkg";
		if (http_download(start, NULL, pkg_path, 1))
			show_message(_("Update downloaded to %s"), pkg_path);
		else
			show_message(_("Download error!"));
	}

end_update:
	free(buffer);
	return;
}

static void log_callback(int sel)
{
	apollo_config.dbglog = !sel;

	if (!apollo_config.dbglog)
	{
		dbglogger_stop();
		show_message(_("Debug Logging Disabled"));
		return;
	}

	dbglogger_init_mode(FILE_LOGGER, APOLLO_PATH "novavault.log", 0);
	show_message("%s\n\n%s", _("Debug Logging Enabled!"), APOLLO_PATH "novavault.log");
}

static int updateSaveParams(const char* mountPath, const char* title, const char* subtitle, const char* details, uint32_t userParam)
{
	OrbisSaveDataParam saveParams;
	OrbisSaveDataMountPoint mount;

	memset(&saveParams, 0, sizeof(OrbisSaveDataParam));
	memset(&mount, 0, sizeof(OrbisSaveDataMountPoint));

	strlcpy(mount.data, mountPath, sizeof(mount.data));
	strlcpy(saveParams.title, title, ORBIS_SAVE_DATA_TITLE_MAXSIZE);
	strlcpy(saveParams.subtitle, subtitle, ORBIS_SAVE_DATA_SUBTITLE_MAXSIZE);
	strlcpy(saveParams.details, details, ORBIS_SAVE_DATA_DETAIL_MAXSIZE);
	saveParams.userParam = userParam;
	saveParams.mtime = time(NULL);

	int32_t setParamResult = sceSaveDataSetParam(&mount, ORBIS_SAVE_DATA_PARAM_TYPE_ALL, &saveParams, sizeof(OrbisSaveDataParam));
	if (setParamResult < 0) {
		LOG("sceSaveDataSetParam error (%X)", setParamResult);
		return 0;
	}

	return (setParamResult == SUCCESS);
}

int save_app_settings(app_config_t* config)
{
	char filePath[256];
	OrbisSaveDataMount2 mount;
	OrbisSaveDataDirName dirName;
	OrbisSaveDataMountResult mountResult;

	memset(&mount, 0x00, sizeof(mount));
	memset(&mountResult, 0x00, sizeof(mountResult));
	strlcpy(dirName.data, "Settings", sizeof(dirName.data));

	mount.userId = apollo_config.user_id;
	mount.dirName = &dirName;
	mount.blocks = ORBIS_SAVE_DATA_BLOCKS_MIN2;
	mount.mountMode = (ORBIS_SAVE_DATA_MOUNT_MODE_CREATE2 | ORBIS_SAVE_DATA_MOUNT_MODE_RDWR | ORBIS_SAVE_DATA_MOUNT_MODE_COPY_ICON);

	LOG(APP_NAME " %s v%s - Patch Engine v%s", APOLLO_PLATFORM, APOLLO_VERSION, APOLLO_LIB_VERSION);
	if (sceSaveDataMount2(&mount, &mountResult) < 0) {
		LOG("sceSaveDataMount2 ERROR");
		return 0;
	}

	LOG("Saving Settings...");
	snprintf(filePath, sizeof(filePath), APOLLO_SETTING_PATH "settings.bin", mountResult.mountPathName);
	write_buffer(filePath, (uint8_t*) config, sizeof(app_config_t));

	updateSaveParams(mountResult.mountPathName, APP_NAME, _("User Settings"), "github.com/puberty-ux/ps4", 0);
	if (sceSaveDataUmount((void*)&mountResult.mountPathName) < 0)
	{
		LOG("UMOUNT ERROR");
		return 0;
	}

	return 1;
}

int load_app_settings(app_config_t* config)
{
	char filePath[256];
	app_config_t* file_data;
	size_t file_size;
	OrbisSaveDataMount2 mount;
	OrbisSaveDataDirName dirName;
	OrbisSaveDataMountResult mountResult;

	sceUserServiceGetNpAccountId(config->user_id, &config->account_id);
	sceKernelGetOpenPsIdForSystem(config->psid);

	if (sceSaveDataInitialize3(0) != SUCCESS)
	{
		LOG("Failed to initialize save data library");
		return 0;
	}

	memset(&mount, 0x00, sizeof(mount));
	memset(&mountResult, 0x00, sizeof(mountResult));
	strlcpy(dirName.data, "Settings", sizeof(dirName.data));

	mount.userId = apollo_config.user_id;
	mount.dirName = &dirName;
	mount.blocks = ORBIS_SAVE_DATA_BLOCKS_MIN2;
	mount.mountMode = ORBIS_SAVE_DATA_MOUNT_MODE_RDONLY;

	if (sceSaveDataMount2(&mount, &mountResult) < 0) {
		LOG("sceSaveDataMount2 ERROR");
		return 0;
	}

	LOG("Loading Settings...");
	snprintf(filePath, sizeof(filePath), APOLLO_SETTING_PATH "settings.bin", mountResult.mountPathName);

	if (read_buffer(filePath, (uint8_t**) &file_data, &file_size) == SUCCESS && file_size == sizeof(app_config_t))
	{
		file_data->user_id = config->user_id;
		file_data->account_id = config->account_id;
		file_data->psid[0] = config->psid[0];
		file_data->psid[1] = config->psid[1];
		memcpy(config, file_data, file_size);

		LOG("Settings loaded: UserID (%08x) AccountID (%016lX)", config->user_id, config->account_id);
		LOG("PSID: %016lX%016lX", ES64(config->psid[0]), ES64(config->psid[1]));
		free(file_data);
	}

	if (sceSaveDataUmount((void*)&mountResult.mountPathName) < 0)
	{
		LOG("UMOUNT ERROR");
		return 0;
	}

	return 1;
}
