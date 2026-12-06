/* /data/ps-export-bridge/config.json: where the broker is and how often to publish.
 *
 *   { "host": "192.168.1.10", "port": 1883, "username": "ps5", "password": "...", "interval": 10,
 *     "power_actions": true }
 *
 * host is a name or an IPv4 address; port 1-65535; username up to 64 bytes and password up to 128 (both may
 * be empty, and may not hold a quote or backslash); interval 5-300 seconds while a game runs, interval_idle
 * 5-600 seconds while none runs (default 60; the same value for both gives a fixed rate). The password is stored as given: MQTT sends it as given too.
 * device_name (default "PS5", 1-64 bytes, no quote or backslash) is the device's name in Home Assistant.
 * power_actions (default true) lets Home Assistant put the console in rest mode or turn it off.
 * detail is "basic" (default) or "extended": extended also sends every temperature sensor, CPU core, power rail,
 * network interface and the memory pools. */
#ifndef CONFIG_H
#define CONFIG_H

#include <stdbool.h>
#include <stddef.h>

#ifndef CONFIG_DIRECTORY /* the host tests point it elsewhere */
#define CONFIG_DIRECTORY "/data/ps-export-bridge"
#endif
#define CONFIG_PATH CONFIG_DIRECTORY "/config.json"
#define CONFIG_MAX_SIZE 4096

typedef struct {
	char host[254];
	int port;
	char username[65];
	char device_name[65]; /* the device's name in Home Assistant, default "PS5" */
	char password[129];
	char web_password[129]; /* "web_password": the web page asks for it; "" leaves the page open */
	int interval;      /* seconds between state messages while a game runs */
	int interval_idle; /* the same while none runs */
	bool power_actions;
	bool trophies;     /* "trophies" (default true): trophy data goes to Home Assistant */
	bool extended;    /* "detail": "extended" */
	bool psn;         /* "psn" (default false): the account's games count too, also those that are not on the console */
	char link[12];    /* "link": how Home Assistant gets the values, "mqtt" (default), "integration" (the PS Export Bridge integration asks; no
	                     broker connection, its settings kept) or "both" */
	char trophy_games[1024]; /* ticked games: trophy sets besides those of the last six months, and played titles, "NPWR..,PPSA.." */
	char games_off[1024];    /* unticked games that would be sent by default: trophy sets and title IDs */
	unsigned measure; /* which measurements run (measure.h), default MEASURE_SAFE; "measure": "info,fan,..." */
} config;

/* Defaults: no host (not configured), port 1883, interval 10 in a game and 60 without, power actions on. */
void config_defaults(config* out);
/* Checks text as a config. Fields left out keep the value in out (so a PUT may leave the password out), except
   the password when host changes: then it is cleared, and the username stays.
   False with a reason in error when it isn't valid; out is then unchanged. */
bool config_parse(const char* text, size_t length, config* out, char* error, size_t error_size);
/* Reads config.json into out (defaults when there is none). False with the reason when it can't be read. */
bool config_load(config* out, char* error, size_t error_size);
/* Writes config.json through a temporary file. False with the reason when it fails. */
bool config_save(const config* c, char* error, size_t error_size);
/* The config as JSON, without the password: "password_set" says whether there is one. */
void config_public_json(const config* c, char* out, size_t cap);
bool config_ready(const config* c);
/* Copies every file of the folder earlier versions used into CONFIG_DIRECTORY, once: only while CONFIG_DIRECTORY
   has no config.json. old_directory (/data/ps5-ha) when it exists, else older_directory
   (/data/ps5-homeassistant).
   The old folder stays as it is. True when something was copied. */
bool config_migrate(const char* old_directory, const char* older_directory);

#endif
