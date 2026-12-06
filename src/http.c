/* HTTP/1.0 on loopback, after ps5-exporter's http.c: deadlines for a whole request and response, so a slow
   client can't hold the single-threaded server. */
#include "http.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>

#define REQUEST_DEADLINE_MS 5000
#define RESPONSE_DEADLINE_MS 5000
#define SOCKET_TIMEOUT_MS 2000
#define MAX_REQUEST 8192

static long long now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void set_timeout(int fd, int ms)
{
	struct timeval tv = { ms / 1000, (ms % 1000) * 1000 };
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static int send_all(int fd, const char* data, size_t len, long long deadline)
{
	while (len > 0) {
		if (now_ms() > deadline) return -1;
		ssize_t n = send(fd, data, len, 0);
		if (n <= 0) {
			if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
			return -1;
		}
		data += n;
		len -= (size_t)n;
	}
	return 0;
}

static const char* reason(int code)
{
	switch (code) {
	case 200: return "OK";
	case 202: return "Accepted";
	case 400: return "Bad Request";
	case 401: return "Unauthorized";
	case 409: return "Conflict";
	case 404: return "Not Found";
	case 405: return "Method Not Allowed";
	case 403: return "Forbidden";
	case 413: return "Payload Too Large";
	default: return "Internal Server Error";
	}
}

int http_body_length(const char* req, size_t cap, size_t* want)
{
	*want = 0;
	const char* end = strstr(req, "\r\n\r\n");
	if (end == NULL) return 400;
	for (const char* line = strstr(req, "\r\n"); line && line < end; line = strstr(line + 2, "\r\n")) {
		if (strncasecmp(line + 2, "Content-Length:", 15) != 0) continue;
		/* Digits only: strtoul would take "-1" and wrap it to SIZE_MAX. */
		const char* v = line + 17;
		while (*v == ' ' || *v == '\t') v++;
		if (*v < '0' || *v > '9') return 400;
		char* stop = NULL;
		errno = 0;
		unsigned long n = strtoul(v, &stop, 10);
		while (*stop == ' ' || *stop == '\t') stop++;
		if (*stop != '\r') return 400;
		if (errno == ERANGE) return 413;
		*want = n;
	}
	size_t head = (size_t)(end + 4 - req);
	/* No addition: head + want could wrap around. */
	if (head >= cap || *want > cap - 1 - head) return 413;
	return 0;
}

/* Reads one request: the head, then Content-Length bytes of body. 0, or the status to answer. */
static int read_request(int fd, char* req, size_t cap, char** body)
{
	long long deadline = now_ms() + REQUEST_DEADLINE_MS;
	size_t got = 0;
	char* end = NULL;
	while (end == NULL) {
		if (got + 1 >= cap) return 413;
		if (now_ms() > deadline) return 400;
		ssize_t n = recv(fd, req + got, cap - 1 - got, 0);
		if (n <= 0) {
			if (n < 0 && errno == EINTR) continue;
			return 400;
		}
		got += (size_t)n;
		req[got] = 0;
		end = strstr(req, "\r\n\r\n");
	}
	*body = end + 4;
	size_t want = 0;
	int status = http_body_length(req, cap, &want);
	if (status != 0) return status;
	size_t head = (size_t)(*body - req);
	while (got < head + want) {
		if (now_ms() > deadline) return 400;
		ssize_t n = recv(fd, req + got, head + want - got, 0);
		if (n <= 0) {
			if (n < 0 && errno == EINTR) continue;
			return 400;
		}
		got += (size_t)n;
	}
	req[head + want] = 0;
	return 0;
}

int http_serve(int port, int any_address, http_handler handler, volatile int* stop)
{
	int server = socket(AF_INET, SOCK_STREAM, 0);
	if (server < 0) return -1;
	int one = 1;
	setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	struct sockaddr_in addr;
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(any_address ? INADDR_ANY : INADDR_LOOPBACK);
	addr.sin_port = htons((uint16_t)port);
	if (bind(server, (struct sockaddr*)&addr, sizeof(addr)) < 0 || listen(server, 4) < 0) {
		close(server);
		return -1;
	}
	static char req[MAX_REQUEST];
	static char body[16 * 1024];
	static char head[256];
	int failures = 0;
	while (!*stop) {
		struct pollfd p = { .fd = server, .events = POLLIN, .revents = 0 };
		if (poll(&p, 1, 1000) <= 0) continue;
		int fd = accept(server, NULL, NULL);
		if (fd < 0) {
			if (errno == EINTR || errno == EAGAIN || ++failures < 20) continue;
			close(server);
			return -1; /* rest mode closed it: open a new one */
		}
		failures = 0;
		set_timeout(fd, SOCKET_TIMEOUT_MS);
		char* request_body = NULL;
		int code = read_request(fd, req, sizeof(req), &request_body);
		if (code != 0) {
			snprintf(body, sizeof(body), "{\"error\":\"%s\"}", code == 413 ? "the request is too large" : "bad request");
		} else {
			char method[8] = { 0 }, path[128] = { 0 };
			if (sscanf(req, "%7s %127s", method, path) != 2) {
				code = 400;
				snprintf(body, sizeof(body), "{\"error\":\"bad request\"}");
			} else {
				code = handler(method, path, request_body, body, sizeof(body));
			}
		}
		size_t len = strlen(body);
		int hlen = snprintf(head, sizeof(head),
		                    "HTTP/1.0 %d %s\r\nContent-Type: application/json\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
		                    code, reason(code), len);
		long long deadline = now_ms() + RESPONSE_DEADLINE_MS;
		if (hlen > 0 && send_all(fd, head, (size_t)hlen, deadline) == 0) send_all(fd, body, len, deadline);
		close(fd);
	}
	close(server);
	return 0;
}

int http_request(int port, const char* method, const char* path, const char* body, char* out, size_t out_cap,
                 int timeout_ms)
{
	if (out_cap == 0) return -1;
	out[0] = 0;
	long long deadline = now_ms() + timeout_ms;
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0) return -1;
	set_timeout(fd, timeout_ms < SOCKET_TIMEOUT_MS ? timeout_ms : SOCKET_TIMEOUT_MS);
	struct sockaddr_in addr;
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons((uint16_t)port);
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (connect(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
		close(fd);
		return -2;
	}
	char head[512];
	size_t body_len = body ? strlen(body) : 0;
	int hlen = snprintf(head, sizeof(head),
	                    "%s %s HTTP/1.0\r\nHost: 127.0.0.1\r\nContent-Type: application/json\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
	                    method, path, body_len);
	if (hlen <= 0 || (size_t)hlen >= sizeof(head) || send_all(fd, head, (size_t)hlen, deadline) < 0 ||
	    (body_len && send_all(fd, body, body_len, deadline) < 0)) {
		close(fd);
		return -3;
	}
	size_t got = 0;
	while (got + 1 < out_cap && now_ms() <= deadline) {
		ssize_t n = recv(fd, out + got, out_cap - 1 - got, 0);
		if (n <= 0) {
			if (n < 0 && errno == EINTR) continue;
			break;
		}
		got += (size_t)n;
	}
	close(fd);
	out[got] = 0;
	int status = -4;
	if (got > 12 && strncmp(out, "HTTP/", 5) == 0) status = atoi(out + 9);
	char* sep = strstr(out, "\r\n\r\n");
	if (sep) memmove(out, sep + 4, strlen(sep + 4) + 1);
	else out[0] = 0;
	return status;
}

int http_basic_password(const char* head, char* out, size_t cap)
{
	char value[512];
	if (cap == 0 || !http_header(head, "Authorization", value, sizeof(value))) return 0;
	if (strncasecmp(value, "Basic ", 6) != 0) return 0;
	static const char ALPHABET[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	unsigned char plain[384];
	size_t n = 0;
	unsigned bits = 0;
	int have = 0;
	for (const char* p = value + 6; *p && *p != '='; p++) {
		if (*p == ' ') continue;
		const char* at = strchr(ALPHABET, *p);
		if (!at || !*p) return 0;
		bits = bits << 6 | (unsigned)(at - ALPHABET);
		have += 6;
		if (have >= 8) {
			have -= 8;
			if (n + 1 >= sizeof(plain)) return 0;
			plain[n++] = (unsigned char)(bits >> have);
		}
	}
	plain[n] = 0;
	const char* colon = memchr(plain, ':', n);
	if (!colon || strlen(colon + 1) >= cap) return 0;
	snprintf(out, cap, "%s", colon + 1);
	return 1;
}

int http_parse_url(const char* url, char* host, size_t host_cap, int* port, char* path, size_t path_cap)
{
	if (strncmp(url, "http://", 7) != 0) return 0;
	const char* h = url + 7;
	size_t n = strcspn(h, ":/");
	if (n == 0 || n >= host_cap) return 0;
	for (size_t i = 0; i < n; i++) {
		char c = h[i];
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return 0;
	}
	memcpy(host, h, n);
	host[n] = 0;
	const char* rest = h + n;
	*port = 80;
	if (*rest == ':') {
		char* end = NULL;
		long p = strtol(rest + 1, &end, 10);
		if (end == rest + 1 || p < 1 || p > 65535) return 0;
		*port = (int)p;
		rest = end;
	}
	if (*rest == 0) rest = "/";
	if (*rest != '/' || strlen(rest) >= path_cap) return 0;
	/* No spaces or control characters: the path goes into the request line as it is. */
	for (const char* c = rest; *c; c++)
		if ((unsigned char)*c <= ' ' || *c == 127) return 0;
	snprintf(path, path_cap, "%s", rest);
	return 1;
}

int http_download(const char* host, int port, const char* path, const char* file, size_t max_bytes, int timeout_ms)
{
	char service[8];
	snprintf(service, sizeof(service), "%d", port);
	struct addrinfo hints, *list = NULL;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	if (getaddrinfo(host, service, &hints, &list) != 0 || list == NULL) return -1;
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0 || (set_timeout(fd, SOCKET_TIMEOUT_MS), connect(fd, list->ai_addr, list->ai_addrlen)) != 0) {
		if (fd >= 0) close(fd);
		freeaddrinfo(list);
		return -1;
	}
	freeaddrinfo(list);
	long long deadline = now_ms() + timeout_ms;
	char head[512];
	int hlen = snprintf(head, sizeof(head), "GET %s HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n", path, host);
	if (hlen <= 0 || (size_t)hlen >= sizeof(head) || send_all(fd, head, (size_t)hlen, deadline) != 0) {
		close(fd);
		return -1;
	}
	/* On the heap, made once: large static buffers took the console down (tools/check_static.py). */
	static char* data;
	if (!data) data = malloc(2 * 1024 * 1024);
	const size_t data_cap = data ? (size_t)(2 * 1024 * 1024) : 0;
	size_t cap = max_bytes + 1024 < data_cap ? max_bytes + 1024 : data_cap;
	size_t got = 0;
	while (got < cap && now_ms() <= deadline) {
		ssize_t n = recv(fd, data + got, cap - got, 0);
		if (n <= 0) {
			if (n < 0 && errno == EINTR) continue;
			break;
		}
		got += (size_t)n;
	}
	close(fd);
	if (got >= cap || got < 12 || strncmp(data, "HTTP/", 5) != 0 || atoi(data + 9) != 200) return -1;
	char* body = NULL;
	for (size_t i = 0; i + 3 < got; i++) {
		if (memcmp(data + i, "\r\n\r\n", 4) == 0) {
			body = data + i + 4;
			break;
		}
	}
	if (body == NULL) return -1;
	size_t len = got - (size_t)(body - data);
	if (len == 0 || len > max_bytes) return -1;
	char temporary[300];
	snprintf(temporary, sizeof(temporary), "%s.new", file);
	FILE* f = fopen(temporary, "wb");
	if (f == NULL) return -1;
	size_t written = fwrite(body, 1, len, f);
	if (fclose(f) != 0 || written != len || rename(temporary, file) != 0) {
		unlink(temporary);
		return -1;
	}
	return 0;
}

int http_header(const char* head, const char* name, char* out, size_t cap)
{
	size_t n = strlen(name);
	const char* end = strstr(head, "\r\n\r\n");
	for (const char* line = strstr(head, "\r\n"); line && (!end || line < end); line = strstr(line + 2, "\r\n")) {
		if (strncasecmp(line + 2, name, n) == 0 && line[2 + n] == ':') {
			const char* v = line + 3 + n;
			while (*v == ' ' || *v == '\t') v++;
			size_t len = strcspn(v, "\r\n");
			if (len >= cap) len = cap - 1;
			memcpy(out, v, len);
			out[len] = 0;
			return 1;
		}
	}
	return 0;
}

/* Whether a header whose name starts with prefix is in the head. */
static int has_header_prefix(const char* head, const char* prefix)
{
	size_t n = strlen(prefix);
	const char* end = strstr(head, "\r\n\r\n");
	for (const char* line = strstr(head, "\r\n"); line && (!end || line < end); line = strstr(line + 2, "\r\n"))
		if (strncasecmp(line + 2, prefix, n) == 0) return 1;
	return 0;
}

static int ends_with(const char* text, size_t len, const char* suffix)
{
	size_t n = strlen(suffix);
	return len > n && text[len - n - 1] == '.' && strncasecmp(text + len - n, suffix, n) == 0;
}

int http_local_host(const char* head)
{
	char host[260];
	/* Not a browser (Home Assistant, curl): nothing a web page could have sent. */
	if (!http_header(head, "Origin", host, sizeof(host)) && !has_header_prefix(head, "Sec-Fetch-")) return 1;
	if (!http_header(head, "Host", host, sizeof(host)) || !host[0]) return 0;
	if (host[0] == '[') {
		char* close = strchr(host, ']');
		if (!close || (close[1] != 0 && close[1] != ':')) return 0;
		*close = 0;
		struct in6_addr a6;
		return inet_pton(AF_INET6, host + 1, &a6) == 1;
	}
	char* colon = strchr(host, ':');
	if (colon) *colon = 0;
	size_t len = strlen(host);
	if (len && host[len - 1] == '.') host[--len] = 0; /* "ps5.local." names the same host */
	if (len == 0) return 0;
	for (size_t i = 0; i < len; i++) {
		char c = host[i];
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return 0;
	}
	struct in_addr a4;
	if (inet_pton(AF_INET, host, &a4) == 1) return 1;
	if (strcasecmp(host, "localhost") == 0 || strchr(host, '.') == NULL) return 1;
	/* Names that only resolve inside a home network: a public name could point at this console's address
	   (DNS rebinding) and let a web page talk to it as if it were the page itself. */
	static const char* const LOCAL[] = { "local", "lan", "home", "internal", "home.arpa", "localdomain", "fritz.box" };
	for (size_t i = 0; i < sizeof(LOCAL) / sizeof(LOCAL[0]); i++)
		if (ends_with(host, len, LOCAL[i])) return 1;
	return 0;
}

int http_serve_ex(int port, int any_address, http_handler_ex handler, volatile int* stop)
{
	int server = socket(AF_INET, SOCK_STREAM, 0);
	if (server < 0) return -1;
	int one = 1;
	setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	struct sockaddr_in addr;
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(any_address ? INADDR_ANY : INADDR_LOOPBACK);
	addr.sin_port = htons((uint16_t)port);
	if (bind(server, (struct sockaddr*)&addr, sizeof(addr)) < 0 || listen(server, 8) < 0) {
		close(server);
		return -1;
	}
	static char req[MAX_REQUEST];
	static char scratch[288 * 1024]; /* the full metrics text fits */
	static char head[384];
	int failures = 0;
	while (!*stop) {
		struct pollfd p = { .fd = server, .events = POLLIN, .revents = 0 };
		if (poll(&p, 1, 1000) <= 0) continue;
		int fd = accept(server, NULL, NULL);
		if (fd < 0) {
			if (errno == EINTR || errno == EAGAIN || ++failures < 20) continue;
			close(server);
			return -1; /* rest mode closed it: open a new one */
		}
		failures = 0;
		set_timeout(fd, SOCKET_TIMEOUT_MS);
		char* request_body = NULL;
		http_response r = { 400, "application/json", scratch, 0, NULL, NULL };
		int code = read_request(fd, req, sizeof(req), &request_body);
		char method[8] = { 0 }, path[160] = { 0 };
		if (code != 0 || sscanf(req, "%7s %159s", method, path) != 2) {
			r.code = code == 413 ? 413 : 400;
			snprintf(scratch, sizeof(scratch), "{\"error\":\"%s\"}", r.code == 413 ? "the request is too large" : "bad request");
		} else {
			char* query = strchr(path, '?');
			if (query) *query = 0;
			scratch[0] = 0;
			handler(method, path, req, request_body, scratch, sizeof(scratch), &r);
		}
		int file = -1;
		struct stat st;
		if (r.file) {
			file = open(r.file, O_RDONLY);
			if (file < 0 || fstat(file, &st) != 0 || !S_ISREG(st.st_mode)) {
				if (file >= 0) close(file);
				file = -1;
				r.code = 404;
				r.type = "application/json";
				r.data = scratch;
				snprintf(scratch, sizeof(scratch), "{\"error\":\"not found\"}");
			} else {
				r.length = (size_t)st.st_size;
			}
		}
		if (file < 0 && r.data == scratch) r.length = strlen(scratch);
		int hlen = snprintf(head, sizeof(head),
		                    "HTTP/1.0 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: %s\r\n"
		                    "X-Content-Type-Options: nosniff\r\n%sConnection: close\r\n\r\n",
		                    r.code, reason(r.code), r.type, r.length, file >= 0 ? "max-age=3600" : "no-store",
		                    r.header ? r.header : "");
		/* Files (game art) may take a few MB: a longer deadline, sent in pieces. */
		long long deadline = now_ms() + (file >= 0 ? 20000 : RESPONSE_DEADLINE_MS);
		if (hlen > 0 && send_all(fd, head, (size_t)hlen, deadline) == 0 && strcmp(method, "HEAD") != 0) {
			if (file >= 0) {
				static char chunk[64 * 1024];
				ssize_t n;
				while ((n = read(file, chunk, sizeof(chunk))) > 0)
					if (send_all(fd, chunk, (size_t)n, deadline) != 0) break;
			} else {
				send_all(fd, r.data, r.length, deadline);
			}
		}
		if (file >= 0) close(file);
		close(fd);
	}
	close(server);
	return 0;
}
