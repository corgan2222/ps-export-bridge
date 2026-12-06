#include "mediasrv.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

/* ---- what may be served ---- */

static const char* ending(const char* path)
{
	const char* dot = strrchr(path, '.');
	const char* slash = strrchr(path, '/');
	return dot && (!slash || dot > slash) ? dot : "";
}

const char* media_type(const char* path)
{
	const char* e = ending(path);
	if (strcasecmp(e, ".jpg") == 0 || strcasecmp(e, ".jpeg") == 0) return "image/jpeg";
	if (strcasecmp(e, ".webm") == 0) return "video/webm";
	if (strcasecmp(e, ".mp4") == 0) return "video/mp4";
	return "";
}

bool media_path_ok(const char* path)
{
	if (!path || (strncmp(path, "photo/", 6) != 0 && strncmp(path, "video/", 6) != 0) || strlen(path) > 300) return false;
	if (strstr(path, "..") || strstr(path, "//") || path[strlen(path) - 1] == '/') return false;
	for (const char* c = path; *c; c++) {
		const bool fine = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || strchr("_-./", *c);
		if (!fine) return false;
	}
	return media_type(path)[0] != 0;
}

bool media_range(const char* header, long long size, long long* from, long long* to, bool* partial)
{
	*partial = false;
	*from = 0;
	*to = size - 1;
	if (!header || !header[0]) return true;
	long long a = -1, b = -1;
	char* end = NULL;
	if (strncmp(header, "bytes=", 6) != 0 || strchr(header, ',')) return false;
	const char* p = header + 6;
	if (*p == '-') {
		/* The last n bytes. */
		const long long n = strtoll(p + 1, &end, 10);
		if (end == p + 1 || *end || n <= 0) return false;
		a = n >= size ? 0 : size - n;
		b = size - 1;
	} else {
		a = strtoll(p, &end, 10);
		if (end == p || *end != '-') return false;
		p = end + 1;
		if (*p) {
			b = strtoll(p, &end, 10);
			if (end == p || *end) return false;
		} else {
			b = size - 1;
		}
	}
	if (a < 0 || a >= size || b < a) return false;
	if (b > size - 1) b = size - 1;
	*from = a;
	*to = b;
	*partial = true;
	return true;
}

/* ---- the list ---- */

typedef struct {
	char path[256];
	char title_id[16];
	long long size;
	long long time;
	bool video;
} media_item;

typedef struct {
	media_item* items;
	int count;
	int cap;
} media_items;

/* Walks one folder below root; rel is its path relative to root ("photo/NPXS40087/..."). */
static void collect(const char* root, const char* rel, int depth, bool video, media_items* out)
{
	char folder[512];
	snprintf(folder, sizeof(folder), "%s/%s", root, rel);
	DIR* d = opendir(folder);
	if (!d) return;
	struct dirent* e;
	while ((e = readdir(d)) != NULL) {
		char child[300], full[600];
		struct stat st;
		if (e->d_name[0] == '.') continue;
		if ((size_t)snprintf(child, sizeof(child), "%s/%s", rel, e->d_name) >= sizeof(child)) continue;
		snprintf(full, sizeof(full), "%s/%s", root, child);
		if (stat(full, &st) != 0) continue;
		if (S_ISDIR(st.st_mode)) {
			if (depth > 0) collect(root, child, depth - 1, video, out);
			continue;
		}
		if (!S_ISREG(st.st_mode) || !media_path_ok(child) || strlen(child) >= sizeof(out->items[0].path)) continue;
		if (out->count == out->cap) {
			const int cap = out->cap ? out->cap * 2 : 256;
			media_item* more = realloc(out->items, sizeof(media_item) * (size_t)cap);
			if (!more) continue;
			out->items = more;
			out->cap = cap;
		}
		media_item* m = &out->items[out->count++];
		memset(m, 0, sizeof(*m));
		snprintf(m->path, sizeof(m->path), "%s", child);
		m->size = (long long)st.st_size;
		m->time = (long long)st.st_mtime;
		m->video = video;
		/* The game is the folder named like a title ID: .../NPXS40087/PPSA38500/1f5/<file>. */
		for (const char* p = child; (p = strchr(p, '/')) != NULL; p++)
			if ((strncmp(p + 1, "PPSA", 4) == 0 || strncmp(p + 1, "CUSA", 4) == 0) && strspn(p + 5, "0123456789") == 5 && p[10] == '/') {
				snprintf(m->title_id, sizeof(m->title_id), "%.9s", p + 1);
				break;
			}
	}
	closedir(d);
}

static int newest_first(const void* a, const void* b)
{
	const media_item *x = a, *y = b;
	return x->time < y->time ? 1 : x->time > y->time ? -1 : strcmp(x->path, y->path);
}

int media_list(const char* root, int cap, Buf* out)
{
	media_items all = { NULL, 0, 0 };
	collect(root, "photo", 4, false, &all);
	collect(root, "video", 4, true, &all);
	if (all.count) qsort(all.items, (size_t)all.count, sizeof(media_item), newest_first);
	const int n = all.count < cap ? all.count : cap;
	buf_addf(out, "{\"items\":[");
	for (int i = 0; i < n; i++) {
		const media_item* m = &all.items[i];
		buf_addf(out, "%s{\"type\":\"%s\",\"title_id\":\"%s\",\"path\":\"%s\",\"size\":%lld,\"time\":%lld}", i ? "," : "",
		         m->video ? "video" : "photo", m->title_id, m->path, m->size, m->time);
	}
	buf_addf(out, "],\"total\":%d}", all.count);
	free(all.items);
	return n;
}

/* ---- the server ---- */

static char g_root[256];
static char g_token[80];
static int g_busy;
static pthread_mutex_t g_busy_lock = PTHREAD_MUTEX_INITIALIZER;

static long long now_ms(void)
{
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return (long long)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

static int send_all(int fd, const char* data, size_t len)
{
	while (len > 0) {
		const ssize_t n = send(fd, data, len, 0);
		if (n <= 0) {
			if (n < 0 && errno == EINTR) continue;
			return -1;
		}
		data += n;
		len -= (size_t)n;
	}
	return 0;
}

/* A header's value from the request, "" when it has none. */
static void header(const char* request, const char* name, char* out, size_t cap)
{
	const size_t n = strlen(name);
	out[0] = 0;
	for (const char* line = strstr(request, "\r\n"); line && line[2] && !(line[2] == '\r' && line[3] == '\n'); line = strstr(line + 2, "\r\n")) {
		if (strncasecmp(line + 2, name, n) != 0 || line[2 + n] != ':') continue;
		const char* v = line + 3 + n;
		while (*v == ' ' || *v == '\t') v++;
		size_t len = strcspn(v, "\r\n");
		if (len >= cap) len = cap - 1;
		memcpy(out, v, len);
		out[len] = 0;
		return;
	}
}

static void answer_text(int fd, int code, const char* reason, const char* type, const char* body)
{
	char head[256];
	const int n = snprintf(head, sizeof(head), "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
	                       code, reason, type, strlen(body));
	if (send_all(fd, head, (size_t)n) == 0) send_all(fd, body, strlen(body));
}

static void answer_file(int fd, const char* full, const char* type, const char* range, bool head_only)
{
	char head[400];
	struct stat st;
	const int file = open(full, O_RDONLY);
	if (file < 0 || fstat(file, &st) != 0 || !S_ISREG(st.st_mode)) {
		if (file >= 0) close(file);
		answer_text(fd, 404, "Not Found", "application/json", "{\"error\":\"not found\"}");
		return;
	}
	long long from, to;
	bool partial;
	if (!media_range(range, (long long)st.st_size, &from, &to, &partial)) {
		const int n = snprintf(head, sizeof(head), "HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */%lld\r\nContent-Length: 0\r\nConnection: close\r\n\r\n",
		                       (long long)st.st_size);
		send_all(fd, head, (size_t)n);
		close(file);
		return;
	}
	const long long length = st.st_size ? to - from + 1 : 0;
	int n = snprintf(head, sizeof(head), "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %lld\r\nAccept-Ranges: bytes\r\nCache-Control: private, max-age=86400\r\n",
	                 partial ? "206 Partial Content" : "200 OK", type, length);
	if (partial) n += snprintf(head + n, sizeof(head) - (size_t)n, "Content-Range: bytes %lld-%lld/%lld\r\n", from, to, (long long)st.st_size);
	n += snprintf(head + n, sizeof(head) - (size_t)n, "Connection: close\r\n\r\n");
	if (send_all(fd, head, (size_t)n) == 0 && !head_only && length > 0 && lseek(file, (off_t)from, SEEK_SET) == (off_t)from) {
		/* 64 KB at a time from the disk: no deadline for the whole file, but each piece must get out within the
		   socket's send timeout, or the reader is gone. */
		char* chunk = malloc(64 * 1024);
		long long left = length;
		while (chunk && left > 0) {
			const ssize_t got = read(file, chunk, (size_t)(left < 64 * 1024 ? left : 64 * 1024));
			if (got <= 0 || send_all(fd, chunk, (size_t)got) != 0) break;
			left -= got;
		}
		free(chunk);
	}
	close(file);
}

/* The token compared in constant time, so its length and content do not show in how long a refusal takes. */
static bool token_ok(const char* given)
{
	const size_t a = strlen(given), b = strlen(g_token);
	unsigned diff = (unsigned)(a ^ b);
	for (size_t i = 0; i < b; i++) diff |= (unsigned char)g_token[i] ^ (unsigned char)(i < a ? given[i] : 0);
	return b > 0 && diff == 0;
}

static void serve_one(int fd)
{
	char request[4096], method[8] = "", path[400] = "", given[96], range[64];
	size_t got = 0;
	const long long deadline = now_ms() + 5000;
	request[0] = 0;
	while (got + 1 < sizeof(request) && !strstr(request, "\r\n\r\n") && now_ms() < deadline) {
		const ssize_t n = recv(fd, request + got, sizeof(request) - 1 - got, 0);
		if (n <= 0) break;
		got += (size_t)n;
		request[got] = 0;
	}
	if (!strstr(request, "\r\n\r\n") || sscanf(request, "%7s %399s", method, path) != 2) {
		answer_text(fd, 400, "Bad Request", "application/json", "{\"error\":\"bad request\"}");
		return;
	}
	char* query = strchr(path, '?');
	if (query) *query = 0;
	const bool head_only = strcmp(method, "HEAD") == 0;
	if (strcmp(method, "GET") != 0 && !head_only) {
		answer_text(fd, 405, "Method Not Allowed", "application/json", "{\"error\":\"read only\"}");
		return;
	}
	header(request, "X-PS-Export-Bridge-Token", given, sizeof(given));
	if (!token_ok(given)) {
		answer_text(fd, 401, "Unauthorized", "application/json", "{\"error\":\"the token is missing or wrong\"}");
		return;
	}
	header(request, "Range", range, sizeof(range));
	if (strcmp(path, "/media/list") == 0) {
		static pthread_mutex_t listing = PTHREAD_MUTEX_INITIALIZER;
		char* text = malloc(2u << 20);
		if (!text) {
			answer_text(fd, 503, "Service Unavailable", "application/json", "{\"error\":\"no memory\"}");
			return;
		}
		Buf b;
		buf_init(&b, text, 2u << 20);
		pthread_mutex_lock(&listing);
		media_list(g_root, 5000, &b);
		pthread_mutex_unlock(&listing);
		answer_text(fd, 200, "OK", "application/json", text);
		free(text);
		return;
	}
	const bool thumb = strncmp(path, "/media/thumb/", 13) == 0;
	if (thumb || strncmp(path, "/media/file/", 12) == 0) {
		const char* rel = path + (thumb ? 13 : 12);
		char full[700];
		if (!media_path_ok(rel)) {
			answer_text(fd, 404, "Not Found", "application/json", "{\"error\":\"not found\"}");
			return;
		}
		if (thumb) {
			/* The console keeps a small JPEG beside each screenshot; a video's small picture is JPEG XR, which no
			   browser shows, so it has none here. */
			if (strncmp(rel, "photo/", 6) != 0) {
				answer_text(fd, 404, "Not Found", "application/json", "{\"error\":\"no small picture\"}");
				return;
			}
			snprintf(full, sizeof(full), "%s/thumbnails/%s.jpeg", g_root, rel);
			answer_file(fd, full, "image/jpeg", "", head_only);
			return;
		}
		snprintf(full, sizeof(full), "%s/%s", g_root, rel);
		answer_file(fd, full, media_type(rel), range, head_only);
		return;
	}
	answer_text(fd, 404, "Not Found", "application/json", "{\"error\":\"not found\"}");
}

static void* connection(void* arg)
{
	const int fd = (int)(long)arg;
	serve_one(fd);
	close(fd);
	pthread_mutex_lock(&g_busy_lock);
	g_busy--;
	pthread_mutex_unlock(&g_busy_lock);
	return NULL;
}

static void* listener(void* unused)
{
	(void)unused;
	for (;;) {
		const int server = socket(AF_INET, SOCK_STREAM, 0);
		int one = 1;
		struct sockaddr_in addr;
		memset(&addr, 0, sizeof(addr));
		addr.sin_family = AF_INET;
		addr.sin_addr.s_addr = htonl(INADDR_ANY);
		addr.sin_port = htons(MEDIA_PORT);
		if (server >= 0) setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
		if (server < 0 || bind(server, (struct sockaddr*)&addr, sizeof(addr)) != 0 || listen(server, 8) != 0) {
			if (server >= 0) close(server);
			sleep(2);
			continue;
		}
		int failures = 0;
		for (;;) {
			const int fd = accept(server, NULL, NULL);
			if (fd < 0) {
				if (errno == EINTR || errno == EAGAIN || ++failures < 20) continue;
				break; /* rest mode closed it: open a new one */
			}
			failures = 0;
			/* A reader that stops reading lets a send wait at most this long. */
			struct timeval tv = { 15, 0 };
			setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
			/* Only the request head is received: a client that sends nothing gives its slot back within a few
			   seconds (serve_one's deadline plus one wait), so idle connections cannot hold both slots. */
			struct timeval head_wait = { 2, 0 };
			setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &head_wait, sizeof(head_wait));
			pthread_mutex_lock(&g_busy_lock);
			const bool room = g_busy < MEDIA_STREAMS;
			if (room) g_busy++;
			pthread_mutex_unlock(&g_busy_lock);
			pthread_t t;
			if (!room) {
				answer_text(fd, 503, "Service Unavailable", "application/json", "{\"error\":\"busy\"}");
				close(fd);
			} else if (pthread_create(&t, NULL, connection, (void*)(long)fd) == 0) {
				pthread_detach(t);
			} else {
				close(fd);
				pthread_mutex_lock(&g_busy_lock);
				g_busy--;
				pthread_mutex_unlock(&g_busy_lock);
			}
		}
		close(server);
	}
	return NULL;
}

void mediasrv_start(const char* root, const char* token)
{
	pthread_t t;
	snprintf(g_root, sizeof(g_root), "%s", root);
	snprintf(g_token, sizeof(g_token), "%s", token);
	if (pthread_create(&t, NULL, listener, NULL) == 0) pthread_detach(t);
}
