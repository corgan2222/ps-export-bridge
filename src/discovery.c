#include "discovery.h"

#include <stdio.h>

#include "collect/gta6_stats.h"
#include "json.h"
#include "measure.h"
#include <string.h>
#include <time.h>

/* One entity: its component and object id, and the JSON members that differ per entity. */
typedef struct {
	const char* component;
	const char* object;
	const char* name;
	const char* members; /* without the leading comma */
	bool power;          /* only while power actions are on; otherwise its discovery is removed */
	bool keeps_value;    /* no availability: keeps its last value while the console sleeps */
} entity;

#define VALUE(key) "\"value_template\":\"{{ value_json." key " }}\""

static const entity ENTITIES[] = {
	{ "sensor", "temperature", "Temperature",
	  "\"device_class\":\"temperature\",\"unit_of_measurement\":\"\xC2\xB0" "C\",\"state_class\":\"measurement\"," VALUE("temperature"), false, false },
	{ "sensor", "temp_cpu", "CPU temperature",
	  "\"device_class\":\"temperature\",\"unit_of_measurement\":\"\xC2\xB0" "C\",\"state_class\":\"measurement\"," VALUE("temp_cpu"), false, false },
	{ "sensor", "temp_soc_max", "SoC temperature (hottest)",
	  "\"device_class\":\"temperature\",\"unit_of_measurement\":\"\xC2\xB0" "C\",\"state_class\":\"measurement\"," VALUE("temp_soc_max"), false, false },
	{ "sensor", "temp_soc_avg", "SoC temperature (average)",
	  "\"device_class\":\"temperature\",\"unit_of_measurement\":\"\xC2\xB0" "C\",\"state_class\":\"measurement\",\"suggested_display_precision\":1," VALUE("temp_soc_avg"), false, false },
	{ "sensor", "cpu_frequency", "CPU clock",
	  "\"device_class\":\"frequency\",\"unit_of_measurement\":\"MHz\",\"state_class\":\"measurement\"," VALUE("cpu_frequency"), false, false },
	/* The game's art, a small JPEG on ps5/<id>/game_art; a placeholder while no game runs (main.c). */
	{ "image", "game_art", "Game art", "\"content_type\":\"image/jpeg\"", false, false },
	/* The newest trophy, from the notification database (main.c): on ps5/<id>/last_trophy and its icon on
	   ps5/<id>/trophy_icon. Both keep their value while the console sleeps. */
	/* The running game's trophy progress (trophies.c), on ps5/<id>/game_trophies. */
	{ "sensor", "trophy_progress", "Trophy progress",
	  "\"unit_of_measurement\":\"%\",\"state_class\":\"measurement\",\"icon\":\"mdi:trophy-outline\"," VALUE("progress"), false, true },
	/* The chosen trophy games (main.c), each with its own image entity: the count, the list as attributes. */
	{ "sensor", "trophy_games", "Trophy games", "\"icon\":\"mdi:trophy-variant\"," VALUE("games | count"), false, true },
	{ "sensor", "last_trophy", "Last trophy", "\"icon\":\"mdi:trophy-award\"," VALUE("trophy"), false, true },
	{ "image", "trophy_icon", "Last trophy icon", "\"content_type\":\"image/jpeg\"", false, true },
	{ "sensor", "power", "Power",
	  "\"device_class\":\"power\",\"unit_of_measurement\":\"W\",\"state_class\":\"measurement\"," VALUE("power"), false, false },
	{ "sensor", "gpu_power", "GPU power",
	  "\"device_class\":\"power\",\"unit_of_measurement\":\"W\",\"state_class\":\"measurement\"," VALUE("gpu_power"), false, false },
	{ "sensor", "fan", "Fan",
	  "\"unit_of_measurement\":\"%\",\"state_class\":\"measurement\",\"icon\":\"mdi:fan\"," VALUE("fan"), false, false },
	{ "sensor", "cpu_load", "CPU load",
	  "\"unit_of_measurement\":\"%\",\"state_class\":\"measurement\",\"icon\":\"mdi:cpu-64-bit\"," VALUE("cpu_load"), false, false },
	{ "sensor", "gpu_clock", "GPU clock",
	  "\"device_class\":\"frequency\",\"unit_of_measurement\":\"MHz\",\"state_class\":\"measurement\"," VALUE("gpu_clock"), false, false },
	{ "sensor", "fps", "Frame rate",
	  "\"unit_of_measurement\":\"fps\",\"state_class\":\"measurement\",\"icon\":\"mdi:speedometer\"," VALUE("fps"), false, false },
	{ "sensor", "game", "Game", "\"icon\":\"mdi:gamepad-variant\"," VALUE("game"), false, false },
	{ "sensor", "play_run", "Playing for",
	  "\"device_class\":\"duration\",\"unit_of_measurement\":\"min\",\"suggested_display_precision\":0,\"icon\":\"mdi:timer-play\"," VALUE("play_run"), false, false },
	{ "sensor", "play_today", "Played today",
	  "\"device_class\":\"duration\",\"unit_of_measurement\":\"min\",\"suggested_display_precision\":0,\"icon\":\"mdi:calendar-clock\"," VALUE("play_today"), false, false },
	{ "sensor", "play_total", "Played in total",
	  "\"device_class\":\"duration\",\"unit_of_measurement\":\"h\",\"suggested_display_precision\":1,\"icon\":\"mdi:history\"," VALUE("play_total"), false, false },
	{ "sensor", "game_id", "Game title ID", "\"icon\":\"mdi:identifier\",\"entity_category\":\"diagnostic\"," VALUE("game_id"), false, false },
	{ "sensor", "uptime", "Uptime",
	  "\"device_class\":\"duration\",\"unit_of_measurement\":\"s\",\"entity_category\":\"diagnostic\"," VALUE("uptime"), false, false },
	{ "sensor", "free_space", "Free space",
	  "\"device_class\":\"data_size\",\"unit_of_measurement\":\"GB\",\"suggested_display_precision\":1,\"state_class\":\"measurement\"," VALUE("free_space"), false, false },
	{ "sensor", "free_ext", "Free space (extended storage)",
	  "\"device_class\":\"data_size\",\"unit_of_measurement\":\"GB\",\"suggested_display_precision\":1,\"state_class\":\"measurement\"," VALUE("free_ext"), false, false },
	{ "sensor", "free_usb", "Free space (USB)",
	  "\"device_class\":\"data_size\",\"unit_of_measurement\":\"GB\",\"suggested_display_precision\":1,\"state_class\":\"measurement\"," VALUE("free_usb"), false, false },
	{ "sensor", "ip_address", "IP address",
	  "\"icon\":\"mdi:ip-network\",\"entity_category\":\"diagnostic\"," VALUE("ip_address"), false, true },
	{ "binary_sensor", "game_running", "Game running",
	  "\"icon\":\"mdi:controller\",\"payload_on\":true,\"payload_off\":false," VALUE("game_running"), false, false },
	{ "binary_sensor", "exporter", "Metrics",
	  "\"device_class\":\"connectivity\",\"entity_category\":\"diagnostic\",\"payload_on\":true,\"payload_off\":false," VALUE("exporter"), false, false },
	/* GTA VI's completion (collect/gta6.c): only while the measurement "gta6" is on, else removed. */
	{ "sensor", "gta6_overall", "GTA VI - Completion",
	  "\"unit_of_measurement\":\"%\",\"state_class\":\"measurement\",\"suggested_display_precision\":1,\"icon\":\"mdi:progress-check\"," VALUE("gta6_overall"), false, false },
	{ "sensor", "gta6_story", "GTA VI - Story",
	  "\"unit_of_measurement\":\"%\",\"state_class\":\"measurement\",\"suggested_display_precision\":1,\"icon\":\"mdi:book-open-variant\"," VALUE("gta6_story"), false, false },
	{ "sensor", "gta6_optional_tasks", "GTA VI - Optional tasks (of 100)",
	  "\"state_class\":\"measurement\",\"icon\":\"mdi:checkbox-marked-outline\"," VALUE("gta6_optional_tasks"), false, false },
	{ "sensor", "gta6_gang_operations", "GTA VI - Gang operations (of 39)",
	  "\"state_class\":\"measurement\",\"icon\":\"mdi:account-group\"," VALUE("gta6_gang_operations"), false, false },
	{ "sensor", "gta6_robberies", "GTA VI - Robberies and fencing",
	  "\"unit_of_measurement\":\"%\",\"state_class\":\"measurement\",\"suggested_display_precision\":1,\"icon\":\"mdi:safe\"," VALUE("gta6_robberies"), false, false },
	{ "sensor", "gta6_activities", "GTA VI - Activities and collecting",
	  "\"unit_of_measurement\":\"%\",\"state_class\":\"measurement\",\"suggested_display_precision\":1,\"icon\":\"mdi:map-marker-star\"," VALUE("gta6_activities"), false, false },
	{ "sensor", "gta6_discovery", "GTA VI - Discovery",
	  "\"unit_of_measurement\":\"%\",\"state_class\":\"measurement\",\"suggested_display_precision\":1,\"icon\":\"mdi:compass\"," VALUE("gta6_discovery"), false, false },
	{ "sensor", "gta6_vehicles", "GTA VI - Vehicles (of 200)",
	  "\"state_class\":\"measurement\",\"icon\":\"mdi:car-sports\"," VALUE("gta6_vehicles"), false, false },
	{ "sensor", "gta6_weapons", "GTA VI - Weapons (of 50)",
	  "\"state_class\":\"measurement\",\"icon\":\"mdi:pistol\"," VALUE("gta6_weapons"), false, false },
	{ "sensor", "gta6_animals", "GTA VI - Animals (of 100)",
	  "\"state_class\":\"measurement\",\"icon\":\"mdi:paw\"," VALUE("gta6_animals"), false, false },
	{ "sensor", "gta6_play_time", "GTA VI - Play time",
	  "\"device_class\":\"duration\",\"unit_of_measurement\":\"h\",\"suggested_display_precision\":1,\"state_class\":\"total_increasing\",\"icon\":\"mdi:timer-outline\"," VALUE("gta6_play_time"), false, false },
	{ "sensor", "gta6_money_earned", "GTA VI - Money earned",
	  "\"unit_of_measurement\":\"$\",\"state_class\":\"total_increasing\",\"icon\":\"mdi:cash\"," VALUE("gta6_money_earned"), false, false },
	/* GTA VI's checklist line by line (GTA6_DETAIL): only while the line's group is switched on too. */
#define GTA6_COUNT(object, name, icon) { "sensor", "gta6_" object, "GTA VI - " name, \
	"\"state_class\":\"measurement\",\"icon\":\"mdi:" icon "\"," VALUE("gta6_" object), false, false }
#define GTA6_UNIT(object, name, unit, icon) { "sensor", "gta6_" object, "GTA VI - " name, \
	"\"unit_of_measurement\":\"" unit "\",\"state_class\":\"measurement\",\"icon\":\"mdi:" icon "\"," VALUE("gta6_" object), false, false }
	GTA6_COUNT("bank_jobs", "Bank jobs (of 22)", "bank"),
	GTA6_COUNT("payday_loans", "Payday loan jobs (of 7)", "cash-clock"),
	GTA6_COUNT("smash_n_grabs", "Smash 'n' grabs (of 34)", "diamond-stone"),
	GTA6_COUNT("stick_ups", "Stick ups (of 50)", "store-alert"),
	GTA6_UNIT("narcotics_fenced", "Narcotics fenced", "$", "cash-multiple"),
	GTA6_UNIT("jewelry_fenced", "Jewelry fenced", "$", "cash-multiple"),
	GTA6_UNIT("marked_bills_fenced", "Marked bills fenced", "$", "cash-multiple"),
	GTA6_COUNT("vaults", "Vaults hit (of 8)", "safe-square"),
	GTA6_UNIT("vehicles_fenced", "Vehicles fenced", "$", "cash-multiple"),
	GTA6_COUNT("kenton_sets", "Kenton sets (of 5)", "cards-outline"),
	GTA6_COUNT("card_sets", "Collectible card sets (of 15)", "cards"),
	GTA6_COUNT("waink", "WAiNK locations (of 100)", "map-marker-radius"),
	GTA6_COUNT("underwater", "Underwater discoveries (of 33)", "diving-scuba"),
	GTA6_COUNT("magazines", "Magazines, books and comics (of 30)", "book-open-page-variant"),
	GTA6_COUNT("meditation", "Meditation spots (of 15)", "meditation"),
	GTA6_UNIT("flamingos_or_playlists_1", "Cocaine flamingos or unique playlists (1)", "%", "bird"),
	GTA6_UNIT("flamingos_or_playlists_2", "Cocaine flamingos or unique playlists (2)", "%", "playlist-music"),
	GTA6_COUNT("styles", "Discovered styles (of 70)", "tshirt-crew"),
	GTA6_COUNT("races", "Unique races won (of 30)", "flag-checkered"),
	GTA6_COUNT("race_challenges", "Race challenge gold medals (of 10)", "medal"),
	GTA6_COUNT("shooting_ranges", "Shooting range gold medals (of 42)", "target"),
	GTA6_COUNT("video_games", "Video games played (of 4)", "gamepad-variant-outline"),
	GTA6_COUNT("pool", "Pool opponents defeated (of 5)", "billiards"),
	GTA6_COUNT("mini_golf", "Mini golf locations played (of 2)", "golf"),
	GTA6_COUNT("hoops", "Basketball hoops (of 90)", "basketball"),
	GTA6_COUNT("drone_trials", "Drone time trials (of 42)", "quadcopter"),
	GTA6_COUNT("stunts", "Stunts (of 300)", "motorbike"),
	GTA6_COUNT("challenges", "Challenges (of 70)", "trophy-variant-outline"),
	GTA6_COUNT("bret_decks", "Bret's target decks (of 15)", "cards-playing-outline"),
#undef GTA6_COUNT
#undef GTA6_UNIT
	{ "notify", "notify", "Notification",
	  /* The message as plain text: an MQTT notify template only gets the message (value), no title. A title comes
	     with JSON on ps5/<id>/command/notify (discovery_command). */
	  "\"icon\":\"mdi:message-text\"", false, false },
	{ "button", "rest", "Rest mode", "\"icon\":\"mdi:power-sleep\",\"payload_press\":\"PRESS\"", true, false },
	{ "button", "power_off", "Power off", "\"icon\":\"mdi:power\",\"payload_press\":\"PRESS\"", true, false },
	{ "button", "start_game", "Start game", "\"icon\":\"mdi:play\",\"payload_press\":\"PRESS\"", false, false },
	/* Live events (ps5/<id>/event/<object>, not retained): events.c makes them. */
	{ "event", "trophy", "Trophy",
	  "\"icon\":\"mdi:trophy\",\"event_types\":[\"bronze\",\"silver\",\"gold\",\"platinum\"]", false, false },
	{ "event", "download", "Download",
	  "\"icon\":\"mdi:download\",\"event_types\":[\"installed\",\"ready\",\"addon_ready\",\"update_added\",\"other\"]",
	  false, false },
	{ "event", "game", "Game started or stopped",
	  "\"icon\":\"mdi:gamepad-variant\",\"event_types\":[\"started\",\"stopped\"]", false, false },
	{ "event", "storage", "Storage job",
	  "\"icon\":\"mdi:harddisk\",\"event_types\":[\"completed\",\"failed\",\"cancelled\"]", false, false },
	/* The account's presence (psn.c): a friend came online, a chat has something new. */
	{ "event", "psn", "PlayStation Network",
	  "\"icon\":\"mdi:account-multiple\",\"event_types\":[\"friend_online\",\"message\"]", false, false },
};
#define ENTITY_COUNT ((int)(sizeof(ENTITIES) / sizeof(ENTITIES[0])))


int discovery_count(void)
{
	return ENTITY_COUNT;
}


/* Text between JSON quotes: control characters dropped, quotes and backslashes escaped. A label value from
   Prometheus text arrives escaped already (\" and \\), which is valid JSON as it stands. */
static void add_text(Buf* b, const char* text, bool escaped)
{
	for (size_t i = 0; text[i]; i++) {
		unsigned char c = (unsigned char)text[i];
		if (c < 32) continue;
		if (escaped && c == '\\' && (text[i + 1] == '"' || text[i + 1] == '\\')) {
			buf_addf(b, "\\%c", text[i + 1]);
			i++;
			continue;
		}
		if (c == '"' || c == '\\') buf_addf(b, "\\%c", c);
		else buf_addf(b, "%c", c);
	}
}

static char g_device_name[65] = "PS5";

static bool g_trophies = true;

void discovery_set_trophies(bool on)
{
	g_trophies = on;
}

/* The entities of the trophy data: removed (an empty retained config) while "trophies" is off. */
static bool trophy_entity(const char* object)
{
	static const char* const OBJECTS[] = { "trophy_progress", "trophy_games", "last_trophy", "trophy_icon" };
	for (size_t i = 0; i < sizeof(OBJECTS) / sizeof(OBJECTS[0]); i++)
		if (strcmp(object, OBJECTS[i]) == 0) return true;
	return false;
}

/* A GTA VI entity is published while "gta6" is on; a line of the checklist (GTA6_DETAIL) only while its group is too. */
static bool gta6_entity_on(const char* name)
{
	if (!measure_on(M_GTA6)) return false;
	for (int i = 0; i < GTA6_DETAILS; i++)
		if (strcmp(name, GTA6_DETAIL[i].name) == 0) return (gta6_groups() & GTA6_DETAIL[i].group) != 0;
	return true;
}

void discovery_set_device_name(const char* name)
{
	snprintf(g_device_name, sizeof(g_device_name), "%s", name && name[0] ? name : "PS5");
}

/* The device and origin blocks every entity ends with, and the closing brace. */
static void add_device(Buf* b, const char* id, const readings* r, const char* version)
{
	buf_addf(b, "\"device\":{\"identifiers\":[\"ps5_%s\"],\"name\":\"", id);
	add_text(b, g_device_name, false);
	buf_addf(b, "\",\"manufacturer\":\"Sony Interactive Entertainment\",");
	buf_addf(b, "\"model\":\"");
	add_text(b, r->model[0] ? r->model : "PlayStation 5", true);
	buf_addf(b, "\",\"sw_version\":\"");
	add_text(b, r->firmware, true);
	buf_addf(b, "\"");
	if (r->address[0]) buf_addf(b, ",\"configuration_url\":\"http://%s:%d/\"", r->address, DISCOVERY_WEB_PORT);
	buf_addf(b, "},\"origin\":{\"name\":\"PS Export Bridge\",\"sw\":\"%s\",\"url\":\"https://github.com/corgan2222/ps-export-bridge\"}}",
	         version);
}

bool discovery_message(int index, const char* id, const readings* r, bool power_actions, const char* version, char* topic,
                       size_t topic_cap, Buf* b)
{
	if (index < 0 || index >= ENTITY_COUNT) return false;
	const entity* e = &ENTITIES[index];
	snprintf(topic, topic_cap, DISCOVERY_PREFIX "/%s/ps5_%s/%s/config", e->component, id, e->object);
	if (e->power && !power_actions) return true; /* an empty retained config removes the entity */
	if (!g_trophies && trophy_entity(e->object)) return true;
	if (strncmp(e->object, "gta6_", 5) == 0 && !gta6_entity_on(e->object + 5)) return true;
	/* default_entity_id: object_id is ignored since Home Assistant 2026.4. */
	buf_addf(b, "{\"name\":\"%s\",\"unique_id\":\"ps5_%s_%s\",\"default_entity_id\":\"%s.ps5_%s\",", e->name, id, e->object,
	         e->component, e->object);
	const bool image = strcmp(e->component, "image") == 0;
	const char* own = strcmp(e->object, "last_trophy") == 0      ? "last_trophy"
	                  : strcmp(e->object, "trophy_progress") == 0 ? "game_trophies"
	                  : strcmp(e->object, "trophy_games") == 0    ? "trophy_games"
	                                                              : NULL;
	if (own)
		buf_addf(b, "\"state_topic\":\"ps5/%s/%s\",\"json_attributes_topic\":\"ps5/%s/%s\",", id, own, id, own);
	else if (strcmp(e->component, "sensor") == 0 || strcmp(e->component, "binary_sensor") == 0) {
		buf_addf(b, "\"state_topic\":\"ps5/%s/state\",", id);
		/* A drive's free space carries the drive's size as the attribute "total", in GB; null without the drive. */
		if (strncmp(e->object, "free_", 5) == 0)
			buf_addf(b, "\"json_attributes_topic\":\"ps5/%s/state\","
			            "\"json_attributes_template\":\"{{ {'total': value_json.size_%s} | tojson }}\",", id, e->object + 5);
	}
	else if (strcmp(e->component, "event") == 0)
		buf_addf(b, "\"state_topic\":\"ps5/%s/event/%s\",", id, e->object);
	else if (image)
		buf_addf(b, "\"image_topic\":\"ps5/%s/%s\",", id, e->object);
	else
		buf_addf(b, "\"command_topic\":\"ps5/%s/command/%s\",", id, e->object);
	if (e->keeps_value) {
		buf_addf(b, "%s,", e->members);
	} else {
		buf_addf(b, "\"availability\":[{\"topic\":\"ps5/%s/availability\"}", id);
		buf_addf(b, "],\"availability_mode\":\"all\",%s,", e->members);
	}
	add_device(b, id, r, version);
	return true;
}

void discovery_payload_topic(const char* object, int kind, const char* id, char* topic, size_t topic_cap)
{
	snprintf(topic, topic_cap, DISCOVERY_PREFIX "/%s/ps5_%s/%s%s/config", kind == DISCOVERY_PAYLOAD_STATUS ? "binary_sensor" : "button",
	         id, kind == DISCOVERY_PAYLOAD_STATUS ? "" : "start_", object);
}

bool discovery_payload_message(const chain_payload* p, int kind, const char* id, const readings* r, const char* version,
                               char* topic, size_t topic_cap, Buf* b)
{
	if (kind == DISCOVERY_PAYLOAD_START && !p->can_start) return false;
	discovery_payload_topic(p->object, kind, id, topic, topic_cap);
	const char* prefix = kind == DISCOVERY_PAYLOAD_STATUS ? "" : "start_";
	buf_addf(b, "{\"name\":\"%s", kind == DISCOVERY_PAYLOAD_STATUS ? "" : "Start ");
	add_text(b, p->name, false);
	buf_addf(b, "\",\"unique_id\":\"ps5_%s_%s%s\",\"default_entity_id\":\"%s.ps5_%s%s\",", id, prefix, p->object,
	         kind == DISCOVERY_PAYLOAD_STATUS ? "binary_sensor" : "button", prefix, p->object);
	if (kind == DISCOVERY_PAYLOAD_STATUS) {
		/* null (the process table unread, or no process matches the name) shows as Unknown. */
		buf_addf(b, "\"state_topic\":\"ps5/%s/payloads\",\"device_class\":\"running\",\"entity_category\":\"diagnostic\","
		            "\"payload_on\":true,\"payload_off\":false,\"value_template\":\"{{ value_json.%s }}\",",
		         id, p->object);
	} else {
		buf_addf(b, "\"command_topic\":\"ps5/%s/command/start/%s\",\"payload_press\":\"PRESS\",\"icon\":\"mdi:play-circle\","
		            "\"entity_category\":\"config\",",
		         id, p->object);
	}
	buf_addf(b, "\"availability\":[{\"topic\":\"ps5/%s/availability\"}],", id);
	add_device(b, id, r, version);
	return true;
}

void discovery_payload_state(const chain_payload* payloads, const int* running, int count, Buf* b)
{
	buf_addf(b, "{");
	for (int i = 0; i < count; i++)
		buf_addf(b, "%s\"%s\":%s", i ? "," : "", payloads[i].object,
		         running[i] < 0 ? "null" : running[i] ? "true" : "false");
	buf_addf(b, "}");
}

void discovery_detail_topic(const char* object, const char* id, char* topic, size_t topic_cap)
{
	snprintf(topic, topic_cap, DISCOVERY_PREFIX "/sensor/ps5_%s/%s/config", id, object);
}

bool discovery_detail_message(const detail* d, const char* id, const readings* r, const char* version, char* topic,
                              size_t topic_cap, Buf* b)
{
	static const char* const MEMBERS[] = {
		[DETAIL_TEMPERATURE] = "\"device_class\":\"temperature\",\"unit_of_measurement\":\"\xC2\xB0" "C\",\"state_class\":\"measurement\"",
		[DETAIL_LOAD] = "\"unit_of_measurement\":\"%\",\"state_class\":\"measurement\",\"icon\":\"mdi:cpu-64-bit\"",
		[DETAIL_POWER] = "\"device_class\":\"power\",\"unit_of_measurement\":\"W\",\"state_class\":\"measurement\"",
		[DETAIL_DATA] = "\"device_class\":\"data_size\",\"unit_of_measurement\":\"MB\",\"suggested_display_precision\":0,"
		                "\"state_class\":\"measurement\"",
		[DETAIL_COUNT] = "\"state_class\":\"measurement\",\"icon\":\"mdi:format-list-numbered\"",
	};
	if ((int)d->kind < 0 || d->kind > DETAIL_COUNT || !d->object[0]) return false;
	discovery_detail_topic(d->object, id, topic, topic_cap);
	buf_addf(b, "{\"name\":\"");
	add_text(b, d->name, false);
	buf_addf(b, "\",\"unique_id\":\"ps5_%s_%s\",\"default_entity_id\":\"sensor.ps5_%s\",\"state_topic\":\"ps5/%s/details\","
	            "\"value_template\":\"{{ value_json.%s }}\",\"entity_category\":\"diagnostic\",%s,"
	            "\"availability\":[{\"topic\":\"ps5/%s/availability\"}],",
	         id, d->object, d->object, id, d->object, MEMBERS[d->kind], id);
	add_device(b, id, r, version);
	return true;
}

void discovery_last_trophy(const notification_row* t, int total, Buf* b)
{
	static const char* const GRADES[][2] = {
		{ "Bronze", "bronze" }, { "Silver", "silver" }, { "Gold", "gold" }, { "Platinum", "platinum" },
	};
	const char* grade = "";
	for (size_t i = 0; i < sizeof(GRADES) / sizeof(GRADES[0]); i++)
		if (strcmp(t->grade, GRADES[i][0]) == 0) grade = GRADES[i][1];
	const struct {
		const char* key;
		const char* text;
	} members[] = {
		{ "trophy", t->trophy_name }, { "grade", grade },           { "description", t->description },
		{ "game", t->set_name },      { "progress", t->progress }, { "trophy_id", t->trophy_id },
		{ "trophy_set", t->np_comm_id },
	};
	buf_addf(b, "{");
	for (size_t i = 0; i < sizeof(members) / sizeof(members[0]); i++) {
		buf_addf(b, "%s\"%s\":\"", i ? "," : "", members[i].key);
		add_text(b, members[i].text, false);
		buf_addf(b, "\"");
	}
	/* When it was earned, as the notification's update time (UTC). */
	time_t seconds = (time_t)(t->updated_ms / 1000);
	struct tm utc;
	char when[32] = "";
	if (t->updated_ms > 0 && gmtime_r(&seconds, &utc)) strftime(when, sizeof(when), "%Y-%m-%dT%H:%M:%SZ", &utc);
	buf_addf(b, ",\"earned\":\"%s\"", when);
	/* How many of the set are earned, by grade, and how many it has; left out when unknown. */
	static const char* const COUNTS[] = { "bronze", "silver", "gold", "platinum" };
	int earned = 0;
	bool known = true;
	for (int i = 0; i < 4; i++) {
		if (t->unlocked[i] < 0) {
			known = false;
			continue;
		}
		buf_addf(b, ",\"earned_%s\":%d", COUNTS[i], t->unlocked[i]);
		earned += t->unlocked[i];
	}
	if (known) buf_addf(b, ",\"earned_total\":%d", earned);
	if (total > 0) buf_addf(b, ",\"trophies\":%d", total);
	buf_addf(b, "}");
}

void discovery_game_trophies(const trophy_game* g, bool running, Buf* b)
{
	if (!g) {
		buf_addf(b, "{\"progress\":null}");
		return;
	}
	static const char* const GRADES[5] = { "", "platinum", "gold", "silver", "bronze" };
	const trophy_summary* t = &g->s;
	buf_addf(b, "{\"progress\":%d,\"earned\":%d,\"trophies\":%d", t->progress, t->earned, t->total);
	for (int k = 1; k <= 4; k++) buf_addf(b, ",\"earned_%s\":%d,\"%s\":%d", GRADES[k], t->earned_grade[k], GRADES[k], t->grade[k]);
	buf_addf(b, ",\"trophy_set\":\"");
	add_text(b, g->set, false);
	buf_addf(b, "\",\"game\":\"");
	add_text(b, g->name, false);
	buf_addf(b, "\",\"running\":%s", running ? "true" : "false");
	if (t->last_unix > 0) {
		buf_addf(b, ",\"last_trophy\":\"");
		add_text(b, g->last_trophy, false);
		buf_addf(b, "\",\"last_description\":\"");
		add_text(b, g->last_detail, false);
		if (g->last_trophy_en[0]) {
			buf_addf(b, "\",\"last_trophy_en\":\"");
			add_text(b, g->last_trophy_en, false);
			buf_addf(b, "\",\"last_description_en\":\"");
			add_text(b, g->last_detail_en, false);
		}
		buf_addf(b, "\",\"last_grade\":\"%s\"", t->last_grade >= 1 && t->last_grade <= 4 ? GRADES[t->last_grade] : "");
		time_t seconds = (time_t)t->last_unix;
		struct tm utc;
		char when[32];
		if (gmtime_r(&seconds, &utc) && strftime(when, sizeof(when), "%Y-%m-%dT%H:%M:%SZ", &utc))
			buf_addf(b, ",\"last_earned\":\"%s\",\"last_trophy_id\":%d", when, t->last_id);
	}
	buf_addf(b, "}");
}

/* NPWR46385_00 -> npwr46385_00, for object and entity ids. */
static void lower_set(const char* set, char* out, size_t cap)
{
	size_t j = 0;
	for (; set[j] && j + 1 < cap; j++) out[j] = set[j] >= 'A' && set[j] <= 'Z' ? (char)(set[j] + 32) : set[j];
	out[j] = 0;
}

static void add_utc(Buf* b, const char* key, long long unix)
{
	time_t seconds = (time_t)unix;
	struct tm utc;
	char when[32];
	if (unix > 0 && gmtime_r(&seconds, &utc) && strftime(when, sizeof(when), "%Y-%m-%dT%H:%M:%SZ", &utc))
		buf_addf(b, ",\"%s\":\"%s\"", key, when);
}

void discovery_clean_title(const char* in, char* out, size_t cap)
{
	static const char* const MARKS[] = { "\xe2\x84\xa2", "\xc2\xae", "\xc2\xa9" }; /* trade mark, registered, copyright */
	size_t j = 0;
	if (cap == 0) return;
	while (*in && j + 1 < cap) {
		bool mark = false;
		for (size_t m = 0; m < sizeof(MARKS) / sizeof(MARKS[0]) && !mark; m++)
			if (strncmp(in, MARKS[m], strlen(MARKS[m])) == 0) in += strlen(MARKS[m]), mark = true;
		if (mark) continue;
		if (*in == ' ' && (j == 0 || out[j - 1] == ' ')) {
			in++;
			continue;
		}
		out[j++] = *in++;
	}
	while (j > 0 && out[j - 1] == ' ') j--;
	out[j] = 0;
	/* A name from a trophy set's metadata can carry the set's own suffix (FIFA 23-Trophäen). */
	static const char* const SUFFIXES[] = { "-Troph\xc3\xa4" "en", " Troph\xc3\xa4" "en", " Trophies", "-Trophies" };
	for (size_t s = 0; s < sizeof(SUFFIXES) / sizeof(SUFFIXES[0]); s++) {
		const size_t n = strlen(SUFFIXES[s]);
		if (j > n && strcmp(out + j - n, SUFFIXES[s]) == 0) out[j -= n] = 0;
	}
	/* Word by word: a word of more than three letters in capitals gets one capital (DAYS -> Days); shorter ones
	   are mostly abbreviations (EA, UFC) and stay, as do words in mixed or small letters (of, Ragnarök) and roman
	   numerals (VI, VIII). Short words that are no abbreviations are listed in WORDS and change too (CUT -> Cut).
	   ponytail: a fixed list; add a word when a title shows it in capitals. */
	static const char* const WORDS[] = { "A", "AN", "OF", "TO", "IN", "ON", "AT", "BY", "THE", "AND", "FOR", "CUT", "WAR",
		                                 "DAY", "NEW", "ONE", "TWO", "SIX", "TEN", "AGE", "RED", "SKY", "SEA", "MAN", "BOY",
		                                 "GOD", "OLD", "BIG", "END", "OUT", "WAY", "ART", "AIR", "ICE", "SUN" };
	for (char* w = out; *w;) {
		char* end = w;
		while (*end && *end != ' ') end++;
		bool roman = true, capitals = true;
		int letters = 0;
		char word[4] = "";
		for (char* c = w; c < end; c++) {
			if ((*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z')) {
				if (letters < 3) word[letters] = *c, word[letters + 1] = 0;
				letters++, roman &= strchr("IVX", *c) != NULL;
			}
			if ((*c >= 'a' && *c <= 'z') || (unsigned char)*c >= 0x80) capitals = false;
		}
		bool listed = false;
		for (size_t k = 0; k < sizeof(WORDS) / sizeof(WORDS[0]) && letters <= 3 && !listed; k++) listed = strcmp(word, WORDS[k]) == 0;
		if (capitals && (letters > 3 || listed) && !(roman && letters <= 4 && !listed)) {
			bool first = true;
			for (char* c = w; c < end; c++) {
				if (*c >= 'A' && *c <= 'Z' && !first) *c = (char)(*c + 32);
				if (*c >= 'A' && *c <= 'Z') first = false;
			}
		}
		w = *end ? end + 1 : end;
	}
}

void discovery_game_key(const char* title_id, const char* set, char* out, size_t cap)
{
	lower_set(title_id && title_id[0] ? title_id : set, out, cap);
}

const char* discovery_platform(const char* title_id)
{
	return strncmp(title_id, "PPSA", 4) == 0 ? "PS5" : strncmp(title_id, "CUSA", 4) == 0 ? "PS4" : "";
}

/* A game's platform: by its title ID; without one, a game with a trophy set is a PS5 game, because the console
   keeps PS5 sets in the trophy data read here (20 of 20 sets the network also knew were PS5 sets, 2026-12-06). */
static const char* game_platform(const trophy_game* g)
{
	const char* by_title = discovery_platform(g->title_id);
	return g->platform[0] ? g->platform : by_title[0] ? by_title : g->set[0] ? "PS5" : "";
}

void discovery_trophy_list(const trophy_game* g, const trophy_entry* list, int count, const char* meta, size_t meta_len,
                           const char* meta_en, size_t meta_en_len, Buf* b)
{
	static const char* const GRADE[5] = { "", "platinum", "gold", "silver", "bronze" };
	const struct {
		const char* json;
		size_t len;
		const char* name;
		const char* detail;
	} texts[] = { { meta, meta_len, "name", "description" }, { meta_en, meta_en_len, "name_en", "description_en" } };
	buf_addf(b, "{\"set\":\"%s\"", g->set);
	if (g->title_id[0]) buf_addf(b, ",\"title_id\":\"%s\"", g->title_id);
	buf_addf(b, ",\"platform\":\"%s\",\"trophies\":[", game_platform(g));
	for (int i = 0; i < count; i++) {
		buf_addf(b, "%s{\"id\":%d,\"grade\":\"%s\",\"earned\":%s", i ? "," : "", list[i].id,
		         list[i].grade >= 1 && list[i].grade <= 4 ? GRADE[list[i].grade] : "", list[i].earned ? "true" : "false");
		if (list[i].earned) add_utc(b, "earned_at", list[i].when);
		for (size_t t = 0; t < sizeof(texts) / sizeof(texts[0]); t++) {
			char name[96] = "", detail[192] = "";
			if (!texts[t].json || !trophies_meta_trophy(texts[t].json, texts[t].len, list[i].id, name, sizeof(name), detail, sizeof(detail)))
				continue;
			buf_addf(b, ",\"%s\":\"", texts[t].name);
			add_text(b, name, false);
			buf_addf(b, "\",\"%s\":\"", texts[t].detail);
			add_text(b, detail, false);
			buf_addf(b, "\"");
		}
		buf_addf(b, "}");
	}
	buf_addf(b, "]}");
}

void discovery_trophy_game(const trophy_game* g, bool full, Buf* b)
{
	char key[16], name[sizeof(g->name)];
	discovery_game_key(g->title_id, g->set, key, sizeof(key));
	discovery_clean_title(g->name, name, sizeof(name));
	buf_addf(b, "{\"name\":\"");
	add_text(b, name, false);
	buf_addf(b, "\"");
	if (g->title_id[0]) buf_addf(b, ",\"title_id\":\"%s\"", g->title_id);
	if (game_platform(g)[0]) buf_addf(b, ",\"platform\":\"%s\"", game_platform(g));
	buf_addf(b, ",\"entity\":\"image.ps5_game_%s\"", key);
	if (g->sessions > 0 || g->played_s > 0) {
		buf_addf(b, ",\"played_hours\":%.1f,\"sessions\":%d", g->played_s / 3600, g->sessions);
		add_utc(b, "last_played", g->last_played);
	}
	if (g->psn_sessions > 0 || g->psn_played_s > 0)
		buf_addf(b, ",\"account_played_hours\":%.1f,\"account_sessions\":%d", g->psn_played_s / 3600, g->psn_sessions);
	if (g->psn_last[0]) {
		buf_addf(b, ",\"account_last_played\":\"");
		add_text(b, g->psn_last, false);
		buf_addf(b, "\"");
	}
	if (g->icon_url[0]) {
		buf_addf(b, ",\"icon_url\":\"");
		add_text(b, g->icon_url, false);
		buf_addf(b, "\"");
	}
	if (g->psn_trophies > 0)
		buf_addf(b, ",\"psn_progress\":%d,\"psn_earned\":%d,\"psn_trophies\":%d", g->psn_progress, g->psn_earned, g->psn_trophies);
	if (!g->set[0]) {
		buf_addf(b, "}");
		return;
	}
	buf_addf(b, ",\"progress\":%d,\"earned\":%d,\"trophies\":%d,\"platinum_earned\":%s", g->s.progress, g->s.earned,
	         g->s.total, g->s.earned_grade[1] > 0 ? "true" : "false");
	add_utc(b, "last_earned", g->s.last_unix);
	if (g->last_trophy[0]) {
		buf_addf(b, ",\"last_trophy\":\"");
		add_text(b, g->last_trophy, false);
		buf_addf(b, "\"");
	}
	buf_addf(b, ",\"set\":\"%s\"", g->set);
	if (full) {
		/* For the web page: the English name and the newest trophy's id (its icon is /api/trophy-icon/<set>/<id>). */
		if (g->last_trophy_en[0]) {
			buf_addf(b, ",\"last_trophy_en\":\"");
			add_text(b, g->last_trophy_en, false);
			buf_addf(b, "\"");
		}
		if (g->s.last_id >= 0 && g->s.earned > 0) {
			static const char* const GRADE[5] = { "", "platinum", "gold", "silver", "bronze" };
			buf_addf(b, ",\"last_id\":%d,\"last_grade\":\"%s\",\"last_description\":\"", g->s.last_id,
			         g->s.last_grade >= 1 && g->s.last_grade <= 4 ? GRADE[g->s.last_grade] : "");
			add_text(b, g->last_detail, false);
			buf_addf(b, "\",\"last_description_en\":\"");
			add_text(b, g->last_detail_en, false);
			buf_addf(b, "\"");
		}
		static const char* const GRADES[5] = { "", "platinum", "gold", "silver", "bronze" };
		for (int k = 1; k <= 4; k++)
			buf_addf(b, ",\"earned_%s\":%d,\"%s\":%d", GRADES[k], g->s.earned_grade[k], GRADES[k], g->s.grade[k]);
		add_utc(b, "changed", g->changed);
	}
	buf_addf(b, "}");
}

/* ---- trophy games and the trophy history: retained images that stay when the console is off ---- */


void discovery_game_topics(const char* key, const char* id, char* config_topic, size_t config_cap, char* base,
                           size_t base_cap)
{
	snprintf(config_topic, config_cap, DISCOVERY_PREFIX "/image/ps5_%s/game_%s/config", id, key);
	snprintf(base, base_cap, "ps5/%s/game/%s", id, key);
}

/* An image entity without availability: Home Assistant keeps showing it while the console is off. */
static void add_image_entity(Buf* b, const char* name, const char* unique, const char* base, const char* id,
                             const readings* r, const char* version)
{
	buf_addf(b, "{\"name\":\"");
	add_text(b, name, false);
	buf_addf(b, "\",\"unique_id\":\"ps5_%s_%s\",\"default_entity_id\":\"image.ps5_%s\",\"image_topic\":\"%s/icon\","
	            "\"json_attributes_topic\":\"%s\",\"content_type\":\"image/jpeg\",",
	         id, unique, unique, base, base);
	add_device(b, id, r, version);
}

bool discovery_game_entity(const trophy_game* g, const char* id, const readings* r, const char* version, char* topic,
                           size_t topic_cap, Buf* b)
{
	char base[96], key[16], unique[32];
	discovery_game_key(g->title_id, g->set, key, sizeof(key));
	discovery_game_topics(key, id, topic, topic_cap, base, sizeof(base));
	char name[112], title[sizeof(g->name)];
	snprintf(unique, sizeof(unique), "game_%s", key);
	discovery_clean_title(g->name, title, sizeof(title));
	snprintf(name, sizeof(name), "Game %s", title); /* the games stand together in Home Assistant's lists */
	add_image_entity(b, name, unique, base, id, r, version);
	return !b->truncated;
}

void discovery_screenshot_topics(const char* id, char* config_topic, size_t config_cap, char* base, size_t base_cap)
{
	snprintf(config_topic, config_cap, DISCOVERY_PREFIX "/image/ps5_%s/screenshot/config", id);
	snprintf(base, base_cap, "ps5/%s/screenshot", id);
}

void discovery_screenshot(const char* id, const readings* r, const char* version, Buf* b)
{
	char base[64];
	snprintf(base, sizeof(base), "ps5/%s/screenshot", id);
	add_image_entity(b, "Latest screenshot", "screenshot", base, id, r, version);
}

void discovery_screenshot_state(const char* path, long long taken, Buf* b)
{
	const char* name = strrchr(path, '/');
	buf_addf(b, "{\"file\":\"");
	add_text(b, name ? name + 1 : path, false);
	buf_addf(b, "\"");
	/* The console sorts its screenshots by game: .../photo/NPXS40087/PPSA38500/1f5/<file> (firmware 12.20). */
	for (const char* p = path; (p = strchr(p, '/')) != NULL; p++)
		if ((strncmp(p + 1, "PPSA", 4) == 0 || strncmp(p + 1, "CUSA", 4) == 0) && strspn(p + 5, "0123456789") == 5 && p[10] == '/') {
			buf_addf(b, ",\"title_id\":\"%.9s\",\"game_entity\":\"image.ps5_game_", p + 1);
			for (int i = 1; i <= 9; i++) buf_addf(b, "%c", p[i] >= 'A' && p[i] <= 'Z' ? p[i] + 32 : p[i]);
			buf_addf(b, "\"");
			break;
		}
	add_utc(b, "taken", taken);
	buf_addf(b, "}");
}

void discovery_account_topics(const char* id, char* config_topic, size_t config_cap, char* state, size_t state_cap)
{
	snprintf(config_topic, config_cap, DISCOVERY_PREFIX "/sensor/ps5_%s/psn_account/config", id);
	snprintf(state, state_cap, "ps5/%s/psn_account", id);
}

void discovery_account(const char* id, const readings* r, const char* version, Buf* b)
{
	buf_addf(b, "{\"name\":\"PSN account\",\"unique_id\":\"ps5_%s_psn_account\",\"default_entity_id\":\"sensor.ps5_psn_account\","
	            "\"state_topic\":\"ps5/%s/psn_account\",\"value_template\":\"{{ value_json.level }}\","
	            "\"json_attributes_topic\":\"ps5/%s/psn_account\",\"icon\":\"mdi:sony-playstation\",",
	         id, id, id);
	add_device(b, id, r, version);
}

void discovery_trophy_sensor_topics(const char* key, const char* id, char* config_topic, size_t config_cap, char* state,
                                    size_t state_cap)
{
	snprintf(config_topic, config_cap, DISCOVERY_PREFIX "/sensor/ps5_%s/game_%s_trophies/config", id, key);
	snprintf(state, state_cap, "ps5/%s/game/%s/trophies", id, key);
}

void discovery_trophy_sensor_state(const trophy_game* g, const trophy_entry* list, int count, const char* meta,
                                   size_t meta_len, const psn_trophy* psn, int psn_count, Buf* b)
{
	static const char* const GRADE[5] = { "", "platinum", "gold", "silver", "bronze" };
	/* The icons of a set lie in one folder: its address once, the file names per trophy. */
	char icon_base[160] = "";
	for (int k = 0; k < psn_count && !icon_base[0]; k++) {
		const char* slash = strrchr(psn[k].icon, '/');
		if (slash && (size_t)(slash - psn[k].icon) + 2 < sizeof(icon_base)) snprintf(icon_base, sizeof(icon_base), "%.*s", (int)(slash - psn[k].icon) + 1, psn[k].icon);
	}
	const size_t base_len = strlen(icon_base);
	int earned = 0;
	const size_t head = buf_mark(b);
	for (int pass = 0; pass < 2; pass++) {
		/* Twice: the count of earned trophies stands in front, and is known after the list. */
		buf_rewind(b, head);
		buf_addf(b, "{\"earned\":%d,\"total\":%d,\"set\":\"%s\",\"icon_base\":\"", earned, count, g->set);
		add_text(b, icon_base, false);
		buf_addf(b, "\",\"trophies\":[");
		earned = 0;
		for (int i = 0; i < count; i++) {
			const psn_trophy* p = NULL;
			for (int k = 0; k < psn_count && !p; k++)
				if (psn[k].id == list[i].id) p = &psn[k];
			char name[128] = "", detail[320] = "";
			if (!meta || !trophies_meta_trophy(meta, meta_len, list[i].id, name, sizeof(name), detail, sizeof(detail))) {
				snprintf(name, sizeof(name), "%s", p ? p->name : "");
				snprintf(detail, sizeof(detail), "%s", p ? p->detail : "");
			}
			const bool has = list[i].earned || (p && p->earned);
			earned += has;
			buf_addf(b, "%s{\"id\":%d,\"grade\":\"%s\",\"earned\":%s,\"name\":\"", i ? "," : "", list[i].id,
			         list[i].grade >= 1 && list[i].grade <= 4 ? GRADE[list[i].grade] : "", has ? "true" : "false");
			add_text(b, name, false);
			buf_addf(b, "\",\"description\":\"");
			add_text(b, detail, false);
			buf_addf(b, "\"");
			if (list[i].earned) add_utc(b, "earned_at", list[i].when);
			else if (p && p->earned && p->earned_at[0]) {
				buf_addf(b, ",\"earned_at\":\"");
				add_text(b, p->earned_at, false);
				buf_addf(b, "\"");
			}
			if (p && p->rate[0] && strspn(p->rate, "0123456789.") == strlen(p->rate)) buf_addf(b, ",\"rate\":%s", p->rate);
			if (p && p->icon[0]) {
				buf_addf(b, ",\"icon\":\"");
				add_text(b, base_len && strncmp(p->icon, icon_base, base_len) == 0 ? p->icon + base_len : p->icon, false);
				buf_addf(b, "\"");
			}
			buf_addf(b, "}");
		}
		buf_addf(b, "]}");
	}
}

bool discovery_history_entity(int slot, const char* id, const readings* r, const char* version, char* topic,
                              size_t topic_cap, Buf* b)
{
	char base[64], unique[32], name[32];
	snprintf(topic, topic_cap, DISCOVERY_PREFIX "/image/ps5_%s/trophy_history_%d/config", id, slot);
	snprintf(base, sizeof(base), "ps5/%s/trophy_history/%d", id, slot);
	snprintf(unique, sizeof(unique), "trophy_history_%d", slot);
	snprintf(name, sizeof(name), "Trophy history %d", slot);
	add_image_entity(b, name, unique, base, id, r, version);
	return !b->truncated;
}

void discovery_history_item(const trophy_history_item* h, Buf* b)
{
	if (!h) {
		buf_addf(b, "{\"trophy\":null}");
		return;
	}
	static const char* const GRADES[5] = { "", "platinum", "gold", "silver", "bronze" };
	char key[16];
	discovery_game_key(h->title_id, h->set, key, sizeof(key));
	buf_addf(b, "{\"trophy\":\"");
	add_text(b, h->name, false);
	buf_addf(b, "\",\"description\":\"");
	add_text(b, h->detail, false);
	char game[sizeof(h->game)];
	discovery_clean_title(h->game, game, sizeof(game));
	buf_addf(b, "\",\"grade\":\"%s\",\"game\":\"", h->grade >= 1 && h->grade <= 4 ? GRADES[h->grade] : "");
	add_text(b, game, false);
	buf_addf(b, "\",\"trophy_set\":\"%s\",\"trophy_id\":%d,\"game_entity\":\"image.ps5_game_%s\"", h->set, h->id, key);
	add_utc(b, "earned", h->when);
	buf_addf(b, "}");
}

void discovery_details_state(const detail* details, int count, Buf* b)
{
	buf_addf(b, "{");
	for (int i = 0; i < count; i++)
		buf_addf(b, "%s\"%s\":%.*f", i ? "," : "", details[i].object, details[i].kind == DETAIL_COUNT ? 0 : 1, details[i].value);
	buf_addf(b, "}");
}

/* An option of the game select: "Name (TITLEID)". */
static void add_game_option(Buf* b, const game_entry* g)
{
	buf_addf(b, "\"");
	add_text(b, g->name, false);
	buf_addf(b, " (%s)\"", g->title_id);
}

bool discovery_games_message(const game_entry* games, int count, const char* id, const readings* r, const char* version,
                             char* topic, size_t topic_cap, Buf* b)
{
	snprintf(topic, topic_cap, DISCOVERY_PREFIX "/select/ps5_%s/game_select/config", id);
	if (count <= 0) return true; /* no titles: an empty retained config removes the select */
	buf_addf(b, "{\"name\":\"Game to start\",\"unique_id\":\"ps5_%s_game_select\",\"default_entity_id\":\"select.ps5_game_select\","
	            "\"command_topic\":\"ps5/%s/command/game_select\",\"optimistic\":true,\"icon\":\"mdi:gamepad-square\",\"options\":[",
	         id, id);
	for (int i = 0; i < count; i++) {
		if (i) buf_addf(b, ",");
		add_game_option(b, &games[i]);
	}
	buf_addf(b, "],\"availability\":[{\"topic\":\"ps5/%s/availability\"}],", id);
	add_device(b, id, r, version);
	return true;
}

bool discovery_game_from_option(const char* option, char* title_id, size_t cap)
{
	size_t n = strlen(option);
	if (n < 4 || option[n - 1] != ')') return false;
	const char* open = strrchr(option, '(');
	if (!open) return false;
	size_t len = (size_t)(option + n - 1 - (open + 1));
	if (len < 4 || len >= cap) return false;
	for (size_t i = 0; i < len; i++) {
		char c = open[1 + i];
		if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return false;
	}
	memcpy(title_id, open + 1, len);
	title_id[len] = 0;
	return true;
}

static void add_reading(Buf* b, const char* key, const reading* r, int decimals)
{
	if (r->have) buf_addf(b, "\"%s\":%.*f,", key, decimals, r->value);
	else buf_addf(b, "\"%s\":null,", key);
}

void discovery_state(const readings* r, Buf* b)
{
	buf_addf(b, "{");
	add_reading(b, "temperature", &r->temperature, 0);
	add_reading(b, "temp_cpu", &r->temp_cpu, 0);
	add_reading(b, "temp_soc_max", &r->temp_soc_max, 0);
	add_reading(b, "temp_soc_avg", &r->temp_soc_avg, 1);
	add_reading(b, "cpu_frequency", &r->cpu_frequency, 0);
	add_reading(b, "power", &r->power, 1);
	add_reading(b, "gpu_power", &r->gpu_power, 1);
	add_reading(b, "fan", &r->fan, 0);
	add_reading(b, "cpu_load", &r->cpu_load, 0);
	add_reading(b, "gpu_clock", &r->gpu_clock, 0);
	add_reading(b, "fps", &r->fps, 0);
	add_reading(b, "uptime", &r->uptime, 0);
	reading run = r->play_run, played = r->play_today, total = r->play_total; /* minutes and hours */
	run.value /= 60;
	played.value /= 60;
	total.value /= 3600;
	add_reading(b, "play_run", &run, 1);
	add_reading(b, "play_today", &played, 1);
	add_reading(b, "play_total", &total, 2);
	const struct {
		const char* key;
		const reading* bytes;
	} drives[] = { { "free_space", &r->free_space }, { "free_ext", &r->free_ext }, { "free_usb", &r->free_usb },
		       { "size_space", &r->size_space }, { "size_ext", &r->size_ext }, { "size_usb", &r->size_usb } };
	for (size_t i = 0; i < sizeof(drives) / sizeof(drives[0]); i++) {
		reading gigabytes = *drives[i].bytes;
		gigabytes.value /= 1e9;
		add_reading(b, drives[i].key, &gigabytes, 1);
	}
	/* The game: its name when ShadowMountPlus knows it, else the title ID; null when none runs. */
	if (r->game_running && r->game_id[0]) {
		buf_addf(b, "\"game\":\"");
		add_text(b, r->game_name[0] ? r->game_name : r->game_id, true);
		buf_addf(b, "\",\"game_id\":\"");
		add_text(b, r->game_id, true);
		buf_addf(b, "\",");
	} else {
		buf_addf(b, "\"game\":null,\"game_id\":null,");
	}
	if (measure_on(M_GTA6)) {
		/* GTA VI's completion: the last values read, and the state says how fresh they are (ok, saved, loading,
		   unknown version); null until the first read. */
		if (r->gta6_state[0]) {
			buf_addf(b, "\"gta6_state\":\"");
			add_text(b, r->gta6_state, true);
			buf_addf(b, "\",");
		} else {
			buf_addf(b, "\"gta6_state\":null,");
		}
		const struct {
			const char* key;
			const reading* value;
			int decimals;
		} gta6[] = { { "gta6_overall", &r->gta6_overall, 2 },        { "gta6_story", &r->gta6_story, 2 },
			     { "gta6_optional_tasks", &r->gta6_optional_tasks, 0 }, { "gta6_gang_operations", &r->gta6_gang_operations, 0 },
			     { "gta6_robberies", &r->gta6_robberies, 2 },     { "gta6_activities", &r->gta6_activities, 2 },
			     { "gta6_discovery", &r->gta6_discovery, 2 },     { "gta6_vehicles", &r->gta6_vehicles, 0 },
			     { "gta6_weapons", &r->gta6_weapons, 0 },         { "gta6_animals", &r->gta6_animals, 0 },
			     { "gta6_play_time", &r->gta6_play_time, 1 },     { "gta6_money_earned", &r->gta6_money, 0 } };
		for (size_t i = 0; i < sizeof(gta6) / sizeof(gta6[0]); i++) add_reading(b, gta6[i].key, gta6[i].value, gta6[i].decimals);
		const unsigned groups = gta6_groups();
		for (int i = 0; i < GTA6_DETAILS; i++) {
			if (!(GTA6_DETAIL[i].group & groups)) continue;
			char key[48];
			snprintf(key, sizeof(key), "gta6_%s", GTA6_DETAIL[i].name);
			add_reading(b, key, &r->gta6_detail[i], GTA6_DETAIL[i].total ? 0 : 2);
		}
	}
	/* Whether GTA VI is installed, whatever is switched on: the page shows its measurements only then. */
	buf_addf(b, "\"gta6_installed\":%s,", r->gta6_installed ? "true" : "false");
	if (r->address[0]) buf_addf(b, "\"ip_address\":\"%s\",", r->address);
	else buf_addf(b, "\"ip_address\":null,");
	buf_addf(b, "\"game_running\":%s,\"exporter\":%s}", r->game_running ? "true" : "false",
	         r->exporter ? "true" : "false");
}

/* Valid UTF-8 without control characters other than newline. */
static bool valid_text(const unsigned char* s, size_t len)
{
	for (size_t i = 0; i < len;) {
		unsigned char c = s[i];
		if (c < 0x80) {
			if ((c < 32 && c != '\n') || c == 127) return false;
			i++;
			continue;
		}
		size_t n = (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 0;
		if (n == 0 || i + n > len) return false;
		for (size_t k = 1; k < n; k++)
			if ((s[i + k] & 0xc0) != 0x80) return false;
		i += n;
	}
	return true;
}

/* A JSON string member's text with the common escapes decoded (\\" \\\\ \\n \\/; \\u is refused), validated. */
static bool take_text(const json_node* n, char* out, size_t cap)
{
	if (n->type != JSON_STRING) return false;
	size_t j = 0;
	for (size_t i = 0; i < n->length; i++) {
		char c = n->text[i];
		if (c == '\\') {
			if (++i >= n->length) return false;
			char e = n->text[i];
			c = e == 'n' ? '\n' : (e == '"' || e == '\\' || e == '/') ? e : 0;
			if (c == 0) return false;
		}
		if (j + 1 >= cap) return false;
		out[j++] = c;
	}
	out[j] = 0;
	return valid_text((const unsigned char*)out, j);
}

command discovery_command(const char* id, const char* topic, size_t topic_len, const unsigned char* payload,
                          size_t payload_len)
{
	command c;
	memset(&c, 0, sizeof(c));
	char prefix[64];
	int n = snprintf(prefix, sizeof(prefix), "ps5/%s/command/", id);
	if (n <= 0 || (size_t)n >= topic_len || strncmp(topic, prefix, (size_t)n) != 0) return c;
	const char* action = topic + n;
	size_t action_len = topic_len - (size_t)n;
#define ACTION(text) (action_len == strlen(text) && strncmp(action, text, action_len) == 0)
	if (ACTION("notify")) {
		/* {"title": ..., "message": ..., "image": "http://..."} through mqtt.publish, or plain text (the notify
		   entity). */
		if (payload_len > 0 && payload[0] == '{') {
			static json_document doc;
			if (!json_parse(&doc, (const char*)payload, payload_len) || doc.nodes[0].type != JSON_OBJECT) return c;
			const json_node* message = json_member(&doc, &doc.nodes[0], "message");
			const json_node* title = json_member(&doc, &doc.nodes[0], "title");
			if (message == NULL || !take_text(message, c.text, sizeof(c.text))) return c;
			if (title != NULL && title->type == JSON_STRING && !take_text(title, c.title, sizeof(c.title))) return c;
			const json_node* image = json_member(&doc, &doc.nodes[0], "image");
			if (image != NULL && image->type == JSON_STRING &&
			    (!take_text(image, c.image, sizeof(c.image)) || strncmp(c.image, "http://", 7) != 0))
				return c;
			const json_node* fit = json_member(&doc, &doc.nodes[0], "image_fit");
			/* The middle square fills the icon and looked better on the TV than a border; "contain" keeps all of it. */
			c.image_cover = !(fit != NULL && fit->type == JSON_STRING && fit->length == 7 && memcmp(fit->text, "contain", 7) == 0);
		} else {
			if (payload_len == 0 || payload_len >= sizeof(c.text) || !valid_text(payload, payload_len)) return c;
			memcpy(c.text, payload, payload_len);
			c.text[payload_len] = 0;
		}
		if (c.text[0] == 0) return c;
		c.kind = COMMAND_NOTIFY;
	} else if (ACTION("rest") || ACTION("power_off")) {
		/* Home Assistant's button sends PRESS; anything else is not a press. */
		if (payload_len == 5 && memcmp(payload, "PRESS", 5) == 0) c.kind = ACTION("rest") ? COMMAND_REST : COMMAND_POWER_OFF;
	} else if (ACTION("start_game")) {
		if (payload_len == 5 && memcmp(payload, "PRESS", 5) == 0) c.kind = COMMAND_START_GAME;
	} else if (ACTION("game_select")) {
		/* The chosen option, "Name (TITLEID)": only its title ID is kept. */
		char option[257];
		if (payload_len == 0 || payload_len >= sizeof(option) || !valid_text(payload, payload_len)) return c;
		memcpy(option, payload, payload_len);
		option[payload_len] = 0;
		if (discovery_game_from_option(option, c.text, sizeof(c.text))) c.kind = COMMAND_SELECT_GAME;
	} else if (action_len > 6 && strncmp(action, "start/", 6) == 0) {
		/* start/<object>: a payload of the boot chain; main checks the object against the chain. */
		size_t len = action_len - 6;
		if (len >= sizeof(c.text) || payload_len != 5 || memcmp(payload, "PRESS", 5) != 0) return c;
		for (size_t i = 0; i < len; i++) {
			char ch = action[6 + i];
			if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_')) return c;
		}
		memcpy(c.text, action + 6, len);
		c.text[len] = 0;
		c.kind = COMMAND_START_PAYLOAD;
	}
#undef ACTION
	return c;
}
