#include "mdns.h"

#include <arpa/inet.h>
#include <errno.h>
#include <stdint.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#define TYPE_A 1
#define TYPE_PTR 12
#define TYPE_TXT 16
#define TYPE_SRV 33
#define TYPE_ANY 255
#define TTL 120

/* Writes a dotted name as DNS labels; false when it does not fit. */
static bool put_name(unsigned char* out, size_t cap, size_t* at, const char* name)
{
	const char* p = name;
	while (*p) {
		const char* dot = strchr(p, '.');
		const size_t n = dot ? (size_t)(dot - p) : strlen(p);
		if (n == 0 || n > 63 || *at + 1 + n >= cap) return false;
		out[(*at)++] = (unsigned char)n;
		memcpy(out + *at, p, n);
		*at += n;
		p += n + (dot ? 1 : 0);
	}
	if (*at + 1 > cap) return false;
	out[(*at)++] = 0;
	return true;
}

/* Reads a name (following compression) into text, dotted; false on a broken packet. at moves past it. */
static bool get_name(const unsigned char* pkt, size_t len, size_t* at, char* text, size_t cap)
{
	size_t pos = *at, out = 0;
	bool jumped = false;
	for (int hops = 0; hops < 16; hops++) {
		if (pos >= len) return false;
		const unsigned char n = pkt[pos];
		if (n == 0) {
			if (!jumped) *at = pos + 1;
			text[out] = 0;
			return true;
		}
		if ((n & 0xC0) == 0xC0) {
			if (pos + 1 >= len) return false;
			if (!jumped) *at = pos + 2;
			jumped = true;
			pos = ((size_t)(n & 0x3F) << 8) | pkt[pos + 1];
			continue;
		}
		if (pos + 1 + n > len || out + n + 2 > cap) return false;
		if (out) text[out++] = '.';
		memcpy(text + out, pkt + pos + 1, n);
		out += n;
		pos += 1 + n;
	}
	return false;
}

bool mdns_wanted(const unsigned char* pkt, size_t len, const mdns_service* s)
{
	if (len < 12 || (pkt[2] & 0x80)) return false; /* too short, or an answer */
	const int questions = (pkt[4] << 8) | pkt[5];
	char instance[160], host[96], name[256];
	snprintf(instance, sizeof(instance), "%s.%s", s->instance, MDNS_SERVICE);
	snprintf(host, sizeof(host), "%s.local", s->host);
	size_t at = 12;
	for (int q = 0; q < questions; q++) {
		if (!get_name(pkt, len, &at, name, sizeof(name)) || at + 4 > len) return false;
		const int type = (pkt[at] << 8) | pkt[at + 1];
		at += 4;
		if (strcasecmp(name, MDNS_SERVICE) == 0 && (type == TYPE_PTR || type == TYPE_ANY)) return true;
		if (strcasecmp(name, instance) == 0 || strcasecmp(name, host) == 0) return true;
	}
	return false;
}

static bool put_record(unsigned char* out, size_t cap, size_t* at, const char* name, int type, bool flush)
{
	if (!put_name(out, cap, at, name) || *at + 10 > cap) return false;
	out[(*at)++] = (unsigned char)(type >> 8);
	out[(*at)++] = (unsigned char)type;
	out[(*at)++] = flush ? 0x80 : 0x00; /* class IN, cache flush for the unique records */
	out[(*at)++] = 1;
	out[(*at)++] = 0, out[(*at)++] = 0, out[(*at)++] = (unsigned char)(TTL >> 8), out[(*at)++] = (unsigned char)TTL;
	return true; /* the caller writes the data length and the data */
}

static void set_length(unsigned char* out, size_t length_at, size_t end)
{
	const size_t n = end - length_at - 2;
	out[length_at] = (unsigned char)(n >> 8);
	out[length_at + 1] = (unsigned char)n;
}

size_t mdns_answer(const mdns_service* s, unsigned char* out, size_t cap)
{
	char instance[160], host[96];
	snprintf(instance, sizeof(instance), "%s.%s", s->instance, MDNS_SERVICE);
	snprintf(host, sizeof(host), "%s.local", s->host);
	if (cap < 12) return 0;
	memset(out, 0, 12);
	out[2] = 0x84; /* a response, authoritative */
	out[7] = 4;    /* four answers */
	size_t at = 12, len_at;
	/* PTR: the type points at the instance */
	if (!put_record(out, cap, &at, MDNS_SERVICE, TYPE_PTR, false) || at + 2 > cap) return 0;
	len_at = at, at += 2;
	if (!put_name(out, cap, &at, instance)) return 0;
	set_length(out, len_at, at);
	/* SRV: the instance's host and port */
	if (!put_record(out, cap, &at, instance, TYPE_SRV, true) || at + 8 > cap) return 0;
	len_at = at, at += 2;
	out[at++] = 0, out[at++] = 0, out[at++] = 0, out[at++] = 0; /* priority, weight */
	out[at++] = (unsigned char)(s->port >> 8), out[at++] = (unsigned char)s->port;
	if (!put_name(out, cap, &at, host)) return 0;
	set_length(out, len_at, at);
	/* TXT */
	if (!put_record(out, cap, &at, instance, TYPE_TXT, true) || at + 2 > cap) return 0;
	len_at = at, at += 2;
	bool any = false;
	for (int i = 0; i < 4; i++) {
		const size_t n = strlen(s->txt[i]);
		if (!n) continue;
		if (at + 1 + n > cap) return 0;
		out[at++] = (unsigned char)n;
		memcpy(out + at, s->txt[i], n);
		at += n;
		any = true;
	}
	if (!any) {
		if (at + 1 > cap) return 0;
		out[at++] = 0;
	}
	set_length(out, len_at, at);
	/* A: the host's address */
	if (!put_record(out, cap, &at, host, TYPE_A, true) || at + 6 > cap) return 0;
	out[at++] = 0, out[at++] = 4;
	memcpy(out + at, s->ip, 4);
	at += 4;
	return at;
}

static mdns_service g_service;

/* The multicast socket on port 5353, joined to 224.0.0.251; -1 when that fails. */
static int open_socket(void)
{
	const int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0) return -1;
	const int yes = 1;
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
#ifdef SO_REUSEPORT
	setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &yes, sizeof(yes));
#endif
	struct sockaddr_in any;
	memset(&any, 0, sizeof(any));
	any.sin_family = AF_INET;
	any.sin_port = htons(5353);
	any.sin_addr.s_addr = htonl(INADDR_ANY);
	struct ip_mreq join;
	join.imr_multiaddr.s_addr = inet_addr("224.0.0.251");
	join.imr_interface.s_addr = htonl(INADDR_ANY);
	const unsigned char ttl = 255;
	if (bind(fd, (struct sockaddr*)&any, sizeof(any)) != 0 ||
	    setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &join, sizeof(join)) != 0) {
		close(fd);
		return -1;
	}
	setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
	return fd;
}

static void* respond(void* arg)
{
	int fd = (int)(intptr_t)arg;
	static unsigned char in[1500], out[1024];
	struct sockaddr_in group;
	memset(&group, 0, sizeof(group));
	group.sin_family = AF_INET;
	group.sin_port = htons(5353);
	group.sin_addr.s_addr = inet_addr("224.0.0.251");
	const size_t n = mdns_answer(&g_service, out, sizeof(out));
	/* Announce: three times, a second apart, as RFC 6762 asks. */
	for (int i = 0; i < 3 && n; i++) {
		sendto(fd, out, n, 0, (struct sockaddr*)&group, sizeof(group));
		sleep(1);
	}
	int errors = 0;
	for (;;) {
		const ssize_t got = fd >= 0 ? recv(fd, in, sizeof(in), 0) : -1;
		if (got < 0) {
			if (fd >= 0 && errno == EINTR) continue;
			/* Rest mode closes sockets: wait instead of spinning, and open a new one after a few failures. */
			sleep(1);
			if (++errors >= 5) {
				if (fd >= 0) close(fd);
				fd = open_socket();
				errors = 0;
			}
			continue;
		}
		errors = 0;
		if (got > 0 && n && mdns_wanted(in, (size_t)got, &g_service)) sendto(fd, out, n, 0, (struct sockaddr*)&group, sizeof(group));
	}
	return NULL;
}

bool mdns_start(const mdns_service* s)
{
	g_service = *s;
	const int fd = open_socket();
	if (fd < 0) return false;
	pthread_t t;
	if (pthread_create(&t, NULL, respond, (void*)(intptr_t)fd) != 0) {
		close(fd);
		return false;
	}
	pthread_detach(t);
	return true;
}
