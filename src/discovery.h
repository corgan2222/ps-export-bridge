/* Home Assistant MQTT discovery: the "PS5" device, its entities, the state message and the commands.
 *
 * Topics, for a console with id <id> (its MAC address without colons):
 *   ps5/<id>/availability       online / offline (retained; offline is the last will)
 *   ps5/<id>/state              one JSON object with every value (retained)
 *   ps5/<id>/command/<action>   notify (text), rest, power_off (PRESS; only while power actions are on), start_game (PRESS),
 *                               game_select ("Name (TITLEID)"), start/<payload object> (PRESS)
 *   ps5/<id>/payloads           {"payload_x": true|false|null, ...}: whether each boot chain payload runs (retained)
 *   ps5/<id>/event/<object>     trophy, download, game, storage: {"event_type": ..., ...} (not retained)
 *   ps5/<id>/details            {"temp_soc0": ..., "cpu_core_0": ..., ...}: only with "detail": "extended" (retained)
 *   ps5/<id>/last_trophy        the newest trophy: name, grade, description, game, progress (retained)
 *   ps5/<id>/trophy_icon        its icon, a JPEG (retained)
 *   ps5/<id>/game_art           the running game's art, a JPEG; a placeholder while none runs (retained)
 *   homeassistant/<component>/ps5_<id>/<object>/config   discovery (retained) */
#ifndef DISCOVERY_H
#define DISCOVERY_H

#include <stdbool.h>
#include <stddef.h>

#include "buf.h"
#include "chain.h"
#include "events.h"
#include "psn_proto.h"
#include "trophies.h"
#include "sources.h"

#define DISCOVERY_PREFIX "homeassistant"
#define DISCOVERY_WEB_PORT 9161 /* the web page, linked from the device in Home Assistant */

/* The device's name in Home Assistant (config device_name); "PS5" until set, and for an empty name. */
void discovery_set_device_name(const char* name);
/* Whether the trophy entities are sent (config "trophies"); while off their configs are empty, which removes them.
   On until set. */
void discovery_set_trophies(bool on);
/* How many discovery messages there are. */
int discovery_count(void);
/* Discovery message index: its topic and its JSON config. False past the last one. The rest mode and power off
   buttons get an empty payload while power_actions is off: retained, that removes them from Home Assistant. */
bool discovery_message(int index, const char* id, const readings* r, bool power_actions, const char* version, char* topic,
                       size_t topic_cap, Buf* payload);
/* The state message. */
void discovery_state(const readings* r, Buf* payload);

/* The boot chain's payloads (decision log D14): a status binary_sensor each on ps5/<id>/payloads, and a start
   button (ps5/<id>/command/start/<object>) for those that may be started. */
#define DISCOVERY_PAYLOAD_STATUS 0
#define DISCOVERY_PAYLOAD_START 1
/* The discovery topic of a payload's entity, also to remove it (an empty retained config). */
void discovery_payload_topic(const char* object, int kind, const char* id, char* topic, size_t topic_cap);
/* False for a start button the payload does not get. */
bool discovery_payload_message(const chain_payload* p, int kind, const char* id, const readings* r, const char* version,
                               char* topic, size_t topic_cap, Buf* payload);
/* {"payload_x": true|false|null, ...}; running[i] is chain_running()'s answer. */
void discovery_payload_state(const chain_payload* payloads, const int* running, int count, Buf* payload);

/* The extended values (sources_parse_details), on ps5/<id>/details: a diagnostic sensor each. The topic also serves
   to remove one (an empty retained config). */
void discovery_detail_topic(const char* object, const char* id, char* topic, size_t topic_cap);
bool discovery_detail_message(const detail* d, const char* id, const readings* r, const char* version, char* topic,
                              size_t topic_cap, Buf* payload);
/* {"trophy": ..., "grade": "gold", "description", "game", "progress", "trophy_id", "trophy_set", "earned", earned_<grade>, earned_total, trophies (the set's
   count, total > 0)} for
   ps5/<id>/last_trophy. */
void discovery_last_trophy(const notification_row* trophy, int total, Buf* payload);
/* A game's trophies for ps5/<id>/game_trophies and the web page: {"progress": 12, "earned", "trophies",
   earned_<grade>, <grade>, "trophy_set", "game", "running", and of its newest earned trophy "last_earned",
   "last_trophy_id", "last_trophy", "last_description", "last_grade"}; {"progress": null} for NULL. */
void discovery_game_trophies(const trophy_game* game, bool running, Buf* payload);
/* A game title for Home Assistant: trade mark, registered and copyright signs dropped, a word of more
   than three letters in capitals with one capital (DAYS GONE -> Days Gone); shorter ones (EA, UFC), words in small
   or mixed letters and roman numerals (VI) stay. */
void discovery_clean_title(const char* in, char* out, size_t cap);
/* A game's key in entity ids: its title ID, else its trophy set, in lower case (ppsa38500, npwr46385_00). */
void discovery_game_key(const char* title_id, const char* set, char* out, size_t cap);
/* One game: {"name", "title_id", "entity", then with a trophy set "progress", "earned", "trophies",
   "platinum_earned", "last_earned", "last_trophy", "set", and with play time "played_hours", "sessions",
   "last_played"}; full adds per grade and "changed". */
void discovery_trophy_game(const trophy_game* g, bool full, Buf* payload);
/* "PS5" for a PPSA title, "PS4" for a CUSA title, "" when the title ID does not say (a game no longer installed). */
const char* discovery_platform(const char* title_id);
/* A set's trophies as JSON for the local API: id, grade, earned, earned_at, and the name and description in the
   console's language (meta) and in English (meta_en); either metadata may be NULL. */
void discovery_trophy_list(const trophy_game* g, const trophy_entry* list, int count, const char* meta, size_t meta_len,
                           const char* meta_en, size_t meta_en_len, Buf* payload);
/* The image of a game (image.ps5_game_<key>): its icon on <base>/icon, discovery_trophy_game() as its attributes
   on <base>, no availability, so it stays while the console is off. base is ps5/<id>/game/<key>; the config topic
   also serves to remove it. */
void discovery_game_topics(const char* key, const char* id, char* config_topic, size_t config_cap, char* base,
                           size_t base_cap);
bool discovery_game_entity(const trophy_game* g, const char* id, const readings* r, const char* version, char* topic,
                           size_t topic_cap, Buf* payload);
/* The newest screenshot as an image (image.ps5_screenshot): its topics, the discovery message, and the attributes
   {"file","title_id","game_entity","taken"}: the file's name, the game it is from when the path says so, and when it was taken. The picture itself goes to <base>/icon. */
void discovery_screenshot_topics(const char* id, char* config_topic, size_t config_cap, char* base, size_t base_cap);
void discovery_screenshot(const char* id, const readings* r, const char* version, Buf* b);
void discovery_screenshot_state(const char* path, long long taken, Buf* b);
/* The account as a sensor: its topics, and the discovery message. The state is psn_overview's JSON: the trophy
   level is the sensor's value, everything else its attributes. */
void discovery_account_topics(const char* id, char* config_topic, size_t config_cap, char* state, size_t state_cap);
void discovery_account(const char* id, const readings* r, const char* version, Buf* b);
/* A game's trophies as a sensor of their own: its state is the number earned, its attributes carry every
   trophy. The topics, the discovery message, and the state: {"earned","total","set","icon_base","trophies":[{"id",
   "grade","name","description","earned","earned_at","rate","icon"}]}. list is the console's side, meta the set's
   tropmeta JSON for the names (may be NULL); psn the network's side (may be none), which adds how rare a trophy is,
   its icon as an address Home Assistant can load (icon_base plus icon), and what only the account has earned. */
void discovery_trophy_sensor_topics(const char* key, const char* id, char* config_topic, size_t config_cap, char* state,
                                    size_t state_cap);
bool discovery_trophy_sensor(const trophy_game* g, const char* id, const readings* r, const char* version, char* topic,
                             size_t topic_cap, Buf* b);
void discovery_trophy_sensor_state(const trophy_game* g, const trophy_entry* list, int count, const char* meta,
                                   size_t meta_len, const psn_trophy* psn, int psn_count, Buf* b);
/* The trophy history: TROPHY_HISTORY_SLOTS images (image.ps5_trophy_history_<n>), newest first, each the
   trophy's icon on ps5/<id>/trophy_history/<n>/icon and discovery_history_item() on ps5/<id>/trophy_history/<n>. */
#define TROPHY_HISTORY_SLOTS 10
bool discovery_history_entity(int slot, const char* id, const readings* r, const char* version, char* topic,
                              size_t topic_cap, Buf* payload);
/* {"trophy", "description", "grade", "game", "trophy_set", "trophy_id", "game_entity", "earned"};
   {"trophy": null} for an empty slot (NULL). */
void discovery_history_item(const trophy_history_item* h, Buf* payload);
/* {"temp_soc0": 61.0, ...} */
void discovery_details_state(const detail* details, int count, Buf* payload);

/* The "Game to start" select: options "Name (TITLEID)" from ShadowMountPlus' list. With no titles the payload stays
   empty, which removes the select. */
bool discovery_games_message(const game_entry* games, int count, const char* id, const readings* r, const char* version,
                             char* topic, size_t topic_cap, Buf* payload);
/* The title ID at the end of an option: "Minecraft (PPSA17221)" gives PPSA17221. */
bool discovery_game_from_option(const char* option, char* title_id, size_t cap);

typedef enum {
	COMMAND_NONE,
	COMMAND_NOTIFY,
	COMMAND_REST,
	COMMAND_POWER_OFF,
	COMMAND_START_PAYLOAD, /* text: the payload's object id */
	COMMAND_SELECT_GAME,   /* text: the chosen title ID */
	COMMAND_START_GAME
} command_kind;

typedef struct {
	command_kind kind;
	char text[257];     /* COMMAND_NOTIFY: the message; START_PAYLOAD: the object id; SELECT_GAME: the title ID */
	char title[65];     /* COMMAND_NOTIFY: its title, "" for the default */
	char image[512];    /* COMMAND_NOTIFY: an http:// address of a picture for its icon, "" for the default */
	bool image_cover;   /* COMMAND_NOTIFY: the picture's middle square (default), all of it with "image_fit": "contain" */
} command;

/* Checks a message on ps5/<id>/command/<action>: the action from the topic, the payload validated.
   COMMAND_NONE when it is not a command or not valid (too long, not UTF-8). */
command discovery_command(const char* id, const char* topic, size_t topic_len, const unsigned char* payload,
                          size_t payload_len);

#endif
