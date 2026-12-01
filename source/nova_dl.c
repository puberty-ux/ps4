/*
 * Nova Vault - download manager.
 * One download runs at a time in a background thread (the rest wait in
 * the queue), so the app stays smooth. Downloads can be paused, resumed
 * (also after restarting the app: HTTP ranges continue where the file
 * stopped), cancelled, and installed when they finish. A download can be
 * made of several pieces (big official game updates) that are joined into
 * one file.
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/stat.h>
#include <curl/curl.h>
#include <SDL2/SDL.h>
#include <mini18n.h>

#include "saves.h"
#include "menu.h"
#include "common.h"
#include "util.h"
#include "settings.h"
#include "nova.h"

#define DL_MAX      48
#define DL_LIST     APOLLO_PATH "downloads.txt"

static nv_dl_t jobs[DL_MAX];
static int job_count = 0;
static int next_id = 1;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static volatile int worker_up = 0;
static volatile int stop_flag = 0;     /* pause / cancel of the running job */
static volatile int running_id = 0;

static char user_agent[64] = "Mozilla/5.0 (PLAYSTATION 4; 1.00)";

/* ---------- saving the list ---------- */

static void _save(void)
{
	FILE* f = fopen(DL_LIST, "w");
	if (!f) return;

	for (int i = 0; i < job_count; i++)
	{
		nv_dl_t* j = &jobs[i];
		int st = j->state == DL_RUNNING ? DL_PAUSED : j->state;
		fprintf(f, "job|%d|%d|%d|%llu|%s|%s|%s\n", st, j->kind, j->install, (unsigned long long) j->total, j->tid, j->title, j->dest);
		for (int u = 0; u < j->n_urls; u++)
			fprintf(f, "url|%llu|%s\n", (unsigned long long) j->sizes[u], j->urls[u]);
	}
	fclose(f);
}

static void _load(void)
{
	char line[2048];
	FILE* f = fopen(DL_LIST, "r");
	nv_dl_t* j = NULL;

	if (!f) return;
	while (fgets(line, sizeof(line), f))
	{
		line[strcspn(line, "\r\n")] = 0;
		if (!strncmp(line, "job|", 4) && job_count < DL_MAX)
		{
			char* p[8];
			int n = 0;
			for (char* t = strtok(line, "|"); t && n < 8; t = strtok(NULL, "|"))
				p[n++] = t;
			if (n < 8) { j = NULL; continue; }

			j = &jobs[job_count++];
			memset(j, 0, sizeof(*j));
			j->id = next_id++;
			j->state = atoi(p[1]);
			j->kind = atoi(p[2]);
			j->install = atoi(p[3]);
			j->total = strtoull(p[4], NULL, 10);
			snprintf(j->tid, sizeof(j->tid), "%s", p[5]);
			snprintf(j->title, sizeof(j->title), "%s", p[6]);
			snprintf(j->dest, sizeof(j->dest), "%s", p[7]);
			if (j->state == DL_RUNNING || j->state == DL_QUEUED)
				j->state = DL_PAUSED;

			struct stat st;
			j->done = stat(j->dest, &st) == 0 ? (uint64_t) st.st_size : 0;
		}
		else if (j && !strncmp(line, "url|", 4) && j->n_urls < NV_DL_PIECES)
		{
			char* size = line + 4;
			char* url = strchr(size, '|');
			if (!url) continue;
			*url++ = 0;
			j->sizes[j->n_urls] = strtoull(size, NULL, 10);
			j->urls[j->n_urls++] = strdup(url);
		}
	}
	fclose(f);
}

/* ---------- the worker ---------- */

typedef struct
{
	nv_dl_t* job;
	FILE* fp;
	uint64_t base;          /* where the current piece starts in the file */
	uint64_t start;         /* file size when this request started */
	uint64_t written;
	uint32_t last_tick;
	uint64_t last_bytes;
} xfer_t;

static size_t _write(void* ptr, size_t size, size_t nmemb, void* user)
{
	xfer_t* x = user;
	size_t n = fwrite(ptr, size, nmemb, x->fp);
	x->written += n * size;
	x->job->done = x->start + x->written;
	return n * size;
}

static int _progress(void* user, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow)
{
	xfer_t* x = user;
	uint32_t now = SDL_GetTicks();
	(void) dltotal; (void) dlnow; (void) ultotal; (void) ulnow;

	if (now - x->last_tick >= 700)
	{
		double s = (now - x->last_tick) / 1000.0;
		double sp = (x->job->done - x->last_bytes) / s;
		x->job->speed = x->job->speed > 0 ? x->job->speed * 0.6 + sp * 0.4 : sp;
		x->last_tick = now;
		x->last_bytes = x->job->done;
	}
	return stop_flag ? 1 : 0;
}

/* finds the piece and the offset inside it for 'done' bytes */
static int _piece_for(const nv_dl_t* j, uint64_t done, uint64_t* offset)
{
	uint64_t cum = 0;
	for (int i = 0; i < j->n_urls; i++)
	{
		if (!j->sizes[i] || done < cum + j->sizes[i])
		{
			*offset = done - cum;
			return i;
		}
		cum += j->sizes[i];
	}
	*offset = 0;
	return j->n_urls;      /* all pieces done */
}

static int _run(nv_dl_t* j)
{
	CURL* c = curl_easy_init();
	struct stat st;
	char err[CURL_ERROR_SIZE] = "";

	if (!c)
	{
		snprintf(j->err, sizeof(j->err), "%s", "network not ready");
		return DL_FAILED;
	}

	mkdirs(j->dest);
	j->done = stat(j->dest, &st) == 0 ? (uint64_t) st.st_size : 0;
	j->speed = 0;

	for (;;)
	{
		uint64_t off;
		int p = _piece_for(j, j->done, &off);
		if (p >= j->n_urls)
			break;

		FILE* fp = fopen(j->dest, "ab");
		if (!fp)
		{
			snprintf(j->err, sizeof(j->err), "%s", "can't write the file (is the disk full?)");
			curl_easy_cleanup(c);
			return DL_FAILED;
		}

		xfer_t x = { j, fp, j->done - off, j->done, 0, SDL_GetTicks(), j->done };
		char range[48];

		curl_easy_reset(c);
		curl_easy_setopt(c, CURLOPT_URL, j->urls[p]);
		curl_easy_setopt(c, CURLOPT_USERAGENT, user_agent);
		curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
		curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 0L);
		curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
		curl_easy_setopt(c, CURLOPT_MAXREDIRS, 20L);
		curl_easy_setopt(c, CURLOPT_FAILONERROR, 1L);
		curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
		curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
		curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 60L);
		curl_easy_setopt(c, CURLOPT_BUFFERSIZE, 512L * 1024L);
		curl_easy_setopt(c, CURLOPT_ERRORBUFFER, err);
		curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, _write);
		curl_easy_setopt(c, CURLOPT_WRITEDATA, &x);
		curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, _progress);
		curl_easy_setopt(c, CURLOPT_XFERINFODATA, &x);
		curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
		if (off > 0)
		{
			snprintf(range, sizeof(range), "%llu-", (unsigned long long) off);
			curl_easy_setopt(c, CURLOPT_RANGE, range);
		}

		CURLcode rc = curl_easy_perform(c);
		long code = 0;
		curl_off_t len = -1;
		curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
		curl_easy_getinfo(c, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &len);
		fclose(fp);

		j->done = stat(j->dest, &st) == 0 ? (uint64_t) st.st_size : j->done;

		if (rc == CURLE_ABORTED_BY_CALLBACK)
		{
			curl_easy_cleanup(c);
			return stop_flag == 2 ? DL_CANCELLED : DL_PAUSED;
		}
		if (rc != CURLE_OK)
		{
			/* server ignored the range: start that piece over */
			if (rc == CURLE_RANGE_ERROR || code == 416)
			{
				truncate(j->dest, (off_t)(j->done - off));
				j->done -= off;
				continue;
			}
			snprintf(j->err, sizeof(j->err), "%s", err[0] ? err : curl_easy_strerror(rc));
			curl_easy_cleanup(c);
			return DL_FAILED;
		}

		/* a single download of unknown size is complete once the request ends */
		if (!j->sizes[p])
		{
			j->sizes[p] = j->done - (x.base);
			if (j->n_urls == 1) j->total = j->done;
			break;
		}
		(void) len;
	}

	curl_easy_cleanup(c);
	j->total = j->done;
	return DL_DONE;
}

static void* _worker(void* arg)
{
	(void) arg;

	for (;;)
	{
		nv_dl_t* j = NULL;

		pthread_mutex_lock(&lock);
		for (int i = 0; i < job_count; i++)
			if (jobs[i].state == DL_QUEUED)
			{
				j = &jobs[i];
				j->state = DL_RUNNING;
				running_id = j->id;
				stop_flag = 0;
				break;
			}
		if (!j)
		{
			worker_up = 0;
			running_id = 0;
			pthread_mutex_unlock(&lock);
			return NULL;
		}
		pthread_mutex_unlock(&lock);

		LOG("Download %s -> %s", j->title, j->dest);
		int result = _run(j);

		pthread_mutex_lock(&lock);
		j->state = result;
		j->speed = 0;
		running_id = 0;
		if (result == DL_CANCELLED)
		{
			unlink(j->dest);
			j->done = 0;
		}
		_save();
		pthread_mutex_unlock(&lock);
	}
}

static void _kick(void)
{
	pthread_t t;

	if (worker_up)
		return;
	worker_up = 1;
	if (pthread_create(&t, NULL, &_worker, NULL) == 0)
		pthread_detach(t);
	else
		worker_up = 0;
}

/* ---------- API ---------- */

void nv_dl_init(void)
{
	int fw = get_firmware_version();
	snprintf(user_agent, sizeof(user_agent), "StoreHAX/GL-0x%x", (fw & 0xFFFF) << 16);
	mkdirs(APOLLO_PATH "downloads/");
	_load();
}

int nv_dl_add(const char* title, const char* tid, const char* dest, char* const* urls, const uint64_t* sizes, int n, int kind, int install)
{
	if (n <= 0 || n > NV_DL_PIECES)
		return -1;

	pthread_mutex_lock(&lock);

	/* the same file again: restart that entry instead */
	for (int i = 0; i < job_count; i++)
		if (!strcmp(jobs[i].dest, dest) && jobs[i].state != DL_RUNNING)
		{
			for (int u = 0; u < jobs[i].n_urls; u++) free(jobs[i].urls[u]);
			memmove(&jobs[i], &jobs[i + 1], sizeof(nv_dl_t) * (job_count - i - 1));
			job_count--;
			break;
		}

	if (job_count >= DL_MAX)
	{
		/* drop the oldest finished one */
		for (int i = 0; i < job_count; i++)
			if (jobs[i].state == DL_DONE || jobs[i].state == DL_INSTALLED || jobs[i].state == DL_CANCELLED)
			{
				for (int u = 0; u < jobs[i].n_urls; u++) free(jobs[i].urls[u]);
				memmove(&jobs[i], &jobs[i + 1], sizeof(nv_dl_t) * (job_count - i - 1));
				job_count--;
				break;
			}
	}
	if (job_count >= DL_MAX)
	{
		pthread_mutex_unlock(&lock);
		return -1;
	}

	nv_dl_t* j = &jobs[job_count++];
	memset(j, 0, sizeof(*j));
	j->id = next_id++;
	snprintf(j->title, sizeof(j->title), "%s", title);
	snprintf(j->tid, sizeof(j->tid), "%s", tid ? tid : "");
	snprintf(j->dest, sizeof(j->dest), "%s", dest);
	j->kind = kind;
	j->install = install;
	for (int u = 0; u < n; u++)
	{
		j->urls[u] = strdup(urls[u]);
		j->sizes[u] = sizes ? sizes[u] : 0;
		j->total += j->sizes[u];
	}
	j->n_urls = n;
	j->state = DL_QUEUED;
	unlink(dest);
	_save();
	pthread_mutex_unlock(&lock);

	_kick();
	return j->id;
}

int nv_dl_count(void)        { return job_count; }
nv_dl_t* nv_dl_get(int i)    { return (i >= 0 && i < job_count) ? &jobs[job_count - 1 - i] : NULL; }   /* newest first */
int nv_dl_active(void)       { return running_id != 0; }

int nv_dl_pending(void)
{
	int n = 0;
	for (int i = 0; i < job_count; i++)
		n += (jobs[i].state == DL_QUEUED || jobs[i].state == DL_RUNNING);
	return n;
}

void nv_dl_pause(nv_dl_t* j)
{
	pthread_mutex_lock(&lock);
	if (j->state == DL_RUNNING)
		stop_flag = 1;
	else if (j->state == DL_QUEUED)
		j->state = DL_PAUSED;
	_save();
	pthread_mutex_unlock(&lock);
}

void nv_dl_resume(nv_dl_t* j)
{
	pthread_mutex_lock(&lock);
	if (j->state == DL_PAUSED || j->state == DL_FAILED)
	{
		j->state = DL_QUEUED;
		j->err[0] = 0;
	}
	_save();
	pthread_mutex_unlock(&lock);
	_kick();
}

void nv_dl_cancel(nv_dl_t* j)
{
	pthread_mutex_lock(&lock);
	if (j->state == DL_RUNNING)
		stop_flag = 2;
	else if (j->state != DL_DONE && j->state != DL_INSTALLED)
	{
		j->state = DL_CANCELLED;
		unlink(j->dest);
		j->done = 0;
	}
	_save();
	pthread_mutex_unlock(&lock);
}

void nv_dl_remove(nv_dl_t* j, int delete_file)
{
	pthread_mutex_lock(&lock);
	if (j->state == DL_RUNNING)
	{
		pthread_mutex_unlock(&lock);
		return;
	}
	if (delete_file)
		unlink(j->dest);
	for (int u = 0; u < j->n_urls; u++)
		free(j->urls[u]);
	int i = (int)(j - jobs);
	memmove(&jobs[i], &jobs[i + 1], sizeof(nv_dl_t) * (job_count - i - 1));
	job_count--;
	_save();
	pthread_mutex_unlock(&lock);
}

/* installs or unpacks finished downloads (runs on the main thread) */
int nv_dl_finish(nv_dl_t* j)
{
	if (j->state != DL_DONE)
		return 0;

	if (j->kind == DL_KIND_PKG)
	{
		int ret = nv_pkg_install(j->dest);
		if (ret == 0)
		{
			j->state = DL_INSTALLED;
			nv_toast("%s %s", _("Installing"), j->title);
		}
		else
		{
			snprintf(j->err, sizeof(j->err), "%s 0x%08X", _("install error"), (unsigned) ret);
			show_message("%s\n%s\n\n%s 0x%08X\n%s", _("The package could not be installed:"), j->title, _("Error"), (unsigned) ret,
				_("Check that GoldHEN is running and there is enough space. The file stays in Downloads."));
			return 0;
		}
	}
	else if (j->kind == DL_KIND_GOLDHEN_PATCHES)
	{
		mkdirs(NV_GOLDHEN_PATH "patches/");
		if (extract_zip(j->dest, NV_GOLDHEN_PATH))
		{
			j->state = DL_INSTALLED;
			unlink(j->dest);
			nv_toast(_("GoldHEN game patches updated"));
		}
		else
		{
			snprintf(j->err, sizeof(j->err), "%s", _("could not unpack"));
			return 0;
		}
	}
	else
		j->state = DL_INSTALLED;

	pthread_mutex_lock(&lock);
	_save();
	pthread_mutex_unlock(&lock);
	return 1;
}

void nv_dl_tick(void)
{
	static int last_states[DL_MAX];

	for (int i = 0; i < job_count; i++)
	{
		nv_dl_t* j = &jobs[i];
		if (j->state == DL_DONE && last_states[i] != DL_DONE)
		{
			if (j->install || j->kind == DL_KIND_GOLDHEN_PATCHES)
				nv_dl_finish(j);
			else
				nv_toast("%s %s", _("Downloaded"), j->title);
		}
		else if (j->state == DL_FAILED && last_states[i] == DL_RUNNING)
			nv_toast("%s %s", _("Download failed:"), j->title);
		last_states[i] = j->state;
	}
}
