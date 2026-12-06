/* A game's trophy progress from the console's own files, read only (pure; tested on the host).
 *
 * TRPTITLE.DAT (/user/home/<user>/trophy2/nobackup/data/<set>/) starts with "T2PD": a 0x40 byte header, then blocks
 * of 0x400 data bytes each followed by its SHA-256 (stride 0x420). Records lie in the data without the hashes, on
 * 16 byte steps from 0x1c0, each starting with its type and size (big-endian u32): 0x500/0xc0 holds a trophy's id
 * (+0x10) and grade (+0x14: 1 platinum, 2 gold, 3 silver, 4 bronze); 0x800/0x50 its state, id (+0x10), flags
 * (+0x14, bit 0 when earned: 0x11, or 0x01 in older files) and the time (+0x20, microseconds since 0001-01-01). Layout from
 * github.com/kauansilvalopes/trophy (src/t2pd.hpp), checked against a console on firmware 12.20, 2026-12-06.
 *
 * The game's trophy set is named in /system_data/priv/appmeta/<title id>/trophy2/npbind.dat as NPWRnnnnn_00. */
#ifndef TROPHIES_H
#define TROPHIES_H

#include <stdbool.h>
#include <stddef.h>

typedef struct {
	int total;            /* trophies in the set */
	int grade[5];         /* by grade, index 1 platinum ... 4 bronze */
	int earned;
	int earned_grade[5];
	int progress;         /* percent, by trophy points (bronze 15, silver 30, gold 90, platinum 180), rounded down */
	long long last_unix;  /* when the newest earned trophy was earned, 0 when none */
	int last_id;          /* its id, -1 when none */
	int last_grade;       /* its grade, 0 when none */
} trophy_summary;

/* An earned trophy: its id, grade (1 platinum ... 4 bronze) and when (seconds since the epoch). */
typedef struct {
	int id;
	int grade;
	long long when;
} trophy_earned;

/* A game: its trophy set on the console and its play time (main.c fills it, discovery.c writes it). A game
   played without trophies has no set; one whose title is not installed has no title ID. */
typedef struct {
	char set[16];          /* NPWRnnnnn_nn, "" when the game has no trophies here */
	char title_id[16];     /* PPSAnnnnn from the installed app's npbind.dat, "" when unknown */
	double played_s;       /* all-time play time, 0 with sessions 0 when none is known */
	int sessions;
	long long last_played; /* unix seconds, 0 when unknown */
	char name[96];         /* the game's name from the set's metadata, else the set */
	char last_trophy[96];  /* the newest earned trophy's name, "" when none */
	char last_trophy_en[96];   /* the same in English, "" when the set has no English metadata */
	char last_detail_en[192];
	char last_detail[192]; /* its description, "" when none */
	long long changed;     /* when the progress file last changed, seconds since the epoch */
	char file[192];        /* its TRPTITLE.DAT */
	trophy_summary s;
	/* What the account knows of the game, from the PlayStation Network: its trophies there (psn_trophies 0 when
	   the account has no such set) and the play time on every console (both 0 when none). */
	int psn_progress;
	int psn_earned;
	int psn_trophies;
	double psn_played_s;
	int psn_sessions;
	char psn_last[32];     /* when the account last played it, "2025-12-04T19:20:00Z", "" when unknown */
	char platform[16];     /* "PS5", "PS4", "PS3", ... as the account names it, "" when it does not know the game */
	char icon_url[192];    /* the game's icon on Sony's servers, "" when the account does not know the set */
} trophy_game;

/* A trophy of the history: one earned trophy with its game and names. */
typedef struct {
	char set[16];
	char title_id[16];
	char game[96];
	char name[96];
	char detail[192];
	int id;
	int grade;          /* 1 platinum ... 4 bronze */
	long long when;     /* seconds since the epoch */
} trophy_history_item;

/* A trophy of a set, earned or not: when is seconds since the epoch, 0 while it is not earned. */
typedef struct {
	int id;
	int grade;
	bool earned;
	long long when;
} trophy_entry;

/* Every trophy of the set, by id, at most cap; the count (0 when it is not a T2PD file). */
int trophies_all(const unsigned char* data, size_t len, trophy_entry* out, int cap);
/* False when it is not a T2PD file or holds no trophies. */
bool trophies_summary(const unsigned char* data, size_t len, trophy_summary* out);
/* The earned trophies, newest first, at most cap; the count (0 when none or not a T2PD file). */
int trophies_earned(const unsigned char* data, size_t len, trophy_earned* out, int cap);
/* From a trophy set's tropmeta_<language>.json (inside its TROPHY.UCP): the game's name
   (metadata.titleMetadata.name) and a trophy's name by id. JSON escapes are decoded, \uXXXX to UTF-8. False when
   it is not there. */
bool trophies_meta_title(const char* json, size_t len, char* out, size_t cap);
/* detail (may be NULL) gets the trophy's description, "" when it has none. */
bool trophies_meta_trophy(const char* json, size_t len, int id, char* out, size_t cap, char* detail, size_t detail_cap);
/* The first NPWRnnnnn_nn in an npbind.dat into out. False when there is none. */
/* An app's name from its param.json text (localizedParameters): German first, else English, else the first
   titleName. False when there is none. */
bool trophies_app_title(const char* text, char* out, size_t cap);
bool trophies_set_from_npbind(const unsigned char* data, size_t len, char* out, size_t cap);

#endif
