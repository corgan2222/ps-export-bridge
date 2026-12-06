#include "nanodns.h"

#include <ctype.h>
#include <fnmatch.h>
#include <stdio.h>
#include <string.h>

/* The next line of the text without its line end and outer blanks, in lower case; false at the end. */
static bool next_line(const char** at, char* line, size_t cap)
{
	const char* s = *at;
	if (!s || !*s) return false;
	const char* end = strchr(s, '\n');
	size_t len = end ? (size_t)(end - s) : strlen(s);
	*at = end ? end + 1 : s + len;
	while (len && isspace((unsigned char)*s)) s++, len--;
	while (len && isspace((unsigned char)s[len - 1])) len--;
	if (len >= cap) len = cap - 1;
	for (size_t i = 0; i < len; i++) line[i] = (char)tolower((unsigned char)s[i]);
	line[len] = 0;
	return true;
}

/* Calls each(key, value, user) for every "key=value" or bare "key" line of a section, comments left out; stops
   when each answers true, and answers that. */
static bool each_entry(const char* ini, const char* section, bool (*each)(const char*, const char*, void*), void* user)
{
	char line[256], wanted[64];
	bool inside = false;
	snprintf(wanted, sizeof(wanted), "[%s]", section);
	while (next_line(&ini, line, sizeof(line))) {
		if (!line[0] || line[0] == '#' || line[0] == ';') continue;
		if (line[0] == '[') {
			inside = strcmp(line, wanted) == 0;
			continue;
		}
		if (!inside) continue;
		char* value = strchr(line, '=');
		if (value) {
			/* "key = value" reads like "key=value". */
			for (char* e = value; e > line && isspace((unsigned char)e[-1]); e--) e[-1] = 0;
			*value++ = 0;
			while (isspace((unsigned char)*value)) value++;
		}
		if (each(line, value ? value : "", user)) return true;
	}
	return false;
}

typedef struct {
	const char* host;
	char* rule;
	size_t cap;
} lookup;

static bool matches(const char* mask, const char* value, void* user)
{
	lookup* l = user;
	if (fnmatch(mask, l->host, 0) != 0) return false;
	if (l->rule) snprintf(l->rule, l->cap, "%s%s%s", mask, value[0] ? "=" : "", value);
	return true;
}

bool nanodns_override(const char* ini, const char* host, char* rule, size_t cap)
{
	char lower[256];
	size_t n = 0;
	for (; host && host[n] && n + 1 < sizeof(lower); n++) lower[n] = (char)tolower((unsigned char)host[n]);
	lower[n] = 0;
	if (rule && cap) rule[0] = 0;
	if (!ini || !n) return false;
	lookup free_pass = { lower, NULL, 0 }, caught = { lower, rule, cap };
	if (each_entry(ini, "exceptions", matches, &free_pass)) return false;
	return each_entry(ini, "overrides", matches, &caught);
}

static bool doh_server(const char* key, const char* value, void* user)
{
	/* Public resolvers that answer DNS over HTTPS at their bare address, with a certificate for that address. */
	static const struct {
		const char* address;
		const char* url;
	} KNOWN[] = { { "1.1.1.1", "https://1.1.1.1/dns-query" }, { "1.0.0.1", "https://1.0.0.1/dns-query" },
		      { "8.8.8.8", "https://8.8.8.8/dns-query" }, { "8.8.4.4", "https://8.8.4.4/dns-query" },
		      { "9.9.9.9", "https://9.9.9.9/dns-query" } };
	if (strcmp(key, "server") != 0) return false;
	for (size_t i = 0; i < sizeof(KNOWN) / sizeof(KNOWN[0]); i++)
		if (strcmp(value, KNOWN[i].address) == 0) {
			*(const char**)user = KNOWN[i].url;
			return true;
		}
	return false;
}

const char* nanodns_doh(const char* ini)
{
	const char* url = NULL;
	if (ini) each_entry(ini, "upstream", doh_server, &url);
	return url;
}
