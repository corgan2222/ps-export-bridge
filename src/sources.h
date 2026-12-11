/* What the bridge publishes: measured in this payload (collect.c, the collectors of ps5-exporter). */
#ifndef SOURCES_H
#define SOURCES_H

#include <stdbool.h>
#include <stddef.h>

#include "collect/gta6_stats.h"

#define EXPORTER_PORT 9100

/* A value with have = false is published as null (HA shows it as unknown), never as 0. */
typedef struct {
	bool have;
	double value;
} reading;

typedef struct {
	bool exporter;          /* the measurement worked (collect.c; formerly: ps5-exporter answered) */
	reading temperature;    /* hottest sensor, C */
	reading temp_cpu;       /* the CPU sensor, C */
	reading temp_soc_max;   /* hottest of the SoC sensors (soc0, soc1, ...), C */
	reading temp_soc_avg;   /* their average, C */
	reading cpu_frequency;  /* MHz */
	reading power;          /* ps5_power_watts */
	reading gpu_power;      /* rail 0 */
	reading fan;            /* percent */
	reading cpu_load;       /* percent, average over the logical CPUs */
	reading gpu_clock;      /* MHz */
	reading fps;
	reading uptime;         /* seconds */
	reading play_run;       /* seconds the running game has run without a break (main.c, playtime.c) */
	reading play_today;     /* seconds it ran today in total */
	reading play_total;     /* seconds it ran in all, as far as PS Export Bridge and the console's log know */
	reading free_space;     /* bytes free on /user */
	reading free_ext;       /* bytes free on the extended storage, /mnt/ext1 */
	reading free_usb;       /* bytes free on the first USB drive, /mnt/usb0 */
	reading size_space;     /* bytes in all on /user */
	reading size_ext;       /* bytes in all on the extended storage */
	reading size_usb;       /* bytes in all on the first USB drive */
	/* GTA VI's completion (collect/gta6.c), while it runs and the measurement "gta6" is on */
	char gta6_state[24];    /* "ok", "loading", "unsupported_version"; "" when GTA VI does not run */
	reading gta6_overall;   /* percent, the game's own figure */
	reading gta6_story;     /* percent */
	reading gta6_robberies; /* percent: robberies and fencing */
	reading gta6_activities; /* percent: exploration, activities and collecting */
	reading gta6_discovery; /* percent */
	reading gta6_optional_tasks, gta6_gang_operations, gta6_vehicles, gta6_weapons, gta6_animals; /* counts */
	reading gta6_play_time; /* hours */
	reading gta6_money;     /* dollars earned in all */
	reading gta6_detail[GTA6_DETAILS]; /* each line of the groups switched on, as GTA6_DETAIL lists them */
	bool gta6_installed;    /* GTA VI is installed on the PS5 (checked every few minutes) */
	bool game_running;
	char game_id[16];       /* title ID, "" when none */
	char game_name[128];    /* from ShadowMountPlus' list, "" when unknown */
	char model[64];
	char firmware[16];
	char exporter_version[16];
	char address[16];       /* the console's IPv4 address on the network, "" when unknown */
} readings;

/* ShadowMountPlus' current or last storage job (copy, move, unpack, delete), from its HTTP API on 127.0.0.1:10101. */
#define SHADOWMOUNT_PORT 10101

typedef struct {
	bool have;              /* ShadowMountPlus answered with a job */
	long long job_id;
	char state[16];         /* preparing ... completed, failed, cancelled */
	char operation[16];     /* copy, move, unpack, delete */
	char title_id[16];
	char destination[256];
	char error[128];        /* result_error, "" when none */
} storage_status;

/* A title ShadowMountPlus lists (games and homebrew; decision log D14). */
#define GAMES_MAX 96

typedef struct {
	char title_id[16];
	char name[96];
} game_entry;

/* Reads the subset of Prometheus text the bridge needs into out (pure; tested on the host). */
void sources_parse_metrics(const char* text, size_t length, readings* out);
/* The extended values: one Home Assistant sensor each, on ps5/<id>/details. */
typedef enum {
	DETAIL_TEMPERATURE, /* C */
	DETAIL_LOAD,        /* percent */
	DETAIL_POWER,       /* W */
	DETAIL_DATA,        /* MB */
	DETAIL_COUNT
} detail_kind;

#define DETAILS_MAX 96

typedef struct {
	char object[40]; /* [a-z0-9_], the key in the state and the entity's object id */
	char name[64];
	detail_kind kind;
	double value;
} detail;

/* Every SoC temperature sensor, CPU core and power rail, the direct memory and swap pools and the process count, in the order of the text (pure; tested on the host). The count. */
int sources_parse_details(const char* text, size_t length, detail* out, int cap);

/* Reads ShadowMountPlus' storage status answer into out (pure; tested on the host). */
void sources_parse_storage(const char* text, storage_status* out);
/* Measures (collect.c). */
void sources_read(readings* out);
/* Asks ShadowMountPlus for its storage job; out->have is false when it does not answer or has had no job. */
void sources_read_storage(storage_status* out);
/* Reads ShadowMountPlus' game list answer, sorted by name (pure; tested on the host). The count, or -1 when it is
   not a game list. */
int sources_parse_games(const char* text, game_entry* out, int cap);
/* Asks ShadowMountPlus for its titles; -1 when it does not answer. */
int sources_read_games(game_entry* out, int cap);

#endif
