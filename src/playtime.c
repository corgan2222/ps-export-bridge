#include "playtime.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "../third_party/sqlite/sqlite3.h"

void playtime_init(playtime* p)
{
	memset(p, 0, sizeof(*p));
}

static int find(const playtime* p, const char* id)
{
	for (int i = 0; i < p->count; i++)
		if (strcmp(p->today[i].id, id) == 0) return i;
	return -1;
}

static void new_day(playtime* p, const char* day)
{
	if (strcmp(p->day, day) == 0) return;
	snprintf(p->day, sizeof(p->day), "%s", day);
	p->count = 0;
}

void playtime_tick(playtime* p, const char* game_id, double elapsed_s, const char* day)
{
	new_day(p, day);
	if (strcmp(game_id, p->game_id) != 0) {
		snprintf(p->game_id, sizeof(p->game_id), "%s", game_id);
		p->run_s = 0;
		return; /* the run starts now: the time before this tick belonged to no game or another one */
	}
	if (!game_id[0] || elapsed_s <= 0) return;
	if (elapsed_s > PLAYTIME_MAX_STEP_S) elapsed_s = PLAYTIME_MAX_STEP_S;
	p->run_s += elapsed_s;
	int i = find(p, game_id);
	if (i < 0) {
		if (p->count >= PLAYTIME_TITLES) return;
		i = p->count++;
		snprintf(p->today[i].id, sizeof(p->today[i].id), "%s", game_id);
		p->today[i].s = 0;
	}
	p->today[i].s += elapsed_s;
}

void playtime_resume(playtime* p, double run_s)
{
	if (!p->game_id[0] || run_s <= p->run_s) return;
	p->run_s = run_s;
	int i = find(p, p->game_id);
	if (i < 0) {
		if (p->count >= PLAYTIME_TITLES) return;
		i = p->count++;
		snprintf(p->today[i].id, sizeof(p->today[i].id), "%s", p->game_id);
		p->today[i].s = 0;
	}
	if (p->today[i].s < run_s) p->today[i].s = run_s;
}

double playtime_today(const playtime* p, const char* game_id)
{
	int i = find(p, game_id);
	return i < 0 ? 0 : p->today[i].s;
}

bool playtime_save(const playtime* p, const char* path)
{
	char temporary[256];
	snprintf(temporary, sizeof(temporary), "%s.new", path);
	FILE* f = fopen(temporary, "w");
	if (!f) return false;
	fprintf(f, "%s\n", p->day);
	for (int i = 0; i < p->count; i++) fprintf(f, "%s %.0f\n", p->today[i].id, p->today[i].s);
	/* On the disk before the name changes: a power cut must not leave an empty file under the real name. */
	const bool flushed = fflush(f) == 0 && fsync(fileno(f)) == 0;
	if (fclose(f) != 0 || !flushed || rename(temporary, path) != 0) {
		remove(temporary);
		return false;
	}
	return true;
}

void playtime_load(playtime* p, const char* path, const char* day)
{
	new_day(p, day);
	FILE* f = fopen(path, "r");
	if (!f) return;
	char line[64];
	if (fgets(line, sizeof(line), f) && strncmp(line, day, 10) == 0 && (line[10] == '\n' || line[10] == 0)) {
		char id[16];
		double s;
		while (p->count < PLAYTIME_TITLES && fgets(line, sizeof(line), f))
			if (sscanf(line, "%15s %lf", id, &s) == 2 && s >= 0) {
				snprintf(p->today[p->count].id, sizeof(p->today[p->count].id), "%s", id);
				p->today[p->count++].s = s;
			}
	}
	fclose(f);
}

static playtotal* total_of(playtotals* t, const char* id)
{
	for (int i = 0; i < t->count; i++)
		if (strcmp(t->t[i].id, id) == 0) return &t->t[i];
	if (t->count >= PLAYTOTAL_TITLES) return NULL;
	playtotal* e = &t->t[t->count++];
	memset(e, 0, sizeof(*e));
	snprintf(e->id, sizeof(e->id), "%s", id);
	return e;
}

void playtotals_run(playtotals* t, const char* id, long long run_start, double run_s, long long now)
{
	if (!id[0] || run_s < 0) return;
	playtotal* e = total_of(t, id);
	if (!e) return;
	if (e->run_start != run_start) {
		e->run_start = run_start;
		e->run_counted = 0;
		e->sessions++;
	}
	if (run_s > e->run_counted) {
		e->s += run_s - e->run_counted;
		e->run_counted = run_s;
	}
	e->last = now;
}

void playtotals_add(playtotals* t, const char* id, double s, int sessions, long long last)
{
	playtotal* e = id[0] && s >= 0 ? total_of(t, id) : NULL;
	if (!e) return;
	e->s += s;
	e->sessions += sessions;
	if (last > e->last) e->last = last;
}

bool playtotals_save(const playtotals* t, const char* path)
{
	char temporary[256];
	snprintf(temporary, sizeof(temporary), "%s.new", path);
	FILE* f = fopen(temporary, "w");
	if (!f) return false;
	for (int i = 0; i < t->count; i++) {
		const playtotal* e = &t->t[i];
		fprintf(f, "%s %.0f %d %lld %lld %.0f\n", e->id, e->s, e->sessions, e->last, e->run_start, e->run_counted);
	}
	/* On the disk before the name changes: a power cut must not leave an empty file under the real name. */
	const bool flushed = fflush(f) == 0 && fsync(fileno(f)) == 0;
	if (fclose(f) != 0 || !flushed || rename(temporary, path) != 0) {
		remove(temporary);
		return false;
	}
	return true;
}

/* The console's system logger keeps an ApplicationSessionEnd event per finished run, with the seconds in the
 * foreground (totalFgTime), for about the last two months (observed 2026-12-06 on firmware 12.20). */
#define SL2_QUERY                                                                                                     \
	"SELECT json_extract(log, '$.appTitleId'), sum(json_extract(log, '$.totalFgTime')), count(*), "                \
	"max(strftime('%s', created_date)) FROM tbl_log WHERE event_id = 'ApplicationSessionEnd' AND user_id0 = ?1 "   \
	"AND json_valid(log) AND json_extract(log, '$.appCategoryType') LIKE '%game' GROUP BY 1"

int playtotals_seed(playtotals* t, const char* sl2_path, unsigned user)
{
	char uri[300];
	snprintf(uri, sizeof(uri), "file:%s?immutable=1", sl2_path);
	sqlite3* db = NULL;
	sqlite3_stmt* q = NULL;
	int n = -1;
	if (sqlite3_open_v2(uri, &db, SQLITE_OPEN_READONLY | SQLITE_OPEN_URI, NULL) == SQLITE_OK &&
	    sqlite3_prepare_v2(db, SL2_QUERY, -1, &q, NULL) == SQLITE_OK) {
		sqlite3_bind_int64(q, 1, (long long)user);
		n = 0;
		while (sqlite3_step(q) == SQLITE_ROW) {
			const char* id = (const char*)sqlite3_column_text(q, 0);
			if (!id) continue;
			playtotals_add(t, id, sqlite3_column_double(q, 1), sqlite3_column_int(q, 2), sqlite3_column_int64(q, 3));
			n++;
		}
	}
	sqlite3_finalize(q);
	sqlite3_close(db);
	return n;
}

bool playtotals_load(playtotals* t, const char* path)
{
	memset(t, 0, sizeof(*t));
	FILE* f = fopen(path, "r");
	if (!f) return false;
	char line[160];
	while (t->count < PLAYTOTAL_TITLES && fgets(line, sizeof(line), f)) {
		playtotal e;
		memset(&e, 0, sizeof(e));
		if (sscanf(line, "%15s %lf %d %lld %lld %lf", e.id, &e.s, &e.sessions, &e.last, &e.run_start, &e.run_counted) == 6 &&
		    e.s >= 0)
			t->t[t->count++] = e;
	}
	fclose(f);
	return true;
}

int playtotals_heal(playtotals* t, const playtotals* from_log)
{
	int changed = 0;
	for (int i = 0; i < from_log->count; i++) {
		const playtotal* l = &from_log->t[i];
		playtotal* mine = NULL;
		for (int k = 0; k < t->count && !mine; k++)
			if (strcmp(t->t[k].id, l->id) == 0) mine = &t->t[k];
		if (!mine) {
			if (t->count >= PLAYTOTAL_TITLES) continue;
			t->t[t->count++] = *l;
			changed++;
		} else if (l->s > mine->s) {
			mine->s = l->s;
			if (l->sessions > mine->sessions) mine->sessions = l->sessions;
			if (l->last > mine->last) mine->last = l->last;
			changed++;
		}
	}
	return changed;
}
