/* What PS Export Bridge says to the PlayStation Network, as text (pure; tested on the host).
 *
 * Every request to Sony is built here from the account's tokens alone. Nothing in this file can see the console:
 * no model, firmware, serial, MAC or address goes into a request, and the tests check that. The requests are the
 * ones the PlayStation App makes, as the open libraries psn-api (achievements-app) and PSNAWP document them:
 * the NPSSO as a cookie gives a code, the code gives an access and a refresh token, the access token reads data. */
#ifndef PSN_PROTO_H
#define PSN_PROTO_H

#include <stdbool.h>
#include <stddef.h>

#define PSN_HEADERS 3

typedef struct {
	bool post;
	char url[512];
	char headers[PSN_HEADERS][4400]; /* "Name: value", "" for none; an access token is a JWT of some kilobytes */
	char body[1024];                 /* form fields of a POST, "" for none */
} psn_request;

typedef struct {
	char access[4096];
	char refresh[512];
	long long access_for;  /* seconds the access token lasts from when it was given */
	long long refresh_for; /* the same for the refresh token */
} psn_tokens;

/* The NPSSO is 64 letters and digits; anything else is refused before it goes anywhere. */
bool psn_npsso_valid(const char* npsso);
/* Step 1: asks for a code. The answer is a redirect whose address carries it. False when the NPSSO is not valid. */
bool psn_request_code(psn_request* r, const char* npsso);
/* The code out of that redirect's address ("...?code=v3.abc&..."); false when it has none. */
bool psn_code_from_redirect(const char* location, char* code, size_t cap);
/* Step 2: the code for tokens; and later the refresh token for new ones. False when the value does not fit. */
bool psn_request_tokens(psn_request* r, const char* code);
bool psn_request_refresh(psn_request* r, const char* refresh_token);
/* The tokens out of the answer to either; false when the answer has none (an error object, or not JSON). */
bool psn_tokens_from_json(const char* json, size_t len, psn_tokens* out);
/* Data: a path below https://m.np.playstation.com/api, e.g. "/trophy/v1/users/me/trophySummary". False when the
   path or the token does not fit, or the path is not a plain one. */
bool psn_request_data(psn_request* r, const char* path, const char* access_token);
/* A whole number of a JSON answer by its key, e.g. "totalItemCount"; fallback when the key is not there. */
long long psn_number(const char* json, const char* key, long long fallback);

/* Sony's lists, read without a JSON tree: an answer with 20 played games is 100 KB and thousands of nodes. */
typedef struct {
	char set[16];      /* NPWRnnnnn_nn */
	char service[12];  /* "trophy2" for PS5 sets, "trophy" for older ones */
	char name[96];
	char platform[16]; /* "PS5", "PS4", "PS4,PS5", ... */
	char icon[192];
	int progress;      /* percent */
	int earned;
	int trophies;      /* all of the set, add-on groups included */
	char updated[32];  /* "2025-12-04T19:16:41Z", "" when unknown */
} psn_set;

typedef struct {
	char title_id[16]; /* PPSAnnnnn, without Sony's "_00" */
	char set[16];      /* the game's trophy set as Sony names it for the title, "" when it has none or was not asked */
	bool asked;        /* whether Sony was asked for the set: a title's set never changes */
	char ids[160];     /* every title ID of the same game, as Sony lists them: other regions and platforms */
	char name[96];     /* as the account's language has it */
	char alias[96];    /* the game's name apart from the language, "" when Sony gives none */
	char category[24]; /* "ps5_native_game", "ps4_game" */
	char icon[192];
	long long seconds; /* play time of the account, on every console */
	int sessions;
	char first[32];
	char last[32];
} psn_played;

/* The trophy sets of an answer to /trophy/v1/users/me/trophyTitles, at most cap; the count. */
int psn_sets_from_json(const char* json, psn_set* out, int cap);
/* The played games of an answer to /gamelist/v2/users/me/titles, at most cap; the count. */
int psn_played_from_json(const char* json, psn_played* out, int cap);
/* The trophy sets of titles, from an answer to /trophy/v1/users/me/titles/trophyTitles?npTitleIds=...: each
   played game the answer names gets its set ("" when the title has none) and is marked asked. The number named. */
int psn_title_sets_from_json(const char* json, psn_played* played, int count);

/* A trophy of a set as the network has it, with what the account earned. */
typedef struct {
	int id;
	char grade[12];     /* "platinum", "gold", "silver", "bronze" */
	char name[128];
	char detail[320];
	char icon[192];
	bool hidden;
	bool earned;
	char earned_at[32]; /* "2023-11-18T13:18:46Z", "" while not earned */
	char rate[12];      /* percent of players who have it, as Sony writes it: "80.6"; "" when unknown */
} psn_trophy;

/* A set's trophies from the two answers Sony gives: what the set defines
   (/trophy/v1/npCommunicationIds/<set>/trophyGroups/all/trophies) and what the account earned
   (/trophy/v1/users/me/npCommunicationIds/<set>/trophyGroups/all/trophies). Either may be NULL. The count. */
int psn_trophies_from_json(const char* defined, const char* earned, psn_trophy* out, int cap);

/* The account's name, its largest avatar and whether it has PS Plus, from an answer to
   /userProfile/v1/internal/users/me/profiles. False when the answer names no account. */
bool psn_profile_from_json(const char* json, char* online_id, size_t id_cap, char* avatar, size_t avatar_cap, bool* plus);
/* "PT228H56M33S" in seconds, 0 when it is not such a text. */
long long psn_duration(const char* iso);

/* ---- presence, friends and chats (the PlayStation App's own requests) ---- */

typedef struct {
	long long account;   /* accountId */
	bool online;         /* primaryPlatformInfo.onlineStatus "online" */
	char platform[8];    /* "PS5", "PS4", "" */
	char title_id[16];   /* the game played now, "" for none */
	char game[96];
} psn_presence;

typedef struct {
	char id[48];         /* groupId */
	char name[64];       /* groupName.value, "" for a chat without a name */
	char modified[24];   /* modifiedTimestamp, as Sony writes it */
	bool new_arrival;    /* existsNewArrival: something unread */
} psn_group;

/* The friends' account numbers from /userProfile/v1/internal/users/<id>/friends; how many, at most cap. */
int psn_friends_from_json(const char* json, long long* out, int cap);
/* Who is online and what they play, from /userProfile/v1/internal/users/basicPresences?type=primary&accountIds=…;
   how many, at most cap. */
int psn_presences_from_json(const char* json, psn_presence* out, int cap);
/* The online IDs from /userProfile/v1/internal/users/profiles?accountIds=…, in the order asked for. */
int psn_online_ids_from_json(const char* json, char (*out)[32], int cap);
/* The chats from /gamingLoungeGroups/v1/members/me/groups?includeFields=…; how many, at most cap. */
int psn_groups_from_json(const char* json, psn_group* out, int cap);

#endif
