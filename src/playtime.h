/* How long the running game has been played: this run, and today in total (pure; tested on the host).
 *
 * A thread in main.c calls playtime_tick every few seconds with the running game's title ID ("" for none) and the
 * day it is. Today's totals are kept per title and start at zero on a new day; they survive a restart of the
 * payload through playtime_save and playtime_load. */
#ifndef PLAYTIME_H
#define PLAYTIME_H

#include <stdbool.h>
#include <stddef.h>

#define PLAYTIME_TITLES 32
#define PLAYTIME_MAX_STEP_S 30.0 /* a longer gap (rest mode, a stalled thread) counts as this much at most */

typedef struct {
	char game_id[16];  /* the game of the current run, "" when none runs */
	double run_s;      /* seconds of the current run */
	char day[11];      /* YYYY-MM-DD the totals belong to */
	int count;
	struct {
		char id[16];
		double s;
	} today[PLAYTIME_TITLES];
} playtime;

void playtime_init(playtime* p);
/* elapsed_s since the last tick (capped at PLAYTIME_MAX_STEP_S). A new game or none ends the run. */
void playtime_tick(playtime* p, const char* game_id, double elapsed_s, const char* day);
/* The current run began run_s ago (the game's process start), before this payload counted it: the run takes
   that, and today's total is at least as long. Nothing while no game runs. */
void playtime_resume(playtime* p, double run_s);
/* Today's seconds of a title, 0 when it was not played today. */
double playtime_today(const playtime* p, const char* game_id);

/* "YYYY-MM-DD\n" then "TITLEID seconds\n" per title. False when it can't be written. */
bool playtime_save(const playtime* p, const char* path);
/* Today's totals from the file, when they belong to day; a missing or broken file leaves p empty. */
void playtime_load(playtime* p, const char* path, const char* day);

#endif
