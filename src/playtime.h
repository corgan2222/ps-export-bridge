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

/* All-time play time per title. A session is one run of the game's process, known by its start time, so a
 * restart of the payload during a run neither counts that run twice nor as a second session. */
#define PLAYTOTAL_TITLES 256

typedef struct {
	char id[16];
	double s;            /* seconds played */
	int sessions;
	long long last;      /* unix time it was last played */
	long long run_start; /* the process start of the session counted last, 0 for none */
	double run_counted;  /* seconds of that session already in s */
} playtotal;

typedef struct {
	int count;
	playtotal t[PLAYTOTAL_TITLES];
} playtotals;

/* The run of id that began at run_start (unix seconds) is run_s long at now: adds what is not counted yet. */
void playtotals_run(playtotals* t, const char* id, long long run_start, double run_s, long long now);
/* Adds finished sessions from elsewhere (the console's log). */
void playtotals_add(playtotals* t, const char* id, double s, int sessions, long long last);
/* Adds the user's finished game sessions from the console's system logger database (sl2_log.db). The number of
   titles found, -1 when the database can't be read. */
int playtotals_seed(playtotals* t, const char* sl2_path, unsigned user);
/* Takes over from the console's log what the totals lack: a title they do not know, or one the log has more
   time for. The totals are the log of the first start plus what was counted since, so the log never has more
   unless the totals were lost (a power cut emptied the file once, 2026-12-06). The number of titles changed. */
int playtotals_heal(playtotals* t, const playtotals* from_log);
/* "TITLEID seconds sessions last run_start run_counted\n" per title. */
bool playtotals_save(const playtotals* t, const char* path);
/* False when the file is missing; a broken line is skipped. */
bool playtotals_load(playtotals* t, const char* path);

#endif
