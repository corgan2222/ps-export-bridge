#include "gta6_stats.h"

#include <string.h>

#define PERCENT 0xd3526971u /* joaat("totalprogressmade"), the low half of every cached percentage */
#define LINES 36            /* the overall figure (line 0) and the 35 lines of the checklist */

/* The checklist as the game shows it: the high half of each line's percentage key, its weight in the overall figure
   and the section the published figure takes it into. */
enum { OVERALL, STORY, OPTIONAL, GANG, ROBBERIES, ACTIVITIES, DISCOVERY };
static const struct {
	uint32_t qualifier;
	unsigned char weight, part;
} LINE[LINES] = {
	{ 0x00000000, 0, OVERALL },
	{ 0xae6e9c22, 50, STORY },      /* story completion */
	{ 0x9cf7e52d, 6, OPTIONAL },    /* optional tasks, of 100 */
	{ 0x336165a1, 3, GANG },        /* gang operations, of 39 */
	{ 0xff8e60ab, 2, ROBBERIES },   /* bank jobs */
	{ 0x394a10cc, 2, ROBBERIES },   /* payday loan jobs */
	{ 0x03db1ca3, 2, ROBBERIES },   /* smash 'n' grabs */
	{ 0x9fd5c77f, 2, ROBBERIES },   /* stick ups */
	{ 0x986f9d9b, 2, ROBBERIES },   /* narcotics fenced */
	{ 0x830d57d1, 2, ROBBERIES },   /* jewelry fenced */
	{ 0xf2100f6e, 2, ROBBERIES },   /* marked bills fenced */
	{ 0x7aee1fa5, 2, ROBBERIES },   /* vaults hit */
	{ 0x45d2d4c4, 2, ROBBERIES },   /* vehicles fenced */
	{ 0x064b814a, 1, ACTIVITIES },  /* Kenton sets */
	{ 0x09055145, 1, ACTIVITIES },  /* collectible card sets */
	{ 0x3854e2d1, 1, ACTIVITIES },  /* WAiNK locations */
	{ 0x3c1ff692, 1, ACTIVITIES },  /* underwater discoveries */
	{ 0xa224761e, 1, ACTIVITIES },  /* magazines, books and comics */
	{ 0xe07dddc2, 1, ACTIVITIES },  /* meditation spots */
	{ 0x66d7b9dd, 1, ACTIVITIES },  /* cocaine flamingos or unique playlists */
	{ 0x69ed6abb, 1, ACTIVITIES },  /* the other of the two */
	{ 0x8b41af94, 1, ACTIVITIES },  /* discovered styles */
	{ 0xd70bb3fc, 1, ACTIVITIES },  /* unique races won */
	{ 0x785b43aa, 1, ACTIVITIES },  /* race challenge gold medals */
	{ 0x3568f5fe, 1, ACTIVITIES },  /* shooting range gold medals */
	{ 0xe92206e3, 1, ACTIVITIES },  /* video games played */
	{ 0xda956bab, 1, ACTIVITIES },  /* pool opponents defeated */
	{ 0xef2d00a2, 1, ACTIVITIES },  /* mini golf locations */
	{ 0x57682bab, 1, ACTIVITIES },  /* basketball hoops */
	{ 0xed95c41d, 1, ACTIVITIES },  /* drone time trials */
	{ 0x0a1a8fe7, 1, ACTIVITIES },  /* stunts */
	{ 0xa1a4b648, 1, ACTIVITIES },  /* challenges */
	{ 0xa49f352b, 1, ACTIVITIES },  /* Bret's target decks */
	{ 0x7fdaf325, 1, DISCOVERY },   /* base model vehicles, of 200 */
	{ 0x7f85cc27, 1, DISCOVERY },   /* standard issue weapons, of 50 */
	{ 0xe759c3f0, 1, DISCOVERY },   /* animals, of 100 */
};

/* The entries after the percentages: five counters, then play time (ms) and money earned in all ($). */
enum { C_OPTIONAL = LINES, C_GANG, C_VEHICLES, C_WEAPONS, C_ANIMALS, PLAY_TIME, MONEY };
static const struct {
	uint64_t key;
	int total;
} COUNTER[GTA6_WANTED - LINES] = {
	{ 0x000000002494118aull, 100 }, { 0x336165a166c83505ull, 39 }, { 0x2b12592f7afe7032ull, 200 },
	{ 0x8dc8c1237afe7032ull, 50 },  { 0x75fa4d0c7afe7032ull, 100 }, { 0x00000000fcf37417ull, 0 },
	{ 0x00000000d5188146ull, 0 },
};

uint64_t gta6_decode(int type, uint64_t stored, uint64_t object)
{
	const uint64_t v = stored ^ (object + 0x18);
	switch (type) {
	case GTA6_U64: return v;
	case GTA6_U16: return v & 0xffff;
	case GTA6_U8: return v & 0xff;
	default: return v & 0xffffffffu; /* i32, u32, f32: the low 32 bits */
	}
}

int gta6_wanted(uint64_t key, uint32_t owner)
{
	if (owner != GTA6_OWNER) return -1;
	if ((uint32_t)key == PERCENT)
		for (int i = 0; i < LINES; i++)
			if (LINE[i].qualifier == (uint32_t)(key >> 32)) return i;
	for (int i = 0; i < GTA6_WANTED - LINES; i++)
		if (COUNTER[i].key == key) return LINES + i;
	return -1;
}

void gta6_take(gta6_raw* raw, int index, int type, uint64_t value)
{
	if (index < 0 || index >= GTA6_WANTED || type == GTA6_SKIP) return;
	double v;
	if (type == GTA6_F32) {
		uint32_t bits = (uint32_t)value;
		float f;
		memcpy(&f, &bits, sizeof(f));
		v = f;
	} else if (type == GTA6_I32) {
		v = (int32_t)(uint32_t)value;
	} else {
		v = (double)value;
	}
	raw->have[index] = true;
	raw->value[index] = v;
}

static int capped(const gta6_raw* raw, int index)
{
	const int total = COUNTER[index - LINES].total;
	const double v = raw->value[index];
	return v < 0 ? 0 : v > total ? total : (int)v;
}

bool gta6_summary(const gta6_raw* raw, gta6_values* out)
{
	memset(out, 0, sizeof(*out));
	for (int i = 0; i < PLAY_TIME; i++)
		if (!raw->have[i]) return false;
	double sum[DISCOVERY + 1] = { 0 }, weight[DISCOVERY + 1] = { 0 };
	for (int i = 1; i < LINES; i++) {
		sum[LINE[i].part] += LINE[i].weight * raw->value[i];
		weight[LINE[i].part] += LINE[i].weight;
	}
	out->overall = raw->value[0];
	out->story = sum[STORY] / weight[STORY];
	out->robberies = sum[ROBBERIES] / weight[ROBBERIES];
	out->activities = sum[ACTIVITIES] / weight[ACTIVITIES];
	out->optional_tasks = capped(raw, C_OPTIONAL);
	out->gang_operations = capped(raw, C_GANG);
	out->vehicles = capped(raw, C_VEHICLES);
	out->weapons = capped(raw, C_WEAPONS);
	out->animals = capped(raw, C_ANIMALS);
	/* From the counters: a cached percentage of these three lines has read 0 beside a counter of 17. */
	out->discovery = (out->vehicles / 2.0 + out->weapons * 2.0 + out->animals) / 3;
	/* 0 is taken as "not kept here"; a game with progress has been played for more than no time. */
	out->have_play_time = raw->have[PLAY_TIME] && raw->value[PLAY_TIME] > 0;
	out->play_hours = raw->value[PLAY_TIME] / 3.6e6;
	out->have_money = raw->have[MONEY];
	out->money = raw->value[MONEY];
	return true;
}

void gta6_metrics(Buf* b, const char* state, const gta6_values* v)
{
	buf_addf(b, "# HELP ps5_gta6_state Reading GTA VI's completion from the game's stat table (while it runs).\n"
	            "# TYPE ps5_gta6_state gauge\nps5_gta6_state{state=\"%s\"} 1\n", state);
	if (!v) return;
	buf_addf(b, "# HELP ps5_gta6_completion_percent GTA VI's completion, overall and per part of the checklist.\n"
	            "# TYPE ps5_gta6_completion_percent gauge\n");
	const struct {
		const char* part;
		double value;
	} percent[] = { { "overall", v->overall },       { "story", v->story },         { "robberies", v->robberies },
		        { "activities", v->activities }, { "discovery", v->discovery } };
	for (size_t i = 0; i < sizeof(percent) / sizeof(percent[0]); i++)
		buf_addf(b, "ps5_gta6_completion_percent{part=\"%s\"} %.4f\n", percent[i].part, percent[i].value);
	buf_addf(b, "# HELP ps5_gta6_done How many of a checklist line are done, capped at its total.\n# TYPE ps5_gta6_done gauge\n");
	const struct {
		const char* part;
		int value, total;
	} done[] = { { "optional_tasks", v->optional_tasks, 100 }, { "gang_operations", v->gang_operations, 39 },
		     { "vehicles", v->vehicles, 200 },             { "weapons", v->weapons, 50 },
		     { "animals", v->animals, 100 } };
	for (size_t i = 0; i < sizeof(done) / sizeof(done[0]); i++)
		buf_addf(b, "ps5_gta6_done{part=\"%s\",total=\"%d\"} %d\n", done[i].part, done[i].total, done[i].value);
	if (v->have_play_time)
		buf_addf(b, "# HELP ps5_gta6_play_time_hours GTA VI's own count of the time played.\n# TYPE ps5_gta6_play_time_hours gauge\n"
		            "ps5_gta6_play_time_hours %.2f\n", v->play_hours);
	if (v->have_money)
		buf_addf(b, "# HELP ps5_gta6_money_earned_dollars Money earned in GTA VI in all.\n# TYPE ps5_gta6_money_earned_dollars gauge\n"
		            "ps5_gta6_money_earned_dollars %.0f\n", v->money);
}
