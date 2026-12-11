/* GTA VI's own 100 % checklist, read from the game's stat table: which entries are wanted, how a value is decoded,
   and the figures PS Export Bridge publishes. No PS5 calls, so the host tests build it; the reading is gta6.c.

   A stat is keyed by joaat(qualifier) << 32 | joaat(name) and an owner hash; every entry used here has the owner
   0x5b5eeffe, except the video games' counter. The checklist's lines keep their completion as a cached percentage (f32, name "percent"), most also a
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

/* The groups of the checklist whose lines are published one by one, as bits; each has its own measurement. */
enum { GTA6_TASKS = 1, GTA6_EXPLORATION = 2, GTA6_ACTIVITIES = 4 };

/* The 29 lines published one by one (the other six are basic values): the field gta6_<name>, the line's index in
   the checklist (0 = overall), its group, its total (0: the line is a percentage) and its counter where one is known
   (0: none; the figure then comes from the line's percentage). Fenced lines count dollars. */
#define GTA6_DETAILS 29
typedef struct {
	const char* name;
	unsigned char line, group;
	int total;
	uint64_t counter;
	uint32_t owner;
} gta6_detail;
extern const gta6_detail GTA6_DETAIL[GTA6_DETAILS];

/* The groups switched on (measure.h); none while "gta6" is off. */
unsigned gta6_groups(void);

/* The stored word XOR the address of the field (object + 0x18), cut to the type's width. */
uint64_t gta6_decode(int type, uint64_t stored, uint64_t object);

/* The wanted entry's index for a key and owner, -1 when the entry is not wanted. The counters of the lines in
   groups are wanted too, at GTA6_WANTED + their index in GTA6_DETAIL. */
int gta6_wanted(uint64_t key, uint32_t owner, unsigned groups);
/* How many entries a pass can find for groups: the walk stops there. */
int gta6_wanted_count(unsigned groups);

/* One pass: the decoded value of each wanted entry found. */
typedef struct {
	bool have[GTA6_WANTED + GTA6_DETAILS];
	double value[GTA6_WANTED + GTA6_DETAILS];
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
	unsigned groups;              /* the groups whose lines detail holds */
	double detail[GTA6_DETAILS]; /* each line's figure, as GTA6_DETAIL lists them */
} gta6_values;

/* The figures from one pass, with the lines of groups; false when an entry of the checklist is missing (the game
   still loads). */
bool gta6_summary(const gta6_raw* raw, unsigned groups, gta6_values* out);

/* The last values on disk, so they outlast GTA VI closing and the payload restarting. Load is false for a missing
   file or one written by a build with another layout. */
bool gta6_save(const gta6_values* v, const char* path);
bool gta6_load(gta6_values* v, const char* path);

/* The Prometheus text for the values (sources.c reads it back); without values only the state line. state is "ok",
   "saved" (the last values, GTA VI does not run), "loading" or "unsupported_version"; the last two carry the last
   values too where there are any. */
void gta6_metrics(Buf* b, const char* state, const gta6_values* v);

#endif
