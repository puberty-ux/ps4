/*
 * Nova Vault - system info: temperatures, fan threshold, storage, IP address
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 *
 * Fan control: PS4 homebrew can only change the temperature at which the
 * fan speeds up (the "threshold"), through /dev/icc_fan ioctl 0xC01C8F07,
 * the same call used by the ps4-fan-threshold payloads. It cannot set RPM.
 */
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <pthread.h>
#include <orbis/libkernel.h>
#include <orbis/NetCtl.h>
#include <SDL2/SDL.h>

#include "saves.h"
#include "common.h"
#include "util.h"
#include "nova.h"

#define FAN_IOCTL        0xC01C8F07
#define FAN_CFG_PATH     APOLLO_PATH "fan.cfg"

typedef int (*temp_fn_t)(int*);
typedef int (*soc_temp_fn_t)(int, int*);

static temp_fn_t     p_cpu_temp = NULL;
static soc_temp_fn_t p_soc_temp = NULL;
static int temp_resolved = 0;

static int fan_threshold = 0;      /* last value we set, 0 = untouched (factory) */
static int fan_user = NV_FAN_DEFAULT;
static int fan_mode = 0;
static int fan_boosted = 0;
static uint32_t fan_tick_ms = 0;

static void _resolve_temp(void)
{
	int32_t h;

	if (temp_resolved)
		return;

	temp_resolved = 1;
	h = sceKernelLoadStartModule("libkernel.sprx", 0, NULL, 0, NULL, NULL);
	if (h <= 0)
		h = 0x2001;   /* libkernel's usual module handle */

	if (sceKernelDlsym(h, "sceKernelGetCpuTemperature", (void**) &p_cpu_temp) < 0)
		p_cpu_temp = NULL;
	if (sceKernelDlsym(h, "sceKernelGetSocSensorTemperature", (void**) &p_soc_temp) < 0)
		p_soc_temp = NULL;

	LOG("Temperature API: cpu=%p soc=%p", p_cpu_temp, p_soc_temp);
}

int nv_cpu_temp(void)
{
	int t = 0;

	_resolve_temp();
	if (!p_cpu_temp || p_cpu_temp(&t) != 0 || t <= 0 || t > 130)
		return -1;

	return t;
}

int nv_soc_temp(void)
{
	int t = 0;

	_resolve_temp();
	if (!p_soc_temp || p_soc_temp(0, &t) != 0 || t <= 0 || t > 130)
		return -1;

	return t;
}

static void _fan_save_cfg(void)
{
	FILE* f = fopen(FAN_CFG_PATH, "w");
	if (!f) return;
	fprintf(f, "mode=%d\nthreshold=%d\n", fan_mode, fan_user);
	fclose(f);
}

static void _fan_load_cfg(void)
{
	static int loaded = 0;
	FILE* f;

	if (loaded) return;
	loaded = 1;

	if ((f = fopen(FAN_CFG_PATH, "r")) == NULL)
		return;

	if (fscanf(f, "mode=%d\nthreshold=%d", &fan_mode, &fan_user) != 2)
	{
		fan_mode = 0;
		fan_user = NV_FAN_DEFAULT;
	}
	fclose(f);

	if (fan_user < NV_FAN_MIN || fan_user > NV_FAN_MAX)
		fan_user = NV_FAN_DEFAULT;
	if (fan_mode < 0 || fan_mode > 2)
		fan_mode = 0;
}

int nv_fan_supported(void)
{
	static int tested = -1;

	if (tested < 0)
	{
		int fd = open("/dev/icc_fan", O_RDONLY, 0);
		tested = (fd >= 0);
		if (fd >= 0) close(fd);
		LOG("Fan control %s", tested ? "available" : "not available");
	}
	return tested;
}

static int _fan_write(int celsius)
{
	uint8_t data[0x20];
	int fd, ret;

	if (celsius < NV_FAN_MIN) celsius = NV_FAN_MIN;
	if (celsius > NV_FAN_MAX) celsius = NV_FAN_MAX;   /* never above the factory default */

	fd = open("/dev/icc_fan", O_RDONLY, 0);
	if (fd < 0)
	{
		LOG("Can't open /dev/icc_fan");
		return 0;
	}

	memset(data, 0, sizeof(data));
	data[5] = (uint8_t) celsius;
	ret = ioctl(fd, FAN_IOCTL, data);
	close(fd);

	LOG("Fan threshold %d C -> %d", celsius, ret);
	if (ret < 0)
		return 0;

	fan_threshold = celsius;
	return 1;
}

int nv_fan_get_threshold(void)
{
	_fan_load_cfg();
	return fan_user;
}

int nv_fan_set_threshold(int celsius)
{
	_fan_load_cfg();

	if (celsius < NV_FAN_MIN) celsius = NV_FAN_MIN;
	if (celsius > NV_FAN_MAX) celsius = NV_FAN_MAX;

	fan_user = celsius;
	_fan_save_cfg();

	if (fan_mode == 0)
		return 1;

	return _fan_write(celsius);
}

int nv_fan_mode(void)
{
	_fan_load_cfg();
	return fan_mode;
}

void nv_fan_set_mode(int mode)
{
	_fan_load_cfg();
	fan_mode = mode;
	fan_boosted = 0;
	_fan_save_cfg();

	if (mode == 0)
		_fan_write(NV_FAN_DEFAULT);
	else
		_fan_write(fan_user);
}

/*
 * Auto safety mode: if the CPU reaches 80 C the threshold drops to 60 C so
 * the fan spins up hard; once it is back under 70 C the user's value returns.
 */
void nv_fan_tick(void)
{
	int t;

	if (fan_mode != 1 || SDL_GetTicks() - fan_tick_ms < 2000)
		return;

	fan_tick_ms = SDL_GetTicks();
	if ((t = nv_cpu_temp()) < 0)
		return;

	if (!fan_boosted && t >= 80)
	{
		fan_boosted = 1;
		_fan_write(60);
		notify_popup(NOTIFICATION_ICON_DEFAULT, "Nova Vault: %d C - fan boosted", t);
	}
	else if (fan_boosted && t < 70)
	{
		fan_boosted = 0;
		_fan_write(fan_user);
	}
}

/* FreeBSD 9 "struct statfs" (the PS4 kernel's), read with syscall 396 */
typedef struct
{
	uint32_t f_version;
	uint32_t f_type;
	uint64_t f_flags;
	uint64_t f_bsize;
	uint64_t f_iosize;
	uint64_t f_blocks;
	uint64_t f_bfree;
	int64_t  f_bavail;
	uint64_t f_files;
	int64_t  f_ffree;
	uint8_t  rest[512];
} nv_statfs_t;

/* raw statfs(2): FreeBSD syscall 396 */
static int _sys_statfs(const char* path, void* buf)
{
	long result;
	int err;

	asm volatile(
		"movq $396, %%rax\n"
		"syscall\n"
		: "=a"(result), "=@ccc"(err)
		: "D"(path), "S"(buf)
		: "rcx", "r11", "rdx", "memory");

	return err ? -1 : (int) result;
}

int nv_free_space_mb(const char* path, uint64_t* total_mb)
{
	nv_statfs_t st;

	memset(&st, 0, sizeof(st));
	if (_sys_statfs(path, &st) < 0 || !st.f_bsize || !st.f_blocks)
		return -1;

	if (total_mb)
		*total_mb = (st.f_blocks * st.f_bsize) / (1024 * 1024);

	return (int)(((uint64_t)(st.f_bavail > 0 ? st.f_bavail : 0) * st.f_bsize) / (1024 * 1024));
}

/*
 * The IP is asked for by the UI and by FTP client threads (PASV). The
 * cached value is only touched under a lock, and every caller gets its own
 * copy: nv_local_ip_r() for threads, nv_local_ip() for the UI thread.
 */
void nv_local_ip_r(char* out, size_t size)
{
	static pthread_mutex_t ip_lock = PTHREAD_MUTEX_INITIALIZER;
	static char ip[32] = "";
	static uint32_t last = 0;
	OrbisNetCtlInfo info;

	pthread_mutex_lock(&ip_lock);
	if (!ip[0] || SDL_GetTicks() - last >= 5000)
	{
		last = SDL_GetTicks();
		memset(&info, 0, sizeof(info));
		if (sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_IP_ADDRESS, &info) < 0 || !info.ip_address[0])
			snprintf(ip, sizeof(ip), "%s", "Not connected");
		else
			snprintf(ip, sizeof(ip), "%s", info.ip_address);
	}
	snprintf(out, size, "%s", ip);
	pthread_mutex_unlock(&ip_lock);
}

/* UI thread only */
const char* nv_local_ip(void)
{
	static char ui_ip[32];
	nv_local_ip_r(ui_ip, sizeof(ui_ip));
	return ui_ip;
}

#ifndef SO_NOSIGPIPE
#define SO_NOSIGPIPE 0x0800      /* FreeBSD (the PS4 kernel) */
#endif

/* a socket that answers a phone or PC: writing to it after the other side
 * hung up returns an error instead of raising SIGPIPE */
void nv_socket_safe(int fd)
{
	int on = 1;
	if (fd >= 0)
		setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
}
