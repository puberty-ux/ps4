/*
 * Nova Vault - small built-in FTP server (passive mode only)
 * Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.
 *
 * Written from scratch for Nova Vault. Supports what FileZilla, WinSCP and
 * the Windows/macOS file managers need: USER PASS SYST FEAT PWD CWD CDUP TYPE
 * PASV EPSV LIST NLST RETR STOR APPE DELE MKD RMD RNFR RNTO SIZE MDTM REST
 * NOOP QUIT. Anyone on the local network can connect (no password), so the
 * server is off by default and switches itself off after 15 idle minutes.
 */
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <time.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <SDL2/SDL.h>

#include "saves.h"
#include "util.h"
#include "nova.h"

#define FTP_BUF          (64 * 1024)
#define FTP_IDLE_LIMIT   (15 * 60 * 1000)
#define FTP_MAX_CLIENTS  8

static volatile int ftp_on = 0;
static volatile int ftp_clients = 0;
static int ftp_listen_fd = -1;
static int ftp_port_num = 2122;
static volatile uint32_t ftp_activity = 0;
static char ftp_event[128] = "";
static char ftp_event_copy[128] = "";     /* what the UI reads (main thread only) */
static SDL_mutex* ftp_event_lock = NULL;
static SDL_Thread* ftp_thread = NULL;

#define FTP_THREAD_STACK (256 * 1024)

typedef struct
{
	int ctrl;
	int pasv_fd;
	char cwd[512];
	char rnfr[512];
	uint64_t rest;
	struct sockaddr_in addr;
} ftp_client_t;

/* the status line is written by client threads and read by the UI: keep it under a lock */
static void _event(const char* fmt, const char* arg)
{
	if (ftp_event_lock) SDL_LockMutex(ftp_event_lock);
	snprintf(ftp_event, sizeof(ftp_event), fmt, arg ? arg : "");
	if (ftp_event_lock) SDL_UnlockMutex(ftp_event_lock);
	ftp_activity = SDL_GetTicks();
}

static void _send(ftp_client_t* c, const char* fmt, ...)
{
	char buf[1024];
	va_list ap;

	va_start(ap, fmt);
	int n = vsnprintf(buf, sizeof(buf) - 2, fmt, ap);
	va_end(ap);
	if (n < 0) n = 0;
	if (n > (int) sizeof(buf) - 3) n = sizeof(buf) - 3;
	buf[n++] = '\r';
	buf[n++] = '\n';
	send(c->ctrl, buf, n, 0);     /* SIGPIPE is ignored: a gone client just fails here */
}

/* turn a client path (absolute or relative) into a clean absolute path */
static void _resolve(const ftp_client_t* c, const char* arg, char* out, size_t size)
{
	char tmp[1024];
	char* parts[128];
	int n = 0;

	if (!arg || !*arg)
		snprintf(tmp, sizeof(tmp), "%s", c->cwd);
	else if (arg[0] == '/')
		snprintf(tmp, sizeof(tmp), "%s", arg);
	else
		snprintf(tmp, sizeof(tmp), "%s/%s", c->cwd, arg);

	/* strtok_r: several client threads and the UI split paths at the same time */
	char* save = NULL;
	for (char* tok = strtok_r(tmp, "/", &save); tok && n < 128; tok = strtok_r(NULL, "/", &save))
	{
		if (strcmp(tok, ".") == 0 || !*tok)
			continue;
		if (strcmp(tok, "..") == 0)
		{
			if (n > 0) n--;
			continue;
		}
		parts[n++] = tok;
	}

	out[0] = 0;
	if (!n)
	{
		snprintf(out, size, "/");
		return;
	}

	for (int i = 0; i < n; i++)
	{
		strncat(out, "/", size - strlen(out) - 1);
		strncat(out, parts[i], size - strlen(out) - 1);
	}
}

static int _open_pasv(ftp_client_t* c, int* port)
{
	struct sockaddr_in sa;
	socklen_t len = sizeof(sa);

	if (c->pasv_fd >= 0)
		close(c->pasv_fd);

	c->pasv_fd = socket(AF_INET, SOCK_STREAM, 0);
	if (c->pasv_fd < 0)
		return 0;

	memset(&sa, 0, sizeof(sa));
	sa.sin_family = AF_INET;
	sa.sin_addr.s_addr = htonl(INADDR_ANY);
	sa.sin_port = 0;

	if (bind(c->pasv_fd, (struct sockaddr*) &sa, sizeof(sa)) < 0 || listen(c->pasv_fd, 1) < 0 ||
		getsockname(c->pasv_fd, (struct sockaddr*) &sa, &len) < 0)
	{
		close(c->pasv_fd);
		c->pasv_fd = -1;
		return 0;
	}

	*port = ntohs(sa.sin_port);
	return 1;
}

static int _accept_data(ftp_client_t* c)
{
	int fd;

	if (c->pasv_fd < 0)
	{
		_send(c, "425 Use PASV first.");
		return -1;
	}

	_send(c, "150 Opening data connection.");
	fd = accept(c->pasv_fd, NULL, NULL);
	close(c->pasv_fd);
	c->pasv_fd = -1;

	if (fd < 0)
		_send(c, "425 Can't open data connection.");
	else
	{
		/* a stalled data connection must not hold the client thread forever */
		struct timeval tv = { 60, 0 };
		nv_socket_safe(fd);
		setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
		setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	}

	return fd;
}

static void _list(ftp_client_t* c, const char* arg, int names_only)
{
	char path[1024], full[1300], line[1600], date[32];
	struct dirent* d;
	struct stat st;
	DIR* dir;
	int fd;

	// clients often send "LIST -la"
	if (arg && arg[0] == '-')
	{
		arg = strchr(arg, ' ');
		if (arg) arg++;
	}

	_resolve(c, arg, path, sizeof(path));
	if ((dir = opendir(path)) == NULL)
	{
		_send(c, "550 Can't open directory.");
		return;
	}

	if ((fd = _accept_data(c)) < 0)
	{
		closedir(dir);
		return;
	}

	while ((d = readdir(dir)) != NULL)
	{
		if (strcmp(d->d_name, ".") == 0 || strcmp(d->d_name, "..") == 0)
			continue;

		snprintf(full, sizeof(full), "%s/%s", strcmp(path, "/") ? path : "", d->d_name);
		if (stat(full, &st) < 0)
			memset(&st, 0, sizeof(st));

		if (names_only)
			snprintf(line, sizeof(line), "%s\r\n", d->d_name);
		else
		{
			struct tm tmv;
			if (localtime_r(&st.st_mtime, &tmv))
				strftime(date, sizeof(date), "%b %d %H:%M", &tmv);
			else
				snprintf(date, sizeof(date), "Jan 01 00:00");
			snprintf(line, sizeof(line), "%crwxrwxrwx 1 ps4 ps4 %llu %s %s\r\n",
				(S_ISDIR(st.st_mode) || d->d_type == DT_DIR) ? 'd' : '-',
				(unsigned long long) st.st_size, date, d->d_name);
		}
		send(fd, line, strlen(line), 0);
	}

	closedir(dir);
	close(fd);
	_send(c, "226 Transfer complete.");
}

static void _retr(ftp_client_t* c, const char* arg)
{
	char path[1024];
	uint8_t* buf;
	int fd, file;
	ssize_t n;

	_resolve(c, arg, path, sizeof(path));
	if ((file = open(path, O_RDONLY, 0)) < 0)
	{
		_send(c, "550 File not found.");
		return;
	}

	if (c->rest)
		lseek(file, c->rest, SEEK_SET);
	c->rest = 0;

	if ((fd = _accept_data(c)) < 0)
	{
		close(file);
		return;
	}

	_event("Sending %s", path);
	buf = malloc(FTP_BUF);
	while (buf && (n = read(file, buf, FTP_BUF)) > 0)
	{
		if (send(fd, buf, n, 0) != n)
			break;
		ftp_activity = SDL_GetTicks();
	}

	free(buf);
	close(file);
	close(fd);
	_send(c, "226 Transfer complete.");
}

/* system folders are never changed over FTP either */
static int _guard(ftp_client_t* c, const char* path)
{
	if (!nv_path_protected(path))
		return 1;
	_send(c, "550 Protected system folder.");
	return 0;
}

static void _stor(ftp_client_t* c, const char* arg, int append)
{
	char path[1024];
	uint8_t* buf;
	int fd, file, flags = O_WRONLY | O_CREAT;
	ssize_t n;

	_resolve(c, arg, path, sizeof(path));
	if (!_guard(c, path))
		return;
	flags |= append ? O_APPEND : (c->rest ? 0 : O_TRUNC);

	if ((file = open(path, flags, 0777)) < 0)
	{
		_send(c, "550 Can't create file.");
		return;
	}

	if (c->rest && !append)
		lseek(file, c->rest, SEEK_SET);
	c->rest = 0;

	if ((fd = _accept_data(c)) < 0)
	{
		close(file);
		return;
	}

	_event("Receiving %s", path);
	buf = malloc(FTP_BUF);
	while (buf && (n = recv(fd, buf, FTP_BUF, 0)) > 0)
	{
		if (write(file, buf, n) != n)
			break;
		ftp_activity = SDL_GetTicks();
	}

	free(buf);
	close(file);
	close(fd);
	_send(c, "226 Transfer complete.");
}

static int _client_thread(void* data)
{
	ftp_client_t* c = data;
	char line[1100];
	char path[1024];
	int len = 0;

	char ip[INET_ADDRSTRLEN] = "?";
	__sync_fetch_and_add(&ftp_clients, 1);
	inet_ntop(AF_INET, &c->addr.sin_addr, ip, sizeof(ip));    /* inet_ntoa's buffer is shared by all threads */
	_event("Client connected: %s", ip);
	_send(c, "220 Nova Vault FTP ready.");

	while (ftp_on)
	{
		char ch;
		ssize_t r = recv(c->ctrl, &ch, 1, 0);
		if (r <= 0)
			break;

		if (ch == '\n' || len >= (int)sizeof(line) - 1)
		{
			while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' '))
				len--;
			line[len] = 0;
			len = 0;

			char* arg = strchr(line, ' ');
			if (arg) *arg++ = 0;
			for (char* p = line; *p; p++)
				if (*p >= 'a' && *p <= 'z') *p -= 32;

			ftp_activity = SDL_GetTicks();

			if (!strcmp(line, "USER"))      _send(c, "331 Any password works.");
			else if (!strcmp(line, "PASS")) _send(c, "230 Logged in.");
			else if (!strcmp(line, "SYST")) _send(c, "215 UNIX Type: L8");
			else if (!strcmp(line, "FEAT")) _send(c, "211-Features:\r\n SIZE\r\n MDTM\r\n REST STREAM\r\n EPSV\r\n UTF8\r\n211 End");
			else if (!strcmp(line, "OPTS")) _send(c, "200 OK.");
			else if (!strcmp(line, "NOOP")) _send(c, "200 OK.");
			else if (!strcmp(line, "TYPE")) _send(c, "200 Type set.");
			else if (!strcmp(line, "MODE") || !strcmp(line, "STRU")) _send(c, "200 OK.");
			else if (!strcmp(line, "PWD") || !strcmp(line, "XPWD")) _send(c, "257 \"%s\" is the current directory.", c->cwd);
			else if (!strcmp(line, "CWD"))
			{
				struct stat st;
				_resolve(c, arg, path, sizeof(path));
				if (stat(path, &st) == 0 && S_ISDIR(st.st_mode))
				{
					snprintf(c->cwd, sizeof(c->cwd), "%s", path);
					_send(c, "250 OK.");
				}
				else
					_send(c, "550 No such directory.");
			}
			else if (!strcmp(line, "CDUP"))
			{
				_resolve(c, "..", path, sizeof(path));
				snprintf(c->cwd, sizeof(c->cwd), "%s", path);
				_send(c, "250 OK.");
			}
			else if (!strcmp(line, "PASV"))
			{
				int port, a, b, cc, d;
				char ipbuf[32];
				nv_local_ip_r(ipbuf, sizeof(ipbuf));
				if (_open_pasv(c, &port) && sscanf(ipbuf, "%d.%d.%d.%d", &a, &b, &cc, &d) == 4)
					_send(c, "227 Entering Passive Mode (%d,%d,%d,%d,%d,%d).", a, b, cc, d, port >> 8, port & 0xFF);
				else
					_send(c, "425 Can't enter passive mode.");
			}
			else if (!strcmp(line, "EPSV"))
			{
				int port;
				if (_open_pasv(c, &port))
					_send(c, "229 Entering Extended Passive Mode (|||%d|).", port);
				else
					_send(c, "425 Can't enter passive mode.");
			}
			else if (!strcmp(line, "PORT") || !strcmp(line, "EPRT")) _send(c, "502 Use passive mode.");
			else if (!strcmp(line, "LIST")) _list(c, arg, 0);
			else if (!strcmp(line, "NLST")) _list(c, arg, 1);
			else if (!strcmp(line, "RETR")) _retr(c, arg);
			else if (!strcmp(line, "STOR")) _stor(c, arg, 0);
			else if (!strcmp(line, "APPE")) _stor(c, arg, 1);
			else if (!strcmp(line, "REST"))
			{
				c->rest = arg ? strtoull(arg, NULL, 10) : 0;
				_send(c, "350 Restarting at %llu.", (unsigned long long) c->rest);
			}
			else if (!strcmp(line, "SIZE"))
			{
				struct stat st;
				_resolve(c, arg, path, sizeof(path));
				if (stat(path, &st) == 0)
					_send(c, "213 %llu", (unsigned long long) st.st_size);
				else
					_send(c, "550 Not found.");
			}
			else if (!strcmp(line, "MDTM"))
			{
				struct stat st;
				char date[32];
				_resolve(c, arg, path, sizeof(path));
				if (stat(path, &st) == 0)
				{
					struct tm tmv;
					if (gmtime_r(&st.st_mtime, &tmv))
						strftime(date, sizeof(date), "%Y%m%d%H%M%S", &tmv);
					else
						snprintf(date, sizeof(date), "19700101000000");
					_send(c, "213 %s", date);
				}
				else
					_send(c, "550 Not found.");
			}
			else if (!strcmp(line, "DELE"))
			{
				_resolve(c, arg, path, sizeof(path));
				if (_guard(c, path))
				{
					_send(c, unlink(path) == 0 ? "250 Deleted." : "550 Can't delete.");
					_event("Deleted %s", path);
				}
			}
			else if (!strcmp(line, "MKD") || !strcmp(line, "XMKD"))
			{
				_resolve(c, arg, path, sizeof(path));
				if (mkdir(path, 0777) == 0)
					_send(c, "257 \"%s\" created.", path);
				else
					_send(c, "550 Can't create directory.");
			}
			else if (!strcmp(line, "RMD") || !strcmp(line, "XRMD"))
			{
				_resolve(c, arg, path, sizeof(path));
				if (_guard(c, path))
					_send(c, rmdir(path) == 0 ? "250 Removed." : "550 Can't remove directory.");
			}
			else if (!strcmp(line, "RNFR"))
			{
				_resolve(c, arg, c->rnfr, sizeof(c->rnfr));
				if (_guard(c, c->rnfr))
					_send(c, "350 Ready for RNTO.");
				else
					c->rnfr[0] = 0;
			}
			else if (!strcmp(line, "RNTO"))
			{
				_resolve(c, arg, path, sizeof(path));
				if (_guard(c, path))
					_send(c, (c->rnfr[0] && rename(c->rnfr, path) == 0) ? "250 Renamed." : "550 Can't rename.");
				c->rnfr[0] = 0;
			}
			else if (!strcmp(line, "QUIT"))
			{
				_send(c, "221 Bye.");
				break;
			}
			else
				_send(c, "502 Command not implemented.");
		}
		else
			line[len++] = ch;
	}

	if (c->pasv_fd >= 0)
		close(c->pasv_fd);
	close(c->ctrl);
	_event("Client disconnected%s", "");
	free(c);
	__sync_fetch_and_sub(&ftp_clients, 1);
	return 0;
}

static int _server_thread(void* data)
{
	(void) data;

	while (ftp_on)
	{
		struct sockaddr_in addr;
		socklen_t len = sizeof(addr);
		int fd = accept(ftp_listen_fd, (struct sockaddr*) &addr, &len);

		if (fd < 0)
		{
			if (!ftp_on) break;
			SDL_Delay(50);
			continue;
		}

		if (ftp_clients >= FTP_MAX_CLIENTS)
		{
			const char* busy = "421 Too many connections.\r\n";
			send(fd, busy, strlen(busy), 0);
			close(fd);
			continue;
		}

		ftp_client_t* c = calloc(1, sizeof(ftp_client_t));
		if (!c)
		{
			close(fd);
			continue;
		}
		nv_socket_safe(fd);
		c->ctrl = fd;
		c->pasv_fd = -1;
		c->addr = addr;
		snprintf(c->cwd, sizeof(c->cwd), "/");

		SDL_Thread* t = SDL_CreateThreadWithStackSize(&_client_thread, "nv_ftp_client", FTP_THREAD_STACK, c);
		if (t)
			SDL_DetachThread(t);
		else
		{
			close(fd);
			free(c);
		}
	}

	return 0;
}

int nv_ftp_start(int port)
{
	struct sockaddr_in sa;
	int yes = 1;

	if (ftp_on)
		return 1;
	if (!ftp_event_lock)
		ftp_event_lock = SDL_CreateMutex();

	ftp_listen_fd = socket(AF_INET, SOCK_STREAM, 0);
	if (ftp_listen_fd < 0)
		return 0;

	setsockopt(ftp_listen_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
	memset(&sa, 0, sizeof(sa));
	sa.sin_family = AF_INET;
	sa.sin_addr.s_addr = htonl(INADDR_ANY);
	sa.sin_port = htons(port);

	if (bind(ftp_listen_fd, (struct sockaddr*) &sa, sizeof(sa)) < 0 || listen(ftp_listen_fd, 8) < 0)
	{
		LOG("FTP: can't bind port %d", port);
		close(ftp_listen_fd);
		ftp_listen_fd = -1;
		return 0;
	}

	ftp_port_num = port;
	ftp_on = 1;
	ftp_activity = SDL_GetTicks();
	{
		char msg[16];
		snprintf(msg, sizeof(msg), "%d", port);
		_event("Listening on port %s", msg);
	}

	ftp_thread = SDL_CreateThreadWithStackSize(&_server_thread, "nv_ftp", FTP_THREAD_STACK, NULL);
	if (!ftp_thread)
	{
		nv_ftp_stop();
		return 0;
	}
	SDL_DetachThread(ftp_thread);
	return 1;
}

void nv_ftp_stop(void)
{
	if (!ftp_on)
		return;

	ftp_on = 0;
	shutdown(ftp_listen_fd, SHUT_RDWR);
	close(ftp_listen_fd);
	ftp_listen_fd = -1;
	_event("Server stopped%s", "");
}

int nv_ftp_running(void)
{
	return ftp_on;
}

int nv_ftp_port(void)
{
	return ftp_port_num;
}

int nv_ftp_clients(void)
{
	return ftp_clients;
}

const char* nv_ftp_last_event(void)
{
	if (ftp_event_lock) SDL_LockMutex(ftp_event_lock);
	snprintf(ftp_event_copy, sizeof(ftp_event_copy), "%s", ftp_event);
	if (ftp_event_lock) SDL_UnlockMutex(ftp_event_lock);
	return ftp_event_copy;
}

int nv_ftp_minutes_left(void)
{
	if (!ftp_on)
		return 0;

	int left = (int)(FTP_IDLE_LIMIT - (SDL_GetTicks() - ftp_activity)) / 60000;
	return left < 0 ? 0 : left + 1;
}

void nv_ftp_tick(void)
{
	if (ftp_on && !ftp_clients && SDL_GetTicks() - ftp_activity > FTP_IDLE_LIMIT)
	{
		nv_ftp_stop();
		notify_popup("cxml://psnotification/tex_default_icon_notification", "Nova Vault: FTP server switched off (idle)");
	}
}
