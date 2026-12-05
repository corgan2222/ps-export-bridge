#include "playtime.h"

#include <stdio.h>
#include <string.h>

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
	if (fclose(f) != 0 || rename(temporary, path) != 0) {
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
