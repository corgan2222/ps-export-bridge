/* PS Export Bridge: the PS5 as a device in Home Assistant, over MQTT.
 *
 * Measures the console (collect.c, ps5-exporter's collectors), publishes the values with Home Assistant's MQTT
 * discovery, and carries out what HA sends: a notification on the screen, rest mode, power off, starting a game
 * or a payload. It also sends live events: trophies and downloads from
 * the system's notification database, games started and stopped, ShadowMountPlus storage jobs. The broker is set
 * in config.json, from the web interface on port 9161 or the local API on 127.0.0.1:9160. */
#include <ctype.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdbool.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <ifaddrs.h>
#include <net/if_dl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>

#include "art.h"
#include "buf.h"
#include "chain.h"
#include "config.h"
#include "discovery.h"
#include "events.h"
#include "http.h"
#include "launch.h"
#include "mqtt.h"
#include "notifications.h"
#include "json.h"
#include "playtime.h"
#include "captures.h"
#include "pair.h"
#include "mdns.h"
#include <netinet/in.h>
#include "mediasrv.h"
#include "psn.h"
#include "power.h"
#include "procs.h"
#include "trophies.h"
#include <dirent.h>
#include <fcntl.h>
#include "sources.h"
#include "collect.h"
#include "measure.h"
#include "web_index.h"

#ifndef HA_VERSION
#define HA_VERSION "0.0.0-dev"
#endif
#define API_PORT 9160
/* The web interface (index page, values, MQTT login) on the network. */
#define WEB_PORT DISCOVERY_WEB_PORT

int sceKernelSendNotificationRequest(uint32_t device, void* request, size_t size, int blocking);

struct notification_request {
	uint8_t reserved[45];
	char message[3075];
};

static void notify(const char* text)
{
	static struct notification_request req;
	memset(&req, 0, sizeof(req));
	snprintf(req.message, sizeof(req.message), "%s", text);
	(void)sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}

/* A rich notification: a title, a line under it and an icon, with the system's InteractiveToastTemplateB. Shape
   from the payload SDK's notify sample (LightningMods, GPL-3.0). libSceNotification is opened on first use, so a
   firmware without it falls back to the plain notification instead of stopping the payload at load. */
#define NOTIFICATION_USER_SYSTEM 0xFE

typedef int (*notification_send_fn)(int user_id, bool is_logged, const char* payload);

static void add_json_text(Buf* b, const char* text)
{
	for (size_t i = 0; text[i]; i++) {
		unsigned char c = (unsigned char)text[i];
		if (c == '"' || c == '\\') buf_addf(b, "\\%c", c);
		else if (c == '\n') buf_addf(b, "\\n");
		else if (c >= 32) buf_addf(b, "%c", c);
	}
}

static int send_rich(const char* payload)
{
	static notification_send_fn send;
	static int tried;
	if (!tried) {
		tried = 1;
		void* library = dlopen("libSceNotification.sprx", RTLD_LAZY);
		if (library) send = (notification_send_fn)dlsym(library, "sceNotificationSend");
	}
	return send ? send(NOTIFICATION_USER_SYSTEM, true, payload) : -1;
}

/* The icon, fetched once from the Home Assistant the broker runs on (its own favicon), so the logo is not shipped
   with the payload. It sits next to config.json: the system UI draws the notification and must be able to read
   it, so the folder and the icon are readable by all; config.json, which holds the password, is not (0600). */
#define ICON_PATH CONFIG_DIRECTORY "/home-assistant.png"
/* The same file as the system UI names it: /data is the payload's name for /user/data, and the system UI only
   knows the latter (an icon at /data/... is not shown). */
#define ICON_URL "/user/data/ps-export-bridge/home-assistant.png"
#define HOME_ASSISTANT_WEB_PORT 8123

static void fetch_icon(const char* host)
{
	if (access(ICON_PATH, R_OK) == 0) return;
	mkdir(CONFIG_DIRECTORY, 0755);
	chmod(CONFIG_DIRECTORY, 0755);
	if (http_download(host, HOME_ASSISTANT_WEB_PORT, "/static/icons/favicon-192x192.png", ICON_PATH, 64 * 1024, 5000) == 0)
		chmod(ICON_PATH, 0644);
}

static void notify_rich(const char* title, const char* body, const char* icon)
{
	static char storage[4096];
	Buf b;
	buf_init(&b, storage, sizeof(storage));
	buf_addf(&b, "{\"rawData\":{\"viewTemplateType\":\"InteractiveToastTemplateB\",\"channelType\":\"Downloads\","
	             "\"useCaseId\":\"IDC\",\"toastOverwriteType\":\"No\",\"isImmediate\":true,\"priority\":100,\"viewData\":{");
	if (icon && icon[0]) {
		buf_addf(&b, "\"icon\":{\"type\":\"Url\",\"parameters\":{\"url\":\"");
		add_json_text(&b, icon);
		buf_addf(&b, "\"}},");
	}
	buf_addf(&b, "\"message\":{\"body\":\"");
	add_json_text(&b, title);
	buf_addf(&b, "\"},\"subMessage\":{\"body\":\"");
	add_json_text(&b, body);
	buf_addf(&b, "\"}},\"platformViews\":{\"previewDisabled\":{\"viewData\":{\"message\":{\"body\":\"");
	add_json_text(&b, title);
	buf_addf(&b, "\"}}}}},\"localNotificationId\":\"%ld\"}", (long)time(NULL));
	if (b.truncated || send_rich(storage) != 0) notify(body);
}

/* ---- shared state between the API thread and the MQTT loop ---- */

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static config g_config;
/* Where the console keeps its captures, and its screenshots among them: photo/NPXS40087/<title ID>/<three
   characters>/<date>_<time>_<number>.jpg, each with a .meta and a .dat beside it (seen on firmware 12.20, 2026-12-06). */
#define CAPTURES_ROOT "/user/av_contents"
#define SCREENSHOTS_ROOT "/user/av_contents/photo"
#define SCREENSHOT_WIDTH 1280
#define SCREENSHOT_MAX (24LL << 20) /* a larger file is left alone: decoding it takes several times its size */

#define MEDIA_TOKEN_PATH CONFIG_DIRECTORY "/media.json"
static char g_media_token[40];

/* The token the media server asks for: made once from the console's random source, kept in media.json (0600). */
static void media_token_load(void)
{
	FILE* f = fopen(MEDIA_TOKEN_PATH, "r");
	char text[128] = "";
	if (f) {
		const size_t n = fread(text, 1, sizeof(text) - 1, f);
		text[n] = 0;
		fclose(f);
		const char* at = strstr(text, "\"token\":\"");
		if (at && sscanf(at + 9, "%32[0-9a-f]", g_media_token) == 1 && strlen(g_media_token) == 32) return;
	}
	unsigned char random[16];
	const int fd = open("/dev/urandom", O_RDONLY);
	const bool fine = fd >= 0 && read(fd, random, sizeof(random)) == (ssize_t)sizeof(random);
	if (fd >= 0) close(fd);
	if (!fine) {
		g_media_token[0] = 0; /* without a token the server refuses every request */
		return;
	}
	for (int i = 0; i < 16; i++) snprintf(g_media_token + 2 * i, 3, "%02x", random[i]);
	mkdir(CONFIG_DIRECTORY, 0755);
	const int out = open(MEDIA_TOKEN_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if (out >= 0) {
		char line[80];
		const int n = snprintf(line, sizeof(line), "{\"token\":\"%s\"}\n", g_media_token);
		if (write(out, line, (size_t)n) != n) unlink(MEDIA_TOKEN_PATH);
		close(out);
	}
}

static volatile int g_send_total, g_send_sent; /* games on their way to Home Assistant: of total, sent are through */
static volatile int g_reconfigured; /* the config changed: connect again */
static volatile int g_quit;
static volatile int g_simulate_trophy; /* the web interface asked for a made-up trophy event */
static bool g_trophy_due = true;       /* send the newest trophy: at a session start and after a trophy event */
static bool g_tgames_stale_due;        /* a trophy event: the trophy games list is read again */
static char g_state[48] = "not configured";
static char g_error[128] = "";
static char g_events_note[128] = ""; /* why an event source is not read, or what was skipped; "" when all is well */

static void set_status(const char* state, const char* error)
{
	pthread_mutex_lock(&g_lock);
	snprintf(g_state, sizeof(g_state), "%s", state);
	snprintf(g_error, sizeof(g_error), "%s", error);
	pthread_mutex_unlock(&g_lock);
}

/* ---- local API ---- */

static int handle(const char* method, const char* path, const char* request_body, char* body, size_t cap)
{
	if (strcmp(path, "/status") == 0 && strcmp(method, "GET") == 0) {
		pthread_mutex_lock(&g_lock);
		snprintf(body, cap,
		         "{\"service\":\"ps-export-bridge\",\"version\":\"%s\",\"state\":\"%s\",\"error\":\"%s\",\"events\":\"%s\"}",
		         HA_VERSION, g_state, g_error, g_events_note);
		pthread_mutex_unlock(&g_lock);
		return 200;
	}
	if (strcmp(path, "/config") == 0 && strcmp(method, "GET") == 0) {
		pthread_mutex_lock(&g_lock);
		config_public_json(&g_config, body, cap);
		pthread_mutex_unlock(&g_lock);
		return 200;
	}
	if (strcmp(path, "/config") == 0 && strcmp(method, "PUT") == 0) {
		char error[128];
		pthread_mutex_lock(&g_lock);
		config next = g_config;
		bool ok = config_parse(request_body, strlen(request_body), &next, error, sizeof(error)) &&
		          config_save(&next, error, sizeof(error));
		if (ok) {
			g_config = next;
			measure_set(g_config.measure);
			g_reconfigured = 1;
			g_send_sent = 0; /* the games go out again: the web page shows how far */
			config_public_json(&g_config, body, cap);
		}
		pthread_mutex_unlock(&g_lock);
		if (!ok) {
			snprintf(body, cap, "{\"error\":\"%s\"}", error);
			return 400;
		}
		return 200;
	}
#if defined(HA_DEV)
	/* Development build: a raw notification template, to try layouts from a PC. */
	if (strcmp(path, "/toast") == 0 && strcmp(method, "POST") == 0) {
		snprintf(body, cap, "{\"code\":%d}", send_rich(request_body));
		return 200;
	}
#endif
	if (strcmp(path, "/quit") == 0 && strcmp(method, "POST") == 0) {
		g_quit = 1;
		snprintf(body, cap, "{}");
		return 200;
	}
	snprintf(body, cap, "{\"error\":\"not found\"}");
	return 404;
}

static void* serve_api(void* unused)
{
	(void)unused;
	while (!g_quit) {
#if defined(HA_DEV)
		const int any_address = 1; /* development build: also on the network, for testing from a PC */
#else
		const int any_address = 0;
#endif
		if (http_serve(API_PORT, any_address, handle, &g_quit) != 0) sleep(1); /* busy port, or rest mode closed it */
	}
	return NULL;
}

/* ---- web interface (WEB_PORT, on the network) ---- */

static char g_id[16]; /* the console's ID (console_id, below) */

/* A change must come from the page itself: the X-PS-Export-Bridge header (a cross-site form can't set it, and the server
   answers no CORS preflight) and, when the browser sends one, an Origin with the same host and port. */
static bool same_site(const char* head)
{
	char marker[8], origin[160], host[160];
	if (!http_header(head, "X-PS-Export-Bridge", marker, sizeof(marker)) || strcmp(marker, "1") != 0) return false;
	if (!http_header(head, "Origin", origin, sizeof(origin))) return true;
	if (!http_header(head, "Host", host, sizeof(host))) return false;
	const char* o = strstr(origin, "://");
	return o && strcmp(o + 3, host) == 0;
}

/* ---- play time: a thread counts it whether or not the broker is connected ---- */

#define PLAYTIME_PATH CONFIG_DIRECTORY "/playtime.txt"
#define PLAYTIME_TICK_S 5

#define PLAYTOTALS_PATH CONFIG_DIRECTORY "/playtotals.txt"
#define SL2_LOG_PATH "/system_data/priv/system_logger2/nobackup/database/sl2_log.db"

static playtime g_playtime;
static playtotals g_totals;      /* all-time per title, under g_playtime_lock */
static long long g_run_start;    /* the running game's process start (unix), under g_playtime_lock */
static pthread_mutex_t g_playtime_lock = PTHREAD_MUTEX_INITIALIZER;

/* Today on the console's clock, YYYY-MM-DD. */
static void today(char* out, size_t cap)
{
	time_t now = time(NULL);
	struct tm local;
	localtime_r(&now, &local);
	strftime(out, cap, "%Y-%m-%d", &local);
}

/* Adds the play time of the game r says runs; null while none runs. */
static void fill_playtime(readings* r)
{
	r->play_run.have = r->play_today.have = r->play_total.have = false;
	if (!r->game_running || !r->game_id[0]) return;
	pthread_mutex_lock(&g_playtime_lock);
	if (strcmp(g_playtime.game_id, r->game_id) == 0) {
		r->play_run.have = r->play_today.have = true;
		r->play_run.value = g_playtime.run_s;
		r->play_today.value = playtime_today(&g_playtime, r->game_id);
		for (int i = 0; i < g_totals.count; i++)
			if (strcmp(g_totals.t[i].id, r->game_id) == 0) {
				r->play_total.have = true;
				r->play_total.value = g_totals.t[i].s;
			}
	}
	pthread_mutex_unlock(&g_playtime_lock);
}

static void* count_playtime(void* unused)
{
	(void)unused;
	char day[16];
	today(day, sizeof(day));
	pthread_mutex_lock(&g_playtime_lock);
	playtime_init(&g_playtime);
	playtime_load(&g_playtime, PLAYTIME_PATH, day);
	pthread_mutex_unlock(&g_playtime_lock);
	/* The first start takes the sessions the console still has in its log; from then on this payload counts. */
	static playtotals loaded;
	static playtotals from_log;
	const bool had_file = playtotals_load(&loaded, PLAYTOTALS_PATH);
	uint32_t user = 0;
	if (launch_foreground_user(&user) == 0 && user != 0 && user != 0xffffffffu) {
		/* Every start: the log gives the totals of the first start, and gives back what a lost file took. */
		memset(&from_log, 0, sizeof(from_log));
		const int n = playtotals_seed(&from_log, SL2_LOG_PATH, user);
		const int healed = n >= 0 ? playtotals_heal(&loaded, &from_log) : 0;
		if (healed || !had_file) {
			mkdir(CONFIG_DIRECTORY, 0755);
			playtotals_save(&loaded, PLAYTOTALS_PATH);
		}
	}
	pthread_mutex_lock(&g_playtime_lock);
	g_totals = loaded;
	pthread_mutex_unlock(&g_playtime_lock);
	struct timespec last;
	clock_gettime(CLOCK_MONOTONIC, &last);
	int since_save = 0;
	while (!g_quit) {
		sleep(PLAYTIME_TICK_S);
		static readings r;
		sources_read(&r);
		struct timespec now;
		clock_gettime(CLOCK_MONOTONIC, &now);
		double elapsed = (double)(now.tv_sec - last.tv_sec) + (double)(now.tv_nsec - last.tv_nsec) / 1e9;
		last = now;
		today(day, sizeof(day));
		pthread_mutex_lock(&g_playtime_lock);
		bool changed = strcmp(g_playtime.game_id, r.game_running ? r.game_id : "") != 0;
		playtime_tick(&g_playtime, r.game_running ? r.game_id : "", elapsed, day);
		if (changed && g_playtime.game_id[0]) {
			/* The run began when the game's process did, also when this payload started later. */
			long long started = procs_started("eboot.bin");
			long long ago = started > 0 ? (long long)time(NULL) - started : -1;
			if (ago > 0 && ago < 7 * 24 * 3600) playtime_resume(&g_playtime, (double)ago);
			g_run_start = started > 0 ? started : (long long)time(NULL) - (long long)g_playtime.run_s;
		}
		if (g_playtime.game_id[0]) playtotals_run(&g_totals, g_playtime.game_id, g_run_start, g_playtime.run_s, (long long)time(NULL));
		/* Saved once a minute while a game runs, and when it changes. */
		since_save += PLAYTIME_TICK_S;
		if (changed || (g_playtime.game_id[0] && since_save >= 60)) {
			mkdir(CONFIG_DIRECTORY, 0755);
			playtime_save(&g_playtime, PLAYTIME_PATH);
			playtotals_save(&g_totals, PLAYTOTALS_PATH);
			since_save = 0;
		}
		pthread_mutex_unlock(&g_playtime_lock);
	}
	return NULL;
}

static bool game_trophies(const char* title_id, trophy_game* out);
static bool trophy_game_by_set(const char* set, trophy_game* out);
static int trophy_games_copy(trophy_game* out, int cap);
static void ha_games_json(Buf* b);
static void ha_extras_json(Buf* b);
#define EVENT_RING 32 /* events kept for MQTT and the integration (g_ring) */
static int ring_since(long long after, console_event* out, long long* seqs, long long* newest);
static void web_command(const char* action, const char* body, char* scratch, size_t cap, http_response* out);
static void trophy_games_json(bool full, bool stale, const char* chosen, const char* off, Buf* b);
static void append_ps5ha_metrics(Buf* out);
static void playtime_json(const char* chosen, const char* off, bool trophies, Buf* b);
static void trophy_set_of_title(const char* title_id, char* set, size_t cap);
static bool is_game(const char* id);
static void prom_label(Buf* b, const char* text);

static void web_state(char* out, size_t cap)
{
	readings r;
	sources_read(&r);
	fill_playtime(&r);
	/* The public config with both game lists full (1023 bytes each) takes about 3.4 KB. */
	char conf[4096];
	Buf b;
	buf_init(&b, out, cap);
	pthread_mutex_lock(&g_lock);
	config_public_json(&g_config, conf, sizeof(conf));
	buf_addf(&b, "{\"service\":\"ps-export-bridge\",\"version\":\"%s\",\"state\":\"%s\",\"error\":\"", HA_VERSION, g_state);
	add_json_text(&b, g_error);
	buf_addf(&b, "\",\"events\":\"");
	add_json_text(&b, g_events_note);
	buf_addf(&b, "\",\"config\":%s,", conf);
	pthread_mutex_unlock(&g_lock);
	buf_addf(&b, "\"console\":{\"model\":\"");
	add_json_text(&b, r.model);
	buf_addf(&b, "\",\"firmware\":\"");
	add_json_text(&b, r.firmware);
	buf_addf(&b, "\",\"id\":\"%s\"},\"readings\":", g_id);
	discovery_state(&r, &b);
	static trophy_game tg;
	bool have = r.game_running && game_trophies(r.game_id, &tg);
	buf_addf(&b, ",\"trophies\":");
	discovery_game_trophies(have ? &tg : NULL, true, &b);
	buf_addf(&b, "}");
}

/* A game's background art (else its icon) from the system's copy of its metadata, into out. Only a title ID
   (capital letters and digits) is accepted, so nothing else can be read. False when there is none. */
static bool art_path(const char* id, char* out, size_t cap)
{
	size_t n = strlen(id);
	bool valid = n >= 4 && n <= 12;
	for (size_t i = 0; valid && i < n; i++) valid = (id[i] >= 'A' && id[i] <= 'Z') || (id[i] >= '0' && id[i] <= '9');
	static const char* const candidates[] = { "/user/appmeta/%s/pic1.png", "/user/appmeta/%s/pic0.png",
		"/user/app/%s/sce_sys/pic1.png", "/user/app/%s/sce_sys/pic0.png", "/user/appmeta/%s/icon0.png" };
	for (size_t i = 0; valid && i < sizeof(candidates) / sizeof(candidates[0]); i++) {
		struct stat st;
		snprintf(out, cap, candidates[i], id);
		if (stat(out, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) return true;
	}
	return false;
}

/* The game's art as MQTT sends it (art.c): its size in out, 0 when there is none. */
static size_t game_art_jpeg(const char* id, unsigned char* out, size_t cap)
{
	char path[96];
	size_t size = 0;
	FILE* f = id[0] && art_path(id, path, sizeof(path)) ? fopen(path, "rb") : NULL;
	if (!f) return 0;
	struct stat st;
	unsigned char* png =
		fstat(fileno(f), &st) == 0 && st.st_size > 0 && st.st_size < 32 * 1024 * 1024 ? malloc((size_t)st.st_size) : NULL;
	if (png && fread(png, 1, (size_t)st.st_size, f) == (size_t)st.st_size) size = art_jpeg(png, (size_t)st.st_size, out, cap);
	free(png);
	fclose(f);
	return size;
}

/* An installed title's icon (/user/appmeta/<title>/icon0.png) in a new buffer (free it); NULL when there is none. */
static unsigned char* read_app_icon(const char* id, size_t* len)
{
	char path[96];
	snprintf(path, sizeof(path), "/user/appmeta/%s/icon0.png", id);
	FILE* f = strchr(id, '/') || strchr(id, '.') ? NULL : fopen(path, "rb");
	if (!f) return NULL;
	struct stat st;
	unsigned char* png = fstat(fileno(f), &st) == 0 && st.st_size > 0 && st.st_size < 8 * 1024 * 1024 ? malloc((size_t)st.st_size) : NULL;
	if (png && fread(png, 1, (size_t)st.st_size, f) != (size_t)st.st_size) {
		free(png);
		png = NULL;
	}
	fclose(f);
	*len = png ? (size_t)st.st_size : 0;
	return png;
}

/* An entry of a trophy set's TROPHY.UCP (art.h), read whole into a new buffer (free it); NULL when it is not there.
   *trophies, when given, is how many trophies the set has. Only a set name of letters, digits and '_' passes. */
static unsigned char* ucp_read(const char* set, const char* entry, size_t* len, int* trophies)
{
	if (trophies) *trophies = 0;
	bool valid = set[0] && strlen(set) < 16;
	for (const char* c = set; valid && *c; c++) valid = (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_';
	if (!valid) return NULL;
	char path[96];
	snprintf(path, sizeof(path), "/user/trophy2/nobackup/conf/%s/TROPHY.UCP", set);
	FILE* f = fopen(path, "rb");
	if (!f) return NULL;
	unsigned char header[ART_UCP_HEADER];
	int count = fread(header, 1, sizeof(header), f) == sizeof(header) ? art_ucp_count(header, sizeof(header)) : -1;
	size_t table_len = count > 0 ? (size_t)count * ART_UCP_ENTRY : 0;
	unsigned char* table = table_len ? malloc(table_len) : NULL;
	unsigned char* data = NULL;
	unsigned long long offset = 0, length = 0;
	if (table && fread(table, 1, table_len, f) == table_len) {
		if (trophies) *trophies = art_ucp_trophies(table, table_len);
		if (art_ucp_find(table, table_len, entry, &offset, &length) && length > 0 && length < 8 * 1024 * 1024 &&
		    fseek(f, (long)offset, SEEK_SET) == 0 && (data = malloc((size_t)length + 1)) != NULL) {
			if (fread(data, 1, (size_t)length, f) == (size_t)length) {
				data[length] = 0; /* JSON entries can be used as text */
				*len = (size_t)length;
			} else {
				free(data);
				data = NULL;
			}
		}
	}
	free(table);
	fclose(f);
	return data;
}

/* A trophy's icon from its set's TROPHY.UCP, shrunk like the game art: its size in out, 0 when there is none. */
static size_t trophy_icon_jpeg(const notification_row* t, int* total, unsigned char* out, size_t cap)
{
	*total = 0;
	bool valid = t->trophy_id[0] && strlen(t->trophy_id) <= 4;
	for (const char* c = t->trophy_id; valid && *c; c++) valid = *c >= '0' && *c <= '9';
	if (!valid) return 0;
	char name[32];
	snprintf(name, sizeof(name), "trop%04d.png", atoi(t->trophy_id));
	size_t len = 0, size = 0;
	unsigned char* png = ucp_read(t->np_comm_id, name, &len, total);
	if (png) size = art_jpeg(png, len, out, cap);
	free(png);
	return size;
}


static void handle_web(const char* method, const char* path, const char* head, const char* body, char* scratch,
                       size_t cap, http_response* out)
{
	/* A browser that reached the console under a public name (DNS rebinding) is refused before anything else. */
	if (!http_local_host(head)) {
		out->code = 403;
		out->type = "application/json";
		out->data = scratch;
		snprintf(scratch, cap, "{\"error\":\"open the page by the PS5's address or a local name\"}");
		return;
	}
	/* With a password set, every request needs it (HTTP Basic; the browser asks, the user name is ignored). */
	char wanted[sizeof(g_config.web_password)], given[sizeof(g_config.web_password)];
	pthread_mutex_lock(&g_lock);
	snprintf(wanted, sizeof(wanted), "%s", g_config.web_password);
	pthread_mutex_unlock(&g_lock);
	/* Home Assistant's integration shows the media token it got by pairing instead; pairing itself needs only its
	   code. */
	char token[40] = "";
	const bool paired = g_media_token[0] && http_header(head, "X-PS-Export-Bridge-Token", token, sizeof(token)) &&
	                    strcmp(token, g_media_token) == 0;
	const bool pairing = strcmp(path, "/api/pair") == 0 && strcmp(method, "POST") == 0;
	if (wanted[0] && !paired && !pairing && (!http_basic_password(head, given, sizeof(given)) || strcmp(given, wanted) != 0)) {
		out->code = 401;
		out->type = "application/json";
		out->data = scratch;
		out->header = "WWW-Authenticate: Basic realm=\"PS Export Bridge\", charset=\"UTF-8\"\r\n";
		snprintf(scratch, cap, "{\"error\":\"password required\"}");
		return;
	}
	out->code = 200;
	out->type = "application/json";
	out->data = scratch;
	if ((strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) && strcmp(method, "GET") == 0) {
		out->type = "text/html; charset=utf-8";
		out->data = WEB_INDEX;
		out->length = sizeof(WEB_INDEX) - 1;
		return;
	}
	if (strcmp(path, "/api/state") == 0 && strcmp(method, "GET") == 0) {
		web_state(scratch, cap);
		return;
	}
	if (strncmp(path, "/api/game-art-mqtt/", 19) == 0 && strcmp(method, "GET") == 0) {
		/* The same picture as Home Assistant gets it, to check the shrinking without a broker. */
		static unsigned char jpeg[60 * 1024];
		size_t size = game_art_jpeg(path + 19, jpeg, sizeof(jpeg));
		if (size == 0) size = art_placeholder(jpeg, sizeof(jpeg));
		out->code = size ? 200 : 500;
		out->type = size ? "image/jpeg" : "application/json";
		if (size) {
			out->data = (const char*)jpeg;
			out->length = size;
		} else {
			snprintf(scratch, cap, "{\"error\":\"no art\"}");
		}
		return;
	}
	if (strncmp(path, "/api/game-art/", 14) == 0 && strcmp(method, "GET") == 0) {
		/* The game's background art (else its icon) from the system's copy of its metadata. Only a title ID
		   (letters and digits) is accepted, so nothing else can be read. */
		static char art[96];
		out->code = 404;
		snprintf(scratch, cap, "{\"error\":\"no art\"}");
		if (art_path(path + 14, art, sizeof(art))) {
			out->code = 200;
			out->type = "image/png";
			out->file = art;
		} else if (strncmp(path + 14, "NPWR", 4) == 0) {
			/* A game that is not installed: its trophy set's icon (ucp_read checks the name). The buffer lives
			   until the next such request, which the single web thread only makes after this one is sent. */
			static unsigned char* icon;
			size_t len = 0;
			free(icon);
			icon = ucp_read(path + 14, "icon0*", &len, NULL);
			if (icon) {
				out->code = 200;
				out->type = "image/png";
				out->data = (const char*)icon;
				out->length = len;
			}
		}
		return;
	}
	if (strcmp(path, "/metrics") == 0 && strcmp(method, "GET") == 0) {
		/* Prometheus text, as ps5-exporter serves it: the web page lists every value from here. */
		out->type = "text/plain; version=0.0.4; charset=utf-8";
		long n = collect_snapshot(scratch, cap, 2000);
		if (n < 0) {
			out->code = 500;
			snprintf(scratch, cap, "# the measurement did not work\n");
			return;
		}
		/* PS Export Bridge's own: the trophies of every game and today's play time. */
		Buf b = { scratch, cap, (size_t)n, false };
		append_ps5ha_metrics(&b);
		return;
	}
	if (strcmp(path, "/api/config") == 0 && strcmp(method, "PUT") == 0) {
		if (!same_site(head)) {
			out->code = 403;
			snprintf(scratch, cap, "{\"error\":\"changes are only accepted from the page itself\"}");
			return;
		}
		out->code = handle("PUT", "/config", body, scratch, cap);
		return;
	}
	if ((strcmp(path, "/api/last-trophy") == 0 || strcmp(path, "/api/last-trophy/icon") == 0) && strcmp(method, "GET") == 0) {
		/* The newest trophy and its icon as MQTT sends them. */
		static notification_row t;
		static unsigned char jpeg[60 * 1024];
		out->code = 404;
		snprintf(scratch, cap, "{\"error\":\"no trophy\"}");
		if (!notifications_last_trophy(NOTIFICATIONS_PATH, &t)) return;
		int total = 0;
		size_t size = trophy_icon_jpeg(&t, &total, jpeg, sizeof(jpeg));
		if (path[16] == 0) {
			Buf b;
			buf_init(&b, scratch, cap);
			discovery_last_trophy(&t, total, &b);
			out->code = 200;
			return;
		}
		if (size) {
			out->code = 200;
			out->type = "image/jpeg";
			out->data = (const char*)jpeg;
			out->length = size;
		}
		return;
	}
	if (strcmp(path, "/api/games") == 0 && strcmp(method, "GET") == 0) {
		/* The installed games (ShadowMountPlus' list without homebrew), for the demo's game choice. */
		static game_entry games[GAMES_MAX];
		int n = sources_read_games(games, GAMES_MAX);
		Buf b;
		buf_init(&b, scratch, cap);
		buf_addf(&b, "{\"games\":[");
		int shown = 0;
		for (int i = 0; i < n; i++) {
			if (!is_game(games[i].title_id)) continue;
			char name[sizeof(games[i].name)];
			discovery_clean_title(games[i].name, name, sizeof(name));
			buf_addf(&b, "%s{\"id\":\"", shown++ ? "," : "");
			add_json_text(&b, games[i].title_id);
			buf_addf(&b, "\",\"name\":\"");
			add_json_text(&b, name);
			buf_addf(&b, "\"}");
		}
		buf_addf(&b, "]}");
		return;
	}
	if (strcmp(path, "/api/playtime") == 0 && strcmp(method, "GET") == 0) {
		/* Every title's all-time play time, most played first. */
		Buf b;
		buf_init(&b, scratch, cap);
		pthread_mutex_lock(&g_lock);
		char chosen[sizeof(g_config.trophy_games)], off[sizeof(g_config.games_off)];
		snprintf(chosen, sizeof(chosen), "%s", g_config.trophy_games);
		snprintf(off, sizeof(off), "%s", g_config.games_off);
		const bool trophies = g_config.trophies;
		pthread_mutex_unlock(&g_lock);
		playtime_json(chosen, off, trophies, &b);
		return;
	}
	if (strcmp(path, "/api/trophy-games") == 0 && strcmp(method, "GET") == 0) {
		/* Every game with trophy progress, newest change first; "recent" marks those Home Assistant gets. */
		Buf b;
		buf_init(&b, scratch, cap);
		pthread_mutex_lock(&g_lock);
		char chosen[sizeof(g_config.trophy_games)], off[sizeof(g_config.games_off)];
		snprintf(chosen, sizeof(chosen), "%s", g_config.trophy_games);
		snprintf(off, sizeof(off), "%s", g_config.games_off);
		pthread_mutex_unlock(&g_lock);
		trophy_games_json(true, false, chosen, off, &b);
		return;
	}
	if (strncmp(path, "/api/trophy-icon/", 17) == 0 && strcmp(method, "GET") == 0) {
		/* A trophy's icon for the web page: /api/trophy-icon/<set>/<id>, a JPEG from the set's TROPHY.UCP. */
		static unsigned char jpeg[60 * 1024];
		char set[16] = "", name[32];
		const char* slash = strchr(path + 17, '/');
		size_t size = 0;
		if (slash && (size_t)(slash - (path + 17)) < sizeof(set)) {
			memcpy(set, path + 17, (size_t)(slash - (path + 17)));
			set[slash - (path + 17)] = 0;
			bool digits = slash[1] != 0 && strlen(slash + 1) <= 4;
			for (const char* c = slash + 1; digits && *c; c++) digits = *c >= '0' && *c <= '9';
			size_t len = 0;
			snprintf(name, sizeof(name), "trop%04d.png", digits ? atoi(slash + 1) : 0);
			unsigned char* png = digits ? ucp_read(set, name, &len, NULL) : NULL;
			if (png) size = art_jpeg_width(png, len, 256, jpeg, sizeof(jpeg));
			free(png);
		}
		out->code = size ? 200 : 404;
		if (size) {
			out->type = "image/jpeg";
			out->data = (const char*)jpeg;
			out->length = size;
		} else {
			snprintf(scratch, cap, "{\"error\":\"no icon\"}");
		}
		return;
	}
	if (strncmp(path, "/api/game-icon/", 15) == 0 && strcmp(method, "GET") == 0) {
		/* A game's icon for the web page's lists: /api/game-icon/<title ID or trophy set>, a small JPEG from the
		   installed app, else from the trophy set (also found by the title ID). */
		static unsigned char jpeg[24 * 1024];
		const char* key = path + 15;
		bool valid = key[0] && strlen(key) < 16;
		for (const char* c = key; valid && *c; c++) valid = (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_';
		size_t len = 0, size = 0;
		unsigned char* png = NULL;
		if (valid && strncmp(key, "NPWR", 4) != 0) png = read_app_icon(key, &len);
		char set[16] = "";
		if (valid && !png) {
			if (strncmp(key, "NPWR", 4) == 0) snprintf(set, sizeof(set), "%s", key);
			else trophy_set_of_title(key, set, sizeof(set));
			if (set[0]) png = ucp_read(set, "icon0*", &len, NULL);
		}
		if (png) size = art_jpeg_width(png, len, 96, jpeg, sizeof(jpeg));
		free(png);
		out->code = size ? 200 : 404;
		if (size) {
			out->type = "image/jpeg";
			out->data = (const char*)jpeg;
			out->length = size;
			out->header = "Cache-Control: max-age=86400\r\n";
		} else {
			snprintf(scratch, cap, "{\"error\":\"no icon\"}");
		}
		return;
	}
	if (strncmp(path, "/api/command/", 13) == 0 && strcmp(method, "POST") == 0) {
		/* The commands MQTT carries on ps5/<id>/command/<action>, for an integration that talks to PS Export Bridge directly:
		   notify, rest, power_off, game_select, start_game. From the page itself or a client that says so. */
		if (!same_site(head)) {
			out->code = 403;
			snprintf(scratch, cap, "{\"error\":\"only with the header X-PS-Export-Bridge: 1\"}");
			return;
		}
		web_command(path + 13, body ? body : "", scratch, cap, out);
		return;
	}
	if (strcmp(path, "/api/ha/extras") == 0 && strcmp(method, "GET") == 0) {
		/* What MQTT sends besides the readings and the games, with the same payloads: the newest trophy, the
		   running game's trophies, the trophy history, the titles of the game select and the chosen one. For the
		   integration's direct way. */
		Buf b;
		buf_init(&b, scratch, cap);
		ha_extras_json(&b);
		if (b.truncated) {
			out->code = 507;
			snprintf(scratch, cap, "{\"error\":\"too large\"}");
		}
		return;
	}
	if (strncmp(path, "/api/ha/events", 14) == 0 && (path[14] == 0 || path[14] == '/') && strcmp(method, "GET") == 0) {
		/* The events MQTT sends on ps5/<id>/event/<object> (trophy, download, storage), with their payloads:
		   /api/ha/events/<n> answers those after number n. "seq" is the newest number, to pass next time. */
		static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
		static console_event events[EVENT_RING];
		static long long seqs[EVENT_RING];
		const long long after = path[14] ? atoll(path + 15) : 0;
		pthread_mutex_lock(&lock);
		long long newest;
		const int n = ring_since(after, events, seqs, &newest);
		Buf b;
		buf_init(&b, scratch, cap);
		buf_addf(&b, "{\"seq\":%lld,\"events\":[", newest);
		for (int i = 0; i < n; i++)
			buf_addf(&b, "%s{\"seq\":%lld,\"object\":\"%s\",\"payload\":%s}", i ? "," : "", seqs[i], events[i].object,
			         events[i].payload[0] ? events[i].payload : "null");
		buf_addf(&b, "]}");
		pthread_mutex_unlock(&lock);
		return;
	}
	if (strcmp(path, "/api/ha/games") == 0 && strcmp(method, "GET") == 0) {
		/* The games Home Assistant gets, with the same attributes MQTT sends: for an integration that asks PS Export Bridge
		   directly instead of listening to MQTT. */
		/* On the heap, made once: 3 MB more of static memory took the console down (tools/check_static.py). */
		static char* big;
		if (!big) big = malloc(3u << 20);
		if (!big) {
			out->code = 503;
			snprintf(scratch, cap, "{\"error\":\"no memory\"}");
			return;
		}
		Buf b;
		buf_init(&b, big, 3u << 20);
		ha_games_json(&b);
		out->code = b.truncated ? 507 : 200;
		out->data = big;
		out->length = b.len;
		return;
	}
	if (strcmp(path, "/api/media") == 0 && strcmp(method, "GET") == 0) {
		/* For the web page: where Home Assistant finds the captures, and the token it needs. */
		if (!same_site(head)) {
			out->code = 403;
			snprintf(scratch, cap, "{\"error\":\"only from the page itself\"}");
			return;
		}
		snprintf(scratch, cap, "{\"port\":%d,\"token\":\"%s\"}", MEDIA_PORT, g_media_token);
		return;
	}
	if (strncmp(path, "/api/pair", 9) == 0 && strcmp(method, "POST") == 0) {
		/* Pairing (pair.c): /api/pair/open, from the page, shows a new code; /api/pair with {"code": "123456"},
		   from Home Assistant, trades the code for the media token. */
		static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
		static pair_state pairing;
		const long long now = (long long)time(NULL);
		pthread_mutex_lock(&lock);
		if (strcmp(path, "/api/pair/open") == 0) {
			unsigned int random = 0;
			const int fd = open("/dev/urandom", O_RDONLY);
			const bool fine = fd >= 0 && read(fd, &random, sizeof(random)) == (ssize_t)sizeof(random);
			if (fd >= 0) close(fd);
			if (!same_site(head) || !fine) {
				out->code = !fine ? 500 : 403;
				snprintf(scratch, cap, "{\"error\":\"%s\"}", !fine ? "no random number" : "only from the page itself");
			} else {
				pair_open(&pairing, random, now);
				snprintf(scratch, cap, "{\"code\":\"%s\",\"seconds\":%d}", pairing.code, pair_left(&pairing, now));
			}
		} else if (path[9] == 0) {
			static json_document doc;
			char guess[8] = "";
			const json_node* code = body && json_parse(&doc, body, strlen(body)) && doc.nodes[0].type == JSON_OBJECT
			                            ? json_member(&doc, &doc.nodes[0], "code") : NULL;
			if (code && code->type == JSON_STRING && code->length == 6) memcpy(guess, code->text, 6);
			if (pair_take(&pairing, guess, now) && g_media_token[0]) {
				snprintf(scratch, cap, "{\"token\":\"%s\",\"port\":%d,\"console_id\":\"%s\"}", g_media_token, MEDIA_PORT, g_id);
			} else {
				out->code = 403;
				snprintf(scratch, cap, "{\"error\":\"wrong or expired code\"}");
			}
		} else {
			out->code = 404;
			snprintf(scratch, cap, "{\"error\":\"not found\"}");
		}
		pthread_mutex_unlock(&lock);
		return;
	}
	if (strncmp(path, "/api/captures", 13) == 0 && (path[13] == 0 || path[13] == '/') && strcmp(method, "GET") == 0) {
		/* What the console keeps below its captures folder: /api/captures lists the folder itself,
		   /api/captures/<folders> one below it. Names, sizes and times only, and nothing outside that folder. */
		char folder[400];
		Buf b;
		buf_init(&b, scratch, cap);
		const char* below = path[13] ? path + 14 : "";
		if (strstr(below, "..") || strlen(below) > 300) {
			out->code = 400;
			snprintf(scratch, cap, "{\"error\":\"not a folder below the captures\"}");
			return;
		}
		snprintf(folder, sizeof(folder), CAPTURES_ROOT "%s%s", below[0] ? "/" : "", below);
		char newest[512];
		long long changed = 0, size = 0;
		const bool found = captures_newest(SCREENSHOTS_ROOT, 4, newest, sizeof(newest), &changed, &size);
		buf_addf(&b, "{\"folder\":\"");
		add_json_text(&b, folder);
		buf_addf(&b, "\",\"newest_screenshot\":\"");
		add_json_text(&b, found ? newest : "");
		buf_addf(&b, "\",\"newest_changed\":%lld,\"newest_size\":%lld,\"entries\":[", changed, size);
		DIR* d = opendir(folder);
		struct dirent* e;
		int n = 0;
		while (d && (e = readdir(d)) != NULL && n < 200) {
			char one[700];
			struct stat st;
			if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
			snprintf(one, sizeof(one), "%s/%s", folder, e->d_name);
			if (stat(one, &st) != 0) continue;
			buf_addf(&b, "%s{\"name\":\"", n++ ? "," : "");
			add_json_text(&b, e->d_name);
			buf_addf(&b, "\",\"dir\":%s,\"size\":%lld,\"changed\":%lld}", S_ISDIR(st.st_mode) ? "true" : "false", (long long)st.st_size,
			         (long long)st.st_mtime);
		}
		if (d) closedir(d);
		buf_addf(&b, "],\"readable\":%s}", d ? "true" : "false");
		return;
	}
	if (strncmp(path, "/api/psn/reach", 14) == 0 && (path[14] == 0 || path[14] == '/') && strcmp(method, "GET") == 0) {
		/* Experimental: whether the console reaches the PlayStation Network over HTTPS; /api/psn/reach/<IPv4> asks
		   the trophy server at that address as well. Asks when called, never by itself, and holds this web server
		   for as long as the requests take. */
		const char* address = path[14] ? path + 15 : "";
		bool plain = strlen(address) <= 15;
		for (const char* c = address; plain && *c; c++) plain = (*c >= '0' && *c <= '9') || *c == '.';
		Buf b;
		buf_init(&b, scratch, cap);
		psn_probe(&b, plain ? address : "");
		return;
	}
	if (strncmp(path, "/api/psn/", 9) == 0 && strncmp(path, "/api/psn/reach", 14) != 0) {
		/* Experimental: the PlayStation Network account. status and overview read; npsso, signin and forget change
		   something and come from the page only. None of them answers with the NPSSO or a token. */
		const char* what = path + 9;
		const bool get = strcmp(method, "GET") == 0;
		char error[200] = "";
		Buf b;
		buf_init(&b, scratch, cap);
		if (get && strcmp(what, "status") == 0) {
			psn_status(&b);
		} else if (get && strcmp(what, "progress") == 0) {
			buf_addf(&b, "{\"sent\":%d,\"total\":%d}", g_send_sent, g_send_total);
		} else if (get && strcmp(what, "overview") == 0) {
			psn_overview(&b);
		} else if (get && strncmp(what, "trophies/NPWR", 13) == 0 && strlen(what + 9) == 12 && what[18] == '_' &&
		           strspn(what + 13, "0123456789") == 5 && strspn(what + 19, "0123456789") == 2) {
			psn_trophies(&b, what + 9);
		} else if (get && strncmp(what, "games", 5) == 0 && (what[5] == 0 || what[5] == '/')) {
			/* /api/psn/games, or /api/psn/games/PS5 for one platform (several with commas). */
			static trophy_game console[128];
			char platforms[32] = "";
			for (size_t i = 0; what[5] && what[6 + i] && i + 1 < sizeof(platforms); i++)
				if (isalnum((unsigned char)what[6 + i]) || what[6 + i] == ',') platforms[i] = what[6 + i], platforms[i + 1] = 0;
				else break;
			psn_games(&b, console, trophy_games_copy(console, 128), platforms);
		} else if (strcmp(what, "relay") == 0 && strcmp(method, "PUT") == 0) {
			/* the integration's relay to Sony (psn.c), {"url": "http://…/api/ps_export_bridge/relay/…"} or {"url": ""}; only from a
			   paired Home Assistant, which calls back with the same token. */
			char token[40] = "";
			static json_document doc;
			const json_node* url = body && json_parse(&doc, body, strlen(body)) && doc.nodes[0].type == JSON_OBJECT
			                           ? json_member(&doc, &doc.nodes[0], "url") : NULL;
			if (!g_media_token[0] || !http_header(head, "X-PS-Export-Bridge-Token", token, sizeof(token)) || strcmp(token, g_media_token) != 0) {
				out->code = 403;
				snprintf(scratch, cap, "{\"error\":\"only from a paired Home Assistant\"}");
			} else if (!url || url->type != JSON_STRING || url->length >= 256 ||
			           (url->length && strncmp(url->text, "http://", 7) != 0 && strncmp(url->text, "https://", 8) != 0)) {
				out->code = 400;
				snprintf(scratch, cap, "{\"error\":\"url: http(s)://… or empty\"}");
			} else {
				char text[256];
				memcpy(text, url->text, url->length);
				text[url->length] = 0;
				psn_set_relay(text, g_media_token);
				psn_status(&b);
			}
		} else if (get || !same_site(head)) {
			out->code = get ? 404 : 403;
			snprintf(scratch, cap, get ? "{\"error\":\"not found\"}" : "{\"error\":\"only from the page itself\"}");
		} else if (strcmp(what, "npsso") == 0 && strcmp(method, "PUT") == 0) {
			static json_document doc;
			char npsso[65] = "";
			const json_node* value = body && json_parse(&doc, body, strlen(body)) && doc.nodes[0].type == JSON_OBJECT
			                             ? json_member(&doc, &doc.nodes[0], "npsso") : NULL;
			if (value && value->type == JSON_STRING && value->length == 64) memcpy(npsso, value->text, 64);
			if (!psn_set_npsso(npsso, error, sizeof(error))) {
				out->code = 400;
				snprintf(scratch, cap, "{\"error\":\"%s\"}", error);
			} else {
				psn_status(&b);
			}
		} else if (strcmp(what, "block") == 0 && strcmp(method, "POST") == 0) {
			/* A test of the relay: {"seconds": n} makes Sony count as out of reach for n seconds (at most an hour,
			   0 ends it), so every request goes through Home Assistant as on a console that cannot reach Sony. */
			static json_document doc;
			const json_node* seconds = body && json_parse(&doc, body, strlen(body)) && doc.nodes[0].type == JSON_OBJECT
			                               ? json_member(&doc, &doc.nodes[0], "seconds") : NULL;
			const int n = seconds && seconds->type == JSON_NUMBER ? (int)seconds->number : -1;
			if (n < 0 || n > 3600) {
				out->code = 400;
				snprintf(scratch, cap, "{\"error\":\"seconds: 0 to 3600\"}");
			} else {
				psn_block_sony(n);
				psn_status(&b);
			}
		} else if (strcmp(what, "signin") == 0 && strcmp(method, "POST") == 0) {
			psn_sign_in(error, sizeof(error));
			psn_status(&b);
		} else if (strcmp(what, "forget") == 0 && strcmp(method, "POST") == 0) {
			psn_forget();
			psn_status(&b);
		} else {
			out->code = 404;
			snprintf(scratch, cap, "{\"error\":\"not found\"}");
		}
		return;
	}
	if (strncmp(path, "/api/trophies/", 14) == 0 && strcmp(method, "GET") == 0) {
		/* Every trophy of a set, earned or not: /api/trophies/<set>, e.g. NPWR21085_00. */
		/* On the heap, made once: large static buffers took the console down (tools/check_static.py). */
		static unsigned char* data;
		if (!data) data = malloc(1 << 20);
		const size_t data_cap = data ? (size_t)(1 << 20) : 0;
		static trophy_entry list[512];
		static trophy_game game;
		const bool found = trophy_game_by_set(path + 14, &game);
		FILE* f = found ? fopen(game.file, "rb") : NULL;
		const size_t len = f ? fread(data, 1, data_cap, f) : 0;
		if (f) fclose(f);
		const int n = trophies_all(data, len, list, (int)(sizeof(list) / sizeof(list[0])));
		if (n <= 0) {
			out->code = 404;
			snprintf(scratch, cap, "{\"error\":\"no such trophy set\"}");
			return;
		}
		size_t meta_len = 0, en_len = 0;
		char* meta = (char*)ucp_read(game.set, "tropmeta_de-DE.json", &meta_len, NULL);
		char* en = (char*)ucp_read(game.set, "tropmeta_en-US.json", &en_len, NULL);
		Buf b;
		buf_init(&b, scratch, cap);
		discovery_trophy_list(&game, list, n, meta, meta_len, en, en_len, &b);
		free(meta);
		free(en);
		return;
	}
	if (strncmp(path, "/api/game-trophies/", 19) == 0 && strcmp(method, "GET") == 0) {
		/* A game's trophy progress as MQTT sends it, by title ID. */
		static trophy_game tg;
		Buf b;
		buf_init(&b, scratch, cap);
		bool have = game_trophies(path + 19, &tg);
		discovery_game_trophies(have ? &tg : NULL, false, &b);
		out->code = have ? 200 : 404;
		return;
	}
	if (strcmp(path, "/api/simulate/trophy") == 0 && strcmp(method, "POST") == 0) {
		/* A made-up gold trophy on ps5/<id>/event/trophy, to try automations without earning one. */
		if (!same_site(head)) {
			out->code = 403;
			snprintf(scratch, cap, "{\"error\":\"only from the page itself\"}");
			return;
		}
		pthread_mutex_lock(&g_lock);
		const bool connected = strcmp(g_state, "connected") == 0;
		pthread_mutex_unlock(&g_lock);
		if (connected) g_simulate_trophy = 1;
		out->code = connected ? 202 : 409;
		snprintf(scratch, cap, connected ? "{\"ok\":true}" : "{\"error\":\"not connected to the broker\"}");
		return;
	}
	out->code = 404;
	snprintf(scratch, cap, "{\"error\":\"not found\"}");
}

static void* serve_web(void* unused)
{
	(void)unused;
	while (!g_quit) {
		if (http_serve_ex(WEB_PORT, 1, handle_web, &g_quit) != 0) sleep(1); /* busy port, or rest mode closed it */
	}
	return NULL;
}

/* ---- MQTT ---- */

static char g_topic[160];

/* The console's id: the MAC address of its first interface with one, without colons. */
static void console_id(void)
{
	snprintf(g_id, sizeof(g_id), "unknown");
	struct ifaddrs* list = NULL;
	if (getifaddrs(&list) != 0) return;
	for (struct ifaddrs* a = list; a; a = a->ifa_next) {
		if (!a->ifa_addr || a->ifa_addr->sa_family != AF_LINK || strncmp(a->ifa_name, "lo", 2) == 0) continue;
		const struct sockaddr_dl* dl = (const struct sockaddr_dl*)a->ifa_addr;
		if (dl->sdl_alen != 6) continue;
		const unsigned char* m = (const unsigned char*)LLADDR(dl);
		snprintf(g_id, sizeof(g_id), "%02x%02x%02x%02x%02x%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
		break;
	}
	freeifaddrs(list);
}

/* Announces PS Export Bridge for Home Assistant's discovery (mdns.c): the web port, the console's ID and model.
   ponytail: the address is read once at start; a console that gets a new address announces it after a restart. */
static void announce(void)
{
	mdns_service s;
	memset(&s, 0, sizeof(s));
	struct ifaddrs* list = NULL;
	if (getifaddrs(&list) != 0) return;
	for (struct ifaddrs* a = list; a; a = a->ifa_next) {
		if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET || strncmp(a->ifa_name, "lo", 2) == 0) continue;
		memcpy(s.ip, &((const struct sockaddr_in*)a->ifa_addr)->sin_addr, 4);
		break;
	}
	freeifaddrs(list);
	if (!s.ip[0]) return;
	static readings r;
	sources_read(&r);
	snprintf(s.instance, sizeof(s.instance), "PS5 %s", g_id + (strlen(g_id) > 6 ? strlen(g_id) - 6 : 0));
	snprintf(s.host, sizeof(s.host), "ps-export-bridge-%s", g_id);
	s.port = WEB_PORT;
	snprintf(s.txt[0], sizeof(s.txt[0]), "id=%s", g_id);
	snprintf(s.txt[1], sizeof(s.txt[1]), "model=%.50s", r.model[0] ? r.model : "PS5");
	snprintf(s.txt[2], sizeof(s.txt[2]), "version=%s", HA_VERSION);
	snprintf(s.txt[3], sizeof(s.txt[3]), "media_port=%d", MEDIA_PORT);
	if (!mdns_start(&s)) fprintf(stderr, "PS Export Bridge: mDNS port taken, no discovery\n");
}

static const char* topic(const char* suffix)
{
	snprintf(g_topic, sizeof(g_topic), "ps5/%s/%s", g_id, suffix);
	return g_topic;
}

static int publish_text(mqtt* m, const char* t, const char* text, int retain)
{
	return mqtt_publish(m, t, text, strlen(text), retain);
}

static int publish_discovery(mqtt* m, const readings* r, bool power_actions)
{
	static char storage[4096];
	char t[192];
	for (int i = 0; i < discovery_count(); i++) {
		Buf b;
		buf_init(&b, storage, sizeof(storage));
		if (!discovery_message(i, g_id, r, power_actions, HA_VERSION, t, sizeof(t), &b) || b.truncated) continue;
		if (publish_text(m, t, storage, 1) != 0) return -1;
	}
	return 0;
}

static int publish_state(mqtt* m, const readings* r)
{
	static char storage[DISCOVERY_STATE_MAX];
	Buf b;
	buf_init(&b, storage, sizeof(storage));
	discovery_state(r, &b);
	if (b.truncated) return 0;
	if (publish_text(m, topic("state"), storage, 1) != 0) return -1;
	/* online again with every state: an "offline" that arrived late (the broker's last will for a connection
	   that rest mode broke, or the one sent before a power action) is undone within one interval. */
	return publish_text(m, topic("availability"), "online", 1);
}

static long long now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---- live events (events.c): the cursor lives as long as the payload, across sessions ---- */

#define EVENTS_TICK_MS 2000

static event_state g_events;
/* g_events is written by the events thread (watch_events) and by the MQTT loop (reading_events, which sets the
   running game a trophy event names): every events_from_* call on it holds this lock. */
static pthread_mutex_t g_events_lock = PTHREAD_MUTEX_INITIALIZER;
static notifications_reader g_notifications;
static volatile int g_games_due = 1; /* read ShadowMountPlus' titles again */

/* The note goes into /status between JSON quotes: quotes, backslashes and control characters become spaces. */
static void set_events_note(const char* note)
{
	pthread_mutex_lock(&g_lock);
	size_t i = 0;
	for (; note[i] && i + 1 < sizeof(g_events_note); i++) {
		unsigned char c = (unsigned char)note[i];
		g_events_note[i] = (c < 32 || c == '"' || c == '\\') ? ' ' : (char)c;
	}
	g_events_note[i] = 0;
	pthread_mutex_unlock(&g_lock);
}

static int publish_events(mqtt* m, const console_event* events, int count)
{
	char suffix[32];
	for (int i = 0; i < count; i++) {
		snprintf(suffix, sizeof(suffix), "event/%s", events[i].object);
		if (publish_text(m, topic(suffix), events[i].payload, 0) != 0) return -1;
	}
	return 0;
}

/* The events of the notification database and of ShadowMountPlus' storage job, kept for whoever passes them on:
   the MQTT loop and the integration (/api/ha/events). A thread fills it whether or not a broker is connected. */
static struct {
	long long seq;
	console_event e;
} g_ring[EVENT_RING];
static long long g_ring_seq; /* the newest event's number; 0: none yet */
static pthread_mutex_t g_ring_lock = PTHREAD_MUTEX_INITIALIZER;

static void ring_add(const console_event* events, int count)
{
	pthread_mutex_lock(&g_ring_lock);
	for (int i = 0; i < count; i++) {
		if (strcmp(events[i].object, "trophy") == 0) g_trophy_due = g_tgames_stale_due = true;
		g_ring_seq++;
		g_ring[g_ring_seq % EVENT_RING].seq = g_ring_seq;
		g_ring[g_ring_seq % EVENT_RING].e = events[i];
	}
	pthread_mutex_unlock(&g_ring_lock);
}

/* Reads and clears a flag ring_add sets from the events thread (g_trophy_due, g_tgames_stale_due). */
static bool take_flag(bool* flag)
{
	pthread_mutex_lock(&g_ring_lock);
	const bool was = *flag;
	*flag = false;
	pthread_mutex_unlock(&g_ring_lock);
	return was;
}

static void set_flag(bool* flag)
{
	pthread_mutex_lock(&g_ring_lock);
	*flag = true;
	pthread_mutex_unlock(&g_ring_lock);
}

/* The kept events after number `after`, oldest first, at most EVENT_RING; returns how many, *newest the last number. */
static int ring_since(long long after, console_event* out, long long* seqs, long long* newest)
{
	int n = 0;
	pthread_mutex_lock(&g_ring_lock);
	*newest = g_ring_seq;
	long long first = g_ring_seq - EVENT_RING + 1;
	if (after + 1 > first) first = after + 1;
	if (first < 1) first = 1;
	for (long long s = first; s <= g_ring_seq; s++) {
		if (g_ring[s % EVENT_RING].seq != s) continue;
		out[n] = g_ring[s % EVENT_RING].e;
		if (seqs) seqs[n] = s;
		n++;
	}
	pthread_mutex_unlock(&g_ring_lock);
	return n;
}

/* Sends what came since the last call; across sessions, so events of a short disconnection still go out. */
static int publish_ring(mqtt* m)
{
	static long long sent;
	static console_event events[EVENT_RING];
	long long newest;
	int n = ring_since(sent, events, NULL, &newest);
	if (publish_events(m, events, n) != 0) return -1;
	sent = newest;
	return 0;
}

/* The notification database and ShadowMountPlus' storage job, every EVENTS_TICK_MS, into the ring. */
static void check_events(void)
{
	if (g_simulate_trophy) {
		g_simulate_trophy = 0;
		notification_row row;
		memset(&row, 0, sizeof(row));
		snprintf(row.channel, sizeof(row.channel), "Trophies");
		snprintf(row.use_case, sizeof(row.use_case), "NUC55");
		snprintf(row.grade, sizeof(row.grade), "Gold");
		snprintf(row.trophy_name, sizeof(row.trophy_name), "Test trophy from PS Export Bridge");
		snprintf(row.trophy_id, sizeof(row.trophy_id), "0");
		snprintf(row.np_comm_id, sizeof(row.np_comm_id), "NPWR00000_00");
		console_event simulated;
		pthread_mutex_lock(&g_events_lock);
		const int made = events_from_row(&g_events, &row, &simulated);
		pthread_mutex_unlock(&g_events_lock);
		if (made) ring_add(&simulated, 1);
	}
	static notification_row rows[NOTIFICATIONS_MAX_ROWS];
	static console_event events[NOTIFICATIONS_MAX_ROWS];
	int count = 0;
	char error[128];
	pthread_mutex_lock(&g_events_lock);
	const long long last_id = g_events.last_id, last_updated_ms = g_events.last_updated_ms;
	pthread_mutex_unlock(&g_events_lock);
	notifications_result result = notifications_poll(&g_notifications, last_id, last_updated_ms, rows, &count, error, sizeof(error));
	if (result == NOTIFICATIONS_ERROR) set_events_note(error);
	if (result == NOTIFICATIONS_READ) {
		struct timespec wall;
		clock_gettime(CLOCK_REALTIME, &wall);
		long long wall_ms = (long long)wall.tv_sec * 1000 + wall.tv_nsec / 1000000;
		char skipped[sizeof(g_events.skipped)];
		pthread_mutex_lock(&g_events_lock);
		int n = events_from_notifications(&g_events, rows, count, wall_ms, events, NOTIFICATIONS_MAX_ROWS);
		snprintf(skipped, sizeof(skipped), "%s", g_events.skipped);
		pthread_mutex_unlock(&g_events_lock);
		set_events_note(skipped);
		ring_add(events, n);
	}
	storage_status storage;
	sources_read_storage(&storage);
	pthread_mutex_lock(&g_events_lock);
	int n = events_from_storage(&g_events, &storage, events, NOTIFICATIONS_MAX_ROWS);
	pthread_mutex_unlock(&g_events_lock);
	if (n > 0) g_games_due = 1; /* a copy, move or delete can change the list of titles */
	ring_add(events, n);
}

/* Watches for events all the time, so the integration gets them without a broker as well. */
static void* watch_events(void* unused)
{
	(void)unused;
	static char social[16][320];
	while (!g_quit) {
		check_events();
		/* The PlayStation Network's presence events (psn.c) go the same way, as event/psn. */
		const int n = psn_take_events(social, 16);
		for (int i = 0; i < n; i++) {
			console_event e;
			snprintf(e.object, sizeof(e.object), "psn");
			snprintf(e.payload, sizeof(e.payload), "%s", social[i]);
			ring_add(&e, 1);
		}
		usleep(EVENTS_TICK_MS * 1000);
	}
	return NULL;
}

static int reading_events(mqtt* m, const readings* r)
{
	console_event events[2];
	pthread_mutex_lock(&g_events_lock);
	int n = events_from_reading(&g_events, r, events, 2);
	pthread_mutex_unlock(&g_events_lock);
	return publish_events(m, events, n);
}

/* ---- the boot chain's payloads and the titles to start (decision log D14) ---- */

#define GAMES_REFRESH_MS (5LL * 60 * 1000)
#define PUBLISHED_PAYLOADS CONFIG_DIRECTORY "/payloads.txt" /* object ids with discovery sent, to remove them later */

static chain_payload g_chain[CHAIN_MAX];
static int g_chain_count;
static long long g_chain_mtime = -1;
static game_entry g_games[GAMES_MAX];
static int g_games_count = -1;
static char g_selected[16]; /* the title chosen in the select; written under g_command_lock and g_lock */
static char g_processes[PROCS_MAX][20]; /* the MQTT loop's (publish_chain_state) */
/* Commands come from the MQTT loop (on_message) and from the web thread (web_command): one at a time. The MQTT
   loop also takes it while it replaces g_games and g_chain, which the commands read. */
static pthread_mutex_t g_command_lock = PTHREAD_MUTEX_INITIALIZER;

/* Reads the boot chain again when its file changed (or another one is used). True when the list of payloads
   changed. */
static bool load_chain(void)
{
	char path[160], dir[128];
	struct stat st;
	long long mtime = -2;
	if (chain_locate(path, sizeof(path), dir, sizeof(dir)) && stat(path, &st) == 0)
		mtime = (long long)st.st_mtime * 1000000000LL + st.st_mtim.tv_nsec + (long long)st.st_size;
	if (mtime == g_chain_mtime) return false;
	g_chain_mtime = mtime;
	static chain_payload next[CHAIN_MAX];
	int count = 0;
	FILE* f = mtime >= 0 ? fopen(path, "r") : NULL;
	if (f) {
		static char text[16 * 1024];
		size_t n = fread(text, 1, sizeof(text), f);
		fclose(f);
		count = chain_parse(text, n, dir, next, CHAIN_MAX);
	}
	bool changed = count != g_chain_count;
	for (int i = 0; !changed && i < count; i++) changed = strcmp(next[i].object, g_chain[i].object) != 0;
	pthread_mutex_lock(&g_command_lock);
	memcpy(g_chain, next, sizeof(next));
	g_chain_count = count;
	pthread_mutex_unlock(&g_command_lock);
	return changed;
}

/* Status and start entities for the chain; those of payloads that left the chain are removed (empty retained
   configs), using the list kept from the last time. */
static int publish_chain_discovery(mqtt* m, const readings* r)
{
	static char storage[4096];
	char t[192];
	FILE* f = fopen(PUBLISHED_PAYLOADS, "r");
	char line[64];
	while (f && fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = 0;
		bool kept = false;
		for (int i = 0; i < g_chain_count; i++) kept |= strcmp(line, g_chain[i].object) == 0;
		if (kept || !line[0]) continue;
		for (int kind = DISCOVERY_PAYLOAD_STATUS; kind <= DISCOVERY_PAYLOAD_START; kind++) {
			discovery_payload_topic(line, kind, g_id, t, sizeof(t));
			if (publish_text(m, t, "", 1) != 0) {
				fclose(f);
				return -1;
			}
		}
	}
	if (f) fclose(f);
	mkdir(CONFIG_DIRECTORY, 0755);
	f = fopen(PUBLISHED_PAYLOADS, "w");
	for (int i = 0; i < g_chain_count; i++) {
		if (f) fprintf(f, "%s\n", g_chain[i].object);
		for (int kind = DISCOVERY_PAYLOAD_STATUS; kind <= DISCOVERY_PAYLOAD_START; kind++) {
			Buf b;
			buf_init(&b, storage, sizeof(storage));
			if (!discovery_payload_message(&g_chain[i], kind, g_id, r, HA_VERSION, t, sizeof(t), &b) || b.truncated) continue;
			if (publish_text(m, t, storage, 1) != 0) {
				if (f) fclose(f);
				return -1;
			}
		}
	}
	if (f) fclose(f);
	return 0;
}

/* Whether each chain payload runs, from the process table (not from ps5-exporter, which is one of them). */
static int publish_chain_state(mqtt* m)
{
	int count = procs_names(g_processes, PROCS_MAX);
	int running[CHAIN_MAX] = {0};
	for (int i = 0; i < g_chain_count; i++) running[i] = chain_running(&g_chain[i], (const char(*)[20])g_processes, count);
	static char storage[1024];
	Buf b;
	buf_init(&b, storage, sizeof(storage));
	discovery_payload_state(g_chain, running, g_chain_count, &b);
	if (b.truncated) return 0;
	return publish_text(m, topic("payloads"), storage, 1);
}

static int publish_games_discovery(mqtt* m, const readings* r)
{
	static char storage[24 * 1024];
	char t[192];
	Buf b;
	buf_init(&b, storage, sizeof(storage));
	if (!discovery_games_message(g_games, g_games_count, g_id, r, HA_VERSION, t, sizeof(t), &b) || b.truncated) return 0;
	return publish_text(m, t, storage, 1);
}

/* ShadowMountPlus' titles, every GAMES_REFRESH_MS and after a storage job; the select is sent again when the list
   changed. A ShadowMountPlus that does not answer keeps the last list. */
static int refresh_games(mqtt* m, const readings* r)
{
	static game_entry next[GAMES_MAX];
	int count = sources_read_games(next, GAMES_MAX);
	if (count < 0) return 0;
	if (count == g_games_count && memcmp(next, g_games, sizeof(game_entry) * (size_t)count) == 0) return 0;
	pthread_mutex_lock(&g_command_lock);
	memcpy(g_games, next, sizeof(next));
	g_games_count = count;
	pthread_mutex_unlock(&g_command_lock);
	return publish_games_discovery(m, r);
}

/* ---- "detail": "extended": a sensor per SoC sensor, core, rail and interface, on ps5/<id>/details ---- */

#define PUBLISHED_DETAILS CONFIG_DIRECTORY "/details.txt" /* object ids with discovery sent, to remove them later */

static detail g_details[DETAILS_MAX];
static int g_details_count;
static unsigned g_details_sent; /* hash of the object ids whose discovery went out; 0: none yet */

static void read_details(void)
{
	static char text[256 * 1024];
	long n = collect_snapshot(text, sizeof(text), 2000);
	g_details_count = n < 0 ? 0 : sources_parse_details(text, (size_t)n, g_details, DETAILS_MAX);
}

static unsigned details_hash(void)
{
	unsigned h = 2166136261u;
	for (int i = 0; i < g_details_count; i++)
		for (const char* p = g_details[i].object; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
	return h ? h : 1;
}

/* Sends the discovery of the current details, removes those sent before that are gone (or all of them, with
   "detail": "basic"), using the list kept from the last time. */
static int publish_details_discovery(mqtt* m, const readings* r, bool extended)
{
	static char storage[2048];
	char t[192];
	if (!extended) g_details_count = 0;
	FILE* f = fopen(PUBLISHED_DETAILS, "r");
	char line[64];
	while (f && fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = 0;
		bool kept = !line[0];
		for (int i = 0; i < g_details_count && !kept; i++) kept = strcmp(line, g_details[i].object) == 0;
		if (kept) continue;
		discovery_detail_topic(line, g_id, t, sizeof(t));
		if (publish_text(m, t, "", 1) != 0) {
			fclose(f);
			return -1;
		}
	}
	if (f) fclose(f);
	mkdir(CONFIG_DIRECTORY, 0755);
	f = fopen(PUBLISHED_DETAILS, "w");
	for (int i = 0; i < g_details_count; i++) {
		if (f) fprintf(f, "%s\n", g_details[i].object);
		Buf b;
		buf_init(&b, storage, sizeof(storage));
		if (!discovery_detail_message(&g_details[i], g_id, r, HA_VERSION, t, sizeof(t), &b) || b.truncated) continue;
		if (publish_text(m, t, storage, 1) != 0) {
			if (f) fclose(f);
			return -1;
		}
	}
	if (f) fclose(f);
	g_details_sent = details_hash();
	/* basic: the retained values go too */
	return extended ? 0 : publish_text(m, topic("details"), "", 1);
}

/* Every interval with "detail": "extended": the values, and the discovery again when the set changed (a USB
   network adapter, a sensor that started answering). */
static int publish_details(mqtt* m, const readings* r)
{
	read_details();
	if (details_hash() != g_details_sent && publish_details_discovery(m, r, true) != 0) return -1;
	static char storage[8192];
	Buf b;
	buf_init(&b, storage, sizeof(storage));
	discovery_details_state(g_details, g_details_count, &b);
	if (b.truncated) return 0;
	return publish_text(m, topic("details"), storage, 1);
}

/* ---- the running game's art, shrunk (art.c), on ps5/<id>/game_art ---- */

static char g_art_for[16]; /* the title whose art was sent, "" for none */
static bool g_art_due = true;

static int publish_art(mqtt* m, const readings* r)
{
	const char* id = r->game_running ? r->game_id : "";
	if (!g_art_due && strcmp(id, g_art_for) == 0) return 0;
	g_art_due = false;
	snprintf(g_art_for, sizeof(g_art_for), "%s", id);
	static unsigned char jpeg[60 * 1024];
	/* Every change is sent: no game, or a game without art, gets the placeholder, so the old picture goes. */
	size_t size = game_art_jpeg(id, jpeg, sizeof(jpeg));
	if (size == 0) size = art_placeholder(jpeg, sizeof(jpeg));
	return size > 0 ? mqtt_publish(m, topic("game_art"), jpeg, size, 1) : 0;
}

/* ---- the newest trophy, on ps5/<id>/last_trophy and its icon on ps5/<id>/trophy_icon ---- */

static long long g_trophy_sent;  /* the notification id sent last */

/* The newest TRPTITLE.DAT of this trophy set among the console's users (the one that played last). */
static bool read_game_trophies(const char* title_id, trophy_game* out);
static void trophy_game_names(trophy_game* g);

/* The folder under /user/home of the user in front of the console; "" when the system does not say, and then
   every user's files count (the newest wins). */
static void foreground_home(char* out, size_t cap)
{
	uint32_t id = 0;
	out[0] = 0;
	if (launch_foreground_user(&id) == 0 && id != 0 && id != 0xffffffffu) snprintf(out, cap, "%08x", (unsigned)id);
}

/* The web interface and the MQTT loop both ask; the read shares one buffer. */
static bool game_trophies(const char* title_id, trophy_game* out)
{
	/* The web page asks every few seconds: the same title's answer is kept for a while (a trophy event shows up
	   within that time, which is enough). */
	enum { KEEP_MS = 15000 };
	static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
	static char cached_id[16];
	static long long cached_at;
	static bool cached_ok;
	static trophy_game cached;
	pthread_mutex_lock(&lock);
	if (strcmp(cached_id, title_id) != 0 || now_ms() - cached_at > KEEP_MS) {
		cached_ok = read_game_trophies(title_id, &cached);
		snprintf(cached_id, sizeof(cached_id), "%s", title_id);
		cached_at = now_ms();
	}
	bool ok = cached_ok;
	if (ok) *out = cached;
	pthread_mutex_unlock(&lock);
	return ok;
}

static bool read_game_trophies(const char* title_id, trophy_game* out)
{
	memset(out, 0, sizeof(*out));
	char* set = out->set;
	const size_t set_cap = sizeof(out->set);
	bool valid = title_id[0] && strlen(title_id) <= 12;
	for (const char* c = title_id; valid && *c; c++) valid = (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9');
	if (!valid) return false;
	char path[160];
	/* On the heap, made once: large static buffers took the console down (tools/check_static.py). Only
	   game_trophies calls this, under its lock. */
	static unsigned char* buffer;
	if (!buffer) buffer = malloc(1 << 20);
	if (!buffer) return false;
	const size_t buffer_cap = 1 << 20;
	snprintf(path, sizeof(path), "/system_data/priv/appmeta/%s/trophy2/npbind.dat", title_id);
	FILE* f = fopen(path, "rb");
	if (!f) {
		/* A PS4 title keeps it in its own folder. */
		snprintf(path, sizeof(path), "/system_data/priv/appmeta/%s/npbind.dat", title_id);
		f = fopen(path, "rb");
	}
	if (!f) return false;
	size_t n = fread(buffer, 1, 64 * 1024, f);
	fclose(f);
	if (!trophies_set_from_npbind(buffer, n, set, set_cap)) return false;
	char user[16];
	foreground_home(user, sizeof(user));
	DIR* d = opendir("/user/home");
	if (!d) return false;
	char best[160] = "";
	long long newest = -1;
	struct dirent* e;
	while ((e = readdir(d)) != NULL) {
		if (e->d_name[0] == '.' || strlen(e->d_name) > 16 || (user[0] && strcmp(e->d_name, user) != 0)) continue;
		struct stat st;
		snprintf(path, sizeof(path), "/user/home/%s/trophy2/nobackup/data/%s/TRPTITLE.DAT", e->d_name, set);
		if (stat(path, &st) == 0 && S_ISREG(st.st_mode) && (long long)st.st_mtime > newest) {
			newest = (long long)st.st_mtime;
			snprintf(best, sizeof(best), "%s", path);
		}
	}
	closedir(d);
	if (!best[0] || !(f = fopen(best, "rb"))) return false;
	n = fread(buffer, 1, buffer_cap, f);
	fclose(f);
	if (!trophies_summary(buffer, n, &out->s)) return false;
	trophy_game_names(out);
	return true;
}

/* ---- every game with trophy progress on the console ---- */

#define TROPHY_GAMES_MAX 128
#define TROPHY_GAMES_FRESH_S 600                  /* read again after this, or after a trophy event */
#define TROPHY_RECENT_S (183LL * 24 * 3600)       /* sent to Home Assistant: changed in the last six months */

static trophy_game g_tgames[TROPHY_GAMES_MAX];
static int g_tgames_count;
static long long g_tgames_at; /* monotonic seconds of the last read, 0 for never */
static pthread_mutex_t g_tgames_lock = PTHREAD_MUTEX_INITIALIZER;

/* The game of a trophy set, from the last read of the trophy games; false when the console has no such set. */
static bool trophy_game_by_set(const char* set, trophy_game* out)
{
	bool found = false;
	pthread_mutex_lock(&g_tgames_lock);
	for (int i = 0; i < g_tgames_count && !found; i++) {
		found = strcmp(g_tgames[i].set, set) == 0;
		if (found) *out = g_tgames[i];
	}
	pthread_mutex_unlock(&g_tgames_lock);
	return found;
}

/* The trophy set of an installed title, from the last read of the trophy games; "" when unknown. */
static void trophy_set_of_title(const char* title_id, char* set, size_t cap)
{
	set[0] = 0;
	pthread_mutex_lock(&g_tgames_lock);
	for (int i = 0; i < g_tgames_count && !set[0]; i++)
		if (strcmp(g_tgames[i].title_id, title_id) == 0) snprintf(set, cap, "%s", g_tgames[i].set);
	pthread_mutex_unlock(&g_tgames_lock);
}

static int newest_first(const void* a, const void* b)
{
	const trophy_game *x = a, *y = b;
	return x->changed < y->changed ? 1 : x->changed > y->changed ? -1 : strcmp(x->set, y->set);
}

/* The game's name and its newest trophy's name from the set's metadata: German first, else English.
   ponytail: two fixed languages; take the console's language when someone needs another. */
static void trophy_game_names(trophy_game* g)
{
	static const char* const LANGUAGES[] = { "tropmeta_de-DE.json", "tropmeta_en-US.json" };
	snprintf(g->name, sizeof(g->name), "%s", g->set);
	bool named = false;
	for (size_t i = 0; i < sizeof(LANGUAGES) / sizeof(LANGUAGES[0]); i++) {
		size_t len = 0;
		char* json = (char*)ucp_read(g->set, LANGUAGES[i], &len, NULL);
		if (!json) continue;
		if (!named) named = trophies_meta_title(json, len, g->name, sizeof(g->name));
		if (g->s.last_id >= 0 && !g->last_trophy[0])
			trophies_meta_trophy(json, len, g->s.last_id, g->last_trophy, sizeof(g->last_trophy), g->last_detail,
			                     sizeof(g->last_detail));
		/* The web page shows the English name when it runs in another language than German. */
		if (i == 1 && g->s.last_id >= 0)
			trophies_meta_trophy(json, len, g->s.last_id, g->last_trophy_en, sizeof(g->last_trophy_en), g->last_detail_en,
			                     sizeof(g->last_detail_en));
		free(json);
	}
}

static void build_trophy_metrics(const trophy_game* games, int count);

/* The installed titles' trophy sets (/system_data/priv/appmeta/<title>/trophy2/npbind.dat): each set found gets
   its title ID. */
static void map_title_ids(trophy_game* games, int count)
{
	DIR* d = opendir("/system_data/priv/appmeta");
	struct dirent* e;
	static unsigned char buffer[64 * 1024];
	while (d && (e = readdir(d)) != NULL) {
		if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof(games[0].title_id)) continue;
		char path[160], set[16];
		snprintf(path, sizeof(path), "/system_data/priv/appmeta/%s/trophy2/npbind.dat", e->d_name);
		FILE* f = fopen(path, "rb");
		if (!f) {
			/* A PS4 title keeps it in its own folder. */
			snprintf(path, sizeof(path), "/system_data/priv/appmeta/%s/npbind.dat", e->d_name);
			f = fopen(path, "rb");
		}
		if (!f) continue;
		size_t n = fread(buffer, 1, sizeof(buffer), f);
		fclose(f);
		if (!trophies_set_from_npbind(buffer, n, set, sizeof(set))) continue;
		for (int i = 0; i < count; i++)
			if (strcmp(games[i].set, set) == 0 && !games[i].title_id[0])
				snprintf(games[i].title_id, sizeof(games[i].title_id), "%s", e->d_name);
	}
	if (d) closedir(d);
}

/* An installed title's name from /user/appmeta/<title>/param.json (the first titleName); false when unknown. */
static bool app_title_name(const char* title_id, char* out, size_t cap)
{
	char path[96];
	enum { TEXT_CAP = 16 * 1024 };
	snprintf(path, sizeof(path), "/user/appmeta/%s/param.json", title_id);
	FILE* f = fopen(path, "r");
	if (!f) return false;
	/* A buffer per call: the MQTT loop (ha_games) and the web thread both ask. */
	char* text = malloc(TEXT_CAP);
	size_t n = text ? fread(text, 1, TEXT_CAP - 1, f) : 0;
	fclose(f);
	if (!text) return false;
	text[n] = 0;
	const bool found = trophies_app_title(text, out, cap);
	free(text);
	return found;
}

static void read_trophy_games(void)
{
	static trophy_game found[TROPHY_GAMES_MAX];
	int count = 0;
	char user[16];
	foreground_home(user, sizeof(user));
	DIR* users = opendir("/user/home");
	struct dirent* u;
	while (users && (u = readdir(users)) != NULL) {
		if (u->d_name[0] == '.' || strlen(u->d_name) > 16 || (user[0] && strcmp(u->d_name, user) != 0)) continue;
		char dir[128];
		snprintf(dir, sizeof(dir), "/user/home/%s/trophy2/nobackup/data", u->d_name);
		DIR* sets = opendir(dir);
		struct dirent* e;
		while (sets && (e = readdir(sets)) != NULL) {
			if (strncmp(e->d_name, "NPWR", 4) != 0 || strlen(e->d_name) >= sizeof(found[0].set)) continue;
			char path[192];
			struct stat st;
			snprintf(path, sizeof(path), "%s/%s/TRPTITLE.DAT", dir, e->d_name);
			if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
			/* The same set for several users: the one that changed last. */
			int at = -1;
			for (int i = 0; i < count && at < 0; i++)
				if (strcmp(found[i].set, e->d_name) == 0) at = i;
			if (at >= 0 && found[at].changed >= (long long)st.st_mtime) continue;
			if (at < 0 && count >= TROPHY_GAMES_MAX) continue;
			trophy_game g;
			memset(&g, 0, sizeof(g));
			snprintf(g.set, sizeof(g.set), "%s", e->d_name);
			snprintf(g.file, sizeof(g.file), "%s", path);
			g.changed = (long long)st.st_mtime;
			/* On the heap, made once: large static buffers took the console down (tools/check_static.py). */
			static unsigned char* data;
			if (!data) data = malloc(1 << 20);
			const size_t data_cap = data ? (size_t)(1 << 20) : 0;
			FILE* f = fopen(path, "rb");
			size_t n = f && data ? fread(data, 1, data_cap, f) : 0; /* no buffer when malloc failed */
			if (f) fclose(f);
			if (!trophies_summary(data, n, &g.s)) continue;
			found[at >= 0 ? at : count++] = g;
		}
		if (sets) closedir(sets);
	}
	if (users) closedir(users);
	for (int i = 0; i < count; i++) trophy_game_names(&found[i]);
	map_title_ids(found, count);
	qsort(found, (size_t)count, sizeof(found[0]), newest_first);
	pthread_mutex_lock(&g_tgames_lock);
	memcpy(g_tgames, found, sizeof(found[0]) * (size_t)count);
	g_tgames_count = count;
	g_tgames_at = now_ms() / 1000;
	build_trophy_metrics(found, count);
	pthread_mutex_unlock(&g_tgames_lock);
}

/* Whether a set is in the config's comma-separated list of chosen trophy games. */
static bool chosen_set(const char* list, const char* set)
{
	size_t n = strlen(set);
	for (const char* p = list; p && *p;) {
		const char* comma = strchr(p, ',');
		size_t len = comma ? (size_t)(comma - p) : strlen(p);
		if (len == n && strncmp(p, set, n) == 0) return true;
		p = comma ? comma + 1 : NULL;
	}
	return false;
}

static void refresh_trophy_games(bool stale)
{
	static pthread_mutex_t reading = PTHREAD_MUTEX_INITIALIZER;
	pthread_mutex_lock(&reading);
	if (stale || !g_tgames_at || now_ms() / 1000 - g_tgames_at > TROPHY_GAMES_FRESH_S) read_trophy_games();
	pthread_mutex_unlock(&reading);
}

/* ---- trophies and play time as Prometheus text, appended to /metrics ---- */

static char g_trophy_metrics[160 * 1024]; /* built with each read of the trophy games, under g_tgames_lock */

/* A label value: backslash, quote and newline escaped as the text format wants. */
static void prom_label(Buf* b, const char* text)
{
	for (const char* p = text; *p; p++) {
		if (*p == '\\' || *p == '"') buf_addf(b, "\\%c", *p);
		else if (*p == '\n') buf_addf(b, "\\n");
		else buf_addf(b, "%c", *p);
	}
}

static void prom_game(Buf* b, const trophy_game* g)
{
	buf_addf(b, "set=\"");
	prom_label(b, g->set);
	buf_addf(b, "\",game=\"");
	prom_label(b, g->name);
	buf_addf(b, "\"");
}

/* Every game with trophy progress, and every trophy earned in it (the trophy history), for the user in front. */
static void build_trophy_metrics(const trophy_game* games, int count)
{
	static const char* const GRADES[5] = { "", "platinum", "gold", "silver", "bronze" };
	static char text[sizeof(g_trophy_metrics)];
	Buf b;
	buf_init(&b, text, sizeof(text));
	buf_addf(&b, "# HELP ps5_trophy_progress_ratio Trophy progress of a game (by trophy points), from the console's own files.\n"
	             "# TYPE ps5_trophy_progress_ratio gauge\n");
	for (int i = 0; i < count; i++) {
		buf_addf(&b, "ps5_trophy_progress_ratio{");
		prom_game(&b, &games[i]);
		buf_addf(&b, "} %.2f\n", games[i].s.progress / 100.0);
	}
	buf_addf(&b, "# HELP ps5_trophies Trophies a game has, by grade.\n# TYPE ps5_trophies gauge\n");
	for (int i = 0; i < count; i++)
		for (int g = 1; g <= 4; g++) {
			buf_addf(&b, "ps5_trophies{");
			prom_game(&b, &games[i]);
			buf_addf(&b, ",grade=\"%s\"} %d\n", GRADES[g], games[i].s.grade[g]);
		}
	buf_addf(&b, "# HELP ps5_trophies_earned Trophies earned in a game, by grade.\n# TYPE ps5_trophies_earned gauge\n");
	for (int i = 0; i < count; i++)
		for (int g = 1; g <= 4; g++) {
			buf_addf(&b, "ps5_trophies_earned{");
			prom_game(&b, &games[i]);
			buf_addf(&b, ",grade=\"%s\"} %d\n", GRADES[g], games[i].s.earned_grade[g]);
		}
	buf_addf(&b, "# HELP ps5_trophy_set_changed_timestamp_seconds When a game's trophy progress last changed (it was played).\n"
	             "# TYPE ps5_trophy_set_changed_timestamp_seconds gauge\n");
	for (int i = 0; i < count; i++) {
		buf_addf(&b, "ps5_trophy_set_changed_timestamp_seconds{");
		prom_game(&b, &games[i]);
		buf_addf(&b, "} %lld\n", games[i].changed);
	}
	buf_addf(&b, "# HELP ps5_trophy_earned_timestamp_seconds When a trophy was earned: the trophy history of every game.\n"
	             "# TYPE ps5_trophy_earned_timestamp_seconds gauge\n");
	/* On the heap, made once: large static buffers took the console down (tools/check_static.py). */
	static unsigned char* data;
	if (!data) data = malloc(1 << 20);
	const size_t data_cap = data ? (size_t)(1 << 20) : 0;
	static trophy_earned earned[256];
	static const char* const LANGUAGES[] = { "tropmeta_de-DE.json", "tropmeta_en-US.json" };
	for (int i = 0; i < count && !b.truncated; i++) {
		FILE* f = fopen(games[i].file, "rb");
		if (!f) continue;
		size_t len = fread(data, 1, data_cap, f);
		fclose(f);
		int n = trophies_earned(data, len, earned, (int)(sizeof(earned) / sizeof(earned[0])));
		if (n <= 0) continue;
		size_t meta_len = 0;
		char* meta = NULL;
		for (size_t l = 0; l < sizeof(LANGUAGES) / sizeof(LANGUAGES[0]) && !meta; l++)
			meta = (char*)ucp_read(games[i].set, LANGUAGES[l], &meta_len, NULL);
		for (int k = 0; k < n; k++) {
			char name[96] = "";
			if (meta) trophies_meta_trophy(meta, meta_len, earned[k].id, name, sizeof(name), NULL, 0);
			buf_addf(&b, "ps5_trophy_earned_timestamp_seconds{");
			prom_game(&b, &games[i]);
			buf_addf(&b, ",trophy_id=\"%d\",trophy=\"", earned[k].id);
			prom_label(&b, name);
			buf_addf(&b, "\",grade=\"%s\"} %lld\n", earned[k].grade >= 1 && earned[k].grade <= 4 ? GRADES[earned[k].grade] : "",
			         earned[k].when);
		}
		free(meta);
	}
	/* Cut on a line: a series cut off in the middle would break the whole scrape. */
	if (b.truncated) {
		char* last = strrchr(text, '\n');
		if (last) last[1] = 0;
	}
	snprintf(g_trophy_metrics, sizeof(g_trophy_metrics), "%s", text);
}

/* A game, not homebrew: an installed title with a trophy set or PSN binding (npbind.dat), which homebrew lacks.
   ponytail: a title that is not installed is judged by its ID alone, PPSA/CUSA below 90000 (homebrew picks
   PPSA9xxxx and made-up prefixes); read the console's own app category if one of them slips through. */
static bool is_game(const char* id)
{
	char path[128];
	struct stat st;
	snprintf(path, sizeof(path), "/system_data/priv/appmeta/%s", id);
	if (strchr(id, '/') || strchr(id, '.')) return false;
	if (stat(path, &st) == 0) {
		snprintf(path, sizeof(path), "/system_data/priv/appmeta/%s/trophy2/npbind.dat", id);
		if (stat(path, &st) == 0) return true;
		snprintf(path, sizeof(path), "/system_data/priv/appmeta/%s/npbind.dat", id);
		return stat(path, &st) == 0;
	}
	if (strlen(id) != 9 || (strncmp(id, "PPSA", 4) != 0 && strncmp(id, "CUSA", 4) != 0)) return false;
	for (int i = 4; i < 9; i++)
		if (id[i] < '0' || id[i] > '9') return false;
	return id[4] != '9';
}

/* All-time play time per game (homebrew left out), most played first, named as ShadowMountPlus lists the game (else the ID).
   Static storage: only the web thread calls it. */
typedef struct {
	playtotal t;
	char name[96];
} played_game;

static int by_seconds(const void* a, const void* b)
{
	const played_game *x = a, *y = b;
	return x->t.s < y->t.s ? 1 : x->t.s > y->t.s ? -1 : strcmp(x->t.id, y->t.id);
}

static int played_games(played_game* out)
{
	static playtotals copy;
	static game_entry games[GAMES_MAX];
	static int n = 0;
	static time_t read_at = 0;
	pthread_mutex_lock(&g_playtime_lock);
	copy = g_totals;
	pthread_mutex_unlock(&g_playtime_lock);
	/* The web page asks for /metrics every few seconds: the names come from ShadowMountPlus once a minute. */
	if (copy.count && time(NULL) - read_at >= 60) {
		int got = sources_read_games(games, GAMES_MAX);
		n = got > 0 ? got : 0;
		read_at = time(NULL);
	}
	int count = 0;
	for (int c = 0; c < copy.count; c++) {
		if (!is_game(copy.t[c].id)) continue;
		const int i = count++;
		out[i].t = copy.t[c];
		snprintf(out[i].name, sizeof(out[i].name), "%s", copy.t[c].id);
		bool named = false;
		for (int k = 0; k < n && !named; k++)
			if (strcmp(games[k].title_id, copy.t[c].id) == 0) {
				snprintf(out[i].name, sizeof(out[i].name), "%s", games[k].name);
				named = true;
			}
		if (!named) app_title_name(copy.t[c].id, out[i].name, sizeof(out[i].name));
	}
	qsort(out, (size_t)count, sizeof(*out), by_seconds);
	return count;
}

static int selected_trophy_games(const char* chosen, const char* off, trophy_game* out, int cap);

/* "chosen": ticked on the web page; "via_trophies": Home Assistant gets it anyway, as a chosen trophy game. */
static void playtime_json(const char* chosen, const char* off, bool trophies, Buf* b)
{
	static played_game list[PLAYTOTAL_TITLES];
	static trophy_game selected[128];
	int n = played_games(list);
	int s = trophies ? selected_trophy_games(chosen, off, selected, 128) : 0;
	buf_addf(b, "{\"games\":[");
	for (int i = 0; i < n; i++) {
		buf_addf(b, "%s{\"id\":\"", i ? "," : "");
		add_json_text(b, list[i].t.id);
		buf_addf(b, "\",\"name\":\"");
		char name[sizeof(list[i].name)];
		discovery_clean_title(list[i].name, name, sizeof(name)); /* as Home Assistant shows it */
		add_json_text(b, name);
		bool via = false;
		for (int k = 0; k < s && !via; k++) via = strcmp(selected[k].title_id, list[i].t.id) == 0;
		/* Its trophy set, so the web page can tick it again whichever of the two was unticked. */
		pthread_mutex_lock(&g_tgames_lock);
		for (int k = 0; k < g_tgames_count; k++)
			if (strcmp(g_tgames[k].title_id, list[i].t.id) == 0) buf_addf(b, "\",\"set\":\"%s", g_tgames[k].set);
		pthread_mutex_unlock(&g_tgames_lock);
		buf_addf(b, "\",\"platform\":\"%s", discovery_platform(list[i].t.id));
		buf_addf(b, "\",\"seconds\":%.0f,\"sessions\":%d,\"last\":%lld,\"chosen\":%s,\"via_trophies\":%s}", list[i].t.s,
		         list[i].t.sessions, list[i].t.last, chosen_set(chosen, list[i].t.id) ? "true" : "false", via ? "true" : "false");
	}
	buf_addf(b, "]}");
}

/* The trophy text (read again when it is old) and today's play time per title, appended to out. */
static void append_ps5ha_metrics(Buf* out)
{
	refresh_trophy_games(false);
	pthread_mutex_lock(&g_tgames_lock);
	buf_addf(out, "%s", g_trophy_metrics);
	pthread_mutex_unlock(&g_tgames_lock);
	buf_addf(out, "# HELP ps5_play_today_seconds How long a title ran today (PS Export Bridge counts while it runs).\n"
	              "# TYPE ps5_play_today_seconds gauge\n");
	pthread_mutex_lock(&g_playtime_lock);
	for (int i = 0; i < g_playtime.count; i++) buf_addf(out, "ps5_play_today_seconds{title_id=\"%s\"} %.0f\n", g_playtime.today[i].id, g_playtime.today[i].s);
	buf_addf(out, "# HELP ps5_play_run_seconds How long the running title has run without a break; 0 when none runs.\n"
	              "# TYPE ps5_play_run_seconds gauge\n");
	buf_addf(out, "ps5_play_run_seconds{title_id=\"%s\"} %.0f\n", g_playtime.game_id, g_playtime.game_id[0] ? g_playtime.run_s : 0.0);
	pthread_mutex_unlock(&g_playtime_lock);
	static played_game list[PLAYTOTAL_TITLES];
	int n = played_games(list);
	static const struct {
		const char *name, *help, *type;
	} FAMILIES[] = {
		{ "ps5_play_total_seconds", "How long a title ran in all (the console's log of about two months, then PS Export Bridge).", "counter" },
		{ "ps5_play_sessions_total", "How often a title was started.", "counter" },
		{ "ps5_play_last_timestamp_seconds", "When a title last ran.", "gauge" },
	};
	for (size_t f = 0; f < sizeof(FAMILIES) / sizeof(FAMILIES[0]); f++) {
		buf_addf(out, "# HELP %s %s\n# TYPE %s %s\n", FAMILIES[f].name, FAMILIES[f].help, FAMILIES[f].name, FAMILIES[f].type);
		for (int i = 0; i < n; i++) {
			buf_addf(out, "%s{title_id=\"", FAMILIES[f].name);
			prom_label(out, list[i].t.id);
			buf_addf(out, "\",game=\"");
			prom_label(out, list[i].name);
			if (f == 0) buf_addf(out, "\"} %.0f\n", list[i].t.s);
			else if (f == 1) buf_addf(out, "\"} %d\n", list[i].t.sessions);
			else buf_addf(out, "\"} %lld\n", list[i].t.last);
		}
	}
}

/* A trophy game Home Assistant gets: changed in the last six months or ticked (config trophy_games), and not
   unticked (config games_off, by set or title ID). */
static bool trophy_game_sent(const trophy_game* g, const char* chosen, const char* off, long long since)
{
	if (chosen_set(off, g->set) || (g->title_id[0] && chosen_set(off, g->title_id))) return false;
	return g->changed >= since || chosen_set(chosen, g->set);
}

/* The list as JSON: every game (full, for the web page, with "recent", "chosen" and "off") or the games Home
   Assistant gets (trophy_game_sent). */
static void trophy_games_json(bool full, bool stale, const char* chosen, const char* off, Buf* b)
{
	refresh_trophy_games(stale);
	const long long since = (long long)time(NULL) - TROPHY_RECENT_S;
	buf_addf(b, "{\"games\":[");
	pthread_mutex_lock(&g_tgames_lock);
	int n = 0;
	for (int i = 0; i < g_tgames_count; i++) {
		const bool recent = g_tgames[i].changed >= since, picked = chosen_set(chosen, g_tgames[i].set),
		           sent = trophy_game_sent(&g_tgames[i], chosen, off, since);
		if (!full && !sent) continue;
		if (n++) buf_addf(b, ",");
		discovery_trophy_game(&g_tgames[i], full, b);
		if (full) {
			if (!b->truncated) buf_rewind(b, buf_mark(b) - 1); /* reopen the object for the flags */
			buf_addf(b, ",\"recent\":%s,\"chosen\":%s,\"sent\":%s}", recent ? "true" : "false", picked ? "true" : "false",
			         sent ? "true" : "false");
		}
	}
	pthread_mutex_unlock(&g_tgames_lock);
	buf_addf(b, "]}");
}

/* A copy of the games Home Assistant gets, newest change first; the count. */
static int selected_trophy_games(const char* chosen, const char* off, trophy_game* out, int cap)
{
	const long long since = (long long)time(NULL) - TROPHY_RECENT_S;
	int n = 0;
	pthread_mutex_lock(&g_tgames_lock);
	for (int i = 0; i < g_tgames_count && n < cap; i++)
		if (trophy_game_sent(&g_tgames[i], chosen, off, since)) out[n++] = g_tgames[i];
	pthread_mutex_unlock(&g_tgames_lock);
	return n;
}

static unsigned text_hash(const char* s)
{
	unsigned h = 2166136261u;
	for (; *s; s++) h = (h ^ (unsigned char)*s) * 16777619u;
	return h;
}

#define TROPHY_ICON_WIDTH 256
#define PUBLISHED_TROPHY_GAMES CONFIG_DIRECTORY "/trophy_games.txt" /* up to 0.23: sets with a trophies image */
#define PUBLISHED_GAMES CONFIG_DIRECTORY "/games.txt"               /* keys with a game image, to remove later */
#define GAMES_HA_MAX (TROPHY_GAMES_MAX + 64)

/* The games Home Assistant gets: the chosen trophy games (changed in the last six months, or ticked) and the
   played games ticked on the web page, each with its play time; without trophies, the ticked ones only. */
static int ha_games(const config* c, trophy_game* out, int cap)
{
	int n = c->trophies ? selected_trophy_games(c->trophy_games, c->games_off, out, cap) : 0;
	/* A copy per call: the MQTT loop and the web thread (/api/ha/games) both ask. */
	playtotals* totals = malloc(sizeof(*totals));
	if (totals) {
		pthread_mutex_lock(&g_playtime_lock);
		*totals = g_totals;
		pthread_mutex_unlock(&g_playtime_lock);
	}
	for (int i = 0; totals && i < totals->count; i++) {
		const playtotal* p = &totals->t[i];
		int at = -1;
		for (int k = 0; k < n && at < 0; k++)
			if (strcmp(out[k].title_id, p->id) == 0) at = k;
		if (at < 0) {
			if (!chosen_set(c->trophy_games, p->id) || !is_game(p->id) || n >= cap) continue;
			at = n++;
			memset(&out[at], 0, sizeof(out[at]));
			snprintf(out[at].title_id, sizeof(out[at].title_id), "%s", p->id);
			if (!app_title_name(p->id, out[at].name, sizeof(out[at].name)))
				snprintf(out[at].name, sizeof(out[at].name), "%s", p->id);
		}
		out[at].played_s = p->s;
		out[at].sessions = p->sessions;
		out[at].last_played = p->last;
	}
	free(totals);
	psn_fill(out, n);
	if (c->trophies && c->psn) n = psn_add_ticked(c->trophy_games, out, n, cap);
	return n;
}

/* Every game with trophy progress as it is now, with its play time here, at most cap; the count. */
static int trophy_games_copy(trophy_game* out, int cap)
{
	refresh_trophy_games(false);
	pthread_mutex_lock(&g_tgames_lock);
	const int count = g_tgames_count < cap ? g_tgames_count : cap;
	memcpy(out, g_tgames, sizeof(trophy_game) * (size_t)count);
	pthread_mutex_unlock(&g_tgames_lock);
	/* The play time is read under its lock, straight into the copy. */
	pthread_mutex_lock(&g_playtime_lock);
	for (int i = 0; i < g_totals.count; i++)
		for (int k = 0; k < count; k++)
			if (out[k].title_id[0] && strcmp(out[k].title_id, g_totals.t[i].id) == 0) {
				out[k].played_s = g_totals.t[i].s;
				out[k].sessions = g_totals.t[i].sessions;
				out[k].last_played = g_totals.t[i].last;
			}
	pthread_mutex_unlock(&g_playtime_lock);
	return count;
}

/* The trophy images up to 0.23 (image.ps5_trophies_<set>) go, once. */
static int remove_old_trophy_images(mqtt* m)
{
	FILE* f = fopen(PUBLISHED_TROPHY_GAMES, "r");
	if (!f) return 0;
	char line[32], t[192];
	int rc = 0;
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = 0;
		if (!line[0]) continue;
		char lower[16];
		size_t j = 0;
		for (; line[j] && j + 1 < sizeof(lower); j++) lower[j] = line[j] >= 'A' && line[j] <= 'Z' ? (char)(line[j] + 32) : line[j];
		lower[j] = 0;
		snprintf(t, sizeof(t), DISCOVERY_PREFIX "/image/ps5_%s/trophies_%s/config", g_id, lower);
		rc |= publish_text(m, t, "", 1);
		snprintf(t, sizeof(t), "ps5/%s/trophy_game/%s", g_id, line);
		rc |= publish_text(m, t, "", 1);
		snprintf(t, sizeof(t), "ps5/%s/trophy_game/%s/icon", g_id, line);
		rc |= publish_text(m, t, "", 1);
	}
	fclose(f);
	if (rc == 0) remove(PUBLISHED_TROPHY_GAMES);
	return rc;
}

/* ps5/<id>/trophy_games (the sensor's list) and an image entity per chosen game: discovery and icon once per
   session, the attributes when they changed. Games no longer chosen are removed (empty retained messages). */
/* The icon of a game the console has no picture for, from Sony's servers, as a JPEG; 0 when it cannot be had.
   Loaded once and kept: every new connection to the broker sends the icons again. */
static size_t account_icon(const char* key, const char* url, unsigned char* out, size_t cap)
{
	static struct {
		char key[16];
		unsigned char* jpeg;
		size_t size;
	} kept[GAMES_HA_MAX];
	static int kept_count;
	for (int i = 0; i < kept_count; i++)
		if (strcmp(kept[i].key, key) == 0) {
			if (kept[i].size && kept[i].size <= cap) memcpy(out, kept[i].jpeg, kept[i].size);
			return kept[i].size <= cap ? kept[i].size : 0;
		}
	const size_t room = 3u << 20;
	unsigned char* image = malloc(room);
	const size_t len = image ? psn_image(url, image, room) : 0;
	/* Older games have a wide banner for an icon: made square with the whole picture in it, as Home Assistant
	   shows a game's picture in a circle. */
	int square_len = 0;
	unsigned char* square = len ? art_png(image, len, TROPHY_ICON_WIDTH, false, &square_len) : NULL;
	const size_t size = square ? art_jpeg_width(square, (size_t)square_len, TROPHY_ICON_WIDTH, out, cap) : 0;
	free(square);
	free(image);
	if (kept_count < GAMES_HA_MAX) {
		/* A failure is kept too, as size 0: no second try for every game at every connection. */
		snprintf(kept[kept_count].key, sizeof(kept[kept_count].key), "%s", key);
		kept[kept_count].jpeg = size ? malloc(size) : NULL;
		if (kept[kept_count].jpeg) memcpy(kept[kept_count].jpeg, out, size);
		kept[kept_count].size = kept[kept_count].jpeg ? size : 0;
		kept_count++;
	}
	return size;
}

/* The newest screenshot as an image for Home Assistant, sent when a newer one appeared; looked for once a minute.
   Not while a game runs: shrinking a 4K picture needs tens of megabytes for a moment. */
static int publish_screenshot(mqtt* m, const readings* r, bool force)
{
	static char sent_path[512], entity[2048], attributes[600];
	static long long sent_changed, next_look;
	static bool known;
	static unsigned char jpeg[400 * 1024];
	char config_topic[192], base[64], t[96], path[512];
	long long changed = 0, size = 0;
	if (force) known = false, sent_changed = 0, next_look = 0;
	if (r->game_running || now_ms() < next_look) return 0;
	next_look = now_ms() + 60000;
	if (!captures_newest(SCREENSHOTS_ROOT, 4, path, sizeof(path), &changed, &size)) return 0;
	if (known && changed == sent_changed && strcmp(path, sent_path) == 0) return 0;
	discovery_screenshot_topics(g_id, config_topic, sizeof(config_topic), base, sizeof(base));
	size_t len = 0;
	if (size > 0 && size <= SCREENSHOT_MAX) {
		unsigned char* data = malloc((size_t)size);
		FILE* f = data ? fopen(path, "rb") : NULL;
		const size_t got = f ? fread(data, 1, (size_t)size, f) : 0;
		if (f) fclose(f);
		if (got == (size_t)size) len = art_jpeg_width(data, got, SCREENSHOT_WIDTH, jpeg, sizeof(jpeg));
		free(data);
	}
	/* A picture that cannot be read or shrunk is not tried again until a newer one appears. */
	snprintf(sent_path, sizeof(sent_path), "%s", path);
	sent_changed = changed;
	if (!len) {
		known = true;
		return 0;
	}
	if (!known) {
		Buf e;
		buf_init(&e, entity, sizeof(entity));
		discovery_screenshot(g_id, r, HA_VERSION, &e);
		if (!e.truncated && publish_text(m, config_topic, entity, 1) != 0) return -1;
	}
	known = true;
	Buf a;
	buf_init(&a, attributes, sizeof(attributes));
	discovery_screenshot_state(path, changed, &a);
	snprintf(t, sizeof(t), "%s/icon", base);
	if (mqtt_publish(m, t, jpeg, len, 1) != 0 || publish_text(m, base, attributes, 1) != 0) return -1;
	return 0;
}

/* The account as a sensor (sensor.ps5_psn_account): the trophy level as its state, the name, picture and counts
   as attributes. Sent when the account is in use and its answer changed; removed when it is not in use. */
static int publish_account(mqtt* m, const readings* r, const config* c, bool force)
{
	static char text[1024], entity[2048];
	static unsigned sent;
	static bool known;
	char config_topic[192], state[96];
	discovery_account_topics(g_id, config_topic, sizeof(config_topic), state, sizeof(state));
	const bool wanted = c->trophies && c->psn, on = wanted && psn_account(text, sizeof(text));
	if (force) sent = 0, known = false;
	/* Wanted but not read yet (the first minute after a start): leave Home Assistant's entity as it is. Removing
	   it here took it away at every start, and another integration could take its entity ID meanwhile. */
	if (wanted && !on) return 0;
	if (!on) {
		if (known || force) {
			if (publish_text(m, config_topic, "", 1) != 0 || publish_text(m, state, "", 1) != 0) return -1;
			known = false;
		}
		return 0;
	}
	const unsigned hash = text_hash(text);
	if (known && hash == sent) return 0;
	if (!known) {
		Buf e;
		buf_init(&e, entity, sizeof(entity));
		discovery_account(g_id, r, HA_VERSION, &e);
		if (!e.truncated && publish_text(m, config_topic, entity, 1) != 0) return -1;
	}
	if (publish_text(m, state, text, 1) != 0) return -1;
	known = true;
	sent = hash;
	return 0;
}

static const char* trophy_list_text_locked(const trophy_game* g);

/* A game's trophies as text for its attributes: ,"trophy_list":{"earned","total","set","icon_base","trophies":[...]}
   (discovery_trophy_sensor_state), "" when it has none. Built again only when the game's trophy file or the
   network's answer for its set changed, and kept until then: reading a set's metadata is not cheap. */
static const char* trophy_list_text(const trophy_game* g)
{
	/* Called by the MQTT loop and by the web page's /api/ha/games: its buffers are shared. */
	static pthread_mutex_t lists = PTHREAD_MUTEX_INITIALIZER;
	pthread_mutex_lock(&lists);
	const char* text = trophy_list_text_locked(g);
	pthread_mutex_unlock(&lists);
	return text;
}

static const char* trophy_list_text_locked(const trophy_game* g)
{
	static struct {
		char set[16];
		long long stamp;
		char* text;
	} kept[GAMES_HA_MAX];
	static int kept_count;
	static trophy_entry list[512];
	static psn_trophy psn[256];
	static char payload[96 * 1024];
	if (!g->set[0]) return "";
	long long read_at = 0;
	const int psn_count = psn_kept_trophies(g->set, psn, 256, &read_at);
	const long long stamp = g->changed * 4 + read_at + 1;
	int at = -1;
	for (int k = 0; k < kept_count && at < 0; k++)
		if (strcmp(kept[k].set, g->set) == 0) at = k;
	if (at >= 0 && kept[at].stamp == stamp) return kept[at].text ? kept[at].text : "";
	int count = 0;
	char* meta = NULL;
	size_t meta_len = 0;
	if (g->file[0]) {
		unsigned char* data = malloc(1 << 20);
		FILE* f = data ? fopen(g->file, "rb") : NULL;
		const size_t len = f ? fread(data, 1, 1 << 20, f) : 0;
		if (f) fclose(f);
		count = trophies_all(data, len, list, (int)(sizeof(list) / sizeof(list[0])));
		free(data);
		meta = (char*)ucp_read(g->set, "tropmeta_de-DE.json", &meta_len, NULL);
		if (!meta) meta = (char*)ucp_read(g->set, "tropmeta_en-US.json", &meta_len, NULL);
	} else {
		/* A set only the account has: the network's list stands in for the console's. */
		static const char* const GRADE[5] = { "", "platinum", "gold", "silver", "bronze" };
		for (int i = 0; i < psn_count && count < 512; i++) {
			trophy_entry* e = &list[count++];
			memset(e, 0, sizeof(*e));
			e->id = psn[i].id;
			for (int k = 1; k <= 4; k++)
				if (strcmp(psn[i].grade, GRADE[k]) == 0) e->grade = k;
		}
	}
	if (count < 0) count = 0;
	Buf b;
	buf_init(&b, payload, sizeof(payload));
	buf_addf(&b, ",\"trophy_list\":");
	discovery_trophy_sensor_state(g, list, count, meta, meta_len, psn, psn_count, &b);
	free(meta);
	if (at < 0) {
		if (kept_count >= GAMES_HA_MAX) return "";
		at = kept_count++;
		snprintf(kept[at].set, sizeof(kept[at].set), "%s", g->set);
		kept[at].text = NULL;
	}
	free(kept[at].text);
	kept[at].text = count > 0 && !b.truncated ? strdup(payload) : NULL;
	kept[at].stamp = stamp;
	return kept[at].text ? kept[at].text : "";
}


static void ha_games_json(Buf* b)
{
	static trophy_game games[GAMES_HA_MAX];
	static config c;
	static char attributes[100 * 1024];
	pthread_mutex_lock(&g_lock);
	c = g_config;
	pthread_mutex_unlock(&g_lock);
	const int n = ha_games(&c, games, GAMES_HA_MAX);
	buf_addf(b, "{\"games\":[");
	for (int i = 0; i < n; i++) {
		char key[16];
		Buf a;
		discovery_game_key(games[i].title_id, games[i].set, key, sizeof(key));
		buf_init(&a, attributes, sizeof(attributes));
		discovery_trophy_game(&games[i], true, &a);
		const char* trophies = c.psn ? trophy_list_text(&games[i]) : "";
		if (trophies[0] && !a.truncated && a.len + strlen(trophies) + 2 < sizeof(attributes)) {
			buf_rewind(&a, buf_mark(&a) - 1);
			buf_addf(&a, "%s}", trophies);
		}
		buf_addf(b, "%s{\"key\":\"%s\",\"attributes\":%s}", i ? "," : "", key, a.truncated ? "{}" : attributes);
	}
	buf_addf(b, "]}");
}

static int publish_trophy_games(mqtt* m, const readings* r, const config* c, bool force)
{
	static char storage[32 * 1024], last[32 * 1024];
	static struct {
		char set[16]; /* the game's key */
		unsigned attributes;
	} sent[GAMES_HA_MAX];
	static int sent_count;
	if (force) sent_count = 0, last[0] = 0;
	Buf b;
	buf_init(&b, storage, sizeof(storage));
	trophy_games_json(false, take_flag(&g_tgames_stale_due), c->trophy_games, c->games_off, &b);
	if (!c->trophies) snprintf(storage, sizeof(storage), "%s", ""); /* the retained list goes too */
	if (!b.truncated && strcmp(storage, last) != 0) {
		snprintf(last, sizeof(last), "%s", storage);
		if (publish_text(m, topic("trophy_games"), storage, 1) != 0) return -1;
	}
	if (remove_old_trophy_images(m) != 0) return -1;
	static trophy_game games[GAMES_HA_MAX];
	int n = ha_games(c, games, GAMES_HA_MAX);
	static char keys[GAMES_HA_MAX][16];
	for (int i = 0; i < n; i++) discovery_game_key(games[i].title_id, games[i].set, keys[i], sizeof(keys[i]));
	char config_topic[192], base[96], t[128];
	/* With the account in use but its lists not read yet (the first half minute after a start, or Sony out of
	   reach), the account's games are missing from the list: nothing is removed then, and the file stays. */
	const bool whole = !(c->trophies && c->psn) || psn_lists_read();
	/* Removed: games in the file of the last time that are not sent now. */
	FILE* f = whole ? fopen(PUBLISHED_GAMES, "r") : NULL;
	char line[32];
	while (f && fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = 0;
		bool kept = !line[0];
		for (int i = 0; i < n && !kept; i++) kept = strcmp(line, keys[i]) == 0;
		if (kept) continue;
		char list_config[192], list_state[96];
		discovery_trophy_sensor_topics(line, g_id, list_config, sizeof(list_config), list_state, sizeof(list_state));
		discovery_game_topics(line, g_id, config_topic, sizeof(config_topic), base, sizeof(base));
		snprintf(t, sizeof(t), "%s/icon", base);
		if (publish_text(m, config_topic, "", 1) != 0 || publish_text(m, base, "", 1) != 0 || publish_text(m, t, "", 1) != 0 ||
		    publish_text(m, list_config, "", 1) != 0 || publish_text(m, list_state, "", 1) != 0) {
			fclose(f);
			return -1;
		}
	}
	if (f) fclose(f);
	mkdir(CONFIG_DIRECTORY, 0755);
	f = whole ? fopen(PUBLISHED_GAMES, "w") : NULL;
	g_send_total = n;
	for (int i = 0; i < n; i++) {
		g_send_sent = i;
		if (f) fprintf(f, "%s\n", keys[i]);
		int at = -1;
		for (int k = 0; k < sent_count && at < 0; k++)
			if (strcmp(sent[k].set, keys[i]) == 0) at = k;
		static char attributes[100 * 1024];
		Buf a;
		buf_init(&a, attributes, sizeof(attributes));
		discovery_trophy_game(&games[i], true, &a);
		/* With the account in use, every trophy of the game rides along as one more attribute. */
		/* Not in the first 45 seconds: should building the lists ever take the payload down, the switch on the
		   web page can still be reached after a restart. */
		static long long started;
		if (!started) started = now_ms();
		const char* trophies = c->psn && now_ms() - started > 45000 ? trophy_list_text(&games[i]) : "";
		/* With the account in use a game goes out whole or not yet: after a start the account's lists and each
		   set's trophies take minutes to come back, and a game sent without them would wipe what Home Assistant
		   still holds from before. After ten minutes it goes out as it is. */
		if (c->trophies && c->psn && now_ms() - started < 600000 && (!whole || (games[i].set[0] && !trophies[0]))) continue;
		if (trophies[0] && !a.truncated && a.len + strlen(trophies) + 2 < sizeof(attributes)) {
			buf_rewind(&a, buf_mark(&a) - 1); /* reopen the object */
			buf_addf(&a, "%s}", trophies);
		}
		const unsigned hash = text_hash(attributes);
		if (at >= 0 && sent[at].attributes == hash) continue;
		discovery_game_topics(keys[i], g_id, config_topic, sizeof(config_topic), base, sizeof(base));
		int rc = 0;
		if (at < 0) {
			/* 0.38 sent the trophies as a sensor of their own: that one goes. */
			char list_config[192], list_state[96];
			discovery_trophy_sensor_topics(keys[i], g_id, list_config, sizeof(list_config), list_state, sizeof(list_state));
			rc |= publish_text(m, list_config, "", 1);
			rc |= publish_text(m, list_state, "", 1);
		}
		if (at < 0) {
			/* New this session: discovery, then the game's icon from its trophy set, else from the app. */
			static char entity[2048];
			Buf e;
			buf_init(&e, entity, sizeof(entity));
			if (discovery_game_entity(&games[i], g_id, r, HA_VERSION, config_topic, sizeof(config_topic), &e))
				rc |= publish_text(m, config_topic, entity, 1);
			static unsigned char jpeg[60 * 1024];
			size_t len = 0, size = 0;
			unsigned char* png = games[i].set[0] ? ucp_read(games[i].set, "icon0*", &len, NULL) : NULL;
			if (!png && games[i].title_id[0]) png = read_app_icon(games[i].title_id, &len);
			if (png) size = art_jpeg_width(png, len, TROPHY_ICON_WIDTH, jpeg, sizeof(jpeg));
			free(png);
			if (size == 0 && games[i].icon_url[0]) size = account_icon(keys[i], games[i].icon_url, jpeg, sizeof(jpeg));
			if (size == 0) size = art_placeholder(jpeg, sizeof(jpeg));
			snprintf(t, sizeof(t), "%s/icon", base);
			if (size) rc |= mqtt_publish(m, t, jpeg, size, 1);
			if (sent_count < GAMES_HA_MAX) at = sent_count++, snprintf(sent[at].set, sizeof(sent[at].set), "%s", keys[i]);
		}
		if (!a.truncated) rc |= publish_text(m, base, attributes, 1);
		if (at >= 0) sent[at].attributes = hash;
		if (rc != 0) {
			if (f) fclose(f);
			return -1;
		}
	}
	if (f) fclose(f);
	g_send_sent = n;
	if (publish_screenshot(m, r, force) != 0) return -1;
	return publish_account(m, r, c, force);
}

/* The newest earned trophies of the chosen games, newest first, with names and the game's: the count. */
static int trophy_history_locked(const config* c, trophy_history_item* out, int cap);

/* The MQTT loop and the web API's /api/ha/extras both ask: the reading buffers are shared. */
static int trophy_history(const config* c, trophy_history_item* out, int cap)
{
	static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
	pthread_mutex_lock(&lock);
	const int n = trophy_history_locked(c, out, cap);
	pthread_mutex_unlock(&lock);
	return n;
}

static int trophy_history_locked(const config* c, trophy_history_item* out, int cap)
{
	static trophy_game games[TROPHY_GAMES_MAX];
	int n = selected_trophy_games(c->trophy_games, c->games_off, games, TROPHY_GAMES_MAX);
	int count = 0;
	/* On the heap, made once: large static buffers took the console down (tools/check_static.py). */
	static unsigned char* data;
	if (!data) data = malloc(1 << 20);
	const size_t data_cap = data ? (size_t)(1 << 20) : 0;
	for (int i = 0; i < n; i++) {
		FILE* f = fopen(games[i].file, "rb");
		if (!f) continue;
		size_t len = fread(data, 1, data_cap, f);
		fclose(f);
		trophy_earned earned[TROPHY_HISTORY_SLOTS];
		int got = trophies_earned(data, len, earned, TROPHY_HISTORY_SLOTS);
		for (int k = 0; k < got; k++) {
			/* Kept newest first: insert in place, the oldest falls off the end. */
			int at = count;
			while (at > 0 && out[at - 1].when < earned[k].when) at--;
			if (at >= cap) break;
			if (count < cap) count++;
			memmove(&out[at + 1], &out[at], sizeof(out[0]) * (size_t)(count - 1 - at));
			trophy_history_item* h = &out[at];
			memset(h, 0, sizeof(*h));
			snprintf(h->set, sizeof(h->set), "%s", games[i].set);
			snprintf(h->title_id, sizeof(h->title_id), "%s", games[i].title_id);
			snprintf(h->game, sizeof(h->game), "%s", games[i].name);
			h->id = earned[k].id;
			h->grade = earned[k].grade;
			h->when = earned[k].when;
		}
	}
	/* Names last, only for those kept: German first, else English, as for the games. */
	static const char* const LANGUAGES[] = { "tropmeta_de-DE.json", "tropmeta_en-US.json" };
	for (int i = 0; i < count; i++) {
		for (size_t l = 0; l < sizeof(LANGUAGES) / sizeof(LANGUAGES[0]) && !out[i].name[0]; l++) {
			size_t len = 0;
			char* json = (char*)ucp_read(out[i].set, LANGUAGES[l], &len, NULL);
			if (!json) continue;
			trophies_meta_trophy(json, len, out[i].id, out[i].name, sizeof(out[i].name), out[i].detail, sizeof(out[i].detail));
			free(json);
		}
	}
	return count;
}

/* The trophy history's slots: discovery once per session; attributes and icon when the slot's trophy changed. */
static int publish_trophy_history(mqtt* m, const readings* r, const config* c, bool force)
{
	static unsigned shown[TROPHY_HISTORY_SLOTS + 1];
	static long long seen_at = -1;
	static unsigned seen_choice;
	if (!force && seen_at == g_tgames_at && seen_choice == text_hash(c->trophy_games) + text_hash(c->games_off)) return 0;
	seen_at = g_tgames_at;
	seen_choice = text_hash(c->trophy_games) + text_hash(c->games_off);
	char t[192];
	if (!c->trophies) {
		/* Off: the slots and their retained messages go, once a session. */
		if (!force) return 0;
		for (int slot = 1; slot <= TROPHY_HISTORY_SLOTS; slot++) {
			snprintf(t, sizeof(t), DISCOVERY_PREFIX "/image/ps5_%s/trophy_history_%d/config", g_id, slot);
			if (publish_text(m, t, "", 1) != 0) return -1;
			snprintf(t, sizeof(t), "ps5/%s/trophy_history/%d", g_id, slot);
			if (publish_text(m, t, "", 1) != 0) return -1;
			snprintf(t, sizeof(t), "ps5/%s/trophy_history/%d/icon", g_id, slot);
			if (publish_text(m, t, "", 1) != 0) return -1;
			shown[slot] = 0;
		}
		return 0;
	}
	static trophy_history_item items[TROPHY_HISTORY_SLOTS];
	int n = trophy_history(c, items, TROPHY_HISTORY_SLOTS);
	for (int slot = 1; slot <= TROPHY_HISTORY_SLOTS; slot++) {
		if (force) {
			static char entity[2048];
			Buf e;
			buf_init(&e, entity, sizeof(entity));
			if (discovery_history_entity(slot, g_id, r, HA_VERSION, t, sizeof(t), &e) && publish_text(m, t, entity, 1) != 0)
				return -1;
			shown[slot] = 0;
		}
		const trophy_history_item* h = slot <= n ? &items[slot - 1] : NULL;
		char attributes[1024];
		Buf a;
		buf_init(&a, attributes, sizeof(attributes));
		discovery_history_item(h, &a);
		const unsigned hash = text_hash(attributes);
		if (a.truncated || hash == shown[slot]) continue;
		static unsigned char jpeg[60 * 1024];
		size_t size = 0;
		if (h) {
			char name[32];
			size_t len = 0;
			snprintf(name, sizeof(name), "trop%04d.png", h->id);
			unsigned char* png = ucp_read(h->set, name, &len, NULL);
			if (png) size = art_jpeg_width(png, len, TROPHY_ICON_WIDTH, jpeg, sizeof(jpeg));
			free(png);
		}
		if (size == 0) size = art_placeholder(jpeg, sizeof(jpeg));
		snprintf(t, sizeof(t), "ps5/%s/trophy_history/%d", g_id, slot);
		if (publish_text(m, t, attributes, 1) != 0) return -1;
		snprintf(t, sizeof(t), "ps5/%s/trophy_history/%d/icon", g_id, slot);
		if (size && mqtt_publish(m, t, jpeg, size, 1) != 0) return -1;
		shown[slot] = hash;
	}
	return 0;
}

/* ps5/<id>/game_trophies for the running game, when it changed. */
static bool g_send_trophies = true; /* config "trophies", for this session */
static bool g_trophies_cleared = true;

/* With "trophies" off: the retained trophy messages go, so Home Assistant keeps nothing of them. */
static int clear_trophy_topics(mqtt* m)
{
	if (g_trophies_cleared) return 0;
	static const char* const TOPICS[] = { "trophy_games", "last_trophy", "trophy_icon", "game_trophies" };
	for (size_t i = 0; i < sizeof(TOPICS) / sizeof(TOPICS[0]); i++)
		if (publish_text(m, topic(TOPICS[i]), "", 1) != 0) return -1;
	g_trophies_cleared = true;
	return 0;
}

static void ha_extras_json(Buf* b)
{
	static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
	static config c;
	static readings r;
	static notification_row t;
	static trophy_game tg;
	static trophy_history_item items[TROPHY_HISTORY_SLOTS];
	pthread_mutex_lock(&lock);
	pthread_mutex_lock(&g_lock);
	c = g_config;
	pthread_mutex_unlock(&g_lock);
	sources_read(&r);
	buf_addf(b, "{\"last_trophy\":");
	int total = 0;
	if (c.trophies && notifications_last_trophy(NOTIFICATIONS_PATH, &t)) {
		static unsigned char jpeg[1];
		trophy_icon_jpeg(&t, &total, jpeg, 0); /* only the count of the set's trophies */
		discovery_last_trophy(&t, total, b);
	} else {
		buf_addf(b, "null");
	}
	buf_addf(b, ",\"game_trophies\":");
	/* No game running: the last one played, with "running": false, as MQTT keeps it. */
	char last_id[16] = "";
	if (!r.game_running) {
		long long newest = 0;
		pthread_mutex_lock(&g_playtime_lock);
		for (int i = 0; i < g_totals.count; i++)
			if (g_totals.t[i].last > newest && is_game(g_totals.t[i].id)) {
				newest = g_totals.t[i].last;
				snprintf(last_id, sizeof(last_id), "%s", g_totals.t[i].id);
			}
		pthread_mutex_unlock(&g_playtime_lock);
	}
	const char* shown = r.game_running ? r.game_id : last_id;
	if (c.trophies && shown[0] && game_trophies(shown, &tg)) discovery_game_trophies(&tg, r.game_running, b);
	else buf_addf(b, "null");
	buf_addf(b, ",\"history\":[");
	const int n = c.trophies ? trophy_history(&c, items, TROPHY_HISTORY_SLOTS) : 0;
	for (int i = 0; i < TROPHY_HISTORY_SLOTS; i++) {
		if (i) buf_addf(b, ",");
		discovery_history_item(i < n ? &items[i] : NULL, b);
	}
	/* The titles of the game select, the list MQTT offers (ShadowMountPlus, games and homebrew alike). Read here
	   rather than taken from the MQTT loop, which does not run without a broker; a failed read keeps the last. */
	static game_entry titles[GAMES_MAX], next[GAMES_MAX];
	static int title_count;
	const int read = sources_read_games(next, GAMES_MAX);
	if (read >= 0) memcpy(titles, next, sizeof(next)), title_count = read;
	buf_addf(b, "],\"titles\":[");
	for (int i = 0; i < title_count; i++) {
		buf_addf(b, "%s{\"id\":\"%s\",\"name\":\"", i ? "," : "", titles[i].title_id);
		add_json_text(b, titles[i].name);
		buf_addf(b, "\"}");
	}
	char selected[sizeof(g_selected)];
	pthread_mutex_lock(&g_lock);
	snprintf(selected, sizeof(selected), "%s", g_selected);
	pthread_mutex_unlock(&g_lock);
	buf_addf(b, "],\"selected\":\"%s\"}", selected);
	pthread_mutex_unlock(&lock);
}

static int publish_game_trophies(mqtt* m, const readings* r, bool force)
{
	if (!g_send_trophies) return 0;
	static char last[1536];
	static trophy_game tg, previous;
	static bool had;
	char storage[1536];
	Buf b;
	buf_init(&b, storage, sizeof(storage));
	/* No game: the last game's progress stays, with "running": false; nothing yet sends nothing. */
	bool have = r->game_running && game_trophies(r->game_id, &tg);
	if (have) previous = tg, had = true;
	if (!had) return 0;
	discovery_game_trophies(&previous, have, &b);
	if (b.truncated || (!force && strcmp(storage, last) == 0)) return 0;
	snprintf(last, sizeof(last), "%s", storage);
	return publish_text(m, topic("game_trophies"), storage, 1);
}

static int publish_last_trophy(mqtt* m)
{
	if (!g_send_trophies) return 0;
	if (!take_flag(&g_trophy_due)) return 0;
	static notification_row t;
	if (!notifications_last_trophy(NOTIFICATIONS_PATH, &t) || t.id == g_trophy_sent) return 0;
	static unsigned char jpeg[60 * 1024];
	int total = 0;
	size_t size = trophy_icon_jpeg(&t, &total, jpeg, sizeof(jpeg));
	static char storage[1024];
	Buf b;
	buf_init(&b, storage, sizeof(storage));
	discovery_last_trophy(&t, total, &b);
	if (b.truncated || publish_text(m, topic("last_trophy"), storage, 1) != 0) return b.truncated ? 0 : -1;
	if (size == 0) size = art_placeholder(jpeg, sizeof(jpeg));
	if (size > 0 && mqtt_publish(m, topic("trophy_icon"), jpeg, size, 1) != 0) return -1;
	g_trophy_sent = t.id;
	return 0;
}

static int publish_all_discovery(mqtt* m, const readings* r, const config* c)
{
	if (publish_discovery(m, r, c->power_actions) != 0 || publish_chain_discovery(m, r) != 0) return -1;
	if (c->extended) read_details();
	if (publish_details_discovery(m, r, c->extended) != 0) return -1;
	return g_games_count >= 0 ? publish_games_discovery(m, r) : 0;
}

/* A rich notification with Home Assistant's icon, for what a start did. */
static void tell(const char* text)
{
	notify_rich("Home Assistant", text, access(ICON_PATH, R_OK) == 0 ? ICON_URL : NULL);
}

/* The process list the commands read, apart from the MQTT loop's g_processes; under g_command_lock. */
static char g_command_processes[PROCS_MAX][20];

static bool game_runs(void)
{
	int count = procs_names(g_command_processes, PROCS_MAX);
	for (int i = 0; i < count; i++)
		if (strcmp(g_command_processes[i], "eboot.bin") == 0) return true;
	return false;
}

static void start_payload(const char* object)
{
	static long long last;
	char text[160], error[128];
	const chain_payload* p = NULL;
	for (int i = 0; i < g_chain_count; i++)
		if (strcmp(g_chain[i].object, object) == 0) p = &g_chain[i];
	if (!p || !p->can_start) return; /* not a button this payload offers */
	if (last && now_ms() - last < 10000) return;
	last = now_ms();
	int count = procs_names(g_command_processes, PROCS_MAX);
	int running = chain_running(p, (const char(*)[20])g_command_processes, count);
	if (running != 0) {
		snprintf(text, sizeof(text), running > 0 ? "%s runs already" : "%s: cannot tell whether it runs", p->name);
		tell(text);
		return;
	}
	if (launch_payload(p->path, error, sizeof(error)) != 0) snprintf(text, sizeof(text), "%s did not start: %s", p->name, error);
	else snprintf(text, sizeof(text), "Starting %s", p->name);
	tell(text);
}

static void start_game(void)
{
	static long long last;
	char text[200], error[128];
	if (last && now_ms() - last < 10000) return;
	last = now_ms();
	if (!g_selected[0]) {
		tell("Choose a game to start first");
		return;
	}
	const char* name = g_selected;
	for (int i = 0; i < g_games_count; i++)
		if (strcmp(g_games[i].title_id, g_selected) == 0) name = g_games[i].name;
	if (game_runs()) {
		snprintf(text, sizeof(text), "A game runs: close it first to start %s", name);
		tell(text);
		return;
	}
	int code = 0;
	if (launch_title(g_selected, &code, error, sizeof(error)) != 0) {
		/* A start once answered non-zero and still worked (decision log D14): look before saying it failed. */
		sleep(3);
		if (code == 0 || !game_runs()) {
			snprintf(text, sizeof(text), "%s did not start: %s", name, error);
			tell(text);
		}
		return;
	}
	snprintf(text, sizeof(text), "Starting %s", name);
	tell(text);
}

/* Rest mode or power off, when allowed: says so on the TV, marks the device offline (the session will not
   say goodbye from rest mode), then asks the system. */
static void power_action(const command* c, mqtt* m, const config* conf)
{
	static long long last;
	const char* reason;
	const bool rest = c->kind == COMMAND_REST;
	if (!power_allowed(conf->power_actions, last, now_ms(), &reason)) {
		printf("PS Export Bridge: %s refused: %s\n", rest ? "rest mode" : "power off", reason);
		return;
	}
	last = now_ms();
	notify_rich("Home Assistant", rest ? "Rest mode" : "Turning off", access(ICON_PATH, R_OK) == 0 ? ICON_URL : NULL);
	char will[64];
	snprintf(will, sizeof(will), "ps5/%s/availability", g_id);
	/* Over MQTT the console says it goes; asked over the web API there is no connection to say it on. */
	if (m) publish_text(m, will, "offline", 1);
	sleep(2); /* the notification shows, and the message leaves */
	int rc = rest ? power_rest() : power_off();
	if (rc != 0) {
		printf("PS Export Bridge: %s failed: 0x%08x\n", rest ? "rest mode" : "power off", (unsigned)rc);
		if (m) publish_text(m, will, "online", 1);
		notify(rest ? "PS Export Bridge: rest mode did not start" : "PS Export Bridge: the PS5 did not turn off");
	}
}

typedef struct {
	mqtt* m;
	const config* conf;
} session_context;

/* ---- a picture for a notification's icon ---- */

#define NOTIFY_IMAGE_DIR CONFIG_DIRECTORY "/notify"
#define NOTIFY_IMAGE_SIDE 512             /* the longer side of the stored PNG */
#define NOTIFY_IMAGE_MAX (2L * 1024 * 1024) /* the largest picture fetched */

/* Fetches the picture at url, stores it as a PNG the system UI can read, and gives the address the UI knows it by
   (/user/data/...), or NULL when anything fails: the notification then shows Home Assistant's icon. Each picture
   gets a new name, so the UI cannot show an older one it remembered; the ones before are removed. */
static const char* notify_image(const char* url, bool cover)
{
	static char address[160];
	char host[128], path[512], file[160];
	int port = 0;
	if (!http_parse_url(url, host, sizeof(host), &port, path, sizeof(path))) return NULL;
	mkdir(CONFIG_DIRECTORY, 0755);
	mkdir(NOTIFY_IMAGE_DIR, 0755);
	chmod(NOTIFY_IMAGE_DIR, 0755);
	snprintf(file, sizeof(file), "%s/download.tmp", NOTIFY_IMAGE_DIR);
	if (http_download(host, port, path, file, NOTIFY_IMAGE_MAX, 8000) != 0) return NULL;
	FILE* f = fopen(file, "rb");
	/* On the heap, made once: large static buffers took the console down (tools/check_static.py). */
	static unsigned char* data;
	if (!data) data = malloc(NOTIFY_IMAGE_MAX);
	const size_t data_cap = data ? (size_t)(NOTIFY_IMAGE_MAX) : 0;
	size_t len = f && data ? fread(data, 1, data_cap, f) : 0; /* no buffer when malloc failed */
	if (f) fclose(f);
	unlink(file);
	int png_len = 0;
	unsigned char* png = art_png(data, len, NOTIFY_IMAGE_SIDE, cover, &png_len);
	if (!png) return NULL;
	/* The ones before go first. */
	DIR* d = opendir(NOTIFY_IMAGE_DIR);
	struct dirent* e;
	while (d && (e = readdir(d)) != NULL) {
		if (strncmp(e->d_name, "image-", 6) != 0) continue;
		snprintf(file, sizeof(file), "%s/%s", NOTIFY_IMAGE_DIR, e->d_name);
		unlink(file);
	}
	if (d) closedir(d);
	const long long stamp = now_ms();
	snprintf(file, sizeof(file), "%s/image-%lld.png", NOTIFY_IMAGE_DIR, stamp);
	f = fopen(file, "wb");
	bool ok = f && fwrite(png, 1, (size_t)png_len, f) == (size_t)png_len;
	if (f && fclose(f) != 0) ok = false;
	free(png);
	if (!ok) return NULL;
	chmod(file, 0644);
	/* /data is the payload's name for /user/data; the system UI only knows the latter (see ICON_URL). */
	snprintf(address, sizeof(address), "/user%s/image-%lld.png", NOTIFY_IMAGE_DIR, stamp);
	return address;
}

/* Carries out a command, with g_command_lock held. Notifications at most one per 2 seconds. */
static void run(const command* c, const session_context* s)
{
	static long long last_notify;
	switch (c->kind) {
	case COMMAND_NOTIFY:
		if (now_ms() - last_notify < 2000) return;
		last_notify = now_ms();
		{
			const char* icon = c->image[0] ? notify_image(c->image, c->image_cover) : NULL;
			if (!icon && access(ICON_PATH, R_OK) == 0) icon = ICON_URL;
			notify_rich(c->title[0] ? c->title : "Home Assistant", c->text, icon);
		}
		break;
	case COMMAND_REST:
	case COMMAND_POWER_OFF:
		power_action(c, s->m, s->conf);
		break;
	case COMMAND_START_PAYLOAD:
		start_payload(c->text);
		break;
	case COMMAND_SELECT_GAME:
		pthread_mutex_lock(&g_lock); /* ha_extras_json reads it without the command lock */
		snprintf(g_selected, sizeof(g_selected), "%s", c->text);
		pthread_mutex_unlock(&g_lock);
		break;
	case COMMAND_START_GAME:
		start_game();
		break;
	default:
		break;
	}
}

/* A command from the web API, as if it had come over MQTT: the same checks (discovery_command) and the same
   actions (run), without a connection to the broker. */
static void web_command(const char* action, const char* body, char* scratch, size_t cap, http_response* out)
{
	char topic[96];
	static config conf;
	snprintf(topic, sizeof(topic), "ps5/%s/command/%.40s", g_id, action);
	pthread_mutex_lock(&g_command_lock);
	const command c = discovery_command(g_id, topic, strlen(topic), (const unsigned char*)body, strlen(body));
	if (c.kind == COMMAND_NONE) {
		pthread_mutex_unlock(&g_command_lock);
		out->code = 400;
		snprintf(scratch, cap, "{\"error\":\"unknown command or not valid\"}");
		return;
	}
	pthread_mutex_lock(&g_lock);
	conf = g_config;
	pthread_mutex_unlock(&g_lock);
	const session_context s = { NULL, &conf };
	run(&c, &s);
	pthread_mutex_unlock(&g_command_lock);
	snprintf(scratch, cap, "{\"ok\":true}");
}

static volatile int g_rediscover; /* Home Assistant came back: send discovery again */

static void on_message(const char* t, size_t t_len, const unsigned char* payload, size_t len, void* context)
{
	static const char status[] = DISCOVERY_PREFIX "/status";
	if (t_len == sizeof(status) - 1 && memcmp(t, status, t_len) == 0) {
		if (len == 6 && memcmp(payload, "online", 6) == 0) g_rediscover = 1;
		return;
	}
	pthread_mutex_lock(&g_command_lock);
	command c = discovery_command(g_id, t, t_len, payload, len);
	run(&c, (const session_context*)context);
	pthread_mutex_unlock(&g_command_lock);
}

#define GAME_CHECK_MS 5000 /* how often the session looks whether a game started or stopped */

/* Seconds to the next state message: faster while a game runs. */
static int publish_interval(const config* c, const readings* r)
{
	return r->game_running ? c->interval : c->interval_idle;
}

/* One connection: until it drops, the config changes, or the console slept. Returns 0 when it was used. */
static int session(const config* c)
{
	static mqtt m;
	char client[32], will[64];
	snprintf(client, sizeof(client), "ps5-%s", g_id);
	snprintf(will, sizeof(will), "ps5/%s/availability", g_id);
	mqtt_options o = { client, c->username, c->password, will, "offline", 30 };
	discovery_set_device_name(c->device_name);
	discovery_set_trophies(c->trophies);
	g_send_trophies = c->trophies;
	g_trophies_cleared = c->trophies; /* off: the retained trophy topics are emptied once, below */
	set_status("connecting", "");
	int rc = mqtt_connect(&m, c->host, c->port, &o, 5000);
	if (rc != 0) {
		set_status("disconnected", rc == 4 || rc == 5 ? "the broker refused the username or password"
		                               : rc > 0     ? "the broker refused the connection"
		                                            : "the broker does not answer");
		return -1;
	}
	readings r;
	sources_read(&r);
	fill_playtime(&r);
	if (reading_events(&m, &r) != 0) {
		mqtt_close(&m);
		set_status("disconnected", "the connection dropped");
		return -1;
	}
	session_context context = { &m, c };
	load_chain();
	g_art_due = true;
	set_flag(&g_trophy_due);
	g_trophy_sent = 0;
	if (publish_all_discovery(&m, &r, c) != 0 || publish_text(&m, will, "online", 1) != 0 ||
	    mqtt_subscribe(&m, topic("command/#")) != 0 || mqtt_subscribe(&m, DISCOVERY_PREFIX "/status") != 0 ||
	    publish_state(&m, &r) != 0 || publish_chain_state(&m) != 0 || publish_art(&m, &r) != 0 || publish_last_trophy(&m) != 0 || publish_game_trophies(&m, &r, true) != 0 || clear_trophy_topics(&m) != 0 ||
	    publish_trophy_games(&m, &r, c, true) != 0 || publish_trophy_history(&m, &r, c, true) != 0 ||
	    (c->extended && publish_details(&m, &r) != 0)) {
		mqtt_close(&m);
		set_status("disconnected", "the connection dropped");
		return -1;
	}
	set_status("connected", "");
	fetch_icon(c->host);
	static int greeted;
	if (!greeted) {
		greeted = 1;
		notify("PS Export Bridge: connected to Home Assistant");
	}
	long long next = now_ms() + (long long)publish_interval(c, &r) * 1000;
	long long next_check = now_ms() + GAME_CHECK_MS;
	long long next_events = now_ms();
	long long next_games = now_ms();
	time_t wall = time(NULL);
	for (;;) {
		if (g_quit || g_reconfigured) break;
		/* A jump of the wall clock: the console slept, and rest mode closed the socket without telling. */
		time_t now = time(NULL);
		if (now - wall > 5) break;
		wall = now;
		if (mqtt_poll(&m, 500, on_message, &context) != 0) break;
		if (g_rediscover) {
			g_rediscover = 0;
			if (publish_all_discovery(&m, &r, c) != 0 || publish_trophy_games(&m, &r, c, true) != 0 ||
			    publish_trophy_history(&m, &r, c, true) != 0)
				break;
		}
		if (now_ms() >= next_check) {
			/* A game started or stopped: send at once, not at the end of the slower idle interval. */
			static readings check;
			sources_read(&check);
			if (check.game_running != r.game_running || strcmp(check.game_id, r.game_id) != 0) next = 0;
			next_check = now_ms() + GAME_CHECK_MS;
		}
		if (now_ms() >= next) {
			sources_read(&r);
			fill_playtime(&r);
			if (publish_state(&m, &r) != 0 || reading_events(&m, &r) != 0 || publish_art(&m, &r) != 0 ||
			    publish_game_trophies(&m, &r, false) != 0 || publish_trophy_games(&m, &r, c, false) != 0 ||
			    publish_trophy_history(&m, &r, c, false) != 0)
				break;
			if (c->extended && publish_details(&m, &r) != 0) break;
			if (load_chain() && publish_chain_discovery(&m, &r) != 0) break;
			if (publish_chain_state(&m) != 0) break;
			next = now_ms() + (long long)publish_interval(c, &r) * 1000;
		}
		if (g_games_due || now_ms() >= next_games) {
			g_games_due = 0;
			if (refresh_games(&m, &r) != 0) break;
			next_games = now_ms() + GAMES_REFRESH_MS;
		}
		if (now_ms() >= next_events) {
			if (publish_ring(&m) != 0 || publish_last_trophy(&m) != 0) break;
			next_events = now_ms() + EVENTS_TICK_MS;
		}
	}
	/* A clean goodbye: the will only fires when the connection is lost. */
	publish_text(&m, will, "offline", 1);
	mqtt_close(&m);
	set_status("disconnected", "");
	return 0;
}

/* In libkernel. The ELF loader names a payload sent to it "payload.elf"; this name is what process lists
   (pldmgr, PayLoader) show instead. At most 19 characters, ending in ".elf" so they count it as a payload. */
int sceKernelSetProcessName(const char* name);

/* Connects to the local API port; -1 when nothing listens there. */
static int connect_local_api(void)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0) return -1;
	struct sockaddr_in addr;
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	addr.sin_port = htons((uint16_t)API_PORT);
	if (connect(fd, (struct sockaddr*)&addr, sizeof(addr)) != 0) {
		close(fd);
		return -1;
	}
	return fd;
}

/* A copy loaded while an older one runs (an update from a payload loader) takes over: it asks the older one to
   quit and waits up to 15 s for its port. Two copies would share one MQTT client ID and push each other off the
   broker. */
static void stop_older_copy(void)
{
	int fd = connect_local_api();
	if (fd < 0) return;
	struct timeval wait = { .tv_sec = 2, .tv_usec = 0 }; /* an answer that never ends must not hold up the start */
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof(wait));
	static const char quit[] = "POST /quit HTTP/1.0\r\nContent-Length: 0\r\n\r\n";
	(void)!write(fd, quit, sizeof(quit) - 1);
	char sink[256];
	while (read(fd, sink, sizeof(sink)) > 0) {}
	close(fd);
	for (int i = 0; i < 30; i++) {
		usleep(500 * 1000);
		fd = connect_local_api();
		if (fd < 0) return;
		close(fd);
	}
}

int main(void)
{
	sceKernelSetProcessName("ps5-export-bridge.elf");
	stop_older_copy();
	signal(SIGPIPE, SIG_IGN);
	console_id();
	events_init(&g_events);
	notifications_init(&g_notifications, NOTIFICATIONS_PATH);
	char error[128];
	config_migrate("/data/ps5-ha", "/data/ps5-homeassistant");
	if (!config_load(&g_config, error, sizeof(error))) {
		set_status("not configured", error);
		config_defaults(&g_config);
	}
	measure_set(g_config.measure);
	collect_start();
	media_token_load(); /* before the web thread, which hands the token out */
	pthread_t api, web;
	pthread_create(&api, NULL, serve_api, NULL);
	pthread_create(&web, NULL, serve_web, NULL);
	pthread_t counter;
	pthread_create(&counter, NULL, count_playtime, NULL);
	pthread_t psn;
	pthread_create(&psn, NULL, psn_keep_fresh, NULL);
	pthread_t watcher;
	pthread_create(&watcher, NULL, watch_events, NULL);
	pthread_detach(watcher);
	mediasrv_start(CAPTURES_ROOT, g_media_token);
	announce();
	pthread_detach(counter);
	int backoff = 1;
	while (!g_quit) {
		pthread_mutex_lock(&g_lock);
		config c = g_config;
		g_reconfigured = 0;
		pthread_mutex_unlock(&g_lock);
		if (strcmp(c.link, "integration") == 0) {
			/* the PS Export Bridge integration asks the web API itself; the broker's settings stay for a switch back. */
			set_status("integration", "");
			sleep(1);
			continue;
		}
		if (!config_ready(&c)) {
			set_status("not configured", "");
			sleep(1);
			continue;
		}
		if (session(&c) == 0) {
			backoff = 1;
			continue;
		}
		/* Wait before the next try, but not past a new config. */
		for (int i = 0; i < backoff && !g_quit && !g_reconfigured; i++) sleep(1);
		if (backoff < 60) backoff *= 2;
	}
	pthread_join(api, NULL);
	pthread_join(web, NULL);
	return 0;
}
