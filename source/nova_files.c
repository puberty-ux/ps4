/*
 * Nova Vault - File Explorer back end
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 *
 * Written from scratch (PS4-Xplorer has no license, so none of its code is
 * used; only its feature list inspired this): browse, copy / cut / paste,
 * rename, delete, new folder, zip, extract zip/7z/rar, details, PKG info and
 * PKG install.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <time.h>
#include <sys/stat.h>
#include <orbis/libkernel.h>
#include <mini18n.h>
#include <libjbc.h>

#include "saves.h"
#include "menu.h"
#include "common.h"
#include "sfo.h"
#include "util.h"
#include "nova.h"

#define MAX_FILES     2048
#define MAX_CLIP      256
#define COPY_CHUNK    (4 * 1024 * 1024)

static nv_file_t* files = NULL;
static int files_count = 0;
static char cwd[512] = "/data/";

static char* clip[MAX_CLIP];
static int clip_count = 0;
static int clip_cut = 0;

typedef struct { const char* name; const char* path; int icon; } root_t;

/* the first three are favourites, the rest are drives and system places */
static const root_t roots[] = {
	{ "Downloads",       "/data/novavault/downloads/", NVI_DOWNLOAD },
	{ "Music",           "/data/novavault/library/music/", NVI_MUSIC },
	{ "Videos",          "/data/novavault/library/videos/", NVI_VIDEO },
	{ "USB 0",           "/mnt/usb0/", NVI_DRIVE },
	{ "USB 1",           "/mnt/usb1/", NVI_DRIVE },
	{ "Internal /data",  "/data/", NVI_DRIVE },
	{ "Fake USB",        "/data/fakeusb/", NVI_DRIVE },
	{ "GoldHEN",         "/data/GoldHEN/", NVI_CHEATS },
	{ "Games /user/app", "/user/app/", NVI_GAMES },
	{ "Whole PS4 /",     "/", NVI_SYSTEM },
};

#define ROOT_COUNT ((int)(sizeof(roots) / sizeof(roots[0])))

int nv_files_root_count(void)          { return ROOT_COUNT; }
const char* nv_files_root_name(int i)  { return (i >= 0 && i < ROOT_COUNT) ? roots[i].name : ""; }
const char* nv_files_root_path(int i)  { return (i >= 0 && i < ROOT_COUNT) ? roots[i].path : "/"; }
int nv_files_root_icon(int i)          { return (i >= 0 && i < ROOT_COUNT) ? roots[i].icon : NVI_DRIVE; }

/*
 * Folders Nova never deletes, moves, renames or writes into (from Files, the
 * FTP server or the phone/PC page). Losing them can stop the PS4 or every
 * game from starting, which only a system reinstall fixes.
 *  - "tree": the folder and everything inside it
 *  - "self": only the folder itself (what's inside may be managed)
 */
int nv_path_protected(const char* path)
{
	static const char* tree[] = {
		"/system", "/system_ex", "/system_data", "/system_tmp", "/preinst", "/preinst2", "/update",
		"/dev", "/host", "/hostapp", "/eap_vsh", "/eap_user", "/mnt/sandbox", "/mnt/disc",
		"/user/system", "/user/license", "/user/settings", "/user/appmeta", "/user/addcont",
		NULL };
	static const char* self[] = {
		"/", "/data", "/user", "/user/app", "/user/patch", "/user/home", "/mnt", "/mnt/usb0", "/mnt/usb1",
		"/data/GoldHEN", "/data/novavault", NULL };
	char p[1024];
	size_t n;

	if (!path || path[0] != '/')
		return 1;
	snprintf(p, sizeof(p), "%s", path);
	n = strlen(p);
	while (n > 1 && p[n - 1] == '/')
		p[--n] = 0;
	if (strstr(p, "/../") || (n >= 3 && !strcmp(p + n - 3, "/..")))
		return 1;

	for (int i = 0; self[i]; i++)
		if (!strcmp(p, self[i]))
			return 1;

	for (int i = 0; tree[i]; i++)
	{
		size_t l = strlen(tree[i]);
		if (!strncmp(p, tree[i], l) && (p[l] == 0 || p[l] == '/'))
			return 1;
	}

	/* a user's whole home folder (all their saves) */
	if (!strncmp(p, "/user/home/", 11) && !strchr(p + 11, '/'))
		return 1;
	/* a whole installed game */
	if (!strncmp(p, "/user/app/", 10) && !strchr(p + 10, '/'))
		return 1;

	return 0;
}

static void _protected_msg(const char* path)
{
	show_message("%s\n%s\n\n%s", _("This is a system folder:"), path,
		_("Nova Vault doesn't change it, because the PS4 or your games may stop working without it."));
}

int nv_files_marked_count(void)
{
	int n = 0;
	for (int i = 0; i < files_count; i++)
		n += files[i].marked;
	return n;
}

const char* nv_files_cwd(void)         { return cwd; }
int nv_files_count(void)               { return files_count; }
int nv_files_clipboard_count(void)     { return clip_count; }
int nv_files_clipboard_cut(void)       { return clip_cut; }

nv_file_t* nv_files_get(int i)
{
	return (i >= 0 && i < files_count) ? &files[i] : NULL;
}

static int _file_cmp(const void* a, const void* b)
{
	const nv_file_t* fa = a;
	const nv_file_t* fb = b;

	if (fa->is_dir != fb->is_dir)
		return fb->is_dir - fa->is_dir;

	return strcasecmp(fa->name, fb->name);
}

static void _join(char* out, size_t size, const char* dir, const char* name)
{
	size_t l = strlen(dir);
	snprintf(out, size, "%s%s%s", dir, (l && dir[l - 1] == '/') ? "" : "/", name);
}

void nv_files_reload(void)
{
	struct dirent* d;
	struct stat st;
	char path[1024];
	DIR* dir;

	if (!files)
		files = calloc(MAX_FILES, sizeof(nv_file_t));
	if (!files)
		return;

	files_count = 0;
	if ((dir = opendir(cwd)) == NULL)
		return;

	while ((d = readdir(dir)) != NULL && files_count < MAX_FILES)
	{
		if (strcmp(d->d_name, ".") == 0 || strcmp(d->d_name, "..") == 0)
			continue;

		nv_file_t* f = &files[files_count];
		memset(f, 0, sizeof(*f));
		snprintf(f->name, sizeof(f->name), "%s", d->d_name);

		_join(path, sizeof(path), cwd, d->d_name);
		if (stat(path, &st) == 0)
		{
			f->is_dir = S_ISDIR(st.st_mode);
			f->size = st.st_size;
			f->mtime = st.st_mtime;
			f->mode = st.st_mode;
		}
		else
			f->is_dir = (d->d_type == DT_DIR);

		files_count++;
	}

	closedir(dir);
	qsort(files, files_count, sizeof(nv_file_t), &_file_cmp);
}

void nv_files_open(const char* path)
{
	snprintf(cwd, sizeof(cwd), "%s", path);
	if (cwd[strlen(cwd) - 1] != '/')
		strncat(cwd, "/", sizeof(cwd) - strlen(cwd) - 1);
	nv_files_reload();
}

int nv_files_enter(int i)
{
	char path[512];
	nv_file_t* f = nv_files_get(i);

	if (!f || !f->is_dir)
		return 0;

	_join(path, sizeof(path), cwd, f->name);
	nv_files_open(path);
	return 1;
}

int nv_files_up(void)
{
	size_t len = strlen(cwd);

	if (len <= 1)
		return 0;

	cwd[len - 1] = 0;          // drop trailing '/'
	char* p = strrchr(cwd, '/');
	if (p) p[1] = 0;
	else snprintf(cwd, sizeof(cwd), "/");

	nv_files_reload();
	return 1;
}

void nv_files_mark(int i)
{
	nv_file_t* f = nv_files_get(i);
	if (f) f->marked = !f->marked;
}

/* --------------------------------------------------------------------- */
/*  Recursive helpers with progress                                       */
/* --------------------------------------------------------------------- */

static uint64_t _tree_size(const char* path, int* count)
{
	struct stat st;
	struct dirent* d;
	char sub[1024];
	uint64_t total = 0;
	DIR* dir;

	if (stat(path, &st) < 0)
		return 0;

	if (!S_ISDIR(st.st_mode))
	{
		if (count) (*count)++;
		return st.st_size;
	}

	if ((dir = opendir(path)) == NULL)
		return 0;

	while ((d = readdir(dir)) != NULL)
	{
		if (strcmp(d->d_name, ".") == 0 || strcmp(d->d_name, "..") == 0)
			continue;
		_join(sub, sizeof(sub), path, d->d_name);
		total += _tree_size(sub, count);
	}

	closedir(dir);
	return total;
}

static uint64_t prog_done, prog_total;
static uint8_t* copy_buf = NULL;

static int _copy_one(const char* src, const char* dst)
{
	int in, out;
	ssize_t n;
	char msg[300];

	if ((in = open(src, O_RDONLY, 0)) < 0)
		return 0;
	if ((out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0777)) < 0)
	{
		close(in);
		return 0;
	}

	snprintf(msg, sizeof(msg), "%s", strrchr(src, '/') ? strrchr(src, '/') + 1 : src);
	while ((n = read(in, copy_buf, COPY_CHUNK)) > 0)
	{
		if (write(out, copy_buf, n) != n)
		{
			close(in);
			close(out);
			return 0;
		}
		prog_done += n;
		update_progress_bar(prog_done, prog_total ? prog_total : 1, msg);
	}

	close(in);
	close(out);
	return (n == 0);
}

static int _copy_tree(const char* src, const char* dst)
{
	struct stat st;
	struct dirent* d;
	char s[1024], t[1024];
	DIR* dir;
	int ok = 1;

	if (stat(src, &st) < 0)
		return 0;

	if (!S_ISDIR(st.st_mode))
		return _copy_one(src, dst);

	mkdir(dst, 0777);
	if ((dir = opendir(src)) == NULL)
		return 0;

	while ((d = readdir(dir)) != NULL)
	{
		if (strcmp(d->d_name, ".") == 0 || strcmp(d->d_name, "..") == 0)
			continue;
		_join(s, sizeof(s), src, d->d_name);
		_join(t, sizeof(t), dst, d->d_name);
		ok &= _copy_tree(s, t);
	}

	closedir(dir);
	return ok;
}

static int _delete_tree(const char* path)
{
	struct stat st;
	struct dirent* d;
	char sub[1024];
	DIR* dir;

	if (lstat(path, &st) < 0)
		return 0;

	if (!S_ISDIR(st.st_mode))
		return (unlink(path) == 0);

	if ((dir = opendir(path)) != NULL)
	{
		while ((d = readdir(dir)) != NULL)
		{
			if (strcmp(d->d_name, ".") == 0 || strcmp(d->d_name, "..") == 0)
				continue;
			_join(sub, sizeof(sub), path, d->d_name);
			_delete_tree(sub);
		}
		closedir(dir);
	}

	return (rmdir(path) == 0);
}

static const char* _basename(const char* p)
{
	static char tmp[512];
	snprintf(tmp, sizeof(tmp), "%s", p);
	size_t l = strlen(tmp);
	if (l > 1 && tmp[l - 1] == '/') tmp[l - 1] = 0;
	const char* b = strrchr(tmp, '/');
	return b ? b + 1 : tmp;
}

void nv_human_size(uint64_t n, char* out, size_t size)
{
	if (n >= (1ULL << 30)) snprintf(out, size, "%.2f GB", n / 1073741824.0);
	else if (n >= (1ULL << 20)) snprintf(out, size, "%.1f MB", n / 1048576.0);
	else if (n >= 1024) snprintf(out, size, "%.1f KB", n / 1024.0);
	else snprintf(out, size, "%llu B", (unsigned long long) n);
}

/* --------------------------------------------------------------------- */
/*  Clipboard                                                             */
/* --------------------------------------------------------------------- */

static void _clip_clear(void)
{
	for (int i = 0; i < clip_count; i++)
		free(clip[i]);
	clip_count = 0;
}

static void _clip_set(int focus, int cut)
{
	char path[1024];
	int any = 0;

	_clip_clear();
	clip_cut = cut;

	for (int i = 0; i < files_count && clip_count < MAX_CLIP; i++)
		if (files[i].marked)
		{
			_join(path, sizeof(path), cwd, files[i].name);
			clip[clip_count++] = strdup(path);
			files[i].marked = 0;
			any = 1;
		}

	if (!any && nv_files_get(focus))
	{
		_join(path, sizeof(path), cwd, files[focus].name);
		clip[clip_count++] = strdup(path);
	}

	notify_popup(NOTIFICATION_ICON_DEFAULT, "%d %s - %s", clip_count, _("item(s)"), cut ? _("cut: paste with R2") : _("copied: paste with R2"));
}

void nv_files_paste(void)
{
	char dst[1024];
	int ok = 0, fail = 0, count = 0;

	if (!clip_count)
	{
		show_message(_("Nothing to paste. Use Copy or Cut first."));
		return;
	}

	prog_done = 0;
	prog_total = 0;
	for (int i = 0; i < clip_count; i++)
		prog_total += _tree_size(clip[i], &count);

	if (!copy_buf && (copy_buf = malloc(COPY_CHUNK)) == NULL)
		return;

	init_progress_bar(clip_cut ? _("Moving...") : _("Copying..."));
	for (int i = 0; i < clip_count; i++)
	{
		size_t cl = strlen(clip[i]);
		_join(dst, sizeof(dst), cwd, _basename(clip[i]));
		/* same place, or a folder into itself ("/a" into "/a/b", but not "/ab") */
		if (strcmp(dst, clip[i]) == 0 || (strncmp(dst, clip[i], cl) == 0 && dst[cl] == '/'))
		{
			fail++;
			continue;
		}
		if (nv_path_protected(dst) || (clip_cut && nv_path_protected(clip[i])))
		{
			fail++;
			continue;
		}

		if (clip_cut && rename(clip[i], dst) == 0)
		{
			ok++;
			continue;
		}

		if (_copy_tree(clip[i], dst))
		{
			ok++;
			if (clip_cut)
				_delete_tree(clip[i]);
		}
		else
			fail++;
	}
	end_progress_bar();

	if (clip_cut)
		_clip_clear();

	nv_files_reload();
	show_message("%d %s, %d %s", ok, _("done"), fail, _("failed"));
}

/* --------------------------------------------------------------------- */
/*  PKG                                                                    */
/* --------------------------------------------------------------------- */

static uint32_t _be32(const uint8_t* p)
{
	return ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16) | ((uint32_t) p[2] << 8) | p[3];
}

int nv_pkg_info(const char* path, char* title, char* title_id, char* content_id, char* version, char* category)
{
	uint8_t hdr[0x80];
	uint8_t ent[32];
	int fd, found = 0;
	char tmp_sfo[] = APOLLO_LOCAL_CACHE "pkginfo.sfo";

	if ((fd = open(path, O_RDONLY, 0)) < 0)
		return 0;

	if (read(fd, hdr, sizeof(hdr)) != sizeof(hdr) || _be32(hdr) != 0x7F434E54)
	{
		close(fd);
		return 0;
	}

	uint32_t entries = _be32(hdr + 0x10);
	uint32_t table = _be32(hdr + 0x18);
	if (content_id)
	{
		memcpy(content_id, hdr + 0x40, 0x24);
		content_id[0x24] = 0;
	}

	for (uint32_t i = 0; i < entries && i < 4096; i++)
	{
		if (lseek(fd, table + i * 32, SEEK_SET) < 0 || read(fd, ent, 32) != 32)
			break;

		if (_be32(ent) != 0x1000)        // param.sfo
			continue;

		uint32_t off = _be32(ent + 16), size = _be32(ent + 20);
		uint8_t* buf = (size && size < 0x100000) ? malloc(size) : NULL;
		if (buf && lseek(fd, off, SEEK_SET) >= 0 && read(fd, buf, size) == (ssize_t) size)
			found = (write_buffer(tmp_sfo, buf, size) == SUCCESS);
		free(buf);
		break;
	}
	close(fd);

	if (!found)
		return 1;   // valid PKG, no param.sfo readable

	sfo_context_t* sfo = sfo_alloc();
	if (sfo_read(sfo, tmp_sfo) == 0)
	{
		char* v;
		if (title && (v = (char*) sfo_get_param_value(sfo, "TITLE"))) snprintf(title, 128, "%s", v);
		if (title_id && (v = (char*) sfo_get_param_value(sfo, "TITLE_ID"))) snprintf(title_id, 16, "%s", v);
		if (version && (v = (char*) sfo_get_param_value(sfo, "APP_VER"))) snprintf(version, 16, "%s", v);
		if (category && (v = (char*) sfo_get_param_value(sfo, "CATEGORY"))) snprintf(category, 8, "%s", v);
	}
	sfo_free(sfo);
	unlink_secure(tmp_sfo);
	return 1;
}

typedef int32_t (*inst_init_t)(void);
typedef int32_t (*inst_pkg_t)(const char*, void*);

int nv_pkg_install(const char* path)
{
	static inst_init_t p_init = NULL;
	static inst_pkg_t p_install = NULL;
	jbc_cred cred, old;
	int32_t h, ret;

	if (!p_install)
	{
		h = sceKernelLoadStartModule("/system/common/lib/libSceAppInstUtil.sprx", 0, NULL, 0, NULL, NULL);
		if (h <= 0 ||
			sceKernelDlsym(h, "sceAppInstUtilInitialize", (void**) &p_init) < 0 ||
			sceKernelDlsym(h, "sceAppInstUtilAppInstallPkg", (void**) &p_install) < 0)
		{
			LOG("AppInstUtil not available (%x)", h);
			p_install = NULL;
			return -1;
		}
	}

	// the installer only answers ShellCore's auth ID
	jbc_get_cred(&old);
	cred = old;
	cred.sceProcType = 0x3800000000000010ULL;
	cred.sonyCred = cred.sonyCred | 0x4000000000000000ULL;
	jbc_set_cred(&cred);

	ret = p_init ? p_init() : 0;
	LOG("sceAppInstUtilInitialize: %x", ret);
	ret = p_install(path, NULL);
	LOG("sceAppInstUtilAppInstallPkg(%s): %x", path, ret);

	jbc_set_cred(&old);
	return ret;
}

/* --------------------------------------------------------------------- */
/*  Actions                                                                */
/* --------------------------------------------------------------------- */

static int _ends_with(const char* s, const char* ext)
{
	size_t a = strlen(s), b = strlen(ext);
	return (a >= b && strcasecmp(s + a - b, ext) == 0);
}

static void _details(const char* path, const nv_file_t* f)
{
	char sz[32], when[64];
	int count = 0;
	uint64_t size = f->is_dir ? _tree_size(path, &count) : f->size;

	nv_human_size(size, sz, sizeof(sz));
	struct tm tmv;
	if (localtime_r(&f->mtime, &tmv))
		strftime(when, sizeof(when), "%Y-%m-%d %H:%M", &tmv);
	else
		snprintf(when, sizeof(when), "-");

	if (f->is_dir)
		show_message("%s\n\n%s: %s\n%s: %s (%d %s)\n%s: %s\n%s: %o",
			f->name, _("Path"), path, _("Size"), sz, count, _("files"), _("Modified"), when, _("Permissions"), f->mode & 0777);
	else
		show_message("%s\n\n%s: %s\n%s: %s\n%s: %s\n%s: %o",
			f->name, _("Path"), path, _("Size"), sz, _("Modified"), when, _("Permissions"), f->mode & 0777);
}

static void _pkg_details(const char* path)
{
	char title[128] = "?", tid[16] = "?", cid[0x30] = "?", ver[16] = "?", cat[8] = "?";

	if (!nv_pkg_info(path, title, tid, cid, ver, cat))
	{
		show_message(_("This is not a valid PS4 PKG file."));
		return;
	}

	if (show_dialog(DIALOG_TYPE_YESNO, "%s\n\n%s: %s\n%s: %s\n%s: %s\n%s: %s\n\n%s",
		title, _("Title ID"), tid, _("Content ID"), cid, _("Version"), ver, _("Category"), cat,
		_("Install this PKG now?")))
	{
		int ret = nv_pkg_install(path);
		if (ret == 0)
			show_message(_("Install started. Check the PS4 notifications for progress."));
		else
			show_message("%s (0x%08X)\n%s", _("Install failed"), ret,
				_("Tip: installing from USB works best. Files in /data or /user/app may be refused."));
	}
}

static const char* act_names[ACT_COUNT] = {
	"Open", "Play", "Copy", "Cut", "Paste here", "Rename", "Delete", "New folder",
	"Compress to .zip", "Extract here", "Info", "Install PKG", "Add to Library folder", "Share link", "Add to queue",
};

static const int act_icons[ACT_COUNT] = {
	NVI_FILES, NVI_PLAY, NVI_COPY, NVI_CUT, NVI_PASTE, NVI_RENAME, NVI_TRASH, NVI_FOLDER_PLUS,
	NVI_ZIP, NVI_ZIP, NVI_INFO, NVI_PKG, NVI_LIBRARY, NVI_LINK, NVI_LIST,
};

int nv_files_action_icon(int act)
{
	return (act >= 0 && act < ACT_COUNT) ? act_icons[act] : -1;
}

/* Finder-style kind names and icon colours */
const char* nv_file_kind(const nv_file_t* f)
{
	const char* dot = strrchr(f->name, '.');
	static char buf[32];

	if (f->is_dir) return _("Folder");
	if (nv_is_video_file(f->name)) { snprintf(buf, sizeof(buf), "%s %s", dot + 1, _("video")); goto upper; }
	if (nv_is_audio_file(f->name)) { snprintf(buf, sizeof(buf), "%s %s", dot + 1, _("audio")); goto upper; }
	if (!dot) return _("File");
	if (!strcasecmp(dot, ".pkg")) return _("PS4 package");
	if (!strcasecmp(dot, ".zip") || !strcasecmp(dot, ".7z") || !strcasecmp(dot, ".rar")) { snprintf(buf, sizeof(buf), "%s %s", dot + 1, _("archive")); goto upper; }
	if (!strcasecmp(dot, ".srt") || !strcasecmp(dot, ".ass") || !strcasecmp(dot, ".vtt")) return _("Subtitles");
	if (!strcasecmp(dot, ".png") || !strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg") || !strcasecmp(dot, ".bmp")) { snprintf(buf, sizeof(buf), "%s %s", dot + 1, _("image")); goto upper; }
	if (!strcasecmp(dot, ".json") || !strcasecmp(dot, ".shn") || !strcasecmp(dot, ".mc4")) return _("Cheat file");
	if (!strcasecmp(dot, ".txt") || !strcasecmp(dot, ".ini") || !strcasecmp(dot, ".xml") || !strcasecmp(dot, ".log")) return _("Text");
	if (!strcasecmp(dot, ".bin") || !strcasecmp(dot, ".elf") || !strcasecmp(dot, ".self") || !strcasecmp(dot, ".sprx")) return _("Binary");
	snprintf(buf, sizeof(buf), "%s %s", dot + 1, _("file"));
upper:
	for (char* p = buf; *p && *p != ' '; p++)
		if (*p >= 'a' && *p <= 'z') *p -= 32;
	return buf;
}

int nv_file_icon(const nv_file_t* f, uint32_t* c1, uint32_t* c2)
{
	const char* dot = strrchr(f->name, '.');

	if (f->is_dir) { *c1 = 0x6CC6FFFF; *c2 = 0x2D7FF9FF; return NVI_FILES; }
	if (nv_is_video_file(f->name)) { *c1 = 0xFF7A93FF; *c2 = 0xE0245EFF; return NVI_VIDEO; }
	if (nv_is_audio_file(f->name)) { *c1 = 0xFF6FAEFF; *c2 = 0xFF2D55FF; return NVI_MUSIC; }
	if (dot && !strcasecmp(dot, ".pkg")) { *c1 = 0x8C9BFFFF; *c2 = 0x4253E6FF; return NVI_PKG; }
	if (dot && (!strcasecmp(dot, ".zip") || !strcasecmp(dot, ".7z") || !strcasecmp(dot, ".rar"))) { *c1 = 0x43E3C8FF; *c2 = 0x0E9F9AFF; return NVI_ZIP; }
	if (dot && (!strcasecmp(dot, ".png") || !strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg"))) { *c1 = 0xFFC04DFF; *c2 = 0xFF7A1AFF; return NVI_IMAGE; }
	if (dot && (!strcasecmp(dot, ".json") || !strcasecmp(dot, ".shn") || !strcasecmp(dot, ".mc4"))) { *c1 = 0xFFC04DFF; *c2 = 0xFF7A1AFF; return NVI_CHEATS; }
	if (dot && (!strcasecmp(dot, ".txt") || !strcasecmp(dot, ".ini") || !strcasecmp(dot, ".xml") || !strcasecmp(dot, ".srt") || !strcasecmp(dot, ".log"))) { *c1 = 0x9AA6BCFF; *c2 = 0x4A5568FF; return NVI_TEXT; }
	*c1 = 0x9AA6BCFF; *c2 = 0x4A5568FF;
	return NVI_FILE;
}

int nv_files_actions(int focus, int* out)
{
	nv_file_t* f = nv_files_get(focus);
	int n = 0;

	if (f && f->is_dir) out[n++] = ACT_OPEN;
	if (f && !f->is_dir && (nv_is_audio_file(f->name) || nv_is_video_file(f->name))) out[n++] = ACT_PLAY;
	if (f) { out[n++] = ACT_COPY; out[n++] = ACT_CUT; }
	if (clip_count) out[n++] = ACT_PASTE;
	if (f) out[n++] = ACT_RENAME;
	out[n++] = ACT_NEWDIR;
	if (f) out[n++] = ACT_ZIP;
	if (f && (_ends_with(f->name, ".zip") || _ends_with(f->name, ".7z") || _ends_with(f->name, ".rar")))
		out[n++] = ACT_EXTRACT;
	if (f && _ends_with(f->name, ".pkg")) out[n++] = ACT_PKG;
	if (f && !f->is_dir && nv_is_audio_file(f->name)) out[n++] = ACT_QUEUE;
	if (f && !f->is_dir && nv_lib_kind_for(f->name) >= 0) out[n++] = ACT_LIBRARY;
	if (f && !f->is_dir) out[n++] = ACT_SHARE;
	if (f) out[n++] = ACT_DETAILS;
	if (f) out[n++] = ACT_DELETE;

	return n;
}

const char* nv_files_action_name(int act)
{
	return (act >= 0 && act < ACT_COUNT) ? _(act_names[act]) : "";
}

void nv_files_run(int act, int focus)
{
	char path[1024], dst[1024], name[256];
	nv_file_t* f = nv_files_get(focus);

	if (f)
		_join(path, sizeof(path), cwd, f->name);

	switch (act)
	{
	case ACT_OPEN:
		nv_files_enter(focus);
		break;

	case ACT_PLAY:
		if (f)
			nv_play_media(cwd, f->name);
		break;

	case ACT_COPY:
	case ACT_CUT:
		if (act == ACT_CUT && f && nv_path_protected(path)) { _protected_msg(path); break; }
		_clip_set(focus, act == ACT_CUT);
		break;

	case ACT_QUEUE:
	{
		/* every marked song, or the focused one */
		int added = 0, started = 0;
		for (int i = 0; i < files_count; i++)
			if (files[i].marked && !files[i].is_dir && nv_is_audio_file(files[i].name))
			{
				_join(dst, sizeof(dst), cwd, files[i].name);
				int r = nv_music_enqueue(dst, 0);
				added += r > 0;
				started |= r == 2;
				files[i].marked = 0;
			}
		if (!added && f && !f->is_dir)
		{
			int r = nv_music_enqueue(path, 0);
			added += r > 0;
			started |= r == 2;
		}
		if (added)
			nv_music_hud(started ? _("Playing") : _("Added to the queue"), 0);
		else
			show_message(_("Could not add it to the queue."));
		break;
	}

	case ACT_PASTE:
		nv_files_paste();
		break;

	case ACT_RENAME:
		if (!f) break;
		if (nv_path_protected(path)) { _protected_msg(path); break; }
		snprintf(name, sizeof(name), "%s", f->name);
		if (osk_dialog_get_text(_("New name"), name, sizeof(name)) && name[0] && !strchr(name, '/'))
		{
			_join(dst, sizeof(dst), cwd, name);
			if (rename(path, dst) != 0)
				show_message("%s\n%s", _("Can't rename:"), path);
			nv_files_reload();
		}
		break;

	case ACT_NEWDIR:
		snprintf(name, sizeof(name), "%s", _("New folder"));
		if (osk_dialog_get_text(_("Folder name"), name, sizeof(name)) && name[0] && !strchr(name, '/'))
		{
			_join(dst, sizeof(dst), cwd, name);
			if (mkdir(dst, 0777) != 0)
				show_message("%s\n%s", _("Can't create folder:"), dst);
			nv_files_reload();
		}
		break;

	case ACT_DELETE:
		if (!f) break;
		if (nv_path_protected(path)) { _protected_msg(path); break; }
		if (show_dialog(DIALOG_TYPE_YESNO, "%s\n%s\n\n%s", _("Delete permanently?"), path, _("This can't be undone.")))
		{
			init_loading_screen(_("Deleting..."));
			int ok = _delete_tree(path);
			stop_loading_screen();
			if (!ok)
				show_message("%s\n%s", _("Some files could not be deleted:"), path);
			nv_files_reload();
		}
		break;

	case ACT_ZIP:
		if (!f) break;
		snprintf(dst, sizeof(dst), "%s.zip", path);
		init_loading_screen(_("Compressing..."));
		{
			int ok;
			if (f->is_dir)
			{
				char base[1024];
				snprintf(base, sizeof(base), "%s", cwd);
				if (strlen(base) > 1) base[strlen(base) - 1] = 0;
				snprintf(path + strlen(path), sizeof(path) - strlen(path), "/");
				ok = zip_directory(base, path, dst);
			}
			else
				ok = zip_file(path, dst);
			stop_loading_screen();
			show_message("%s\n%s", ok ? _("Zip file created:") : _("Error creating zip file:"), dst);
		}
		nv_files_reload();
		break;

	case ACT_EXTRACT:
		if (!f) break;
		snprintf(dst, sizeof(dst), "%s", path);
		{
			char* dot = strrchr(dst, '.');
			if (dot) *dot = 0;
		}
		strncat(dst, "/", sizeof(dst) - strlen(dst) - 1);
		mkdirs(dst);
		{
			int ok;
			if (_ends_with(path, ".zip")) { init_loading_screen(_("Extracting...")); ok = extract_zip(path, dst); stop_loading_screen(); }
			else if (_ends_with(path, ".7z")) ok = extract_7zip(path, dst);
			else ok = extract_rar(path, dst);
			show_message("%s\n%s", ok ? _("Extracted to:") : _("Error extracting:"), dst);
		}
		nv_files_reload();
		break;

	case ACT_DETAILS:
		if (f) _details(path, f);
		break;

	case ACT_PKG:
		if (f) _pkg_details(path);
		break;

	case ACT_LIBRARY:
	{
		int any = 0;
		/* every marked song or video, or the focused one */
		for (int i = 0; i < files_count; i++)
			if (files[i].marked && !files[i].is_dir && nv_lib_kind_for(files[i].name) >= 0)
				any++;

		if (!any && f)
			nv_lib_add_dialog(path);
		else if (any)
		{
			char** list = calloc(any, sizeof(char*));
			int n = 0;
			for (int i = 0; i < files_count && n < any; i++)
				if (files[i].marked && !files[i].is_dir && nv_lib_kind_for(files[i].name) >= 0)
				{
					_join(dst, sizeof(dst), cwd, files[i].name);
					list[n++] = strdup(dst);
					files[i].marked = 0;
				}
			for (int i = 0; i < n; i++)
			{
				if (i == 0)
				{
					if (!nv_lib_add_dialog(list[0])) break;
				}
				else
				{
					extern int nv_lib_last_kind, nv_lib_last_index;
					nv_lib_add(nv_lib_last_kind, nv_lib_last_index, list[i]);
				}
			}
			for (int i = 0; i < n; i++) free(list[i]);
			free(list);
		}
		break;
	}

	case ACT_SHARE:
		if (!f) break;
		if (!nv_web_running())
		{
			if (!show_dialog(DIALOG_TYPE_YESNO, "%s\n\n%s", _("Turn on phone & PC sharing?"),
				_("Anyone on your Wi-Fi can open the PS4 files while it is on. It turns off by itself after 15 idle minutes.")))
				break;
			if (!nv_web_start(nv_cfg.web_port))
			{
				show_message(_("Sharing could not start. Another app may use the port."));
				break;
			}
		}
		show_message("%s\n\nhttp://%s:%d/dl%s\n\n%s", _("Open this address on your phone or PC to download the file:"),
			nv_local_ip(), nv_web_port(), path, _("Or open the main address and browse to it."));
		break;
	}
}


/* plays a video full screen, or starts a song and opens Now Playing */
int nv_play_media(const char* folder, const char* name)
{
	char path[1024];

	if (nv_is_video_file(name))
	{
		_join(path, sizeof(path), folder, name);
		nv_play_video(path);
		return 1;
	}

	if (nv_is_audio_file(name))
	{
		if (nv_music_play(folder, name) > 0)
			nv_set_menu(MENU_NOVA_MUSIC);
		else
			show_message(_("No songs could be found in this folder."));
		return 1;
	}

	return 0;
}
