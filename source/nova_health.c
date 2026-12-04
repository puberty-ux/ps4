/*
 * Nova Vault - Health: drive health, system diagnostics, game integrity.
 *
 * Drive health
 *   PS4 apps can't read the drives' SMART data (health %, remaining life,
 *   power-on hours, drive temperature): the PS4 doesn't pass those
 *   commands through to apps. Nova shows what it can measure itself:
 *   capacity and space, file system and mount mode, reads/writes since
 *   the PS4 started, a read test (finds unreadable areas, measures
 *   speed), a write-and-verify test, PS4 uptime and the chip temperature.
 *   Everything else is listed as "Not available on PS4".
 *
 * Diagnostics
 *   Quick checks of security, hardware and software settings, each with
 *   OK / Info / Warning / Problem and what to do about it.
 *
 * Game integrity
 *   For every installed game: the package file (/user/app/<ID>/app.pkg)
 *   and update (/user/patch/<ID>/patch.pkg) are checked against their own
 *   headers - signature, content ID, size, and the SHA-256 checksums the
 *   PKG format stores (header digest, PFS signed digest; a deep check also
 *   hashes the body and the whole game image). The app's metadata
 *   (param.sfo) must match the game. Everything is read only.
 *
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <time.h>
#include <errno.h>
#include <pthread.h>
#include <sys/stat.h>
#include <orbis/libkernel.h>
#include <orbis/UserService.h>
#include <mbedtls/sha256.h>
#include <mini18n.h>

#include "saves.h"
#include "menu.h"
#include "common.h"
#include "settings.h"
#include "sfo.h"
#include "util.h"
#include "nova.h"

int sysctlbyname(const char* name, void* oldp, size_t* oldlenp, const void* newp, size_t newlen);   /* libkernel */

static uint64_t _now_us(void) { return sceKernelGetProcessTime(); }

/* ===================================================================== */
/*  Drives                                                                */
/* ===================================================================== */

/* FreeBSD struct statfs (STATFS_VERSION 0x20030518), read with syscall 396 */
typedef struct
{
	uint32_t f_version, f_type;
	uint64_t f_flags, f_bsize, f_iosize, f_blocks, f_bfree;
	int64_t  f_bavail;
	uint64_t f_files;
	int64_t  f_ffree;
	uint64_t f_syncwrites, f_asyncwrites, f_syncreads, f_asyncreads;
	uint64_t f_spare[10];
	uint32_t f_namemax, f_owner;
	uint32_t f_fsid[2];
	char     f_charspare[80];
	char     f_fstypename[16];
	char     f_mntfromname[88];
	char     f_mntonname[88];
	char     pad[64];          /* room in case this kernel's struct is a bit longer */
} bsd_statfs_t;

#define BSD_MNT_RDONLY 0x1

static int _statfs(const char* path, bsd_statfs_t* st)
{
	long result;
	int err;

	memset(st, 0, sizeof(*st));
	asm volatile(
		"movq $396, %%rax\n"
		"syscall\n"
		: "=a"(result), "=@ccc"(err)
		: "D"(path), "S"(st)
		: "rcx", "r11", "rdx", "memory");
	return (err || !st->f_bsize || !st->f_blocks) ? -1 : 0;
}

static const struct { const char* name; const char* mount; const char* test_dir; } drive_defs[NV_DRIVES] = {
	{ "Internal storage", "/user",     "/data/novavault/" },
	{ "USB 0",            "/mnt/usb0", "/mnt/usb0/"       },
	{ "USB 1",            "/mnt/usb1", "/mnt/usb1/"       },
};

static nv_drive_t drives[NV_DRIVES];
static pthread_mutex_t drive_lock = PTHREAD_MUTEX_INITIALIZER;
static volatile int drive_test_on = -1;      /* index of the drive being tested */
static volatile int drive_cancel = 0;

void nv_drives_refresh(void)
{
	for (int i = 0; i < NV_DRIVES; i++)
	{
		bsd_statfs_t st;
		nv_drive_t* d = &drives[i];

		pthread_mutex_lock(&drive_lock);
		snprintf(d->name, sizeof(d->name), "%s", drive_defs[i].name);
		snprintf(d->mount, sizeof(d->mount), "%s", drive_defs[i].mount);
		d->present = _statfs(drive_defs[i].mount, &st) == 0;
		/* an empty USB mount folder reports the drive it sits on: only a real mount counts */
		if (d->present && i > 0 && strcmp(st.f_mntonname, drive_defs[i].mount) != 0)
			d->present = 0;
		if (d->present)
		{
			d->total = st.f_blocks * st.f_bsize;
			d->free = (st.f_bavail > 0 ? (uint64_t) st.f_bavail : 0) * st.f_bsize;
			d->files_total = st.f_files;
			d->files_free = st.f_ffree > 0 ? (uint64_t) st.f_ffree : 0;
			d->read_only = (st.f_flags & BSD_MNT_RDONLY) != 0;
			d->reads = st.f_syncreads + st.f_asyncreads;
			d->writes = st.f_syncwrites + st.f_asyncwrites;
			snprintf(d->fstype, sizeof(d->fstype), "%.15s", st.f_fstypename);
			snprintf(d->device, sizeof(d->device), "%.87s", st.f_mntfromname);
		}
		pthread_mutex_unlock(&drive_lock);
	}
}

/* a copy, so the UI never reads a half-updated entry */
int nv_drive_get(int i, nv_drive_t* out)
{
	if (i < 0 || i >= NV_DRIVES)
		return 0;
	pthread_mutex_lock(&drive_lock);
	*out = drives[i];
	pthread_mutex_unlock(&drive_lock);
	return 1;
}

int nv_drive_status(const nv_drive_t* d, char* why, size_t size)
{
	why[0] = 0;
	if (!d->present)
	{
		snprintf(why, size, "%s", _("Not connected"));
		return NV_HEALTH_UNKNOWN;
	}
	if (d->test_errors > 0 || d->verify_bad)
	{
		snprintf(why, size, "%s", d->verify_bad ? _("Data written to the drive didn't read back the same")
			: _("Some data couldn't be read: the drive may be failing. Back up what matters."));
		return NV_HEALTH_BAD;
	}
	if (d->read_only)
	{
		snprintf(why, size, "%s", _("The drive is read-only: nothing can be saved to it"));
		return NV_HEALTH_BAD;
	}
	uint64_t gb = 1024ULL * 1024 * 1024;
	if ((d->total && d->free * 10 < d->total) || (!strcmp(d->mount, "/user") && d->free < 10 * gb))
	{
		snprintf(why, size, "%s", _("Almost full: games and saves may fail to install or update"));
		return NV_HEALTH_CAUTION;
	}
	if (d->test_state == NV_TEST_DONE)
		snprintf(why, size, "%s", _("Space is fine and the test found no errors"));
	else
		snprintf(why, size, "%s", _("Space is fine. Run a test to check for unreadable areas."));
	return NV_HEALTH_GOOD;
}

/* seconds since the PS4 last started (0 = not available) */
uint64_t nv_uptime_seconds(void)
{
	struct { int64_t sec; int64_t usec; } boot;
	size_t len = sizeof(boot);

	memset(&boot, 0, sizeof(boot));
	if (sysctlbyname("kern.boottime", &boot, &len, NULL, 0) != 0 || boot.sec <= 0)
		return 0;
	time_t now = time(NULL);
	return now > boot.sec ? (uint64_t)(now - boot.sec) : 0;
}

/* ---------- tests (background thread) ---------- */

#define TEST_CHUNK   (1024 * 1024)
#define READ_BUDGET  (1024ULL * 1024 * 1024)    /* quick read test: up to 1 GB */
#define WRITE_SIZE   (128ULL * 1024 * 1024)     /* write test: 128 MB */

typedef struct { int drive; int kind; } test_job_t;

static void _test_set(int i, void (*fn)(nv_drive_t*, void*), void* arg)
{
	pthread_mutex_lock(&drive_lock);
	fn(&drives[i], arg);
	pthread_mutex_unlock(&drive_lock);
}

static void _progress(nv_drive_t* d, void* arg) { d->test_bytes = *(uint64_t*) arg; }

/* reads 'budget' bytes spread over the files of a folder tree, counting errors */
typedef struct
{
	int drive;
	uint64_t done, budget;
	int errors;
	char first_error[96];
	uint8_t* buf;
} read_walk_t;

static void _read_file(read_walk_t* w, const char* path, uint64_t size)
{
	int fd = open(path, O_RDONLY, 0);
	if (fd < 0)
		return;

	/* a few 8 MB stretches spread over big files, the whole file when small */
	uint64_t want = size < 32ULL * 1024 * 1024 ? size : 32ULL * 1024 * 1024;
	int parts = size < 32ULL * 1024 * 1024 ? 1 : 4;
	for (int p = 0; p < parts && w->done < w->budget && !drive_cancel; p++)
	{
		uint64_t off = parts == 1 ? 0 : (size / parts) * p;
		uint64_t left = want / parts;
		if (lseek(fd, (off_t) off, SEEK_SET) < 0)
			break;
		while (left && w->done < w->budget && !drive_cancel)
		{
			ssize_t n = read(fd, w->buf, left < TEST_CHUNK ? left : TEST_CHUNK);
			if (n < 0)
			{
				if (!w->errors)
					snprintf(w->first_error, sizeof(w->first_error), "%s", path);
				w->errors++;
				break;
			}
			if (n == 0)
				break;
			left -= n;
			w->done += n;
			_test_set(w->drive, _progress, &w->done);
		}
	}
	close(fd);
}

static void _read_tree(read_walk_t* w, const char* dir, int depth)
{
	DIR* dp = opendir(dir);
	struct dirent* d;
	char path[1024];

	if (!dp)
		return;
	while ((d = readdir(dp)) != NULL && w->done < w->budget && !drive_cancel)
	{
		struct stat st;
		if (d->d_name[0] == '.')
			continue;
		snprintf(path, sizeof(path), "%s%s%s", dir, dir[strlen(dir) - 1] == '/' ? "" : "/", d->d_name);
		if (stat(path, &st) != 0)
			continue;
		if (S_ISDIR(st.st_mode) && depth < 6)
			_read_tree(w, path, depth + 1);
		else if (S_ISREG(st.st_mode) && st.st_size > 0)
			_read_file(w, path, st.st_size);
	}
	closedir(dp);
}

typedef struct { int errors; int bad; double rmbs, wmbs; uint64_t total; const char* note; char where[96]; int state; } test_result_t;

static void _apply_result(nv_drive_t* d, void* arg)
{
	test_result_t* r = arg;
	d->test_state = r->state;
	d->test_errors += r->errors;
	if (r->bad) d->verify_bad = 1;
	if (r->rmbs > 0) d->read_mbs = r->rmbs;
	if (r->wmbs > 0) d->write_mbs = r->wmbs;
	snprintf(d->test_note, sizeof(d->test_note), "%s%s%s", r->note ? r->note : "", r->where[0] ? ": " : "", r->where);
}

static void _start_state(nv_drive_t* d, void* arg)
{
	d->test_state = NV_TEST_RUNNING;
	d->test_kind = *(int*) arg;
	d->test_bytes = 0;
	d->test_total = d->test_kind == NV_TEST_READ ? READ_BUDGET : WRITE_SIZE * 2;
	d->test_note[0] = 0;
}

static void* _test_thread(void* arg)
{
	test_job_t job = *(test_job_t*) arg;
	test_result_t r;
	uint8_t* buf = malloc(TEST_CHUNK);
	uint8_t* chk = malloc(TEST_CHUNK);

	free(arg);
	memset(&r, 0, sizeof(r));
	r.state = NV_TEST_DONE;
	nv_crumb("drive test %d kind %d", job.drive, job.kind);

	if (!buf || !chk)
	{
		r.state = NV_TEST_FAILED;
		r.note = "Not enough memory for the test";
		goto out;
	}

	if (job.kind == NV_TEST_READ)
	{
		read_walk_t w;
		memset(&w, 0, sizeof(w));
		w.drive = job.drive;
		w.budget = READ_BUDGET;
		w.buf = buf;
		uint64_t t0 = _now_us();
		/* internal: the installed games are the biggest, oldest data on the drive */
		_read_tree(&w, job.drive == 0 ? "/user/app/" : drive_defs[job.drive].test_dir, 0);
		if (job.drive == 0 && w.done < w.budget && !drive_cancel)
			_read_tree(&w, "/data/", 0);
		uint64_t dt = _now_us() - t0;
		r.errors = w.errors;
		if (w.done && dt) r.rmbs = (w.done / 1048576.0) / (dt / 1e6);
		snprintf(r.where, sizeof(r.where), "%s", w.first_error);
		r.note = w.errors ? "Read errors in" : (w.done ? "Read without errors" : "Nothing to read on this drive");
	}
	else
	{
		char path[128];
		snprintf(path, sizeof(path), "%s.novavault_drive_test", drive_defs[job.drive].test_dir);
		int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
		uint64_t done = 0;
		if (fd < 0)
		{
			r.state = NV_TEST_FAILED;
			r.note = "Can't write to this drive";
			goto out;
		}

		/* a pattern that changes every block, so stale data can't pass the check */
		uint64_t t0 = _now_us();
		for (uint64_t off = 0; off < WRITE_SIZE && !drive_cancel; off += TEST_CHUNK)
		{
			for (int k = 0; k < TEST_CHUNK; k += 8)
			{
				uint64_t v = (off + k) * 0x9E3779B97F4A7C15ULL ^ 0x4E6F7661ULL;
				memcpy(buf + k, &v, 8);
			}
			if (write(fd, buf, TEST_CHUNK) != TEST_CHUNK)
			{
				r.errors++;
				r.note = "Writing failed (drive full or failing)";
				break;
			}
			done += TEST_CHUNK;
			_test_set(job.drive, _progress, &done);
		}
		fsync(fd);
		close(fd);
		uint64_t dt = _now_us() - t0;
		if (done && dt) r.wmbs = (done / 1048576.0) / (dt / 1e6);

		/* read it back and compare */
		if (!r.errors && !drive_cancel && (fd = open(path, O_RDONLY, 0)) >= 0)
		{
			uint64_t rd = 0;
			t0 = _now_us();
			for (uint64_t off = 0; off < WRITE_SIZE && !drive_cancel; off += TEST_CHUNK)
			{
				ssize_t n = read(fd, chk, TEST_CHUNK);
				if (n != TEST_CHUNK)
				{
					r.errors++;
					r.note = "Reading the test data back failed";
					break;
				}
				for (int k = 0; k < TEST_CHUNK; k += 8)
				{
					uint64_t v = (off + k) * 0x9E3779B97F4A7C15ULL ^ 0x4E6F7661ULL;
					if (memcmp(chk + k, &v, 8)) { r.bad = 1; break; }
				}
				if (r.bad)
				{
					r.note = "Data read back differently than written";
					break;
				}
				rd += n;
				uint64_t shown = done + rd;
				_test_set(job.drive, _progress, &shown);
			}
			dt = _now_us() - t0;
			if (rd && dt) r.rmbs = (rd / 1048576.0) / (dt / 1e6);
			close(fd);
		}
		unlink(path);
		if (!r.note)
			r.note = "Written and read back correctly";
	}

	if (drive_cancel)
	{
		r.state = NV_TEST_CANCELLED;
		r.note = "Stopped";
		r.where[0] = 0;
	}

out:
	_test_set(job.drive, _apply_result, &r);
	free(buf);
	free(chk);
	drive_test_on = -1;
	nv_crumb("drive test done");
	return NULL;
}

int nv_drive_test(int i, int kind)
{
	pthread_t t;

	if (i < 0 || i >= NV_DRIVES || drive_test_on >= 0 || !drives[i].present)
		return 0;
	if (kind == NV_TEST_WRITE && drives[i].free < WRITE_SIZE * 2)
		return 0;

	test_job_t* job = malloc(sizeof(test_job_t));
	if (!job)
		return 0;
	job->drive = i;
	job->kind = kind;
	drive_cancel = 0;
	drive_test_on = i;
	_test_set(i, _start_state, &kind);
	if (pthread_create(&t, NULL, &_test_thread, job) != 0)
	{
		free(job);
		drive_test_on = -1;
		test_result_t r = { .state = NV_TEST_FAILED, .note = "Couldn't start the test" };
		_test_set(i, _apply_result, &r);
		return 0;
	}
	pthread_detach(t);
	return 1;
}

void nv_drive_test_cancel(void) { drive_cancel = 1; }
int  nv_drive_testing(void)     { return drive_test_on; }


/* ===================================================================== */
/*  Diagnostics                                                           */
/* ===================================================================== */

static int _add(nv_check_t* out, int n, int max, int group, int level, int fix, const char* title, const char* detail, const char* advice)
{
	if (n >= max)
		return n;
	nv_check_t* c = &out[n];
	memset(c, 0, sizeof(*c));
	c->group = group;
	c->level = level;
	c->fix = fix;
	snprintf(c->title, sizeof(c->title), "%s", title);
	snprintf(c->detail, sizeof(c->detail), "%s", detail ? detail : "");
	snprintf(c->advice, sizeof(c->advice), "%s", advice ? advice : "");
	return n + 1;
}

/* PSN sign-in state: 2 signed in, 1 signed out, -1 unknown */
static int _psn_state(void)
{
	typedef int (*state_fn)(int, int*);
	static state_fn fn = NULL;
	static int tried = 0;
	int state = 0;

	if (!tried)
	{
		tried = 1;
		int h = sceKernelLoadStartModule("/system/common/lib/libSceNpManager.sprx", 0, NULL, 0, NULL, NULL);
		if (h > 0 && sceKernelDlsym(h, "sceNpGetState", (void**) &fn) < 0)
			fn = NULL;
	}
	if (!fn)
		return -1;
	nv_crumb("diag: psn state");
	if (fn(apollo_config.user_id, &state) < 0)
		return -1;
	return state == 2 ? 2 : (state == 1 ? 1 : -1);
}

static int _can_write(const char* dir)
{
	char path[256];
	snprintf(path, sizeof(path), "%s.novavault_write_check", dir);
	FILE* f = fopen(path, "w");
	if (!f) return 0;
	int ok = fputs("ok", f) >= 0;
	ok &= fclose(f) == 0;
	unlink(path);
	return ok;
}

int nv_diag_run(nv_check_t* out, int max)
{
	char d[200], adv[200];
	int n = 0;

	nv_crumb("diag: run");
	nv_drives_refresh();

	/* ---------- security ---------- */
	if (nv_web_running())
		n = _add(out, n, max, NV_DIAG_SECURITY, NV_LEVEL_WARN, NV_FIX_STOP_WEB, _("Phone & PC sharing is on"),
			_("Anyone on your Wi-Fi can open, download and upload files on this PS4 without a password."),
			_("Turn it off when you're done (it also turns itself off after 15 idle minutes)."));
	else
		n = _add(out, n, max, NV_DIAG_SECURITY, NV_LEVEL_OK, 0, _("Phone & PC sharing is off"), NULL, NULL);

	if (nv_ftp_running())
		n = _add(out, n, max, NV_DIAG_SECURITY, NV_LEVEL_WARN, NV_FIX_STOP_FTP, _("FTP server is on"),
			_("Any device on your network can read and change files over FTP; there is no password."),
			_("Turn it off when you're done."));
	else
		n = _add(out, n, max, NV_DIAG_SECURITY, NV_LEVEL_OK, 0, _("FTP server is off"), NULL, NULL);

	int psn = _psn_state();
	if (psn == 2)
		n = _add(out, n, max, NV_DIAG_SECURITY, NV_LEVEL_WARN, 0, _("Signed in to PlayStation Network"),
			_("Using homebrew, cheats or fake packages while online can get the account or the console banned."),
			_("Stay offline while using homebrew (Settings > Network > untick Connect to the Internet), and never use cheats online."));
	else if (psn == 1)
		n = _add(out, n, max, NV_DIAG_SECURITY, NV_LEVEL_OK, 0, _("Not signed in to PlayStation Network"), NULL, NULL);
	else
		n = _add(out, n, max, NV_DIAG_SECURITY, NV_LEVEL_INFO, 0, _("PSN sign-in couldn't be checked"),
			_("This firmware didn't answer the check."), _("If you're signed in, keep homebrew offline."));

	/* plugins that GoldHEN loads into every game */
	{
		char* ini = readTextFile(NV_GOLDHEN_PLUGINS_INI);
		int in_default = 0, others = 0;
		d[0] = 0;
		if (ini)
		{
			char* save = NULL;
			for (char* line = strtok_r(ini, "\r\n", &save); line; line = strtok_r(NULL, "\r\n", &save))
			{
				while (*line == ' ' || *line == '\t') line++;
				if (line[0] == '[') { in_default = !strncmp(line, "[default]", 9); continue; }
				if (!in_default || line[0] == ';' || line[0] == '#' || !line[0]) continue;
				const char* base = strrchr(line, '/');
				base = base ? base + 1 : line;
				if (!strcmp(base, "nova_bgm.prx")) continue;
				others++;
				if (strlen(d) + strlen(base) + 3 < sizeof(d))
					snprintf(d + strlen(d), sizeof(d) - strlen(d), "%s%s", d[0] ? ", " : "", base);
			}
			free(ini);
		}
		if (others)
			n = _add(out, n, max, NV_DIAG_SECURITY, NV_LEVEL_INFO, 0, _("GoldHEN plugins load into every game"), d,
				_("Plugins run inside your games. Keep only ones from sources you trust; remove the rest from /data/GoldHEN/plugins.ini."));
		else
			n = _add(out, n, max, NV_DIAG_SECURITY, NV_LEVEL_OK, 0, _("No extra GoldHEN plugins load into games"), NULL, NULL);
	}

	/* ---------- hardware ---------- */
	int cpu = nv_cpu_temp(), soc = nv_soc_temp();
	if (cpu > 0)
	{
		snprintf(d, sizeof(d), "%s %d\xC2\xB0" "C", _("CPU at"), cpu);
		n = _add(out, n, max, NV_DIAG_HARDWARE, cpu >= 90 ? NV_LEVEL_PROBLEM : cpu >= 80 ? NV_LEVEL_WARN : NV_LEVEL_OK, 0,
			cpu >= 80 ? _("The PS4 is running hot") : _("CPU temperature is normal"), d,
			cpu >= 80 ? _("Give it space to breathe, clean the vents and fan, or use System > Fan > Auto safety.") : NULL);
	}
	else
		n = _add(out, n, max, NV_DIAG_HARDWARE, NV_LEVEL_INFO, 0, _("CPU temperature isn't available"), NULL, NULL);
	if (soc > 0)
	{
		snprintf(d, sizeof(d), "%s %d\xC2\xB0" "C", _("Graphics/memory chip at"), soc);
		n = _add(out, n, max, NV_DIAG_HARDWARE, soc >= 95 ? NV_LEVEL_PROBLEM : soc >= 85 ? NV_LEVEL_WARN : NV_LEVEL_OK, 0,
			soc >= 85 ? _("The graphics chip is hot") : _("Graphics chip temperature is normal"), d,
			soc >= 85 ? _("Clean the vents and fan; keep the PS4 out of closed shelves.") : NULL);
	}

	nv_drive_t in;
	nv_drive_get(0, &in);
	if (in.present)
	{
		char fr[32], tot[32];
		nv_human_size(in.free, fr, sizeof(fr));
		nv_human_size(in.total, tot, sizeof(tot));
		snprintf(d, sizeof(d), "%s %s %s %s", fr, _("free of"), tot, in.read_only ? _("(read-only!)") : "");
		uint64_t gb = 1024ULL * 1024 * 1024;
		int lvl = in.read_only || in.free < 3 * gb ? NV_LEVEL_PROBLEM : in.free < 15 * gb ? NV_LEVEL_WARN : NV_LEVEL_OK;
		n = _add(out, n, max, NV_DIAG_HARDWARE, lvl, 0,
			lvl == NV_LEVEL_OK ? _("Internal storage has room") : in.read_only ? _("Internal storage is read-only") : _("Internal storage is almost full"), d,
			lvl == NV_LEVEL_OK ? NULL : in.read_only ? _("Restart the PS4. If it stays read-only, the drive may be failing: back up your saves.")
				: _("Delete games you don't play or move videos to USB. Updates need free space to install."));
	}
	else
		n = _add(out, n, max, NV_DIAG_HARDWARE, NV_LEVEL_INFO, 0, _("Internal storage couldn't be read"), NULL, NULL);

	for (int i = 1; i < NV_DRIVES; i++)
	{
		nv_drive_t u;
		nv_drive_get(i, &u);
		if (!u.present)
			continue;
		int fat = !strncasecmp(u.fstype, "msdos", 5);
		snprintf(d, sizeof(d), "%s: %s", u.name, u.fstype[0] ? u.fstype : "?");
		n = _add(out, n, max, NV_DIAG_HARDWARE, u.read_only ? NV_LEVEL_WARN : NV_LEVEL_INFO, 0,
			u.read_only ? _("A USB drive is read-only") : fat ? _("USB drive uses FAT32") : _("USB drive connected"), d,
			u.read_only ? _("Check the drive on a PC (it may have errors).") : fat ? _("FAT32 can't hold files over 4 GB. exFAT works for big files.") : NULL);
	}

	/* ---------- software ---------- */
	{
		int fw = get_firmware_version();
		snprintf(d, sizeof(d), "%s %x.%02x  \xC2\xB7  Nova Vault %s", _("Firmware"), (fw >> 8) & 0xFF, fw & 0xFF, APOLLO_VERSION);
		n = _add(out, n, max, NV_DIAG_SOFTWARE, NV_LEVEL_INFO, 0, _("System software"), d, NULL);
	}

	if (dir_exists(NV_GOLDHEN_PATH) == SUCCESS)
		n = _add(out, n, max, NV_DIAG_SOFTWARE, NV_LEVEL_OK, 0, _("GoldHEN folder found"), NULL, NULL);
	else
		n = _add(out, n, max, NV_DIAG_SOFTWARE, NV_LEVEL_WARN, 0, _("GoldHEN folder not found"),
			_("/data/GoldHEN is missing: cheats, patches and plugins won't work."), _("Run GoldHEN once after starting the PS4."));

	if (access("/system_data/priv/mms/app.db", R_OK) == 0)
		n = _add(out, n, max, NV_DIAG_SOFTWARE, NV_LEVEL_OK, 0, _("Jailbreak access works"), NULL, NULL);
	else
		n = _add(out, n, max, NV_DIAG_SOFTWARE, NV_LEVEL_PROBLEM, 0, _("Nova can't reach system files"),
			_("The jailbreak isn't active for this app, so saves, games and cheats can't be read."), _("Run GoldHEN again, then restart Nova Vault."));

	if (_can_write(APOLLO_PATH))
		n = _add(out, n, max, NV_DIAG_SOFTWARE, NV_LEVEL_OK, 0, _("Nova's data folder is writable"), NULL, NULL);
	else
		n = _add(out, n, max, NV_DIAG_SOFTWARE, NV_LEVEL_PROBLEM, 0, _("Nova can't save its settings"),
			APOLLO_PATH, _("Free some space; if that doesn't help, restart the PS4."));

	if (nv_cfg.game_music)
	{
		if (nv_game_music_installed())
			n = _add(out, n, max, NV_DIAG_SOFTWARE, NV_LEVEL_OK, 0, _("Music in games plugin is installed"), NULL, NULL);
		else
			n = _add(out, n, max, NV_DIAG_SOFTWARE, NV_LEVEL_WARN, NV_FIX_PLUGIN, _("Music in games is on but its plugin is missing"),
				_("The plugin file or its plugins.ini line is gone, so music stops when a game starts."), _("Press Fix to install it again."));
	}

	{
		char last[3000];
		nv_crash_last(last, sizeof(last));
		if (last[0])
		{
			/* first lines: the signal and the last step */
			char* sig = strstr(last, "signal:");
			char* steps = strstr(last, "last steps");
			snprintf(d, sizeof(d), "%.*s", sig ? (int) strcspn(sig, "\n") : 0, sig ? sig : "");
			if (steps)
			{
				char* lastline = NULL;
				for (char* p = strchr(steps, '\n'); p && p[1]; p = strchr(p + 1, '\n'))
					lastline = p + 1;
				if (lastline)
					snprintf(d + strlen(d), sizeof(d) - strlen(d), "\n%s %.*s", _("Last step:"), (int) strcspn(lastline, "\n"), lastline);
			}
			snprintf(adv, sizeof(adv), "%s", _("The full report is in /data/novavault/crash.log. Send it to the developer; press Fix to clear it."));
			n = _add(out, n, max, NV_DIAG_SOFTWARE, NV_LEVEL_WARN, NV_FIX_CLEAR_CRASH, _("Nova Vault crashed before"), d, adv);
		}
		else
			n = _add(out, n, max, NV_DIAG_SOFTWARE, NV_LEVEL_OK, 0, _("No crash reports"), NULL, NULL);
	}

	if (apollo_config.dbglog)
		n = _add(out, n, max, NV_DIAG_SOFTWARE, NV_LEVEL_INFO, 0, _("Debug logging is on"),
			_("Nova writes everything it does to /data/novavault/novavault.log, which keeps growing."), _("Turn it off in Settings when you don't need it."));

	{
		int failed = 0;
		for (int i = 0; i < nv_dl_count(); i++)
			failed += nv_dl_get(i)->state == DL_FAILED;
		if (failed)
		{
			snprintf(d, sizeof(d), "%d %s", failed, _("download(s) failed"));
			n = _add(out, n, max, NV_DIAG_SOFTWARE, NV_LEVEL_INFO, 0, _("Some downloads failed"), d, _("Open Store > Downloads to resume or remove them."));
		}
	}

	{
		time_t now = time(NULL);
		struct tm tmv;
		if (!localtime_r(&now, &tmv) || tmv.tm_year + 1900 < 2023)
			n = _add(out, n, max, NV_DIAG_SOFTWARE, NV_LEVEL_WARN, 0, _("The PS4's clock looks wrong"),
				_("A wrong date can break downloads and file dates."), _("Set the date in Settings > Date and Time."));
	}

	return n;
}

int nv_diag_fix(int fix)
{
	switch (fix)
	{
	case NV_FIX_STOP_WEB:    nv_web_stop(); return 1;
	case NV_FIX_STOP_FTP:    nv_ftp_stop(); return 1;
	case NV_FIX_PLUGIN:      return nv_game_music_enable(1);
	case NV_FIX_CLEAR_CRASH: return nv_crash_clear();
	}
	return 0;
}


/* ===================================================================== */
/*  Game integrity                                                        */
/* ===================================================================== */

#define PKG_MAGIC 0x7F434E54

static nv_integrity_t* gi = NULL;
static int gi_n = 0;
static pthread_mutex_t gi_lock = PTHREAD_MUTEX_INITIALIZER;
static volatile int gi_busy = 0;          /* 1 quick scan, 2 deep check */
static volatile int gi_cancel = 0;
static volatile int gi_deep_index = -1;
static volatile uint64_t gi_deep_done = 0, gi_deep_total = 0;

static uint32_t _be32(const uint8_t* p) { return ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16) | ((uint32_t) p[2] << 8) | p[3]; }
static uint64_t _be64(const uint8_t* p) { return ((uint64_t) _be32(p) << 32) | _be32(p + 4); }
static int _zero(const uint8_t* p, int n) { for (int i = 0; i < n; i++) if (p[i]) return 0; return 1; }

typedef struct
{
	uint8_t raw[0x1000];
	uint64_t body_off, body_size, pfs_off, pfs_size, pkg_size, file_size;
	char content_id[37];
} pkg_hdr_t;

/* SHA-256 of [off, off+len) of an open file; 0 ok, -1 read error, -2 cancelled */
static int _sha_range(int fd, uint64_t off, uint64_t len, uint8_t out[32], uint8_t* buf, int deep)
{
	mbedtls_sha256_context ctx;
	int rc = 0;

	mbedtls_sha256_init(&ctx);
	mbedtls_sha256_starts_ret(&ctx, 0);
	if (lseek(fd, (off_t) off, SEEK_SET) < 0)
		rc = -1;
	while (!rc && len)
	{
		if (gi_cancel) { rc = -2; break; }
		size_t want = len < TEST_CHUNK ? (size_t) len : TEST_CHUNK;
		ssize_t n = read(fd, buf, want);
		if (n <= 0) { rc = -1; break; }
		mbedtls_sha256_update_ret(&ctx, buf, n);
		len -= n;
		if (deep)
			gi_deep_done += n;
	}
	if (!rc)
		mbedtls_sha256_finish_ret(&ctx, out);
	mbedtls_sha256_free(&ctx);
	return rc;
}

/* reads and sanity-checks a PKG header; returns a NV_GI_* state */
static int _read_pkg(const char* path, pkg_hdr_t* h, char* why, size_t size)
{
	struct stat st;
	int fd;

	memset(h, 0, sizeof(*h));
	if (stat(path, &st) != 0)
	{
		snprintf(why, size, "%s", _("package file missing"));
		return NV_GI_MISSING;
	}
	h->file_size = st.st_size;
	if (st.st_size < 0x1000)
	{
		snprintf(why, size, "%s", _("package file is empty or cut off"));
		return NV_GI_INCOMPLETE;
	}
	if ((fd = open(path, O_RDONLY, 0)) < 0)
	{
		snprintf(why, size, "%s", _("package file can't be opened"));
		return NV_GI_DAMAGED;
	}
	ssize_t n = read(fd, h->raw, sizeof(h->raw));
	close(fd);
	if (n != (ssize_t) sizeof(h->raw))
	{
		snprintf(why, size, "%s", _("the package header can't be read (read error)"));
		return NV_GI_DAMAGED;
	}
	if (_be32(h->raw) != PKG_MAGIC)
	{
		snprintf(why, size, "%s", _("not a valid PS4 package (wrong signature)"));
		return NV_GI_DAMAGED;
	}

	h->body_off = _be64(h->raw + 0x20);
	h->body_size = _be64(h->raw + 0x28);
	h->pfs_off = _be64(h->raw + 0x410);
	h->pfs_size = _be64(h->raw + 0x418);
	h->pkg_size = _be64(h->raw + 0x430);
	memcpy(h->content_id, h->raw + 0x40, 36);
	h->content_id[36] = 0;

	if (h->pkg_size && h->file_size < h->pkg_size)
	{
		snprintf(why, size, "%s", _("the file is shorter than its header says (install not finished, or cut off)"));
		return NV_GI_INCOMPLETE;
	}
	if ((h->pfs_size && h->pfs_off + h->pfs_size > h->file_size) || (h->body_size && h->body_off + h->body_size > h->file_size))
	{
		snprintf(why, size, "%s", _("parts of the game are missing from the file"));
		return NV_GI_INCOMPLETE;
	}
	return NV_GI_INTACT;
}

/* fast checksums: header (4 KB) and the start of the game image (64 KB) */
static int _quick_hashes(const char* path, pkg_hdr_t* h, uint8_t* buf, char* why, size_t size)
{
	uint8_t sha[32];
	int fd = open(path, O_RDONLY, 0);
	if (fd < 0)
		return NV_GI_INTACT;

	int state = NV_GI_INTACT;
	if (!_zero(h->raw + 0xFE0, 32))
	{
		int rc = _sha_range(fd, 0, 0xFE0, sha, buf, 0);
		if (rc == -1) { snprintf(why, size, "%s", _("read error in the header")); state = NV_GI_DAMAGED; }
		else if (!rc && memcmp(sha, h->raw + 0xFE0, 32)) { snprintf(why, size, "%s", _("header checksum doesn't match")); state = NV_GI_DAMAGED; }
	}
	if (state == NV_GI_INTACT && h->pfs_size >= 0x10000 && !_zero(h->raw + 0x460, 32))
	{
		int rc = _sha_range(fd, h->pfs_off, 0x10000, sha, buf, 0);
		if (rc == -1) { snprintf(why, size, "%s", _("read error at the start of the game data")); state = NV_GI_DAMAGED; }
		else if (!rc && memcmp(sha, h->raw + 0x460, 32)) { snprintf(why, size, "%s", _("game data checksum doesn't match")); state = NV_GI_DAMAGED; }
	}
	close(fd);
	return state;
}

/* the worst of two states (missing < intact < ... by severity) */
static int _worse(int a, int b)
{
	static const int rank[] = { [NV_GI_UNCHECKED] = 0, [NV_GI_INTACT] = 1, [NV_GI_NOPKG] = 2, [NV_GI_MISSING] = 2,
		[NV_GI_INCOMPLETE] = 3, [NV_GI_SUSPICIOUS] = 4, [NV_GI_DAMAGED] = 5, [NV_GI_CHECKING] = 0 };
	return rank[b] > rank[a] ? b : a;
}

static void _check_game(nv_integrity_t* g, uint8_t* buf)
{
	char path[256], why[160], report[sizeof(g->details)];
	char sfo_tid[16] = "", sfo_ver[16] = "";
	pkg_hdr_t h;
	int state = NV_GI_INTACT;

	report[0] = 0;
	#define NOTE(...) snprintf(report + strlen(report), sizeof(report) - strlen(report), __VA_ARGS__)

	/* the game itself */
	snprintf(path, sizeof(path), "/user/app/%s/app.pkg", g->tid);
	int s = _read_pkg(path, &h, why, sizeof(why));
	if (s == NV_GI_MISSING)
	{
		state = NV_GI_NOPKG;
		NOTE("%s: %s\n", _("Game"), _("no app.pkg (a disc game's data, or still installing)"));
	}
	else if (s != NV_GI_INTACT)
	{
		state = _worse(state, s);
		NOTE("%s: %s\n", _("Game"), why);
	}
	else
	{
		char sz[32];
		nv_human_size(h.file_size, sz, sizeof(sz));
		g->pkg_size = h.file_size;
		if (strlen(h.content_id) < 16 || strncmp(h.content_id + 7, g->tid, 9))
		{
			state = _worse(state, NV_GI_SUSPICIOUS);
			NOTE("%s: %s (%s)\n", _("Game"), _("package belongs to another title"), h.content_id);
		}
		else
		{
			s = _quick_hashes(path, &h, buf, why, sizeof(why));
			if (s != NV_GI_INTACT)
			{
				state = _worse(state, s);
				NOTE("%s: %s\n", _("Game"), why);
			}
			else
				NOTE("%s: %s, %s (%s)\n", _("Game"), _("package OK"), sz, h.content_id);
		}
	}

	/* the installed update, if any */
	snprintf(path, sizeof(path), "/user/patch/%s/patch.pkg", g->tid);
	s = _read_pkg(path, &h, why, sizeof(why));
	if (s == NV_GI_MISSING)
		NOTE("%s: %s\n", _("Update"), _("none installed"));
	else if (s != NV_GI_INTACT)
	{
		state = _worse(state, s);
		NOTE("%s: %s\n", _("Update"), why);
	}
	else if (strlen(h.content_id) >= 16 && strncmp(h.content_id + 7, g->tid, 9))
	{
		state = _worse(state, NV_GI_SUSPICIOUS);
		NOTE("%s: %s (%s)\n", _("Update"), _("update belongs to another title"), h.content_id);
	}
	else
	{
		s = _quick_hashes(path, &h, buf, why, sizeof(why));
		if (s != NV_GI_INTACT)
		{
			state = _worse(state, s);
			NOTE("%s: %s\n", _("Update"), why);
		}
		else
			NOTE("%s: %s\n", _("Update"), _("package OK"));
	}

	/* the app's metadata */
	snprintf(path, sizeof(path), "/system_data/priv/appmeta/%s/param.sfo", g->tid);
	sfo_context_t* sfo = sfo_alloc();
	if (sfo && sfo_read(sfo, path) == 0)
	{
		char* v;
		if ((v = (char*) sfo_get_param_value(sfo, "TITLE_ID"))) snprintf(sfo_tid, sizeof(sfo_tid), "%s", v);
		if ((v = (char*) sfo_get_param_value(sfo, "APP_VER"))) snprintf(sfo_ver, sizeof(sfo_ver), "%s", v);
		if (sfo_tid[0] && strcmp(sfo_tid, g->tid))
		{
			state = _worse(state, NV_GI_SUSPICIOUS);
			NOTE("%s: %s %s\n", _("Info"), _("param.sfo is for"), sfo_tid);
		}
		else
			NOTE("%s: param.sfo OK%s%s\n", _("Info"), sfo_ver[0] ? ", v" : "", sfo_ver);
	}
	else
	{
		state = _worse(state, NV_GI_INCOMPLETE);
		NOTE("%s: %s\n", _("Info"), _("param.sfo missing (the home screen can't show this game properly)"));
	}
	if (sfo) sfo_free(sfo);

	snprintf(path, sizeof(path), "/system_data/priv/appmeta/%s/icon0.png", g->tid);
	if (access(path, R_OK) != 0)
		NOTE("%s: %s\n", _("Info"), _("icon missing"));
	#undef NOTE

	pthread_mutex_lock(&gi_lock);
	g->state = state;
	snprintf(g->details, sizeof(g->details), "%s", report);
	pthread_mutex_unlock(&gi_lock);
}

static void* _gi_thread(void* arg)
{
	uint8_t* buf = malloc(TEST_CHUNK);
	(void) arg;

	nv_crumb("integrity: quick scan");
	for (int i = 0; buf && i < gi_n && !gi_cancel; i++)
	{
		pthread_mutex_lock(&gi_lock);
		gi[i].state = NV_GI_CHECKING;
		pthread_mutex_unlock(&gi_lock);
		_check_game(&gi[i], buf);
	}
	pthread_mutex_lock(&gi_lock);
	for (int i = 0; i < gi_n; i++)
		if (gi[i].state == NV_GI_CHECKING)
			gi[i].state = NV_GI_UNCHECKED;
	pthread_mutex_unlock(&gi_lock);
	free(buf);
	gi_busy = 0;
	return NULL;
}

/* builds the list from the installed games (main thread) and checks them in the background */
int nv_integrity_scan(void)
{
	pthread_t t;

	if (gi_busy)
		return 0;

	int n = nv_games_count();
	nv_integrity_t* list = calloc(n ? n : 1, sizeof(nv_integrity_t));
	if (!list)
		return 0;
	for (int i = 0; i < n; i++)
	{
		nv_game_t* g = nv_game(i);
		snprintf(list[i].tid, sizeof(list[i].tid), "%s", g->title_id);
		snprintf(list[i].name, sizeof(list[i].name), "%s", g->name);
		snprintf(list[i].ver, sizeof(list[i].ver), "%s", g->app_ver);
	}

	pthread_mutex_lock(&gi_lock);
	free(gi);
	gi = list;
	gi_n = n;
	pthread_mutex_unlock(&gi_lock);

	gi_cancel = 0;
	gi_busy = 1;
	if (pthread_create(&t, NULL, &_gi_thread, NULL) != 0)
	{
		gi_busy = 0;
		return 0;
	}
	pthread_detach(t);
	return 1;
}

static void* _deep_thread(void* arg)
{
	int idx = (int)(intptr_t) arg;
	uint8_t* buf = malloc(TEST_CHUNK);
	char tid[16], path[256], report[400] = "";
	pkg_hdr_t h;
	int bad = 0, cancelled = 0, nothing = 1;

	pthread_mutex_lock(&gi_lock);
	snprintf(tid, sizeof(tid), "%s", gi[idx].tid);
	pthread_mutex_unlock(&gi_lock);
	nv_crumb("integrity: deep %s", tid);

	/* both packages: body + whole game image against the header's checksums */
	static const char* fmt[2] = { "/user/app/%s/app.pkg", "/user/patch/%s/patch.pkg" };
	uint64_t total = 0;
	pkg_hdr_t hs[2];
	int ok[2];
	char why[160];
	for (int k = 0; k < 2; k++)
	{
		snprintf(path, sizeof(path), fmt[k], tid);
		ok[k] = _read_pkg(path, &hs[k], why, sizeof(why)) == NV_GI_INTACT;
		if (ok[k])
			total += (_zero(hs[k].raw + 0x160, 32) ? 0 : hs[k].body_size) + (_zero(hs[k].raw + 0x440, 32) ? 0 : hs[k].pfs_size);
	}
	gi_deep_total = total ? total : 1;
	gi_deep_done = 0;

	for (int k = 0; buf && k < 2 && !cancelled; k++)
	{
		if (!ok[k]) continue;
		h = hs[k];
		snprintf(path, sizeof(path), fmt[k], tid);
		int fd = open(path, O_RDONLY, 0);
		if (fd < 0) continue;
		const char* what = k ? _("Update") : _("Game");
		uint8_t sha[32];

		if (!_zero(h.raw + 0x160, 32) && h.body_size)
		{
			nothing = 0;
			int rc = _sha_range(fd, h.body_off, h.body_size, sha, buf, 1);
			if (rc == -2) cancelled = 1;
			else if (rc == -1 || memcmp(sha, h.raw + 0x160, 32))
			{
				bad = 1;
				snprintf(report + strlen(report), sizeof(report) - strlen(report), "%s: %s\n", what,
					rc == -1 ? _("read error in the package contents") : _("package contents checksum doesn't match"));
			}
		}
		if (!cancelled && !_zero(h.raw + 0x440, 32) && h.pfs_size)
		{
			nothing = 0;
			int rc = _sha_range(fd, h.pfs_off, h.pfs_size, sha, buf, 1);
			if (rc == -2) cancelled = 1;
			else if (rc == -1 || memcmp(sha, h.raw + 0x440, 32))
			{
				bad = 1;
				snprintf(report + strlen(report), sizeof(report) - strlen(report), "%s: %s\n", what,
					rc == -1 ? _("read error in the game data (bad area on the drive?)") : _("game data checksum doesn't match"));
			}
		}
		close(fd);
	}

	pthread_mutex_lock(&gi_lock);
	if (idx < gi_n && !strcmp(gi[idx].tid, tid))
	{
		nv_integrity_t* g = &gi[idx];
		g->deep = cancelled ? 0 : (nothing ? 3 : bad ? 2 : 1);
		if (bad)
			g->state = NV_GI_DAMAGED;
		snprintf(g->deep_report, sizeof(g->deep_report), "%s", cancelled ? _("Deep check stopped.")
			: nothing ? _("These packages store no checksums to compare.")
			: bad ? report : _("Every byte read fine and all checksums match."));
	}
	pthread_mutex_unlock(&gi_lock);

	free(buf);
	gi_deep_index = -1;
	gi_busy = 0;
	nv_crumb("integrity: deep done");
	return NULL;
}

int nv_integrity_deep(int i)
{
	pthread_t t;

	if (gi_busy || i < 0 || i >= gi_n)
		return 0;
	gi_cancel = 0;
	gi_busy = 2;
	gi_deep_index = i;
	gi_deep_done = 0;
	gi_deep_total = 1;
	if (pthread_create(&t, NULL, &_deep_thread, (void*)(intptr_t) i) != 0)
	{
		gi_busy = 0;
		gi_deep_index = -1;
		return 0;
	}
	pthread_detach(t);
	return 1;
}

void nv_integrity_cancel(void) { gi_cancel = 1; }
int  nv_integrity_busy(void)   { return gi_busy; }
int  nv_integrity_count(void)  { return gi_n; }
int  nv_integrity_deep_index(void) { return gi_deep_index; }

float nv_integrity_deep_progress(void)
{
	uint64_t t = gi_deep_total;
	return t ? (float)((double) gi_deep_done / t) : 0;
}

int nv_integrity_get(int i, nv_integrity_t* out)
{
	int ok = 0;
	pthread_mutex_lock(&gi_lock);
	if (i >= 0 && i < gi_n)
	{
		*out = gi[i];
		ok = 1;
	}
	pthread_mutex_unlock(&gi_lock);
	return ok;
}

void nv_integrity_counts(int* intact, int* problems, int* unchecked)
{
	*intact = *problems = *unchecked = 0;
	pthread_mutex_lock(&gi_lock);
	for (int i = 0; i < gi_n; i++)
	{
		int s = gi[i].state;
		if (s == NV_GI_INTACT) (*intact)++;
		else if (s == NV_GI_UNCHECKED || s == NV_GI_CHECKING) (*unchecked)++;
		else if (s != NV_GI_NOPKG) (*problems)++;
	}
	pthread_mutex_unlock(&gi_lock);
}
