/*
 * Nova Vault - crash logger.
 *
 * The app leaves "crumbs" (short notes of what it is doing: "music: open
 * file", "music: first frame" ...) in a small ring buffer. If the app
 * crashes (bad memory access, illegal instruction, division by zero), the
 * handler writes the last crumbs, the signal and where it happened to
 * /data/novavault/crash.log, then lets the crash continue as before so the
 * PS4 still shows its normal error. On the next start Nova tells you a
 * report was saved, and Health > Diagnostics shows it.
 *
 * The handler only uses open / write / close and its own number
 * formatting: nothing that could allocate memory or take a lock (the
 * crash may have happened while holding one).
 *
 * The PS4 kernel is FreeBSD: its sigaction structure and signal numbers
 * are declared here directly rather than through the Linux-style C
 * library headers, which describe a different layout.
 *
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 */
#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <orbis/libkernel.h>

#include "settings.h"
#include "nova.h"

#define CRASH_LOG    "/data/novavault/crash.log"
#define CRASH_NEW    "/data/novavault/crash.new"   /* exists until the report was shown */
#define CRUMBS       16
#define CRUMB_LEN    120

/* FreeBSD signal numbers and sigaction (the PS4 kernel's) */
#define BSD_SIGILL   4
#define BSD_SIGABRT  6
#define BSD_SIGFPE   8
#define BSD_SIGBUS   10
#define BSD_SIGSEGV  11
#define BSD_SIGSYS   12
#define BSD_SIGPIPE  13
#define BSD_SA_SIGINFO   0x0040
#define BSD_SA_RESETHAND 0x0004
#define BSD_SA_NODEFER   0x0010
#define BSD_SIG_IGN  ((void*) 1)

typedef struct
{
	void* handler;          /* void (*)(int, siginfo*, void* ucontext) with SA_SIGINFO */
	int flags;
	uint32_t mask[4];
} bsd_sigaction_t;

/* libkernel's own sigaction (FreeBSD layout), under a different C name */
extern int bsd_sigaction(int sig, const bsd_sigaction_t* act, bsd_sigaction_t* old) __asm__("sigaction");

static char crumbs[CRUMBS][CRUMB_LEN];
static volatile uint32_t crumb_next = 0;
static volatile int in_handler = 0;

void nv_crumb(const char* fmt, ...)
{
	/* each caller takes its own slot, so threads never write into the same line */
	uint32_t slot = __sync_fetch_and_add(&crumb_next, 1) % CRUMBS;
	char line[CRUMB_LEN];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	memcpy(crumbs[slot], line, CRUMB_LEN);
	crumbs[slot][CRUMB_LEN - 1] = 0;
}

/* ---------- async-signal-safe output ---------- */

static void _w(int fd, const char* s)
{
	size_t n = 0;
	while (s[n] && n < 4096) n++;
	if (n) write(fd, s, n);
}

static void _hex(int fd, uint64_t v)
{
	char b[19];
	b[0] = '0'; b[1] = 'x';
	for (int i = 0; i < 16; i++)
		b[2 + i] = "0123456789ABCDEF"[(v >> ((15 - i) * 4)) & 0xF];
	b[18] = 0;
	_w(fd, b);
}

static void _dec(int fd, uint64_t v)
{
	char b[24];
	int i = 23;
	b[i] = 0;
	do { b[--i] = '0' + v % 10; v /= 10; } while (v && i > 0);
	_w(fd, b + i);
}

static const char* _sig_name(int sig)
{
	switch (sig)
	{
	case BSD_SIGSEGV: return "SIGSEGV (bad memory access)";
	case BSD_SIGBUS:  return "SIGBUS (bad memory access)";
	case BSD_SIGILL:  return "SIGILL (illegal instruction)";
	case BSD_SIGFPE:  return "SIGFPE (division by zero / math error)";
	case BSD_SIGABRT: return "SIGABRT (abort)";
	case BSD_SIGSYS:  return "SIGSYS (bad system call)";
	}
	return "signal";
}

static void _write_report(int sig, void* info, void* uctx)
{
	int fd = open(CRASH_LOG, O_WRONLY | O_CREAT | O_APPEND, 0666);
	if (fd < 0)
		return;

	_w(fd, "\n===== Nova Vault " APOLLO_VERSION " crashed =====\n");
	_w(fd, "signal: ");
	_dec(fd, sig);
	_w(fd, " ");
	_w(fd, _sig_name(sig));
	_w(fd, "\n");

	/* FreeBSD siginfo: si_addr at offset 24 */
	if (info)
	{
		_w(fd, "fault address: ");
		_hex(fd, *(uint64_t*)((char*) info + 24));
		_w(fd, "\n");
	}
	/* FreeBSD ucontext: 16 bytes of signal mask, then mcontext; mc_rip at +160, mc_rsp at +184 */
	if (uctx)
	{
		uint64_t rip = *(uint64_t*)((char*) uctx + 16 + 160);
		uint64_t rsp = *(uint64_t*)((char*) uctx + 16 + 184);
		_w(fd, "rip: ");
		_hex(fd, rip);
		_w(fd, "  (nv_crash_init at ");
		_hex(fd, (uint64_t)(uintptr_t) &nv_crash_init);
		_w(fd, ", offset from nv_crash_init ");
		_hex(fd, rip - (uint64_t)(uintptr_t) &nv_crash_init);
		_w(fd, ")\nrsp: ");
		_hex(fd, rsp);
		_w(fd, "\n");
	}

	_w(fd, "last steps (oldest first):\n");
	uint32_t next = crumb_next;
	for (uint32_t i = 0; i < CRUMBS; i++)
	{
		const char* c = crumbs[(next + i) % CRUMBS];
		if (!c[0]) continue;
		_w(fd, "  ");
		_w(fd, c);
		_w(fd, "\n");
	}
	close(fd);

	fd = open(CRASH_NEW, O_WRONLY | O_CREAT | O_TRUNC, 0666);
	if (fd >= 0)
		close(fd);
}

static void _on_signal(int sig, void* info, void* uctx)
{
	/* a second crash while writing the report: just let it end */
	if (__sync_lock_test_and_set(&in_handler, 1) == 0)
		_write_report(sig, info, uctx);
	/* SA_RESETHAND put the default action back; returning re-runs the
	 * faulting instruction, which now ends the app the usual way (CE-34878-0) */
}

void nv_crash_init(void)
{
	static const int sigs[] = { BSD_SIGSEGV, BSD_SIGBUS, BSD_SIGILL, BSD_SIGFPE, BSD_SIGABRT, BSD_SIGSYS };
	bsd_sigaction_t act, ign;

	mkdir("/data/novavault", 0777);

	memset(&act, 0, sizeof(act));
	act.handler = (void*) &_on_signal;
	act.flags = BSD_SA_SIGINFO | BSD_SA_RESETHAND | BSD_SA_NODEFER;
	for (size_t i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++)
		bsd_sigaction(sigs[i], &act, NULL);

	/* a phone or FTP client hanging up must not end the app */
	memset(&ign, 0, sizeof(ign));
	ign.handler = BSD_SIG_IGN;
	bsd_sigaction(BSD_SIGPIPE, &ign, NULL);

	nv_crumb("app started (%s)", APOLLO_VERSION);
}

/* 1 when the last run crashed and that wasn't shown yet; clears the flag */
int nv_crash_pending(void)
{
	struct stat st;
	if (stat(CRASH_NEW, &st) != 0)
		return 0;
	unlink(CRASH_NEW);
	return 1;
}

/* the last report (up to size-1 bytes of the end of the log), or "" */
void nv_crash_last(char* out, size_t size)
{
	out[0] = 0;
	FILE* f = fopen(CRASH_LOG, "r");
	if (!f) return;

	fseek(f, 0, SEEK_END);
	long len = ftell(f);
	long from = len > 3000 ? len - 3000 : 0;
	fseek(f, from, SEEK_SET);

	static char tail[3001];
	size_t n = fread(tail, 1, sizeof(tail) - 1, f);
	tail[n] = 0;
	fclose(f);

	char* last = NULL;
	for (char* p = strstr(tail, "====="); p; p = strstr(p + 5, "===== Nova"))
		last = p;
	snprintf(out, size, "%s", last ? last : tail);
}

int nv_crash_clear(void)
{
	unlink(CRASH_NEW);
	return unlink(CRASH_LOG) == 0;
}
