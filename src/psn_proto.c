#include "psn_proto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "json.h"

/* The PlayStation App's public client, as psn-api and PSNAWP carry it. */
#define AUTH "https://ca.account.sony.com/api/authz/v3/oauth"
#define CLIENT_ID "09515159-7237-4370-9b40-3806e67c0891"
#define CLIENT_BASIC "MDk1MTUxNTktNzIzNy00MzcwLTliNDAtMzgwNmU2N2MwODkxOnVjUGprYTV0bnRCMktxc1A="
#define REDIRECT "com.scee.psxandroid.scecompcall%3A%2F%2Fredirect"
#define SCOPE "psn%3Amobile.v2.core%20psn%3Aclientapp"
#define FORM "Content-Type: application/x-www-form-urlencoded"

static void clear(psn_request* r, bool post)
{
	memset(r, 0, sizeof(*r));
	r->post = post;
}

/* Letters, digits and the few signs a token or code is made of: nothing that could end a header or a form field. */
static bool token_text(const char* s, size_t max)
{
	size_t n = 0;
	for (; s[n]; n++) {
		const char c = s[n];
		const bool fine = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' ||
		                  c == '_' || c == '~';
		if (!fine || n >= max) return false;
	}
	return n > 0;
}

bool psn_npsso_valid(const char* npsso)
{
	return npsso && strlen(npsso) == 64 && token_text(npsso, 64);
}

bool psn_request_code(psn_request* r, const char* npsso)
{
	clear(r, false);
	if (!psn_npsso_valid(npsso)) return false;
	/* The encoded values carry percent signs: they go in as values, never as part of the format. */
	snprintf(r->url, sizeof(r->url), "%s",
	         AUTH "/authorize?access_type=offline&client_id=" CLIENT_ID "&redirect_uri=" REDIRECT "&response_type=code&scope=" SCOPE);
	snprintf(r->headers[0], sizeof(r->headers[0]), "Cookie: npsso=%s", npsso);
	return true;
}

bool psn_code_from_redirect(const char* location, char* code, size_t cap)
{
	const char* at = location ? strstr(location, "code=") : NULL;
	/* "code=" as a field of its own, not the end of another field's name. */
	while (at && at != location && at[-1] != '?' && at[-1] != '&') at = strstr(at + 1, "code=");
	if (!at) return false;
	at += 5;
	const size_t n = strcspn(at, "&#");
	if (n == 0 || n >= cap) return false;
	memcpy(code, at, n);
	code[n] = 0;
	return token_text(code, cap);
}

bool psn_request_tokens(psn_request* r, const char* code)
{
	clear(r, true);
	if (!code || !token_text(code, 256)) return false;
	snprintf(r->url, sizeof(r->url), AUTH "/token");
	snprintf(r->headers[0], sizeof(r->headers[0]), FORM);
	snprintf(r->headers[1], sizeof(r->headers[1]), "Authorization: Basic " CLIENT_BASIC);
	snprintf(r->body, sizeof(r->body), "code=%s&redirect_uri=%s&grant_type=authorization_code&token_format=jwt", code, REDIRECT);
	return true;
}

bool psn_request_refresh(psn_request* r, const char* refresh_token)
{
	clear(r, true);
	if (!refresh_token || !token_text(refresh_token, sizeof(((psn_tokens*)0)->refresh) - 1)) return false;
	snprintf(r->url, sizeof(r->url), AUTH "/token");
	snprintf(r->headers[0], sizeof(r->headers[0]), FORM);
	snprintf(r->headers[1], sizeof(r->headers[1]), "Authorization: Basic " CLIENT_BASIC);
	snprintf(r->body, sizeof(r->body), "refresh_token=%s&grant_type=refresh_token&token_format=jwt&scope=%s", refresh_token, SCOPE);
	return true;
}

bool psn_tokens_from_json(const char* json, size_t len, psn_tokens* out)
{
	static json_document doc; /* the web server's one thread asks; the tests ask one at a time */
	memset(out, 0, sizeof(*out));
	if (!json_parse(&doc, json, len) || doc.nodes[0].type != JSON_OBJECT) return false;
	const json_node* access = json_member(&doc, &doc.nodes[0], "access_token");
	const json_node* refresh = json_member(&doc, &doc.nodes[0], "refresh_token");
	const json_node* access_for = json_member(&doc, &doc.nodes[0], "expires_in");
	const json_node* refresh_for = json_member(&doc, &doc.nodes[0], "refresh_token_expires_in");
	if (!access || access->type != JSON_STRING || access->length == 0 || access->length >= sizeof(out->access)) return false;
	if (!refresh || refresh->type != JSON_STRING || refresh->length == 0 || refresh->length >= sizeof(out->refresh)) return false;
	memcpy(out->access, access->text, access->length);
	memcpy(out->refresh, refresh->text, refresh->length);
	out->access_for = access_for && access_for->type == JSON_NUMBER ? access_for->number : 0;
	out->refresh_for = refresh_for && refresh_for->type == JSON_NUMBER ? refresh_for->number : 0;
	return token_text(out->access, sizeof(out->access)) && token_text(out->refresh, sizeof(out->refresh));
}

bool psn_request_data(psn_request* r, const char* path, const char* access_token)
{
	static const char BASE[] = "https://m.np.playstation.com/api";
	clear(r, false);
	/* As long as the address has room for: a presence request with 20 account numbers takes about 470. */
	if (!path || path[0] != '/' || strlen(path) > sizeof(r->url) - sizeof(BASE) || !access_token ||
	    !token_text(access_token, sizeof(((psn_tokens*)0)->access) - 1))
		return false;
	/* A plain path with a query: nothing that could start another address or a header. */
	for (const char* c = path; *c; c++) {
		const bool fine = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || strchr("/._-?=&,", *c);
		if (!fine) return false;
	}
	snprintf(r->url, sizeof(r->url), "%s%s", BASE, path);
	snprintf(r->headers[0], sizeof(r->headers[0]), "Authorization: Bearer %s", access_token);
	/* Without it Sony names games and trophies in the account's language. */
	snprintf(r->headers[1], sizeof(r->headers[1]), "Accept-Language: en-US");
	return true;
}

long long psn_number(const char* json, const char* key, long long fallback)
{
	char needle[80];
	snprintf(needle, sizeof(needle), "\"%s\":", key);
	const char* at = json ? strstr(json, needle) : NULL;
	if (!at) return fallback;
	at += strlen(needle);
	/* Sony writes some numbers as text ("trophyLevel":"205"). */
	while (*at == ' ' || *at == '"') at++;
	char* end = NULL;
	const long long value = strtoll(at, &end, 10);
	return end != at ? value : fallback;
}

/* ---- Sony's lists ---- */

typedef struct {
	const char* at;
	size_t len;
} span;

static const char* blanks(const char* s)
{
	while (*s == ' ' || *s == '\n' || *s == '\r' || *s == '\t') s++;
	return s;
}

/* Past the JSON value that starts at s; NULL when the text ends inside it. */
static const char* past_value(const char* s)
{
	if (*s == '"') {
		for (s++; *s && *s != '"'; s++)
			if (*s == '\\' && s[1]) s++;
		return *s ? s + 1 : NULL;
	}
	if (*s == '{' || *s == '[') {
		int depth = 0;
		while (*s) {
			if (*s == '"') {
				s = past_value(s);
				if (!s) return NULL;
				continue;
			}
			if (*s == '{' || *s == '[') depth++;
			else if ((*s == '}' || *s == ']') && --depth == 0) return s + 1;
			s++;
		}
		return NULL;
	}
	while (*s && !strchr(",}] \n\r\t", *s)) s++;
	return s;
}

/* An object's own member by its key, not one of an object inside it; false when it has none. */
static bool member(span object, const char* key, span* value)
{
	const size_t key_len = strlen(key);
	const char* s = object.at ? blanks(object.at) : "";
	if (*s != '{') return false;
	s = blanks(s + 1);
	while (*s == '"') {
		const char* key_end = past_value(s);
		if (!key_end) return false;
		const bool wanted = (size_t)(key_end - s) == key_len + 2 && memcmp(s + 1, key, key_len) == 0;
		s = blanks(key_end);
		if (*s != ':') return false;
		s = blanks(s + 1);
		const char* end = past_value(s);
		if (!end) return false;
		if (wanted) {
			value->at = s;
			value->len = (size_t)(end - s);
			return true;
		}
		s = blanks(end);
		if (*s != ',') return false;
		s = blanks(s + 1);
	}
	return false;
}

/* The next object of an array: item->at NULL asks for the first. False at the end. */
static bool next_item(span array, span* item)
{
	const char* s = item->at ? item->at + item->len : (array.at && *array.at == '[' ? array.at + 1 : "");
	s = blanks(s);
	if (*s == ',') s = blanks(s + 1);
	if (*s != '{') return false;
	const char* end = past_value(s);
	if (!end) return false;
	item->at = s;
	item->len = (size_t)(end - s);
	return true;
}

/* A member's text into out, escapes decoded (\uXXXX to UTF-8), cut at a whole character; "" when it is no text. */
static void text_of(span object, const char* key, char* out, size_t cap)
{
	span v;
	size_t n = 0;
	out[0] = 0;
	if (!member(object, key, &v) || v.len < 2 || v.at[0] != '"') return;
	const char* s = v.at + 1;
	const char* end = v.at + v.len - 1;
	while (s < end) {
		char utf8[4];
		size_t len = 1;
		unsigned char c = (unsigned char)*s;
		if (c == '\\' && s + 1 < end) {
			s++;
			unsigned code = (unsigned char)*s;
			if (*s == 'u' && s + 4 < end && sscanf(s + 1, "%4x", &code) == 1) s += 4;
			else if (*s == 'n' || *s == 'r' || *s == 't') code = ' ';
			s++;
			/* Half of a pair above U+FFFF: Sony writes such characters as they are, not as escapes. */
			if (code >= 0xd800 && code <= 0xdfff) code = '?';
			if (code < 0x80) utf8[0] = (char)code;
			else if (code < 0x800) utf8[0] = (char)(0xc0 | code >> 6), utf8[1] = (char)(0x80 | (code & 63)), len = 2;
			else utf8[0] = (char)(0xe0 | code >> 12), utf8[1] = (char)(0x80 | (code >> 6 & 63)), utf8[2] = (char)(0x80 | (code & 63)), len = 3;
		} else {
			len = c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc0 ? 2 : 1;
			if (s + len > end) break;
			memcpy(utf8, s, len);
			s += len;
		}
		if (n + len >= cap) break;
		if (len == 1 && (unsigned char)utf8[0] < 32) utf8[0] = ' ';
		memcpy(out + n, utf8, len);
		n += len;
	}
	out[n] = 0;
}

static long long number_of(span object, const char* key)
{
	span v;
	if (!member(object, key, &v)) return 0;
	return strtoll(v.at + (v.at[0] == '"'), NULL, 10);
}

/* The four grades of "earnedTrophies" or "definedTrophies" added up. */
static int grades_of(span object, const char* key)
{
	span v;
	if (!member(object, key, &v)) return 0;
	return (int)(number_of(v, "bronze") + number_of(v, "silver") + number_of(v, "gold") + number_of(v, "platinum"));
}

/* The objects of the array under key in an answer, through each, at most cap; the count. */
static int items(const char* json, const char* key, span* each, int cap)
{
	span root = { json, json ? strlen(json) : 0 }, array, item = { NULL, 0 };
	int n = 0;
	if (!json || !member(root, key, &array)) return 0;
	while (n < cap && next_item(array, &item)) each[n++] = item;
	return n;
}

#define PSN_PAGE 256 /* more than a request asks for at once */

int psn_sets_from_json(const char* json, psn_set* out, int cap)
{
	static span each[PSN_PAGE];
	const int n = items(json, "trophyTitles", each, cap < PSN_PAGE ? cap : PSN_PAGE);
	for (int i = 0; i < n; i++) {
		psn_set* s = &out[i];
		memset(s, 0, sizeof(*s));
		text_of(each[i], "npCommunicationId", s->set, sizeof(s->set));
		text_of(each[i], "npServiceName", s->service, sizeof(s->service));
		text_of(each[i], "trophyTitleName", s->name, sizeof(s->name));
		text_of(each[i], "trophyTitlePlatform", s->platform, sizeof(s->platform));
		text_of(each[i], "trophyTitleIconUrl", s->icon, sizeof(s->icon));
		text_of(each[i], "lastUpdatedDateTime", s->updated, sizeof(s->updated));
		s->progress = (int)number_of(each[i], "progress");
		s->earned = grades_of(each[i], "earnedTrophies");
		s->trophies = grades_of(each[i], "definedTrophies");
	}
	return n;
}

long long psn_duration(const char* iso)
{
	long long total = 0;
	if (!iso || strncmp(iso, "PT", 2) != 0) return 0;
	for (const char* s = iso + 2; *s;) {
		char* end = NULL;
		const double value = strtod(s, &end);
		if (end == s) return 0;
		if (*end == 'H') total += (long long)(value * 3600);
		else if (*end == 'M') total += (long long)(value * 60);
		else if (*end == 'S') total += (long long)(value + 0.5);
		else return 0;
		s = end + 1;
	}
	return total;
}

int psn_played_from_json(const char* json, psn_played* out, int cap)
{
	static span each[PSN_PAGE];
	const int n = items(json, "titles", each, cap < PSN_PAGE ? cap : PSN_PAGE);
	for (int i = 0; i < n; i++) {
		psn_played* p = &out[i];
		char duration[32];
		span concept, ids;
		memset(p, 0, sizeof(*p));
		text_of(each[i], "titleId", p->title_id, sizeof(p->title_id));
		char* tail = strchr(p->title_id, '_');
		if (tail) *tail = 0;
		text_of(each[i], "name", p->name, sizeof(p->name));
		text_of(each[i], "category", p->category, sizeof(p->category));
		text_of(each[i], "imageUrl", p->icon, sizeof(p->icon));
		text_of(each[i], "firstPlayedDateTime", p->first, sizeof(p->first));
		text_of(each[i], "lastPlayedDateTime", p->last, sizeof(p->last));
		text_of(each[i], "playDuration", duration, sizeof(duration));
		p->seconds = psn_duration(duration);
		p->sessions = (int)number_of(each[i], "playCount");
		/* Letters, digits, underscores and commas only: the IDs are compared, never printed. */
		if (member(each[i], "concept", &concept)) text_of(concept, "name", p->alias, sizeof(p->alias));
		if (member(each[i], "concept", &concept) && member(concept, "titleIds", &ids)) {
			size_t k = 0;
			for (size_t j = 0; j < ids.len && k + 1 < sizeof(p->ids); j++) {
				const char c = ids.at[j];
				if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == ',') p->ids[k++] = c;
			}
		}
	}
	return n;
}

int psn_title_sets_from_json(const char* json, psn_played* played, int count)
{
	static span each[16];
	const int n = items(json, "titles", each, 16);
	for (int i = 0; i < n; i++) {
		char title_id[16], set[16] = "";
		span sets, first = { NULL, 0 };
		text_of(each[i], "npTitleId", title_id, sizeof(title_id));
		char* tail = strchr(title_id, '_');
		if (tail) *tail = 0;
		if (member(each[i], "trophyTitles", &sets) && next_item(sets, &first)) text_of(first, "npCommunicationId", set, sizeof(set));
		for (int k = 0; k < count; k++)
			if (title_id[0] && strcmp(played[k].title_id, title_id) == 0) {
				snprintf(played[k].set, sizeof(played[k].set), "%s", set);
				played[k].asked = true;
			}
	}
	return n;
}

static bool flag_of(span object, const char* key)
{
	span v;
	return member(object, key, &v) && v.len == 4 && memcmp(v.at, "true", 4) == 0;
}

int psn_trophies_from_json(const char* defined, const char* earned, psn_trophy* out, int cap)
{
	static span each[PSN_PAGE * 4];
	const int limit = cap < PSN_PAGE * 4 ? cap : PSN_PAGE * 4;
	int n = items(defined, "trophies", each, limit);
	for (int i = 0; i < n; i++) {
		psn_trophy* t = &out[i];
		memset(t, 0, sizeof(*t));
		t->id = (int)number_of(each[i], "trophyId");
		text_of(each[i], "trophyType", t->grade, sizeof(t->grade));
		text_of(each[i], "trophyName", t->name, sizeof(t->name));
		text_of(each[i], "trophyDetail", t->detail, sizeof(t->detail));
		text_of(each[i], "trophyIconUrl", t->icon, sizeof(t->icon));
		t->hidden = flag_of(each[i], "trophyHidden");
	}
	const int mine = items(earned, "trophies", each, PSN_PAGE * 4);
	for (int i = 0; i < mine; i++) {
		const int id = (int)number_of(each[i], "trophyId");
		psn_trophy* t = NULL;
		for (int k = 0; k < n && !t; k++)
			if (out[k].id == id) t = &out[k];
		if (!t) {
			/* The definitions did not come: the account's side alone still says what is earned. */
			if (n >= limit) continue;
			t = &out[n++];
			memset(t, 0, sizeof(*t));
			t->id = id;
			text_of(each[i], "trophyType", t->grade, sizeof(t->grade));
			t->hidden = flag_of(each[i], "trophyHidden");
		}
		t->earned = flag_of(each[i], "earned");
		text_of(each[i], "earnedDateTime", t->earned_at, sizeof(t->earned_at));
		text_of(each[i], "trophyEarnedRate", t->rate, sizeof(t->rate));
	}
	return n;
}

bool psn_profile_from_json(const char* json, char* online_id, size_t id_cap, char* avatar, size_t avatar_cap, bool* plus)
{
	span root = { json, json ? strlen(json) : 0 }, avatars, item = { NULL, 0 };
	online_id[0] = avatar[0] = 0;
	*plus = false;
	if (!json) return false;
	text_of(root, "onlineId", online_id, id_cap);
	*plus = flag_of(root, "isPlus");
	/* The last one is the largest. */
	if (member(root, "avatars", &avatars))
		while (next_item(avatars, &item)) text_of(item, "url", avatar, avatar_cap);
	return online_id[0] != 0;
}

/* The next text of an array of texts: item->at NULL asks for the first. False at the end. */
static bool next_text(span array, span* item)
{
	const char* s = item->at ? item->at + item->len : (array.at && *array.at == '[' ? array.at + 1 : "");
	s = blanks(s);
	if (*s == ',') s = blanks(s + 1);
	if (*s != '"') return false;
	const char* end = past_value(s);
	if (!end) return false;
	item->at = s;
	item->len = (size_t)(end - s);
	return true;
}

int psn_friends_from_json(const char* json, long long* out, int cap)
{
	span root = { json, json ? strlen(json) : 0 }, list, item = { NULL, 0 };
	int n = 0;
	if (!json || !member(root, "friends", &list)) return 0;
	while (n < cap && next_text(list, &item)) {
		const long long id = strtoll(item.at + 1, NULL, 10);
		if (id > 0) out[n++] = id;
	}
	return n;
}

int psn_presences_from_json(const char* json, psn_presence* out, int cap)
{
	span root = { json, json ? strlen(json) : 0 }, list, item = { NULL, 0 }, info, titles, title = { NULL, 0 };
	int n = 0;
	if (!json || !member(root, "basicPresences", &list)) return 0;
	while (n < cap && next_item(list, &item)) {
		psn_presence* p = &out[n];
		memset(p, 0, sizeof(*p));
		p->account = number_of(item, "accountId");
		if (member(item, "primaryPlatformInfo", &info)) {
			char status[16];
			text_of(info, "onlineStatus", status, sizeof(status));
			p->online = strcmp(status, "online") == 0;
			text_of(info, "platform", p->platform, sizeof(p->platform));
			for (char* c = p->platform; *c; c++)
				if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 32);
		}
		title.at = NULL;
		if (member(item, "gameTitleInfoList", &titles) && next_item(titles, &title)) {
			text_of(title, "npTitleId", p->title_id, sizeof(p->title_id));
			text_of(title, "titleName", p->game, sizeof(p->game));
		}
		if (p->account > 0) n++;
	}
	return n;
}

int psn_online_ids_from_json(const char* json, char (*out)[32], int cap)
{
	span root = { json, json ? strlen(json) : 0 }, list, item = { NULL, 0 };
	int n = 0;
	if (!json || !member(root, "profiles", &list)) return 0;
	while (n < cap && next_item(list, &item)) text_of(item, "onlineId", out[n++], 32);
	return n;
}

int psn_groups_from_json(const char* json, psn_group* out, int cap)
{
	span root = { json, json ? strlen(json) : 0 }, list, item = { NULL, 0 }, name;
	int n = 0;
	if (!json || !member(root, "groups", &list)) return 0;
	while (n < cap && next_item(list, &item)) {
		psn_group* g = &out[n];
		memset(g, 0, sizeof(*g));
		text_of(item, "groupId", g->id, sizeof(g->id));
		if (member(item, "groupName", &name)) text_of(name, "value", g->name, sizeof(g->name));
		text_of(item, "modifiedTimestamp", g->modified, sizeof(g->modified));
		if (!g->modified[0]) snprintf(g->modified, sizeof(g->modified), "%lld", number_of(item, "modifiedTimestamp"));
		g->new_arrival = flag_of(item, "existsNewArrival");
		if (g->id[0]) n++;
	}
	return n;
}
