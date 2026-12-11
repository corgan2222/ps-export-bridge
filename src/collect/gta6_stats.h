/* GTA VI's own 100 % checklist, read from the game's stat table: which entries are wanted, how a value is decoded,
   and the figures PS Export Bridge publishes. No PS5 calls, so the host tests build it; the reading is gta6.c.

   A stat is keyed by joaat(qualifier) << 32 | joaat(name) and an owner hash; every entry used here has the owner
   0x5b5eeffe. The checklist's lines keep their completion as a cached percentage (f32, name "percent"), most also a
   counter. Checked against PPSA38500 01.002.001. */
#ifndef GTA6_STATS_H
#define GTA6_STATS_H

#include <stdbool.h>
#include <stdint.h>

#include "../buf.h"

#define GTA6_TITLE_ID "PPSA38500"
#define GTA6_OWNER 0x5b5eeffeu

/* The type of a stat, from its getter. */
enum { GTA6_SKIP, GTA6_U64, GTA6_I32, GTA6_U32, GTA6_U16, GTA6_U8, GTA6_F32 };

/* The wanted entries: the overall figure, the 35 checklist lines, five counters, play time and money earned. */
#define GTA6_WANTED 43

/* The stored word XOR the address of the field (object + 0x18), cut to the type's width. */
uint64_t gta6_decode(int type, uint64_t stored, uint64_t object);

/* The wanted entry's index for a key and owner, -1 when the entry is not wanted. */
int gta6_wanted(uint64_t key, uint32_t owner);

/* One pass: the decoded value of each wanted entry found. */
typedef struct {
	bool have[GTA6_WANTED];
	double value[GTA6_WANTED];
} gta6_raw;

/* Keeps a decoded value of entry index (gta6_wanted). */
void gta6_take(gta6_raw* raw, int index, int type, uint64_t value);

/* What is published. Counts are capped at the line's total, as the game's own screen shows them. */
typedef struct {
	double overall, story, robberies, activities, discovery; /* percent */
	int optional_tasks, gang_operations, vehicles, weapons, animals;
	bool have_play_time;
	double play_hours;
	bool have_money;
	double money; /* dollars */
} gta6_values;

/* The figures from one pass; false when an entry of the checklist is missing (the game still loads). */
bool gta6_summary(const gta6_raw* raw, gta6_values* out);

/* The Prometheus text for the values (sources.c reads it back); without values only the state line. state is "ok",
   "loading" or "unsupported_version". */
void gta6_metrics(Buf* b, const char* state, const gta6_values* v);

#endif
