#include "trophies.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HEAD 0x40
#define CHUNK 0x400
#define STRIDE 0x420
#define RECORDS_FROM 0x1c0
#define MAX_ID 1024

static unsigned be32(const unsigned char* p)
{
	return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 | (unsigned)p[2] << 8 | p[3];
}

static unsigned long long be64(const unsigned char* p)
{
	return (unsigned long long)be32(p) << 32 | be32(p + 4);
}

static int newest_first(const void* a, const void* b)
{
	const trophy_earned *x = a, *y = b;
	return x->when < y->when ? 1 : x->when > y->when ? -1 : x->id - y->id;
}

/* The summary, and the earned trophies into list (up to cap, when list is given). */
static bool parse(const unsigned char* data, size_t len, trophy_summary* out, trophy_earned* list, int cap, int* listed,
                  unsigned long long* when_of)
{
	if (listed) *listed = 0;
	memset(out, 0, sizeof(*out));
	out->last_id = -1;
	if (len < HEAD + STRIDE || (len - HEAD) % STRIDE != 0 || memcmp(data, "T2PD", 4) != 0) return false;
	/* The data without the hashes. */
	size_t n = HEAD + (len - HEAD) / STRIDE * CHUNK;
	unsigned char* s = malloc(n);
	if (!s) return false;
	memcpy(s, data, HEAD);
	for (size_t from = HEAD, to = HEAD; from + STRIDE <= len; from += STRIDE, to += CHUNK) memcpy(s + to, data + from, CHUNK);
	unsigned char grade[MAX_ID] = { 0 };
	bool seen[MAX_ID] = { false };
	for (size_t o = RECORDS_FROM; o + 0xc0 <= n; o += 16) {
		if (be32(s + o) != 0x500 || be32(s + o + 4) != 0xc0) continue;
		unsigned id = be32(s + o + 0x10), g = be32(s + o + 0x14);
		if (id < MAX_ID && g >= 1 && g <= 4 && !grade[id]) {
			grade[id] = (unsigned char)g;
			/* For trophies_all: the grade in the low byte marks a trophy the set has, the time comes below. */
			if (when_of) when_of[id] = g;
			out->total++;
			out->grade[g]++;
		}
	}
	unsigned long long last = 0;
	for (size_t o = RECORDS_FROM; o + 0x50 <= n; o += 16) {
		if (be32(s + o) != 0x800 || be32(s + o + 4) != 0x50) continue;
		unsigned id = be32(s + o + 0x10), flags = be32(s + o + 0x14);
		if (id >= MAX_ID || seen[id] || (flags & ~0x11u) != 0) continue;
		seen[id] = true;
		unsigned long long when = be64(s + o + 0x20);
		/* Earned is bit 0: 0x11 in files written lately, 0x01 in older ones (seen on sets from 2022-2023). */
		if (!(flags & 0x01) || when == 0 || !grade[id]) continue;
		out->earned++;
		out->earned_grade[grade[id]]++;
		if (when_of) when_of[id] = when << 8 | grade[id];
		if (list && *listed < cap) {
			trophy_earned* e = &list[(*listed)++];
			e->id = (int)id;
			e->grade = grade[id];
			e->when = (long long)(when / 1000000ULL) - 62135596800LL;
		}
		if (when > last) {
			last = when;
			out->last_id = (int)id;
			out->last_grade = grade[id];
		}
	}
	free(s);
	if (last) out->last_unix = (long long)(last / 1000000ULL) - 62135596800LL;
	static const int POINTS[5] = { 0, 180, 90, 30, 15 };
	int all = 0, got = 0;
	for (int g = 1; g <= 4; g++) {
		all += out->grade[g] * POINTS[g];
		got += out->earned_grade[g] * POINTS[g];
	}
	out->progress = all ? got * 100 / all : 0;
	if (list && *listed > 1) qsort(list, (size_t)*listed, sizeof(list[0]), newest_first);
	return out->total > 0;
}

bool trophies_summary(const unsigned char* data, size_t len, trophy_summary* out)
{
	return parse(data, len, out, NULL, 0, NULL, NULL);
}

int trophies_all(const unsigned char* data, size_t len, trophy_entry* out, int cap)
{
	trophy_summary s;
	int n = 0;
	/* Per id: the grade in the low byte, above it the time earned (it has room: microseconds since year 1 need
	   56 bits until the year 2284). */
	unsigned long long* state = calloc(MAX_ID, sizeof(*state));
	if (!state) return 0;
	if (parse(data, len, &s, NULL, 0, NULL, state)) {
		for (int id = 0; id < MAX_ID && n < cap; id++) {
			if (!state[id]) continue;
			const unsigned long long when = state[id] >> 8;
			out[n].id = id;
			out[n].grade = (int)(state[id] & 0xff);
			out[n].earned = when != 0;
			out[n].when = when ? (long long)(when / 1000000ULL) - 62135596800LL : 0;
			n++;
		}
	}
	free(state);
	return n;
}

int trophies_earned(const unsigned char* data, size_t len, trophy_earned* out, int cap)
{
	trophy_summary s;
	int n = 0;
	return parse(data, len, &s, out, cap, &n, NULL) ? n : 0;
}

/* The JSON string that starts at s (after its opening quote) into out, decoded; false when it does not end. */
static bool json_string_at(const char* s, const char* end, char* out, size_t cap)
{
	size_t j = 0;
	for (; s < end && *s != '"'; s++) {
		unsigned c = (unsigned char)*s;
		if (c == '\\') {
			if (++s >= end) return false;
			c = (unsigned char)*s;
			if (c == 'u') {
				if (end - s < 5) return false;
				char hex[5] = { s[1], s[2], s[3], s[4], 0 };
				c = (unsigned)strtoul(hex, NULL, 16);
				s += 4;
				unsigned char u[3];
				int n = 0;
				if (c < 0x80) u[n++] = (unsigned char)c;
				else if (c < 0x800) u[n++] = (unsigned char)(0xc0 | c >> 6), u[n++] = (unsigned char)(0x80 | (c & 0x3f));
				else u[n++] = (unsigned char)(0xe0 | c >> 12), u[n++] = (unsigned char)(0x80 | (c >> 6 & 0x3f)), u[n++] = (unsigned char)(0x80 | (c & 0x3f));
				for (int k = 0; k < n && j + 1 < cap; k++) out[j++] = (char)u[k];
				continue;
			}
			c = c == 'n' || c == 't' || c == 'r' ? ' ' : c;
		}
		if (j + 1 < cap) out[j++] = (char)c;
	}
	if (cap) out[j < cap ? j : cap - 1] = 0;
	return s < end;
}

static const char* find(const char* json, size_t len, const char* needle)
{
	size_t n = strlen(needle);
	for (size_t i = 0; i + n <= len; i++)
		if (memcmp(json + i, needle, n) == 0) return json + i + n;
	return NULL;
}

bool trophies_meta_title(const char* json, size_t len, char* out, size_t cap)
{
	const char* at = find(json, len, "\"titleMetadata\":{\"name\":\"");
	return at && json_string_at(at, json + len, out, cap);
}

bool trophies_meta_trophy(const char* json, size_t len, int id, char* out, size_t cap, char* detail, size_t detail_cap)
{
	char needle[40];
	snprintf(needle, sizeof(needle), "{\"id\":\"%04d\",\"name\":\"", id);
	const char* at = find(json, len, needle);
	if (!at || !json_string_at(at, json + len, out, cap)) return false;
	if (detail && detail_cap) {
		detail[0] = 0;
		/* The detail follows the name: skip the name's string, then expect ,"detail":" */
		const char* end = json + len;
		for (const char* p = at; p < end; p++) {
			if (*p == '\\') {
				p++;
				continue;
			}
			if (*p != '"') continue;
			static const char KEY[] = ",\"detail\":\"";
			if ((size_t)(end - p - 1) > sizeof(KEY) - 1 && memcmp(p + 1, KEY, sizeof(KEY) - 1) == 0)
				json_string_at(p + sizeof(KEY), end, detail, detail_cap);
			break;
		}
	}
	return true;
}

bool trophies_set_from_npbind(const unsigned char* data, size_t len, char* out, size_t cap)
{
	for (size_t i = 0; i + 12 <= len; i++) {
		if (memcmp(data + i, "NPWR", 4) != 0 || data[i + 9] != '_') continue;
		bool digits = true;
		for (int k = 4; k < 12 && digits; k++) digits = k == 9 || (data[i + k] >= '0' && data[i + k] <= '9');
		if (!digits || cap < 13) continue;
		memcpy(out, data + i, 12);
		out[12] = 0;
		return true;
	}
	return false;
}

bool trophies_app_title(const char* text, char* out, size_t cap)
{
	/* German first, else English, as for the trophy names; else the first language listed. */
	static const char* const LANGUAGES[] = { "\"de-DE\"", "\"en-US\"", "\"en-GB\"" };
	const char* p = NULL;
	for (size_t i = 0; i < sizeof(LANGUAGES) / sizeof(LANGUAGES[0]) && !p; i++) {
		/* The language's object ("en-US": {...}), not the same text as the value of defaultLanguage. */
		const char* block = text;
		while ((block = strstr(block, LANGUAGES[i])) != NULL) {
			const char* q = block + strlen(LANGUAGES[i]);
			while (*q == ' ' || *q == ':' || *q == '\r' || *q == '\n' || *q == '\t') q++;
			if (*q == '{') break;
			block = q;
		}
		const char* close = block ? strchr(block, '}') : NULL;
		p = block ? strstr(block, "\"titleName\"") : NULL;
		if (p && close && p > close) p = NULL;
	}
	if (!p) p = strstr(text, "\"titleName\"");
	if (!p || !(p = strchr(p + 11, ':')) || !(p = strchr(p, '"'))) return false;
	size_t j = 0;
	for (p++; *p && *p != '"' && j + 1 < cap; p++) {
		if (*p == '\\' && p[1]) p++;
		out[j++] = *p;
	}
	out[j] = 0;
	return j > 0;
}
