/*
 * Nova Vault - phone & PC browser sharing.
 * A small web server: open http://<ps4-ip>:8080 on any phone or PC on the
 * same Wi-Fi to browse the PS4, download files (saves, cheats, videos...),
 * watch videos and play music in the browser (HTTP range requests), upload
 * files and make folders. Off by default; turns itself off after 15 idle
 * minutes.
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
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <stdint.h>
#include <SDL2/SDL.h>

#include "saves.h"
#include "common.h"
#include "util.h"
#include "nova.h"

#define WEB_BUF        (256 * 1024)
#define WEB_IDLE_LIMIT (15 * 60 * 1000)
#define WEB_MAX        16

static volatile int web_on = 0;
static volatile int web_clients = 0;
static int web_fd = -1;
static int web_port_num = 8080;
static volatile uint32_t web_activity = 0;
static char web_event[160] = "";
static char web_event_copy[160] = "";
static SDL_mutex* web_event_lock = NULL;

#define WEB_THREAD_STACK (256 * 1024)

static const char page[] =
"<!doctype html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
"<title>Nova Vault</title><style>"
":root{--bg:#0B0E1A;--glass:rgba(28,32,52,.72);--line:rgba(255,255,255,.1);--text:#F2F4F8;--muted:#A9B1C6;--blue:#9EC1FF}"
"*{box-sizing:border-box}body{margin:0;font:15px/1.4 -apple-system,system-ui,Segoe UI,Roboto,sans-serif;color:var(--text);background:var(--bg);"
"background-image:radial-gradient(800px 500px at 90% -10%,rgba(88,120,255,.4),transparent),radial-gradient(700px 500px at 10% 110%,rgba(170,90,230,.3),transparent);min-height:100vh}"
"header{display:flex;align-items:center;gap:12px;padding:14px 18px;border-bottom:1px solid var(--line);background:rgba(10,12,22,.4);position:sticky;top:0;backdrop-filter:blur(12px)}"
"header b{font-size:17px}.logo{width:30px;height:30px;border-radius:8px;background:linear-gradient(135deg,#1A1F4E,#3B1D7A 55%,#0A5C8C);display:grid;place-items:center}"
"main{max-width:1000px;margin:0 auto;padding:18px}.chips{display:flex;gap:8px;flex-wrap:wrap;margin-bottom:14px}"
".chip{padding:8px 14px;border-radius:12px;background:rgba(255,255,255,.08);border:1px solid var(--line);color:var(--text);text-decoration:none;cursor:pointer;font:inherit}"
".chip:hover{background:rgba(255,255,255,.16)}.crumbs{color:var(--muted);margin:6px 2px 12px;word-break:break-all}.crumbs a{color:var(--blue);text-decoration:none}"
".box{background:var(--glass);border:1px solid var(--line);border-radius:18px;overflow:hidden}"
".row{display:flex;align-items:center;gap:12px;padding:10px 14px;border-top:1px solid rgba(255,255,255,.05)}.row:first-child{border-top:0}"
".row:hover{background:rgba(255,255,255,.05)}.ic{width:34px;height:34px;border-radius:9px;flex:none;display:grid;place-items:center;font-size:11px;font-weight:700}"
".n{flex:1;min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}.n a{color:var(--text);text-decoration:none}.m{color:var(--muted);font-size:13px;white-space:nowrap}"
".acts{display:flex;gap:6px}.acts a{color:var(--blue);font-size:13px;text-decoration:none;padding:4px 8px;border-radius:8px;background:rgba(158,193,255,.1)}"
"#player{margin-bottom:14px}video,audio{width:100%;border-radius:14px;background:#000}#bar{height:4px;background:var(--blue);width:0;transition:width .2s}"
".hint{color:var(--muted);font-size:13px;margin-top:12px}"
"</style></head><body><header><div class=logo><svg width=18 height=18 viewBox='34 34 132 132'><path fill='#fff' d='M100 34C105 86 114 95 166 100C114 105 105 114 100 166C95 114 86 105 34 100C86 95 95 86 100 34Z'/></svg></div>"
"<b>Nova Vault</b><span class=m id=who></span></header><div id=bar></div><main>"
"<div class=chips id=quick></div><div class=chips><label class=chip>Upload files<input type=file multiple hidden id=up></label>"
"<button class=chip id=mk>New folder</button></div><div id=player></div><div class=crumbs id=crumbs></div><div class=box id=list></div>"
"<p class=hint>Files go straight to and from your PS4. Sharing turns itself off after 15 idle minutes.</p></main><script>"
"const Q=[['USB 0','/mnt/usb0/'],['Downloads','/data/novavault/downloads/'],['Music','/data/novavault/library/music/'],['Videos','/data/novavault/library/videos/'],"
"['GoldHEN cheats','/data/GoldHEN/cheats/'],['Save backups','/mnt/usb0/PS4/APOLLO/'],['Internal /data','/data/'],['Whole PS4','/']];"
"let cur=decodeURIComponent(location.hash.slice(1))||'/mnt/usb0/';"
"const V=/\\.(mp4|m4v|webm|mov|mkv)$/i,A=/\\.(mp3|m4a|aac|ogg|oga|opus|wav|flac)$/i;"
"function esc(s){return s.replace(/[&<>\"']/g,c=>'&#'+c.charCodeAt(0)+';')}"
"function sz(n){return n>1073741824?(n/1073741824).toFixed(2)+' GB':n>1048576?(n/1048576).toFixed(1)+' MB':n>1024?(n/1024).toFixed(1)+' KB':n+' B'}"
"function dl(p){return '/dl'+p.split('/').map(encodeURIComponent).join('/')}"
"function quick(){document.getElementById('quick').innerHTML=Q.map(q=>`<a class=chip href='#${encodeURIComponent(q[1])}'>${q[0]}</a>`).join('')}"
"async function load(){const r=await fetch('/api/list?path='+encodeURIComponent(cur));const box=document.getElementById('list');"
"let parts=cur.split('/').filter(x=>x),acc='/',c=`<a href='#%2F'>PS4</a>`;for(const p of parts){acc+=p+'/';c+=` › <a href='#${encodeURIComponent(acc)}'>${esc(p)}</a>`}"
"document.getElementById('crumbs').innerHTML=c;if(!r.ok){box.innerHTML='<div class=row>Can\\'t open this folder (is the USB drive plugged in?)</div>';return}"
"const j=await r.json();if(!j.length){box.innerHTML='<div class=row><span class=m>Empty folder</span></div>';return}"
"box.innerHTML=j.map(f=>{const p=cur+f.n;const col=f.d?'linear-gradient(160deg,#6CC6FF,#2D7FF9)':V.test(f.n)?'linear-gradient(160deg,#FF7A93,#E0245E)':A.test(f.n)?'linear-gradient(160deg,#FF6FAE,#FF2D55)':'linear-gradient(160deg,#9AA6BC,#4A5568)';"
"const ext=f.d?'':(f.n.split('.').pop()||'').slice(0,4).toUpperCase();"
"const name=f.d?`<a href='#${encodeURIComponent(p+'/')}'>${esc(f.n)}</a>`:esc(f.n);"
"const acts=f.d?'':((V.test(f.n)||A.test(f.n))?`<a href='#' data-play='${esc(p)}'>Play</a>`:'')+`<a href='${dl(p)}' download>Download</a>`;"
"return `<div class=row><div class=ic style='background:${col}'>${ext}</div><div class=n>${name}</div><span class=m>${f.d?'':sz(f.s)}</span><div class=acts>${acts}</div></div>`}).join('');"
"box.querySelectorAll('[data-play]').forEach(a=>a.onclick=e=>{e.preventDefault();const p=a.dataset.play;const t=V.test(p)?'video':'audio';"
"document.getElementById('player').innerHTML=`<${t} controls autoplay src='${dl(p)}'></${t}>`;window.scrollTo(0,0)})}"
"document.getElementById('up').onchange=async e=>{const bar=document.getElementById('bar');for(const f of e.target.files){await new Promise(res=>{"
"const x=new XMLHttpRequest();x.open('PUT','/up?path='+encodeURIComponent(cur)+'&name='+encodeURIComponent(f.name));"
"x.upload.onprogress=p=>bar.style.width=(p.loaded/p.total*100)+'%';x.onloadend=()=>{bar.style.width=0;res()};x.send(f)})}load()};"
"document.getElementById('mk').onclick=async()=>{const n=prompt('Folder name');if(n){await fetch('/mkdir?path='+encodeURIComponent(cur)+'&name='+encodeURIComponent(n),{method:'POST'});load()}};"
"window.onhashchange=()=>{cur=decodeURIComponent(location.hash.slice(1))||'/';if(!cur.endsWith('/'))cur+='/';load()};quick();load();"
"</script></body></html>";

/* written by the client threads, read by the UI */
static void _event(const char* fmt, const char* arg)
{
	if (web_event_lock) SDL_LockMutex(web_event_lock);
	snprintf(web_event, sizeof(web_event), fmt, arg ? arg : "");
	if (web_event_lock) SDL_UnlockMutex(web_event_lock);
	web_activity = SDL_GetTicks();
}

static int _send_all(int fd, const void* buf, size_t len)
{
	const char* p = buf;
	while (len)
	{
		ssize_t n = send(fd, p, len, 0);
		if (n <= 0) return 0;
		p += n;
		len -= n;
	}
	return 1;
}

static void _reply(int fd, int code, const char* status, const char* type, const char* body)
{
	char head[512];
	size_t len = body ? strlen(body) : 0;
	int n = snprintf(head, sizeof(head), "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\nCache-Control: no-store\r\n\r\n",
		code, status, type, len);
	_send_all(fd, head, n);
	if (len) _send_all(fd, body, len);
}

static void _url_decode(char* s)
{
	char* o = s;
	for (; *s; s++)
	{
		if (*s == '%' && s[1] && s[2])
		{
			char hex[3] = { s[1], s[2], 0 };
			*o++ = (char) strtol(hex, NULL, 16);
			s += 2;
		}
		else if (*s == '+')
			*o++ = ' ';
		else
			*o++ = *s;
	}
	*o = 0;
}

static int _query(const char* q, const char* key, char* out, size_t size)
{
	size_t kl = strlen(key);
	out[0] = 0;
	while (q && *q)
	{
		if (strncmp(q, key, kl) == 0 && q[kl] == '=')
		{
			const char* v = q + kl + 1;
			size_t n = strcspn(v, "&");
			if (n >= size) n = size - 1;
			memcpy(out, v, n);
			out[n] = 0;
			_url_decode(out);
			return 1;
		}
		q = strchr(q, '&');
		if (q) q++;
	}
	return 0;
}

static int _safe(const char* path)
{
	return path[0] == '/' && !strstr(path, "/..");
}

static const char* _stristr(const char* h, const char* n)
{
	size_t l = strlen(n);
	for (; *h; h++)
		if (strncasecmp(h, n, l) == 0)
			return h;
	return NULL;
}

static const char* _mime(const char* p)
{
	const char* d = strrchr(p, '.');
	if (!d) return "application/octet-stream";
	if (!strcasecmp(d, ".mp4") || !strcasecmp(d, ".m4v")) return "video/mp4";
	if (!strcasecmp(d, ".webm")) return "video/webm";
	if (!strcasecmp(d, ".mkv")) return "video/x-matroska";
	if (!strcasecmp(d, ".mov")) return "video/quicktime";
	if (!strcasecmp(d, ".mp3")) return "audio/mpeg";
	if (!strcasecmp(d, ".m4a") || !strcasecmp(d, ".aac")) return "audio/mp4";
	if (!strcasecmp(d, ".ogg") || !strcasecmp(d, ".oga") || !strcasecmp(d, ".opus")) return "audio/ogg";
	if (!strcasecmp(d, ".wav")) return "audio/wav";
	if (!strcasecmp(d, ".flac")) return "audio/flac";
	if (!strcasecmp(d, ".png")) return "image/png";
	if (!strcasecmp(d, ".jpg") || !strcasecmp(d, ".jpeg")) return "image/jpeg";
	if (!strcasecmp(d, ".json") || !strcasecmp(d, ".txt") || !strcasecmp(d, ".ini") || !strcasecmp(d, ".srt")) return "text/plain; charset=utf-8";
	return "application/octet-stream";
}

static void _list(int fd, const char* dir)
{
	DIR* dp = opendir(dir);
	struct dirent* d;
	size_t cap = 64 * 1024, used = 0;
	char* out;
	char path[1024];

	if (!dp)
	{
		_reply(fd, 404, "Not Found", "text/plain", "not found");
		return;
	}

	out = malloc(cap);
	if (!out)
	{
		closedir(dp);
		_reply(fd, 500, "Error", "text/plain", "memory");
		return;
	}
	used += snprintf(out + used, cap - used, "[");

	int first = 1;
	while ((d = readdir(dp)) != NULL)
	{
		struct stat st;
		if (!strcmp(d->d_name, ".") || !strcmp(d->d_name, ".."))
			continue;
		snprintf(path, sizeof(path), "%s%s", dir, d->d_name);
		if (stat(path, &st) != 0)
			continue;

		if (cap - used < 1024)
		{
			cap *= 2;
			char* grown = realloc(out, cap);
			if (!grown) break;
			out = grown;
		}

		used += snprintf(out + used, cap - used, "%s{\"n\":\"", first ? "" : ",");
		for (const char* c = d->d_name; *c && cap - used > 16; c++)
		{
			if (*c == '"' || *c == '\\') out[used++] = '\\';
			if ((unsigned char) *c < 0x20) continue;
			out[used++] = *c;
		}
		used += snprintf(out + used, cap - used, "\",\"d\":%d,\"s\":%llu,\"t\":%ld}",
			S_ISDIR(st.st_mode) ? 1 : 0, (unsigned long long) st.st_size, (long) st.st_mtime);
		first = 0;
	}
	closedir(dp);
	used += snprintf(out + used, cap - used, "]");
	out[used] = 0;

	_reply(fd, 200, "OK", "application/json", out);
	free(out);
}

static void _download(int fd, const char* path, const char* headers, int head_only)
{
	struct stat st;
	char head[768];
	uint64_t start = 0, end;
	int partial = 0;

	if (!_safe(path) || stat(path, &st) != 0 || S_ISDIR(st.st_mode))
	{
		_reply(fd, 404, "Not Found", "text/plain", "not found");
		return;
	}

	end = st.st_size ? (uint64_t) st.st_size - 1 : 0;
	const char* r = _stristr(headers, "\nRange: bytes=");
	if (r && st.st_size)
	{
		r += 14;
		start = strtoull(r, NULL, 10);
		const char* dash = strchr(r, '-');
		if (dash && dash[1] >= '0' && dash[1] <= '9')
			end = strtoull(dash + 1, NULL, 10);
		if (end >= (uint64_t) st.st_size) end = st.st_size - 1;
		if (start > end)
		{
			_reply(fd, 416, "Range Not Satisfiable", "text/plain", "");
			return;
		}
		partial = 1;
	}

	FILE* fp = fopen(path, "rb");
	if (!fp)
	{
		_reply(fd, 403, "Forbidden", "text/plain", "can't read");
		return;
	}

	const char* base = strrchr(path, '/');
	uint64_t len = st.st_size ? end - start + 1 : 0;
	int n = snprintf(head, sizeof(head), "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %llu\r\nAccept-Ranges: bytes\r\n"
		"Content-Disposition: inline; filename=\"%s\"\r\nConnection: close\r\n",
		partial ? "206 Partial Content" : "200 OK", _mime(path), (unsigned long long) len, base ? base + 1 : path);
	if (partial)
		n += snprintf(head + n, sizeof(head) - n, "Content-Range: bytes %llu-%llu/%llu\r\n",
			(unsigned long long) start, (unsigned long long) end, (unsigned long long) st.st_size);
	n += snprintf(head + n, sizeof(head) - n, "\r\n");
	_send_all(fd, head, n);

	if (head_only)
	{
		fclose(fp);
		return;
	}

	char* buf = malloc(WEB_BUF);
	if (buf && len)
	{
		fseek(fp, (long) start, SEEK_SET);
		while (len && web_on)
		{
			size_t want = len > WEB_BUF ? WEB_BUF : (size_t) len;
			size_t got = fread(buf, 1, want, fp);
			if (!got || !_send_all(fd, buf, got)) break;
			len -= got;
			web_activity = SDL_GetTicks();
		}
	}
	free(buf);
	fclose(fp);
	_event("Sent %s", base ? base + 1 : path);
}

static void _upload(int fd, const char* query, const char* headers, char* body, size_t have)
{
	char dir[768], name[256], path[1024];
	const char* cl = _stristr(headers, "\nContent-Length:");
	uint64_t total = cl ? strtoull(cl + 16, NULL, 10) : 0;

	_query(query, "path", dir, sizeof(dir));
	_query(query, "name", name, sizeof(name));
	if (!_safe(dir) || !name[0] || strchr(name, '/') || !strcmp(name, "..") || !strcmp(name, "."))
	{
		_reply(fd, 400, "Bad Request", "text/plain", "bad path");
		return;
	}

	snprintf(path, sizeof(path), "%s%s%s", dir, dir[strlen(dir) - 1] == '/' ? "" : "/", name);
	if (nv_path_protected(path))
	{
		_reply(fd, 403, "Forbidden", "text/plain", "protected system folder");
		return;
	}
	FILE* fp = fopen(path, "wb");
	if (!fp)
	{
		_reply(fd, 403, "Forbidden", "text/plain", "can't write");
		return;
	}

	uint64_t done = 0;
	if (have)
	{
		fwrite(body, 1, have, fp);
		done = have;
	}

	char* buf = malloc(WEB_BUF);
	while (buf && done < total && web_on)
	{
		size_t want = total - done < WEB_BUF ? (size_t)(total - done) : WEB_BUF;
		ssize_t n = recv(fd, buf, want, 0);
		if (n <= 0) break;
		if (fwrite(buf, 1, n, fp) != (size_t) n) break;     /* disk full */
		done += n;
		web_activity = SDL_GetTicks();
	}
	free(buf);
	fclose(fp);

	_reply(fd, done >= total ? 200 : 500, done >= total ? "OK" : "Error", "text/plain", done >= total ? "ok" : "incomplete");
	_event("Received %s", name);
}

static int _client(void* data)
{
	int fd = (int)(intptr_t) data;
	char req[8192];
	size_t len = 0;
	char* end = NULL;

	__sync_fetch_and_add(&web_clients, 1);
	web_activity = SDL_GetTicks();

	while (len < sizeof(req) - 1)
	{
		ssize_t n = recv(fd, req + len, sizeof(req) - 1 - len, 0);
		if (n <= 0) break;
		len += n;
		req[len] = 0;
		if ((end = strstr(req, "\r\n\r\n")) != NULL) break;
	}

	if (end)
	{
		char method[8] = "", target[2048] = "";
		*end = 0;
		char* body = end + 4;
		size_t have = len - (body - req);

		sscanf(req, "%7s %2047s", method, target);
		char* q = strchr(target, '?');
		if (q) *q++ = 0;

		if (!strcmp(method, "GET") && !strcmp(target, "/"))
			_reply(fd, 200, "OK", "text/html; charset=utf-8", page);
		else if (!strcmp(method, "GET") && !strcmp(target, "/api/list"))
		{
			char dir[1024];
			_query(q, "path", dir, sizeof(dir));
			if (!dir[0]) snprintf(dir, sizeof(dir), "/");
			if (dir[strlen(dir) - 1] != '/') strncat(dir, "/", sizeof(dir) - strlen(dir) - 1);
			if (_safe(dir)) _list(fd, dir);
			else _reply(fd, 400, "Bad Request", "text/plain", "bad path");
		}
		else if ((!strcmp(method, "GET") || !strcmp(method, "HEAD")) && !strncmp(target, "/dl/", 4))
		{
			_url_decode(target);
			_download(fd, target + 3, req, !strcmp(method, "HEAD"));
		}
		else if (!strcmp(method, "PUT") && !strcmp(target, "/up"))
			_upload(fd, q, req, body, have);
		else if (!strcmp(method, "POST") && !strcmp(target, "/mkdir"))
		{
			char dir[768], name[256], path[1024];
			_query(q, "path", dir, sizeof(dir));
			_query(q, "name", name, sizeof(name));
			if (_safe(dir) && name[0] && !strchr(name, '/') && strcmp(name, "..") && strcmp(name, "."))
			{
				snprintf(path, sizeof(path), "%s%s%s/", dir, dir[strlen(dir) - 1] == '/' ? "" : "/", name);
				mkdirs(path);
				_reply(fd, 200, "OK", "text/plain", "ok");
			}
			else
				_reply(fd, 400, "Bad Request", "text/plain", "bad name");
		}
		else
			_reply(fd, 404, "Not Found", "text/plain", "not found");
	}

	close(fd);
	__sync_fetch_and_sub(&web_clients, 1);
	return 0;
}

static int _server(void* data)
{
	(void) data;

	while (web_on)
	{
		struct sockaddr_in addr;
		socklen_t alen = sizeof(addr);
		int fd = accept(web_fd, (struct sockaddr*) &addr, &alen);

		if (fd < 0)
		{
			if (!web_on) break;
			SDL_Delay(50);
			continue;
		}

		if (web_clients >= WEB_MAX)
		{
			close(fd);
			continue;
		}

		/* no SIGPIPE when a browser hangs up mid-video (it does that on every seek),
		 * and a silent client gives up after 30 s instead of holding a thread */
		struct timeval tv = { 30, 0 };
		char ip[INET_ADDRSTRLEN] = "?";
		nv_socket_safe(fd);
		setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
		setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
		inet_ntop(AF_INET, &addr.sin_addr, ip, sizeof(ip));
		_event("Connected: %s", ip);

		SDL_Thread* t = SDL_CreateThreadWithStackSize(&_client, "nv_web_client", WEB_THREAD_STACK, (void*)(intptr_t) fd);
		if (t)
			SDL_DetachThread(t);
		else
			close(fd);
	}
	return 0;
}

int nv_web_start(int port)
{
	struct sockaddr_in sa;
	int yes = 1;

	if (web_on)
		return 1;
	if (!web_event_lock)
		web_event_lock = SDL_CreateMutex();

	web_fd = socket(AF_INET, SOCK_STREAM, 0);
	if (web_fd < 0)
		return 0;

	setsockopt(web_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
	memset(&sa, 0, sizeof(sa));
	sa.sin_family = AF_INET;
	sa.sin_addr.s_addr = htonl(INADDR_ANY);
	sa.sin_port = htons(port);

	if (bind(web_fd, (struct sockaddr*) &sa, sizeof(sa)) < 0 || listen(web_fd, 16) < 0)
	{
		close(web_fd);
		web_fd = -1;
		return 0;
	}

	web_port_num = port;
	web_on = 1;
	web_activity = SDL_GetTicks();
	_event("Waiting for a phone or PC%s", "");

	SDL_Thread* t = SDL_CreateThreadWithStackSize(&_server, "nv_web", WEB_THREAD_STACK, NULL);
	if (!t)
	{
		nv_web_stop();
		return 0;
	}
	SDL_DetachThread(t);
	return 1;
}

void nv_web_stop(void)
{
	if (!web_on)
		return;
	web_on = 0;
	shutdown(web_fd, SHUT_RDWR);
	close(web_fd);
	web_fd = -1;
	_event("Stopped%s", "");
}

int nv_web_running(void)            { return web_on; }
int nv_web_port(void)               { return web_port_num; }
int nv_web_clients(void)            { return web_clients; }
const char* nv_web_last_event(void)
{
	if (web_event_lock) SDL_LockMutex(web_event_lock);
	snprintf(web_event_copy, sizeof(web_event_copy), "%s", web_event);
	if (web_event_lock) SDL_UnlockMutex(web_event_lock);
	return web_event_copy;
}

int nv_web_minutes_left(void)
{
	uint32_t idle = SDL_GetTicks() - web_activity;
	return idle >= WEB_IDLE_LIMIT ? 0 : (int)((WEB_IDLE_LIMIT - idle) / 60000) + 1;
}

void nv_web_tick(void)
{
	if (web_on && web_clients == 0 && SDL_GetTicks() - web_activity > WEB_IDLE_LIMIT)
	{
		nv_web_stop();
		notify_popup(NOTIFICATION_ICON_DEFAULT, "Nova Vault: phone & PC sharing turned off (idle)");
	}
}
