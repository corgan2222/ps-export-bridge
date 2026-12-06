#include "config.h"

#include "json.h"
#include "measure.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

void config_defaults(config* out)
{
	memset(out, 0, sizeof(*out));
	out->port = 1883;
	out->interval = 10;
	out->interval_idle = 60;
	out->trophies = true;
	out->power_actions = true; /* rest mode and power off buttons, on until turned off */
	snprintf(out->link, sizeof(out->link), "mqtt");
	snprintf(out->device_name, sizeof(out->device_name), "PS5");
	out->measure = MEASURE_SAFE;
}

bool config_ready(const config* c)
{
	return c->host[0] != 0;
}

bool config_migrate(const char* old_directory, const char* older_directory)
{
	if (access(CONFIG_PATH, F_OK) == 0) return false;
	DIR* d = opendir(old_directory);
	if (!d) {
		old_directory = older_directory;
		d = opendir(old_directory);
	}
	if (!d) return false;
	mkdir(CONFIG_DIRECTORY, 0755);
	bool copied = false;
	struct dirent* e;
	while ((e = readdir(d)) != NULL) {
		char from[320], to[320];
		snprintf(from, sizeof(from), "%s/%s", old_directory, e->d_name);
		snprintf(to, sizeof(to), "%s/%s", CONFIG_DIRECTORY, e->d_name);
		struct stat st;
		if (e->d_name[0] == '.' || stat(from, &st) != 0 || !S_ISREG(st.st_mode)) continue;
		FILE* in = fopen(from, "rb");
		FILE* out = in ? fopen(to, "wb") : NULL;
		char chunk[4096];
		size_t n;
		while (out && (n = fread(chunk, 1, sizeof(chunk), in)) > 0) fwrite(chunk, 1, n, out);
		if (out) {
			fclose(out);
			chmod(to, st.st_mode & 0777); /* config.json keeps 0600, the icon stays readable by all */
			copied = true;
		}
		if (in) fclose(in);
	}
	closedir(d);
	return copied;
}

static bool fail(char* error, size_t size, const char* text)
{
	snprintf(error, size, "%s", text);
	return false;
}

/* A host name or IPv4 address: letters, digits, dots and hyphens. */
static bool valid_host(const char* text, size_t len)
{
	if (len == 0 || len > 253) return false;
	for (size_t i = 0; i < len; i++) {
		char c = text[i];
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-'))
			return false;
	}
	return true;
}

/* No control characters (they would only end up in the MQTT packet), no quote or backslash: the JSON reader
   keeps escapes as written, so those could not be stored and read back unchanged. */
static bool printable(const char* text, size_t len)
{
	for (size_t i = 0; i < len; i++)
		if ((unsigned char)text[i] < 32 || text[i] == 127 || text[i] == '"' || text[i] == '\\') return false;
	return true;
}

static bool copy_string(const json_node* n, char* out, size_t cap)
{
	if (n->type != JSON_STRING || n->length >= cap) return false;
	memcpy(out, n->text, n->length);
	out[n->length] = 0;
	return true;
}

bool config_parse(const char* text, size_t length, config* out, char* error, size_t error_size)
{
	static json_document doc;
	if (!json_parse(&doc, text, length) || doc.nodes[0].type != JSON_OBJECT)
		return fail(error, error_size, "not a JSON object");
	config c = *out;
	const json_node* root = &doc.nodes[0];
	const json_node* n;
	if ((n = json_member(&doc, root, "host")) != NULL) {
		if (n->type != JSON_STRING || !valid_host(n->text, n->length) || !copy_string(n, c.host, sizeof(c.host)))
			return fail(error, error_size, "host: a name or IPv4 address");
	}
	if ((n = json_member(&doc, root, "port")) != NULL) {
		if (n->type != JSON_NUMBER || n->number < 1 || n->number > 65535)
			return fail(error, error_size, "port: 1-65535");
		c.port = (int)n->number;
	}
	if ((n = json_member(&doc, root, "device_name")) != NULL) {
		if (!copy_string(n, c.device_name, sizeof(c.device_name)) || !c.device_name[0] ||
		    !printable(c.device_name, strlen(c.device_name)))
			return fail(error, error_size, "device_name: 1-64 bytes, without quotes or backslashes");
	}
	if ((n = json_member(&doc, root, "username")) != NULL) {
		if (!copy_string(n, c.username, sizeof(c.username)) || !printable(c.username, strlen(c.username)))
			return fail(error, error_size, "username: text without quotes or backslashes, up to 64 bytes");
	}
	if ((n = json_member(&doc, root, "password")) != NULL) {
		if (!copy_string(n, c.password, sizeof(c.password)) || !printable(c.password, strlen(c.password)))
			return fail(error, error_size, "password: text without quotes or backslashes, up to 128 bytes");
	} else if (strcmp(c.host, out->host) != 0) {
		/* Another broker without a password: the stored one is not handed to it. */
		c.password[0] = 0;
	}
	if ((n = json_member(&doc, root, "web_password")) != NULL) {
		if (!copy_string(n, c.web_password, sizeof(c.web_password)) || !printable(c.web_password, strlen(c.web_password)))
			return fail(error, error_size, "web_password: text without quotes or backslashes, up to 128 bytes");
	}
	if ((n = json_member(&doc, root, "interval")) != NULL) {
		if (n->type != JSON_NUMBER || n->number < 5 || n->number > 300)
			return fail(error, error_size, "interval: 5-300 seconds");
		c.interval = (int)n->number;
	}
	if ((n = json_member(&doc, root, "interval_idle")) != NULL) {
		if (n->type != JSON_NUMBER || n->number < 5 || n->number > 600)
			return fail(error, error_size, "interval_idle: 5-600 seconds");
		c.interval_idle = (int)n->number;
	}
	if ((n = json_member(&doc, root, "trophies")) != NULL) {
		if (n->type != JSON_BOOL) return fail(error, error_size, "trophies: true or false");
		c.trophies = n->number != 0;
	}
	if ((n = json_member(&doc, root, "power_actions")) != NULL) {
		if (n->type != JSON_BOOL) return fail(error, error_size, "power_actions: true or false");
		c.power_actions = n->number != 0;
	}
	if ((n = json_member(&doc, root, "psn")) != NULL) {
		if (n->type != JSON_BOOL) return fail(error, error_size, "psn: true or false");
		c.psn = n->number != 0;
	}
	if ((n = json_member(&doc, root, "link")) != NULL) {
		if (n->type != JSON_STRING || !((n->length == 4 && memcmp(n->text, "mqtt", 4) == 0) ||
		                                (n->length == 11 && memcmp(n->text, "integration", 11) == 0) ||
		                                (n->length == 4 && memcmp(n->text, "both", 4) == 0)))
			return fail(error, error_size, "link: mqtt, integration or both");
		memcpy(c.link, n->text, n->length);
		c.link[n->length] = 0;
	}
	if ((n = json_member(&doc, root, "detail")) != NULL) {
		if (n->type != JSON_STRING || !((n->length == 5 && memcmp(n->text, "basic", 5) == 0) ||
		                                (n->length == 8 && memcmp(n->text, "extended", 8) == 0)))
			return fail(error, error_size, "detail: basic or extended");
		c.extended = n->length == 8;
	}
	if ((n = json_member(&doc, root, "trophy_games")) != NULL) {
		/* Trophy set names (NPWR12345_00), title IDs (PPSA12345) and commas only: the list goes into the file as it is. */
		bool valid = n->type == JSON_STRING && copy_string(n, c.trophy_games, sizeof(c.trophy_games));
		for (const char* p = c.trophy_games; valid && *p; p++)
			valid = (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == ',';
		if (!valid) return fail(error, error_size, "trophy_games: trophy set names or title IDs, comma-separated");
	}
	if ((n = json_member(&doc, root, "games_off")) != NULL) {
		bool valid = n->type == JSON_STRING && copy_string(n, c.games_off, sizeof(c.games_off));
		for (const char* p = c.games_off; valid && *p; p++)
			valid = (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == ',';
		if (!valid) return fail(error, error_size, "games_off: trophy set names or title IDs, comma-separated");
	}
	if ((n = json_member(&doc, root, "measure")) != NULL) {
		if (n->type != JSON_STRING || !measure_parse(n->text, n->length, &c.measure))
			return fail(error, error_size, "measure: names of measurements, comma-separated");
	}
	*out = c;
	return true;
}

bool config_load(config* out, char* error, size_t error_size)
{
	config_defaults(out);
	FILE* f = fopen(CONFIG_PATH, "r");
	if (f == NULL) {
		if (errno == ENOENT) return true;
		return fail(error, error_size, "config.json can't be read");
	}
	static char text[CONFIG_MAX_SIZE];
	size_t n = fread(text, 1, sizeof(text) - 1, f);
	int too_big = !feof(f);
	fclose(f);
	if (too_big) return fail(error, error_size, "config.json is too large");
	text[n] = 0;
	return config_parse(text, n, out, error, error_size);
}

/* A JSON string with quotes and backslashes escaped (the fields hold no control characters). */
static void json_string(char* out, size_t cap, const char* text)
{
	size_t j = 0;
	if (cap < 3) return;
	out[j++] = '"';
	for (size_t i = 0; text[i] && j + 3 < cap; i++) {
		if (text[i] == '"' || text[i] == '\\') out[j++] = '\\';
		out[j++] = text[i];
	}
	out[j++] = '"';
	out[j] = 0;
}

bool config_save(const config* c, char* error, size_t error_size)
{
	char host[300], user[150], pass[280], web[280], name[150], measure[400];
	json_string(web, sizeof(web), c->web_password);
	measure_csv(c->measure, measure, sizeof(measure));
	json_string(name, sizeof(name), c->device_name);
	json_string(host, sizeof(host), c->host);
	json_string(user, sizeof(user), c->username);
	json_string(pass, sizeof(pass), c->password);
	mkdir(CONFIG_DIRECTORY, 0755); /* readable: the notification icon sits here too (see main.c) */
	const char* temporary = CONFIG_PATH ".new";
	FILE* f = fopen(temporary, "w");
	if (f == NULL) return fail(error, error_size, "config.json can't be written");
	/* No broker yet (only measurements chosen): leave "host" out, since an empty one would not load again. */
	char host_line[340] = "";
	if (c->host[0]) snprintf(host_line, sizeof(host_line), "\n  \"host\": %s,", host);
	int written = fprintf(f,
	                      "{%s\n  \"device_name\": %s,\n  \"port\": %d,\n  \"username\": %s,\n  \"password\": %s,\n  \"web_password\": %s,\n  \"interval\": %d,\n  \"interval_idle\": %d,\n"
	                      "  \"power_actions\": %s,\n  \"trophies\": %s,\n  \"psn\": %s,\n  \"link\": \"%s\",\n  \"detail\": \"%s\",\n  \"trophy_games\": \"%s\",\n  \"games_off\": \"%s\",\n  \"measure\": \"%s\"\n}\n",
	                      host_line, name, c->port, user, pass, web, c->interval, c->interval_idle, c->power_actions ? "true" : "false",
	                      c->trophies ? "true" : "false", c->psn ? "true" : "false", c->link,
	                      c->extended ? "extended" : "basic", c->trophy_games, c->games_off, measure);
	int closed = fclose(f);
	if (written < 0 || closed != 0 || rename(temporary, CONFIG_PATH) != 0) {
		unlink(temporary);
		return fail(error, error_size, "config.json can't be written");
	}
	chmod(CONFIG_PATH, 0600);
	return true;
}

void config_public_json(const config* c, char* out, size_t cap)
{
	char host[300], user[150], name[150], measure[400];
	json_string(host, sizeof(host), c->host);
	json_string(name, sizeof(name), c->device_name);
	json_string(user, sizeof(user), c->username);
	measure_csv(c->measure, measure, sizeof(measure));
	snprintf(out, cap, "{\"host\":%s,\"device_name\":%s,\"port\":%d,\"username\":%s,\"password_set\":%s,\"web_password_set\":%s,\"interval\":%d,\"interval_idle\":%d,\"power_actions\":%s,\"trophies\":%s,\"psn\":%s,\"link\":\"%s\","
	                   "\"detail\":\"%s\",\"trophy_games\":\"%s\",\"games_off\":\"%s\",\"measure\":\"%s\"}",
	         host, name, c->port, user, c->password[0] ? "true" : "false", c->web_password[0] ? "true" : "false", c->interval, c->interval_idle, c->power_actions ? "true" : "false",
	         c->trophies ? "true" : "false", c->psn ? "true" : "false", c->link, c->extended ? "extended" : "basic", c->trophy_games, c->games_off, measure);
}
