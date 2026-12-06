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

bool trophies_summary(const unsigned char* data, size_t len, trophy_summary* out)
{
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
			out->total++;
			out->grade[g]++;
		}
	}
	unsigned long long last = 0;
	for (size_t o = RECORDS_FROM; o + 0x50 <= n; o += 16) {
		if (be32(s + o) != 0x800 || be32(s + o + 4) != 0x50) continue;
		unsigned id = be32(s + o + 0x10), flags = be32(s + o + 0x14);
		if (id >= MAX_ID || seen[id] || (flags != 0 && flags != 0x10 && flags != 0x11)) continue;
		seen[id] = true;
		unsigned long long when = be64(s + o + 0x20);
		if (flags != 0x11 || when == 0 || !grade[id]) continue;
		out->earned++;
		out->earned_grade[grade[id]]++;
		if (when > last) {
			last = when;
			out->last_id = (int)id;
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
	return out->total > 0;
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
