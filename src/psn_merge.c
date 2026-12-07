#include "psn_merge.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "discovery.h"

#define PLAYED_MAX 1024

static void add_text(Buf* b, const char* text)
{
	for (; *text; text++) {
		const unsigned char c = (unsigned char)*text;
		if (c < 32) continue;
		if (c == '"' || c == '\\') buf_addf(b, "\\%c", c);
		else buf_addf(b, "%c", c);
	}
}

/* Two names with their letters and digits only, case aside: "Hogwarts Legacy" is "HOGWARTS LEGACY®". */
static bool same_name(const char* a, const char* b)
{
	bool any = false;
	for (;;) {
		while (*a && !isalnum((unsigned char)*a)) a++;
		while (*b && !isalnum((unsigned char)*b)) b++;
		if (!*a || !*b) return any && !*a && !*b;
		if (tolower((unsigned char)*a++) != tolower((unsigned char)*b++)) return false;
		any = true;
	}
}

/* True when one of the wanted platforms ("PS5", "PS4,PS5") is among the row's; every row passes without a wish. */
static bool on_platform(const char* platform, const char* wanted)
{
	if (!wanted || !wanted[0]) return true;
	for (const char* w = wanted; *w;) {
		char one[16];
		const size_t len = strcspn(w, ",");
		snprintf(one, sizeof(one), "%.*s", (int)len, w);
		if (one[0] && strstr(platform, one)) return true;
		w += len + (w[len] == ',');
	}
	return false;
}

/* The account's play time for a row: by the trophy set Sony names for the played title, by the title ID (the played game's own, or one of the same game), else by
   the name; -1 when there is none or it is taken (taken NULL: none is). */
static int played_for(const char* set, const char* title_id, const char* name, const psn_played* played, int count, const bool* taken)
{
	/* Sony names the set of a title itself; that beats every guess below. */
	if (set[0])
		for (int i = 0; i < count; i++)
			if (!(taken && taken[i]) && strcmp(played[i].set, set) == 0) return i;
	if (title_id[0])
		for (int i = 0; i < count; i++)
			if (!(taken && taken[i]) && (strcmp(played[i].title_id, title_id) == 0 || strstr(played[i].ids, title_id))) return i;
	for (int i = 0; i < count; i++)
		/* The name only while Sony has not said which set the title has: once it has, the name proves nothing. */
		if (!(taken && taken[i]) && !played[i].asked && (same_name(played[i].name, name) || same_name(played[i].alias, name))) return i;
	return -1;
}

/* ,"key":"text" with the text escaped: what Sony sent is never trusted to be plain. */
static void add_field(Buf* b, const char* key, const char* text)
{
	buf_addf(b, ",\"%s\":\"", key);
	add_text(b, text);
	buf_addf(b, "\"");
}

static void add_play(Buf* out, const psn_played* p)
{
	buf_addf(out, ",\"psn_play\":{\"seconds\":%lld,\"sessions\":%d", p->seconds, p->sessions);
	add_field(out, "first", p->first);
	add_field(out, "last", p->last);
	buf_addf(out, "}");
}

static void add_row(const trophy_game* c, const psn_set* s, const psn_played* played, int played_count, bool* taken,
                    const char* platforms, bool* first, Buf* out)
{
	const char* name = c && c->name[0] ? c->name : s ? s->name : "";
	const char* by_title = c ? discovery_platform(c->title_id) : "";
	/* The network knows the platform of every set; without it a set on the console is a PS5 set. */
	const char* platform = s && s->platform[0] ? s->platform : by_title[0] ? by_title : "PS5";
	/* Both callers pass a console set, a network set or both, so s is set wherever c is NULL. */
	/* cppcheck-suppress nullPointerRedundantCheck */
	const int p = played_for(c ? c->set : s->set, c ? c->title_id : "", name, played, played_count, taken);
	if (p >= 0) taken[p] = true; /* also when the row is left out: it is not a game without trophies */
	if (!on_platform(platform, platforms)) return;
	const char* title_id = c && c->title_id[0] ? c->title_id : p >= 0 ? played[p].title_id : "";
	buf_addf(out, "%s{\"status\":\"%s\"", *first ? "" : ",", !s ? "console only" : !c ? "psn only" : c->s.earned == s->earned ? "same" :
	                                                      c->s.earned > s->earned ? "console ahead" : "psn ahead");
	*first = false;
	/* cppcheck-suppress nullPointerRedundantCheck */
	add_field(out, "set", c ? c->set : s->set);
	add_field(out, "title_id", title_id);
	add_field(out, "platform", platform);
	char clean[128];
	discovery_clean_title(name, clean, sizeof(clean));
	add_field(out, "name", clean);
	add_field(out, "icon", s ? s->icon : "");
	if (c) {
		static const char* const GRADE[5] = { "", "platinum", "gold", "silver", "bronze" };
		buf_addf(out, ",\"console\":{\"progress\":%d,\"earned\":%d,\"trophies\":%d,\"last_earned\":%lld,\"seconds\":%.0f,\"sessions\":%d,\"changed\":%lld",
		         c->s.progress, c->s.earned, c->s.total, c->s.last_unix, c->played_s, c->sessions, c->changed);
		if (c->last_trophy[0]) {
			add_field(out, "last_trophy", c->last_trophy);
			buf_addf(out, ",\"last_id\":%d,\"last_grade\":\"%s\"", c->s.last_id, c->s.last_grade >= 1 && c->s.last_grade <= 4 ? GRADE[c->s.last_grade] : "");
		}
		buf_addf(out, "}");
	}
	if (s) {
		buf_addf(out, ",\"psn\":{\"progress\":%d,\"earned\":%d,\"trophies\":%d", s->progress, s->earned, s->trophies);
		add_field(out, "updated", s->updated);
		add_field(out, "service", s->service);
		buf_addf(out, "}");
	}
	if (p >= 0) add_play(out, &played[p]);
	buf_addf(out, "}");
}

void psn_merge_json(const trophy_game* console, int console_count, const psn_set* sets, int set_count,
                    const psn_played* played, int played_count, const char* platforms, Buf* out)
{
	static bool taken[PLAYED_MAX];
	bool first = true;
	if (played_count > PLAYED_MAX) played_count = PLAYED_MAX;
	memset(taken, 0, sizeof(taken));
	buf_addf(out, "{\"games\":[");
	for (int i = 0; i < console_count; i++) {
		const psn_set* s = NULL;
		for (int k = 0; k < set_count && !s; k++)
			if (strcmp(sets[k].set, console[i].set) == 0) s = &sets[k];
		if (console[i].set[0]) add_row(&console[i], s, played, played_count, taken, platforms, &first, out);
	}
	for (int k = 0; k < set_count; k++) {
		bool here = false;
		for (int i = 0; i < console_count && !here; i++) here = strcmp(sets[k].set, console[i].set) == 0;
		if (!here) add_row(NULL, &sets[k], played, played_count, taken, platforms, &first, out);
	}
	buf_addf(out, "],\"played_without_trophies\":[");
	first = true;
	for (int i = 0; i < played_count; i++) {
		const char* by_title = discovery_platform(played[i].title_id);
		const char* platform = by_title[0] ? by_title : strstr(played[i].category, "ps5") ? "PS5" : strstr(played[i].category, "ps4") ? "PS4" : "";
		if (taken[i] || !on_platform(platform, platforms)) continue;
		buf_addf(out, "%s{\"sessions\":%d", first ? "" : ",", played[i].sessions);
		first = false;
		add_field(out, "title_id", played[i].title_id);
		add_field(out, "platform", platform);
		char clean[128];
		discovery_clean_title(played[i].name, clean, sizeof(clean));
		add_field(out, "name", clean);
		add_field(out, "icon", played[i].icon);
		add_play(out, &played[i]);
		buf_addf(out, "}");
	}
	buf_addf(out, "]}");
}

void psn_merge_game(trophy_game* game, const psn_set* sets, int set_count, const psn_played* played, int played_count)
{
	game->psn_progress = game->psn_earned = game->psn_trophies = game->psn_sessions = 0;
	game->psn_played_s = 0;
	game->icon_url[0] = game->platform[0] = game->psn_last[0] = 0;
	for (int k = 0; k < set_count && game->set[0]; k++)
		if (strcmp(sets[k].set, game->set) == 0) {
			game->psn_progress = sets[k].progress;
			game->psn_earned = sets[k].earned;
			game->psn_trophies = sets[k].trophies;
			snprintf(game->icon_url, sizeof(game->icon_url), "%s", sets[k].icon);
			snprintf(game->platform, sizeof(game->platform), "%s", sets[k].platform);
			break;
		}
	const int p = played_for(game->set, game->title_id, game->name, played, played_count, NULL);
	if (p >= 0) {
		game->psn_played_s = (double)played[p].seconds;
		game->psn_sessions = played[p].sessions;
		snprintf(game->psn_last, sizeof(game->psn_last), "%s", played[p].last);
	}
}

void psn_trophies_json(const char* set, const psn_trophy* trophies, int count, Buf* out)
{
	buf_addf(out, "{\"ok\":true");
	add_field(out, "set", set);
	buf_addf(out, ",\"trophies\":[");
	for (int i = 0; i < count; i++) {
		const psn_trophy* t = &trophies[i];
		buf_addf(out, "%s{\"id\":%d,\"hidden\":%s,\"earned\":%s", i ? "," : "", t->id, t->hidden ? "true" : "false", t->earned ? "true" : "false");
		add_field(out, "grade", t->grade);
		add_field(out, "name", t->name);
		add_field(out, "detail", t->detail);
		add_field(out, "icon", t->icon);
		add_field(out, "earned_at", t->earned_at);
		add_field(out, "rate", t->rate);
		buf_addf(out, "}");
	}
	buf_addf(out, "]}");
}

/* True when id is one of the comma-separated list. */
static bool listed(const char* list, const char* id)
{
	const size_t len = strlen(id);
	for (const char* p = list; len && p && *p;) {
		const size_t one = strcspn(p, ",");
		if (one == len && memcmp(p, id, len) == 0) return true;
		p += one + (p[one] == ',');
	}
	return false;
}

int psn_merge_account_games(const char* ticked, const psn_set* sets, int set_count, const psn_played* played, int played_count,
                            trophy_game* games, int count, int cap)
{
	for (int k = 0; k < set_count && count < cap; k++) {
		bool here = !listed(ticked, sets[k].set);
		for (int i = 0; i < count && !here; i++) here = strcmp(games[i].set, sets[k].set) == 0;
		if (here) continue;
		trophy_game* g = &games[count++];
		memset(g, 0, sizeof(*g));
		snprintf(g->set, sizeof(g->set), "%s", sets[k].set);
		snprintf(g->name, sizeof(g->name), "%s", sets[k].name);
		g->s.progress = sets[k].progress;
		g->s.earned = sets[k].earned;
		g->s.total = sets[k].trophies;
		g->s.last_id = -1;
		/* The title, when Sony named this set for a played one: the entity is then called after it. */
		for (int p = 0; p < played_count; p++)
			if (strcmp(played[p].set, sets[k].set) == 0) {
				snprintf(g->title_id, sizeof(g->title_id), "%s", played[p].title_id);
				break;
			}
		psn_merge_game(g, sets, set_count, played, played_count);
	}
	/* Played games without a trophy set, ticked by their title ID. */
	for (int p = 0; p < played_count && count < cap; p++) {
		bool here = played[p].set[0] || !listed(ticked, played[p].title_id);
		for (int i = 0; i < count && !here; i++) here = strcmp(games[i].title_id, played[p].title_id) == 0;
		if (here) continue;
		trophy_game* g = &games[count++];
		memset(g, 0, sizeof(*g));
		snprintf(g->title_id, sizeof(g->title_id), "%s", played[p].title_id);
		snprintf(g->name, sizeof(g->name), "%s", played[p].name);
		snprintf(g->icon_url, sizeof(g->icon_url), "%s", played[p].icon);
		g->s.last_id = -1;
		g->psn_played_s = (double)played[p].seconds;
		g->psn_sessions = played[p].sessions;
		snprintf(g->psn_last, sizeof(g->psn_last), "%s", played[p].last);
	}
	return count;
}
