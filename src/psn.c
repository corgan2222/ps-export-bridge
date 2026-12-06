#include "psn.h"

#include <curl/curl.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include "cacert_pem.h"
#include "config.h"
#include "json.h"
#include "nanodns.h"
#include "psn_merge.h"
#include "psn_proto.h"

#define PSN_PATH CONFIG_DIRECTORY "/psn.json"
/* PS Export Bridge's own name lookup: DNS over HTTPS at an address, so it needs no lookup itself. Consoles often resolve
   playstation.com to nothing; measured on firmware 12.20, 2026-12-06: the sign-in server resolves, the trophy
   server does not, and both answer once the name is resolved elsewhere. */
#define PSN_DOH "https://1.1.1.1/dns-query"
/* nanoDNS' configuration as it is on the console now, "" when there is none. */
static const char* nanodns_ini(void)
{
	static char text[16 * 1024];
	FILE* f = fopen(NANODNS_PATH, "rb");
	const size_t len = f ? fread(text, 1, sizeof(text) - 1, f) : 0;
	if (f) fclose(f);
	text[len] = 0;
	return text;
}

/* Where PS Export Bridge looks names up: a resolver the owner already lists for nanoDNS, when one of them answers DNS
   over HTTPS; else the default above. */
static const char* doh_url(void)
{
	const char* listed = nanodns_doh(nanodns_ini());
	return listed ? listed : PSN_DOH;
}

/* Says nothing about what asks: no payload name, no console. */
#define PSN_AGENT "Mozilla/5.0"

static struct {
	bool loaded;
	char npsso[65];
	psn_tokens tokens;
	long long access_until;  /* unix seconds, 0 for none */
	long long refresh_until;
	char error[200];         /* why the last sign-in or request failed, "" when it worked */
} g;

/* After a failed sign-in, no new token is asked for until then (unix seconds): every request would sign in again
   and send Sony over a hundred sign-ins an hour for a spent NPSSO. The page's "Sign in" and a new NPSSO lift it. */
#define PSN_SIGN_IN_PAUSE_S 3600
static long long g_sign_in_paused_until;
static bool g_signed_in; /* whether the last signed_in() had a token: only then may an error be cleared */

/* Held while the lists change, and by psn_fill, which must not wait for Sony: it runs in the MQTT loop. */
static pthread_mutex_t g_lists_lock = PTHREAD_MUTEX_INITIALIZER;

typedef struct {
	char* text;
	size_t cap;
	size_t len;
	char location[1024]; /* the Location header of a redirect */
} answer;

static size_t on_body(char* data, size_t size, size_t count, void* user)
{
	answer* a = user;
	const size_t n = size * count, room = a->cap ? a->cap - 1 - a->len : 0;
	const size_t take = n < room ? n : room;
	if (take) memcpy(a->text + a->len, data, take);
	a->len += take;
	if (a->cap) a->text[a->len] = 0;
	return n;
}

static size_t on_header(char* data, size_t size, size_t count, void* user)
{
	answer* a = user;
	const size_t n = size * count;
	if (n > 9 && strncasecmp(data, "location:", 9) == 0) {
		const char* from = data + 9;
		size_t len = n - 9;
		while (len && (*from == ' ' || *from == '\t')) from++, len--;
		while (len && (from[len - 1] == '\r' || from[len - 1] == '\n')) len--;
		if (len < sizeof(a->location)) {
			memcpy(a->location, from, len);
			a->location[len] = 0;
		}
	}
	return n;
}

static bool ready(void)
{
	static bool tried, fine;
	if (!tried) {
		tried = true;
		fine = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
	}
	return fine;
}

/* A handle with what every request shares: the CA roots, checks on, no redirects followed, the neutral agent. */
static CURL* handle(const char* url, bool own_lookup, answer* a)
{
	CURL* curl = ready() ? curl_easy_init() : NULL;
	if (!curl) return NULL;
	struct curl_blob roots = { (void*)CACERT_PEM, sizeof(CACERT_PEM) - 1, CURL_BLOB_NOCOPY };
	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, PSN_AGENT);
	curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &roots);
	curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
	curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
	curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_body);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, a);
	curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, on_header);
	curl_easy_setopt(curl, CURLOPT_HEADERDATA, a);
	if (own_lookup) curl_easy_setopt(curl, CURLOPT_DOH_URL, doh_url());
	return curl;
}

/* ---- the relay: a console that cannot reach Sony has Home Assistant ask for it ----
   the PS Export Bridge integration tells the payload where its relay is (psn_set_relay). A request that fails to
   reach Sony goes there instead,
   and so does every request for the next PSN_RELAY_HOLD_S; Home Assistant sends it to Sony as it is and answers
   with Sony's status, Location and body. Signing in, the lists and the joining stay here. */
#define PSN_RELAY_HOLD_S 3600
static pthread_mutex_t g_relay_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_relay_url[256], g_relay_token[40];
static long long g_relay_since; /* when Sony was last out of reach while a relay was there; 0: never */
static long long g_blocked_until; /* a test: until then Sony counts as out of reach, nothing goes there directly */
static int g_relay_calls, g_relay_failed; /* requests through the relay since the start, and those without an answer */

void psn_block_sony(int seconds)
{
	pthread_mutex_lock(&g_relay_lock);
	g_blocked_until = seconds > 0 ? (long long)time(NULL) + seconds : 0;
	pthread_mutex_unlock(&g_relay_lock);
}

/* Seconds the test block still lasts; 0 for none. */
static long long blocked_for(void)
{
	const long long left = g_blocked_until - (long long)time(NULL);
	return left > 0 ? left : 0;
}

void psn_set_relay(const char* url, const char* token)
{
	pthread_mutex_lock(&g_relay_lock);
	snprintf(g_relay_url, sizeof(g_relay_url), "%s", url);
	snprintf(g_relay_token, sizeof(g_relay_token), "%s", token);
	if (!url[0]) g_relay_since = 0;
	pthread_mutex_unlock(&g_relay_lock);
}

/* "none", "ready" (known, not needed) or "in_use". */
static const char* relay_state(void)
{
	pthread_mutex_lock(&g_relay_lock);
	const char* s = !g_relay_url[0] ? "none" : blocked_for() || (g_relay_since && (long long)time(NULL) - g_relay_since < PSN_RELAY_HOLD_S) ? "in_use" : "ready";
	pthread_mutex_unlock(&g_relay_lock);
	return s;
}

/* The request through the relay; 0 with a reason when there is none or it does not answer. */
static long via_relay(const char* url, bool post, const char* body, const char (*forward)[4400], int forward_count, answer* a,
                      char* error, size_t cap)
{
	char relay[256], token[40];
	pthread_mutex_lock(&g_relay_lock);
	snprintf(relay, sizeof(relay), "%s", g_relay_url);
	snprintf(token, sizeof(token), "%s", g_relay_token);
	pthread_mutex_unlock(&g_relay_lock);
	if (!relay[0]) {
		snprintf(error, cap, "Sony is out of reach and no relay is set");
		return 0;
	}
	CURL* curl = ready() ? curl_easy_init() : NULL;
	if (!curl) {
		snprintf(error, cap, "HTTP is not available");
		return 0;
	}
	a->len = 0;
	a->location[0] = 0;
	if (a->cap) a->text[0] = 0;
	static char line[4500]; /* under g_psn, which every caller holds */
	struct curl_slist* headers = NULL;
	snprintf(line, sizeof(line), "X-PS-Export-Bridge-Token: %s", token);
	headers = curl_slist_append(headers, line);
	snprintf(line, sizeof(line), "X-Relay-URL: %s", url);
	headers = curl_slist_append(headers, line);
	snprintf(line, sizeof(line), "X-Relay-Method: %s", post ? "POST" : "GET");
	headers = curl_slist_append(headers, line);
	for (int i = 0; i < forward_count; i++)
		if (forward[i][0]) {
			snprintf(line, sizeof(line), "X-Relay-Header: %s", forward[i]);
			headers = curl_slist_append(headers, line);
		}
	curl_easy_setopt(curl, CURLOPT_URL, relay);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
	curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
	/* Plain http stays allowed: Home Assistant sits in the home network. An https relay is checked against the same
	   CA roots as Sony. */
	struct curl_blob roots = { (void*)CACERT_PEM, sizeof(CACERT_PEM) - 1, CURL_BLOB_NOCOPY };
	curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &roots);
	curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
	curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
	curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
	curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post ? body : "");
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_body);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, a);
	curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, on_header);
	curl_easy_setopt(curl, CURLOPT_HEADERDATA, a);
	long status = 0;
	const CURLcode result = curl_easy_perform(curl);
	if (result == CURLE_OK) curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
	else snprintf(error, cap, "relay: %s", curl_easy_strerror(result));
	pthread_mutex_lock(&g_relay_lock);
	g_relay_calls++;
	if (status == 0) g_relay_failed++;
	pthread_mutex_unlock(&g_relay_lock);
	curl_slist_free_all(headers);
	curl_easy_cleanup(curl);
	return status;
}

/* Whether to go to the relay first: Sony was out of reach within the last PSN_RELAY_HOLD_S. */
static bool relay_first(void)
{
	pthread_mutex_lock(&g_relay_lock);
	const bool on = blocked_for() || (g_relay_url[0] && g_relay_since && (long long)time(NULL) - g_relay_since < PSN_RELAY_HOLD_S);
	pthread_mutex_unlock(&g_relay_lock);
	return on;
}

/* Sony did not answer directly: true when a relay can take over. */
static bool relay_take_over(void)
{
	pthread_mutex_lock(&g_relay_lock);
	const bool there = g_relay_url[0] != 0;
	if (there) g_relay_since = (long long)time(NULL);
	pthread_mutex_unlock(&g_relay_lock);
	return there;
}

static long direct_request(const psn_request* r, answer* a, char* error, size_t cap);

/* Sends a request of psn_proto.c as it is, straight to Sony or through the relay. The HTTP status, or 0 with the
   reason in error. */
static long send_request(const psn_request* r, answer* a, char* error, size_t cap)
{
	if (relay_first()) return via_relay(r->url, r->post, r->body, r->headers, PSN_HEADERS, a, error, cap);
	const long status = direct_request(r, a, error, cap);
	if (status == 0 && relay_take_over()) return via_relay(r->url, r->post, r->body, r->headers, PSN_HEADERS, a, error, cap);
	return status;
}

static long direct_request(const psn_request* r, answer* a, char* error, size_t cap)
{
	a->len = 0;
	a->location[0] = 0;
	if (a->cap) a->text[0] = 0;
	CURL* curl = handle(r->url, true, a);
	if (!curl) {
		snprintf(error, cap, "HTTPS is not available");
		return 0;
	}
	struct curl_slist* headers = NULL;
	for (int i = 0; i < PSN_HEADERS; i++)
		if (r->headers[i][0]) headers = curl_slist_append(headers, r->headers[i]);
	curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
	if (r->post) curl_easy_setopt(curl, CURLOPT_POSTFIELDS, r->body);
	long status = 0;
	const CURLcode result = curl_easy_perform(curl);
	if (result == CURLE_OK) curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
	else snprintf(error, cap, "%s", curl_easy_strerror(result));
	curl_slist_free_all(headers);
	curl_easy_cleanup(curl);
	return status;
}

static void do_probe(Buf* b, const char* address_given)
{
	/* The first is where a sign-in starts, the second where trophies come from (400 and 401 without a token are
	   the answers hoped for: the server was reached). The last is a control outside Sony. */
	static const struct {
		const char* url;
		const char* lookup; /* whose name lookup: the console's, PS Export Bridge's own, or an address given */
	} PROBES[] = { { "https://ca.account.sony.com/api/v1/ssocookie", "console" },
		       { "https://ca.account.sony.com/api/v1/ssocookie", "own" },
		       { "https://m.np.playstation.com/api/trophy/v1/users/me/trophySummary", "console" },
		       { "https://m.np.playstation.com/api/trophy/v1/users/me/trophySummary", "own" },
		       { "https://api.github.com/zen", "console" },
		       { "https://m.np.playstation.com/api/trophy/v1/users/me/trophySummary", "given" } };
	char pinned[96] = "";
	struct curl_slist* pin = NULL;
	if (address_given && address_given[0]) {
		snprintf(pinned, sizeof(pinned), "m.np.playstation.com:443:%s", address_given);
		pin = curl_slist_append(NULL, pinned);
	}
	const char* ini = nanodns_ini();
	buf_addf(b, "{\"curl\":\"%s\",\"nanodns\":%s,\"lookup\":\"%s\",\"probes\":[", ready() ? curl_version() : "",
	         ini[0] ? "true" : "false", doh_url());
	const size_t count = sizeof(PROBES) / sizeof(PROBES[0]) - (pin ? 0 : 1);
	for (size_t i = 0; i < count; i++) {
		answer none = { NULL, 0, 0, "" };
		const bool given = strcmp(PROBES[i].lookup, "given") == 0;
		CURL* curl = handle(PROBES[i].url, strcmp(PROBES[i].lookup, "own") == 0, &none);
		CURLcode result = CURLE_FAILED_INIT;
		long status = 0;
		char* address = NULL;
		double seconds = 0;
		if (curl) {
			curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
			if (given) curl_easy_setopt(curl, CURLOPT_RESOLVE, pin);
			result = curl_easy_perform(curl);
			curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
			curl_easy_getinfo(curl, CURLINFO_PRIMARY_IP, &address);
			curl_easy_getinfo(curl, CURLINFO_TOTAL_TIME, &seconds);
		}
		/* The rule of nanoDNS that catches this server's name, for the console's own lookup: why it fails. */
		char host[128] = "", rule[160] = "";
		sscanf(PROBES[i].url, "https://%127[^/]", host);
		if (strcmp(PROBES[i].lookup, "console") == 0) nanodns_override(ini, host, rule, sizeof(rule));
		buf_addf(b, "%s{\"url\":\"%s\",\"lookup\":\"%s\",\"curl\":%d,\"error\":\"%s\",\"status\":%ld,\"ip\":\"%s\",\"seconds\":%.2f,\"rule\":\"",
		         i ? "," : "", PROBES[i].url, PROBES[i].lookup, (int)result, result == CURLE_OK ? "" : curl_easy_strerror(result),
		         status, address ? address : "", seconds);
		for (const char* c = rule; *c; c++)
			if (*c != '"' && *c != '\\' && (unsigned char)*c >= 32) buf_addf(b, "%c", *c);
		buf_addf(b, "\"}");
		if (curl) curl_easy_cleanup(curl);
	}
	curl_slist_free_all(pin);
	buf_addf(b, "]}");
}

/* ---- the NPSSO and the tokens ---- */

/* False when the file could not be written in full. */
static bool save(void)
{
	/* The NPSSO and the refresh token only: letters, digits and a few signs, so they need no escaping. The access
	   token lasts an hour and is asked for again after a restart. */
	char text[1024];
	const int n = snprintf(text, sizeof(text), "{\"npsso\":\"%s\",\"refresh\":\"%s\",\"refresh_until\":%lld}\n", g.npsso,
	                       g.tokens.refresh, g.refresh_until);
	const int fd = open(PSN_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if (fd < 0) return false;
	const bool ok = write(fd, text, (size_t)n) == n;
	close(fd);
	if (!ok) unlink(PSN_PATH);
	return ok;
}

static void load(void)
{
	static json_document doc;
	if (g.loaded) return;
	g.loaded = true;
	char text[1024];
	FILE* f = fopen(PSN_PATH, "rb");
	if (!f) return;
	const size_t len = fread(text, 1, sizeof(text) - 1, f);
	fclose(f);
	if (!json_parse(&doc, text, len) || doc.nodes[0].type != JSON_OBJECT) return;
	const json_node* npsso = json_member(&doc, &doc.nodes[0], "npsso");
	const json_node* refresh = json_member(&doc, &doc.nodes[0], "refresh");
	const json_node* until = json_member(&doc, &doc.nodes[0], "refresh_until");
	if (npsso && npsso->type == JSON_STRING && npsso->length == 64) memcpy(g.npsso, npsso->text, 64);
	if (!psn_npsso_valid(g.npsso)) g.npsso[0] = 0;
	if (refresh && refresh->type == JSON_STRING && refresh->length < sizeof(g.tokens.refresh))
		memcpy(g.tokens.refresh, refresh->text, refresh->length);
	g.refresh_until = until && until->type == JSON_NUMBER ? until->number : 0;
}

static bool do_set_npsso(const char* npsso, char* error, size_t cap)
{
	load();
	if (!psn_npsso_valid(npsso)) {
		snprintf(error, cap, "an NPSSO is 64 letters and digits");
		return false;
	}
	memset(&g.tokens, 0, sizeof(g.tokens));
	g.access_until = g.refresh_until = 0;
	g.error[0] = 0;
	memcpy(g.npsso, npsso, 65);
	g_sign_in_paused_until = 0;
	/* Not access(): it fails for this process on the console although the file is there (seen 2026-12-06). */
	if (!save()) {
		snprintf(error, cap, "could not save to " PSN_PATH);
		return false;
	}
	return true;
}

static void do_forget(void)
{
	memset(&g, 0, sizeof(g));
	g.loaded = true;
	g_sign_in_paused_until = 0;
	unlink(PSN_PATH);
}

/* Sony's own words for a refusal, when the answer has some. */
static void refusal(const char* what, long status, const char* body)
{
	static json_document doc;
	const json_node* text = NULL;
	if (body && json_parse(&doc, body, strlen(body)) && doc.nodes[0].type == JSON_OBJECT) {
		text = json_member(&doc, &doc.nodes[0], "error_description");
		const json_node* inner = json_member(&doc, &doc.nodes[0], "error");
		if (!text && inner && inner->type == JSON_OBJECT) text = json_member(&doc, inner, "message");
		if (!text && inner && inner->type == JSON_STRING) text = inner;
	}
	if (text && text->type == JSON_STRING) snprintf(g.error, sizeof(g.error), "%s: HTTP %ld, %.*s", what, status, (int)(text->length > 120 ? 120 : text->length), text->text);
	else snprintf(g.error, sizeof(g.error), "%s: HTTP %ld", what, status);
	for (char* c = g.error; *c; c++)
		if (*c == '"' || *c == '\\' || (unsigned char)*c < 32) *c = ' ';
}

static bool take_tokens(const psn_request* r, const char* what)
{
	static psn_request copy; /* kept out of the caller's way: the answer buffer below is shared */
	static char body[16 * 1024];
	static psn_tokens fresh;
	answer a = { body, sizeof(body), 0, "" };
	char why[120] = "";
	copy = *r;
	const long status = send_request(&copy, &a, why, sizeof(why));
	if (status == 0) {
		snprintf(g.error, sizeof(g.error), "%s: %s", what, why);
		return false;
	}
	if (status != 200 || !psn_tokens_from_json(body, a.len, &fresh)) {
		refusal(what, status, body);
		return false;
	}
	const long long now = (long long)time(NULL);
	g.tokens = fresh;
	g.access_until = now + fresh.access_for;
	g.refresh_until = now + fresh.refresh_for;
	g.error[0] = 0;
	save();
	return true;
}

static bool do_sign_in(char* error, size_t cap)
{
	static psn_request r;
	load();
	bool fine = false;
	if (!psn_request_code(&r, g.npsso)) {
		snprintf(g.error, sizeof(g.error), "no NPSSO yet");
	} else {
		answer a = { NULL, 0, 0, "" };
		char why[120] = "", code[256];
		const long status = send_request(&r, &a, why, sizeof(why));
		if (status == 0) snprintf(g.error, sizeof(g.error), "asking for a code: %s", why);
		else if (!psn_code_from_redirect(a.location, code, sizeof(code)))
			/* Sony answers a spent or wrong NPSSO with a redirect to its sign-in page, without a code. */
			snprintf(g.error, sizeof(g.error), "asking for a code: HTTP %ld without a code; the NPSSO is wrong or has run out", status);
		else fine = psn_request_tokens(&r, code) && take_tokens(&r, "asking for tokens");
	}
	if (!fine) snprintf(error, cap, "%s", g.error);
	return fine;
}

/* A valid access token: the one at hand, a new one for the refresh token, or a new sign-in. */
static bool signed_in(void)
{
	static psn_request r;
	char why[200];
	load();
	const long long now = (long long)time(NULL);
	g_signed_in = true;
	if (g.tokens.access[0] && g.access_until > now + 60) return true;
	g_signed_in = false;
	if (now < g_sign_in_paused_until) return false; /* g.error still says why */
	if (g.tokens.refresh[0] && g.refresh_until > now + 60 && psn_request_refresh(&r, g.tokens.refresh) && take_tokens(&r, "renewing the token"))
		return g_signed_in = true;
	if (!g.npsso[0]) return false;
	g_signed_in = do_sign_in(why, sizeof(why));
	if (!g_signed_in) g_sign_in_paused_until = now + PSN_SIGN_IN_PAUSE_S;
	return g_signed_in;
}

static void do_status(Buf* b)
{
	load();
	const long long now = (long long)time(NULL);
	const bool access = g.tokens.access[0] && g.access_until > now, refresh = g.tokens.refresh[0] && g.refresh_until > now;
	buf_addf(b, "{\"npsso_set\":%s,\"signed_in\":%s,\"access_seconds\":%lld,\"refresh_days\":%lld,\"error\":\"%s\",\"relay\":\"%s\",\"relay_calls\":%d,\"relay_failed\":%d,\"sony_blocked_s\":%lld}",
	         g.npsso[0] ? "true" : "false", access || refresh ? "true" : "false", access ? g.access_until - now : 0,
	         refresh ? (g.refresh_until - now) / 86400 : 0, g.error, relay_state(), g_relay_calls, g_relay_failed, blocked_for());
}

/* A data request's answer into body; false with g.error set. */
static bool fetch(const char* path, char* body, size_t cap)
{
	static psn_request r;
	answer a = { body, cap, 0, "" };
	char why[120] = "";
	if (!signed_in()) return false;
	if (!psn_request_data(&r, path, g.tokens.access)) {
		snprintf(g.error, sizeof(g.error), "the request does not fit");
		return false;
	}
	const long status = send_request(&r, &a, why, sizeof(why));
	if (status == 200) return true;
	if (status == 0) snprintf(g.error, sizeof(g.error), "%s: %s", path, why);
	else refusal(path, status, body);
	return false;
}

/* The last answer of do_overview that read the account, "" for none; under g_lists_lock. */
static char g_account[1024];
static long long g_me; /* the account's number, from the overview */
static void social_fields(Buf* b);

static void do_overview(Buf* b)
{
	static char body[32 * 1024];
	if (!fetch("/trophy/v1/users/me/trophySummary", body, sizeof(body))) {
		buf_addf(b, "{\"ok\":false,\"error\":\"%s\"}", g.error);
		return;
	}
	const char* earned = strstr(body, "\"earnedTrophies\"");
	/* The profile is asked for by the account's number, which this answer carries. */
	const long long account = psn_number(body, "accountId", 0);
	if (account > 0) g_me = account;
	char profile[96];
	snprintf(profile, sizeof(profile), "/userProfile/v1/internal/users/%lld/profiles", account);
	buf_addf(b, "{\"ok\":true,\"level\":%lld,\"progress\":%lld,\"platinum\":%lld,\"gold\":%lld,\"silver\":%lld,\"bronze\":%lld",
	         psn_number(body, "trophyLevel", -1), psn_number(body, "progress", -1), psn_number(earned, "platinum", -1),
	         psn_number(earned, "gold", -1), psn_number(earned, "silver", -1), psn_number(earned, "bronze", -1));
	/* One entry each is enough: the answers say how many there are in all. */
	if (fetch("/trophy/v1/users/me/trophyTitles?limit=1", body, sizeof(body)))
		buf_addf(b, ",\"trophy_sets\":%lld", psn_number(body, "totalItemCount", -1));
	if (fetch("/gamelist/v2/users/me/titles?categories=ps4_game,ps5_native_game&limit=1&offset=0", body, sizeof(body)))
		buf_addf(b, ",\"played_games\":%lld", psn_number(body, "totalItemCount", -1));
	if (account > 0 && fetch(profile, body, sizeof(body))) {
		char online_id[32], avatar[256];
		bool plus = false;
		if (psn_profile_from_json(body, online_id, sizeof(online_id), avatar, sizeof(avatar), &plus)) {
			buf_addf(b, ",\"plus\":%s,\"online_id\":\"", plus ? "true" : "false");
			for (const char* c = online_id; *c; c++)
				if (*c != '"' && *c != '\\' && (unsigned char)*c >= 32) buf_addf(b, "%c", *c);
			buf_addf(b, "\",\"avatar\":\"");
			for (const char* c = avatar; *c; c++)
				if (*c != '"' && *c != '\\' && (unsigned char)*c >= 32) buf_addf(b, "%c", *c);
			buf_addf(b, "\"");
		}
	}
	if (g_signed_in) g.error[0] = 0; /* the profile is an extra: without it the account still reads */
	buf_addf(b, ",\"error\":\"%s\"}", g.error);
	if (!b->truncated && b->len < sizeof(g_account)) {
		pthread_mutex_lock(&g_lists_lock);
		memcpy(g_account, b->data, b->len + 1);
		/* The answer carries the presence as well; the kept account does not, psn_account adds the current one. */
		if (b->len && b->data[b->len - 1] == '}') {
			b->len--;
			social_fields(b);
			buf_addf(b, "}");
		}
		pthread_mutex_unlock(&g_lists_lock);
	}
}

/* ---- the account's lists ---- */

#define PSN_SETS_MAX 1024
#define PSN_KEEP_FRESH_S 3600 /* how old the lists get before PS Export Bridge reads them by itself */
#define PSN_LISTS_FRESH_S 600 /* asked again after this; a page of the lists is a request to Sony each */

static psn_set g_sets[PSN_SETS_MAX];
static psn_played g_played[PSN_SETS_MAX];
static int g_set_count, g_played_count;
static long long g_lists_at; /* unix seconds of the last full read, 0 for never */

/* Reads both lists page by page; false with g.error set, and the lists as they were. */
static bool read_lists(void)
{
	static char body[192 * 1024]; /* 20 played games are about 100 KB, 100 trophy sets about 75 KB (2026-12-06) */
	static psn_set sets[PSN_SETS_MAX];
	static psn_played played[PSN_SETS_MAX];
	char path[160];
	int set_count = 0, played_count = 0;
	for (long long total = 1; set_count < total && set_count < PSN_SETS_MAX;) {
		snprintf(path, sizeof(path), "/trophy/v1/users/me/trophyTitles?limit=100&offset=%d", set_count);
		if (!fetch(path, body, sizeof(body))) return false;
		const int n = psn_sets_from_json(body, sets + set_count, PSN_SETS_MAX - set_count);
		total = psn_number(body, "totalItemCount", 0);
		if (n == 0) break;
		set_count += n;
	}
	for (long long total = 1; played_count < total && played_count < PSN_SETS_MAX;) {
		snprintf(path, sizeof(path), "/gamelist/v2/users/me/titles?categories=ps4_game,ps5_native_game&limit=20&offset=%d", played_count);
		if (!fetch(path, body, sizeof(body))) return false;
		const int n = psn_played_from_json(body, played + played_count, PSN_SETS_MAX - played_count);
		/* The count stands behind the list, after 100 KB: the last one in the answer is the answer's own. */
		const char* count = NULL;
		for (const char* at = body; (at = strstr(at, "\"totalItemCount\":")); at++) count = at;
		total = psn_number(count, "totalItemCount", 0);
		if (n == 0) break;
		played_count += n;
	}
	/* Which trophy set belongs to each played title: Sony answers five titles at a time. What an earlier read
	   learned is kept, so a later read asks for new titles only. */
	for (int i = 0; i < played_count; i++)
		for (int k = 0; k < g_played_count && !played[i].asked; k++)
			if (g_played[k].asked && strcmp(g_played[k].title_id, played[i].title_id) == 0) {
				snprintf(played[i].set, sizeof(played[i].set), "%s", g_played[k].set);
				played[i].asked = true;
			}
	for (int from = 0; from < played_count;) {
		int taken = 0;
		size_t len = (size_t)snprintf(path, sizeof(path), "/trophy/v1/users/me/titles/trophyTitles?npTitleIds=");
		for (; from < played_count && taken < 5; from++) {
			if (played[from].asked || !played[from].title_id[0]) continue;
			len += (size_t)snprintf(path + len, sizeof(path) - len, "%s%s_00", taken ? "," : "", played[from].title_id);
			taken++;
		}
		if (!taken) break;
		/* Without an answer the names still join most rows; the next read asks again. */
		if (!fetch(path, body, sizeof(body))) break;
		psn_title_sets_from_json(body, played, played_count);
	}
	g.error[0] = 0;
	pthread_mutex_lock(&g_lists_lock);
	memcpy(g_sets, sets, sizeof(psn_set) * (size_t)set_count);
	memcpy(g_played, played, sizeof(psn_played) * (size_t)played_count);
	g_set_count = set_count;
	g_played_count = played_count;
	pthread_mutex_unlock(&g_lists_lock);
	g_lists_at = (long long)time(NULL);
	return true;
}

static psn_trophy g_scratch[512]; /* a set's trophies as just read, under g_psn */

/* A set's trophies from Sony into g_scratch; the count, or -1 with g.error set when neither answer came. */
static int read_trophies(const char* set)
{
	static char defined[192 * 1024], earned[96 * 1024];
	char path[160];
	const char* service = "trophy2"; /* PS5 sets; older ones are "trophy", which the list of sets says */
	for (int i = 0; i < g_set_count; i++)
		if (strcmp(g_sets[i].set, set) == 0 && g_sets[i].service[0]) service = g_sets[i].service;
	snprintf(path, sizeof(path), "/trophy/v1/npCommunicationIds/%s/trophyGroups/all/trophies?npServiceName=%s", set, service);
	const bool have_defined = fetch(path, defined, sizeof(defined));
	snprintf(path, sizeof(path), "/trophy/v1/users/me/npCommunicationIds/%s/trophyGroups/all/trophies?npServiceName=%s", set, service);
	const bool have_earned = fetch(path, earned, sizeof(earned));
	if (!have_defined && !have_earned) return -1;
	return psn_trophies_from_json(have_defined ? defined : NULL, have_earned ? earned : NULL, g_scratch, 512);
}

static void do_trophies(Buf* b, const char* set)
{
	const int n = read_trophies(set);
	if (n < 0) buf_addf(b, "{\"ok\":false,\"error\":\"%s\"}", g.error);
	else psn_trophies_json(set, g_scratch, n, b);
}

/* The sets whose trophies Home Assistant gets, kept fresh by psn_keep_fresh; under g_lists_lock. */
#define PSN_KEPT_SETS 80
#define PSN_KEPT_TROPHIES 256
static struct {
	char set[16];
	long long at;    /* unix seconds of the last read, 0 for never */
	long long tried; /* of the last try */
	char updated[32]; /* the set's last change on the account at that read */
	int count;
	psn_trophy* trophies; /* count of them, allocated when read: a set has 20 to 100, rarely more */
} g_kept[PSN_KEPT_SETS];

static void do_games(Buf* b, const trophy_game* console, int console_count, const char* platforms)
{
	const long long now = (long long)time(NULL);
	if ((!g_lists_at || now - g_lists_at > PSN_LISTS_FRESH_S) && !read_lists() && !g_lists_at) {
		buf_addf(b, "{\"ok\":false,\"error\":\"%s\"}", g.error);
		return;
	}
	buf_addf(b, "{\"ok\":true,\"age_seconds\":%lld,\"trophy_sets\":%d,\"played_games\":%d,\"error\":\"%s\",\"lists\":",
	         (long long)time(NULL) - g_lists_at, g_set_count, g_played_count, g.error);
	psn_merge_json(console, console_count, g_sets, g_set_count, g_played, g_played_count, platforms, b);
	buf_addf(b, "}");
}

/* ---- one caller at a time: the web server asks, and the lists are kept fresh from a thread of their own ---- */

static pthread_mutex_t g_psn = PTHREAD_MUTEX_INITIALIZER;
#define LOCKED(call) \
	do { \
		pthread_mutex_lock(&g_psn); \
		call; \
		pthread_mutex_unlock(&g_psn); \
	} while (0)

void psn_probe(Buf* out, const char* address_given) { LOCKED(do_probe(out, address_given)); }
void psn_forget(void)
{
	pthread_mutex_lock(&g_psn);
	do_forget();
	pthread_mutex_lock(&g_lists_lock);
	g_lists_at = 0;
	g_set_count = g_played_count = 0;
	for (int i = 0; i < PSN_KEPT_SETS; i++) free(g_kept[i].trophies);
	memset(g_kept, 0, sizeof(g_kept));
	g_account[0] = 0;
	pthread_mutex_unlock(&g_lists_lock);
	pthread_mutex_unlock(&g_psn);
}
void psn_status(Buf* out) { LOCKED(do_status(out)); }
void psn_overview(Buf* out) { LOCKED(do_overview(out)); }
void psn_trophies(Buf* out, const char* set) { LOCKED(do_trophies(out, set)); }
void psn_games(Buf* out, const trophy_game* console, int count, const char* platforms) { LOCKED(do_games(out, console, count, platforms)); }

bool psn_set_npsso(const char* npsso, char* error, size_t cap)
{
	bool fine;
	LOCKED(fine = do_set_npsso(npsso, error, cap));
	return fine;
}

bool psn_sign_in(char* error, size_t cap)
{
	bool fine;
	LOCKED(g_sign_in_paused_until = 0; fine = do_sign_in(error, cap));
	return fine;
}

size_t psn_image(const char* url, unsigned char* out, size_t cap)
{
	/* Sony's two picture servers only, and never with the account's token. */
	if (strncmp(url, "https://psnobj.prod.dl.playstation.net/", 39) != 0 && strncmp(url, "https://image.api.playstation.com/", 34) != 0) return 0;
	pthread_mutex_lock(&g_psn);
	answer a = { (char*)out, cap, 0, "" };
	long status = 0;
	char why[160];
	if (relay_first()) {
		status = via_relay(url, false, "", NULL, 0, &a, why, sizeof(why));
	} else {
		CURL* curl = handle(url, true, &a);
		if (curl) {
			curl_easy_setopt(curl, CURLOPT_TIMEOUT, 8L);
			if (curl_easy_perform(curl) == CURLE_OK) curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
			curl_easy_cleanup(curl);
		}
		if (status == 0 && relay_take_over()) status = via_relay(url, false, "", NULL, 0, &a, why, sizeof(why));
	}
	pthread_mutex_unlock(&g_psn);
	/* A picture that filled the room was cut: no picture. */
	return status == 200 && a.len + 1 < cap ? a.len : 0;
}

bool psn_lists_read(void)
{
	pthread_mutex_lock(&g_lists_lock);
	const bool read = g_lists_at != 0;
	pthread_mutex_unlock(&g_lists_lock);
	return read;
}

int psn_add_ticked(const char* ticked, trophy_game* games, int count, int cap)
{
	pthread_mutex_lock(&g_lists_lock);
	count = psn_merge_account_games(ticked, g_sets, g_set_count, g_played, g_played_count, games, count, cap);
	pthread_mutex_unlock(&g_lists_lock);
	return count;
}

void psn_fill(trophy_game* games, int count)
{
	pthread_mutex_lock(&g_lists_lock);
	for (int i = 0; i < count; i++) psn_merge_game(&games[i], g_sets, g_set_count, g_played, g_played_count);
	pthread_mutex_unlock(&g_lists_lock);
}

/* When the account last changed a set, as the list of sets says; "" for a set the account does not have. */
static const char* set_updated(const char* set)
{
	for (int i = 0; i < g_set_count; i++)
		if (strcmp(g_sets[i].set, set) == 0) return g_sets[i].updated;
	return "";
}

/* A set's names, icons and trophies never change; what does is what the account earned, which the hourly list
   of sets shows, and how rare a trophy is, which may be a day old. So a set is read once, again when the
   account earned something in it, and else once a day. */
static bool kept_is_stale(int slot, long long now)
{
	return !g_kept[slot].at || strcmp(g_kept[slot].updated, set_updated(g_kept[slot].set)) != 0 || now - g_kept[slot].at > 86400;
}

/* ---- presence, friends and chats: read every PSN_SOCIAL_S while signed in ---- */

#define PSN_SOCIAL_S 300
#define PSN_FRIENDS_MAX 200
#define PSN_BATCH 20 /* account numbers per request: the address must fit psn_request's 512 characters */
#define PSN_GROUPS_MAX 64
#define PSN_SOCIAL_EVENTS 16

static struct {
	bool read;                    /* read at least once */
	bool online;
	char platform[8], title_id[16], game[96];
	int friends, friends_online, friends_playing, new_messages;
	long long at;
} g_social;                      /* under g_lists_lock */
static long long g_online_before[PSN_FRIENDS_MAX];
static int g_online_before_count = -1; /* -1: nothing read yet, no "came online" events for the first look */
static psn_group g_groups_before[PSN_GROUPS_MAX];
static int g_groups_before_count = -1;
static char g_social_events[PSN_SOCIAL_EVENTS][320]; /* event payloads for the ring, under g_lists_lock */
static int g_social_event_count;

/* Copies text into a JSON string body: quotes, backslashes and control characters left out. */
static void add_plain(Buf* b, const char* text)
{
	for (const char* c = text; *c; c++)
		if (*c != '"' && *c != '\\' && (unsigned char)*c >= 32) buf_addf(b, "%c", *c);
}

static void social_event(const char* type, const char* field, const char* value, const char* game)
{
	if (g_social_event_count >= PSN_SOCIAL_EVENTS) return;
	Buf b;
	buf_init(&b, g_social_events[g_social_event_count], sizeof(g_social_events[0]));
	buf_addf(&b, "{\"event_type\":\"%s\",\"%s\":\"", type, field);
	add_plain(&b, value);
	buf_addf(&b, "\"");
	if (game && game[0]) {
		buf_addf(&b, ",\"game\":\"");
		add_plain(&b, game);
		buf_addf(&b, "\"");
	}
	buf_addf(&b, "}");
	if (!b.truncated) g_social_event_count++;
}

/* Reads it all; called with g_psn held. */
static void read_social(void)
{
	static char body[96 * 1024];
	static long long friends[PSN_FRIENDS_MAX], online_now[PSN_FRIENDS_MAX], came[PSN_FRIENDS_MAX];
	static psn_presence p[PSN_BATCH];
	static psn_group groups[PSN_GROUPS_MAX];
	char path[480];
	if (!g_me) return;
	snprintf(path, sizeof(path), "/userProfile/v1/internal/users/%lld/friends?limit=1000", g_me);
	const int friend_count = fetch(path, body, sizeof(body)) ? psn_friends_from_json(body, friends, PSN_FRIENDS_MAX) : -1;
	/* Who was online counts for the next look only when every list answered: a missing batch would make each of
	   its friends "come online" next time. */
	bool complete = friend_count >= 0;
	/* The account itself first, then the friends, PSN_BATCH at a time. */
	int online = 0, playing = 0, came_count = 0;
	bool me_online = false;
	char me_platform[8] = "", me_title[16] = "", me_game[96] = "";
	static char came_games[PSN_FRIENDS_MAX][96];
	for (int start = -1; start < (friend_count > 0 ? friend_count : 0); start += PSN_BATCH) {
		int len = snprintf(path, sizeof(path), "/userProfile/v1/internal/users/basicPresences?type=primary&accountIds=");
		int asked = 0;
		for (int i = start; i < start + PSN_BATCH && i < (friend_count > 0 ? friend_count : 0); i++, asked++)
			len += snprintf(path + len, sizeof(path) - (size_t)len, "%s%lld", asked ? "," : "", i < 0 ? g_me : friends[i]);
		if (!asked) continue;
		if (!fetch(path, body, sizeof(body))) {
			complete = false;
			continue;
		}
		const int n = psn_presences_from_json(body, p, PSN_BATCH);
		for (int k = 0; k < n; k++) {
			if (p[k].account == g_me) {
				me_online = p[k].online;
				snprintf(me_platform, sizeof(me_platform), "%s", p[k].platform);
				snprintf(me_title, sizeof(me_title), "%.9s", p[k].title_id);
				snprintf(me_game, sizeof(me_game), "%s", p[k].game);
				continue;
			}
			if (!p[k].online) continue;
			if (online < PSN_FRIENDS_MAX) online_now[online] = p[k].account;
			online++;
			if (p[k].game[0]) playing++;
			bool before = g_online_before_count < 0;
			for (int j = 0; j < g_online_before_count && !before; j++) before = g_online_before[j] == p[k].account;
			if (!before && came_count < PSN_FRIENDS_MAX) {
				snprintf(came_games[came_count], sizeof(came_games[0]), "%s", p[k].game);
				came[came_count++] = p[k].account;
			}
		}
	}
	/* Names only for those who just came online, so a list of friends costs no more than one request. */
	static char names[PSN_BATCH][32];
	for (int start = 0; start < came_count && start < PSN_SOCIAL_EVENTS; start += PSN_BATCH) {
		int len = snprintf(path, sizeof(path), "/userProfile/v1/internal/users/profiles?accountIds=");
		int asked = 0;
		for (int i = start; i < came_count && i < start + PSN_BATCH; i++, asked++)
			len += snprintf(path + len, sizeof(path) - (size_t)len, "%s%lld", asked ? "," : "", came[i]);
		const int n = fetch(path, body, sizeof(body)) ? psn_online_ids_from_json(body, names, PSN_BATCH) : 0;
		pthread_mutex_lock(&g_lists_lock);
		for (int i = 0; i < n && start + i < came_count; i++) social_event("friend_online", "online_id", names[i], came_games[start + i]);
		pthread_mutex_unlock(&g_lists_lock);
	}
	const int seen = online < PSN_FRIENDS_MAX ? online : PSN_FRIENDS_MAX;
	if (complete) {
		g_online_before_count = seen;
		memcpy(g_online_before, online_now, sizeof(long long) * (size_t)seen);
	} else if (g_online_before_count >= 0) {
		/* Those seen now join the list, so their event does not come twice; nobody leaves it. */
		for (int i = 0; i < seen && g_online_before_count < PSN_FRIENDS_MAX; i++) {
			bool known = false;
			for (int j = 0; j < g_online_before_count && !known; j++) known = g_online_before[j] == online_now[i];
			if (!known) g_online_before[g_online_before_count++] = online_now[i];
		}
	}
	/* Chats: only whether something is unread; a chat counts as new when it changed since the last look. */
	int unread = 0;
	const int group_count = fetch("/gamingLoungeGroups/v1/members/me/groups?includeFields=groupName,modifiedTimestamp,existsNewArrival",
	                              body, sizeof(body)) ? psn_groups_from_json(body, groups, PSN_GROUPS_MAX) : -1;
	pthread_mutex_lock(&g_lists_lock);
	for (int i = 0; i < group_count; i++) {
		if (!groups[i].new_arrival) continue;
		unread++;
		bool known = g_groups_before_count < 0;
		for (int j = 0; j < g_groups_before_count && !known; j++)
			known = strcmp(g_groups_before[j].id, groups[i].id) == 0 && strcmp(g_groups_before[j].modified, groups[i].modified) == 0;
		if (!known) social_event("message", "chat", groups[i].name[0] ? groups[i].name : "Chat", NULL);
	}
	if (group_count >= 0) {
		memcpy(g_groups_before, groups, sizeof(psn_group) * (size_t)group_count);
		g_groups_before_count = group_count;
	}
	g_social.read = true;
	g_social.online = me_online;
	snprintf(g_social.platform, sizeof(g_social.platform), "%s", me_platform);
	snprintf(g_social.title_id, sizeof(g_social.title_id), "%s", me_title);
	snprintf(g_social.game, sizeof(g_social.game), "%s", me_game);
	g_social.friends = friend_count > 0 ? friend_count : 0;
	g_social.friends_online = online;
	g_social.friends_playing = playing;
	g_social.new_messages = unread;
	g_social.at = (long long)time(NULL);
	pthread_mutex_unlock(&g_lists_lock);
	/* Presence is an extra: a refusal here does not mark the account as broken. A failed sign-in does, and its
	   reason stays. */
	if (g_signed_in) g.error[0] = 0;
}

/* The presence fields for the account's JSON, starting with a comma; nothing before the first read. Under
   g_lists_lock. */
static void social_fields(Buf* b)
{
	if (!g_social.read) return;
	buf_addf(b, ",\"online\":%s,\"online_platform\":\"%s\",\"online_title_id\":\"%s\",\"online_game\":\"",
	         g_social.online ? "true" : "false", g_social.platform, g_social.title_id);
	add_plain(b, g_social.game);
	buf_addf(b, "\",\"friends\":%d,\"friends_online\":%d,\"friends_playing\":%d,\"new_messages\":%d,\"presence_at\":%lld",
	         g_social.friends, g_social.friends_online, g_social.friends_playing, g_social.new_messages, g_social.at);
}

int psn_take_events(char (*out)[320], int cap)
{
	pthread_mutex_lock(&g_lists_lock);
	const int n = g_social_event_count < cap ? g_social_event_count : cap;
	memcpy(out, g_social_events, sizeof(g_social_events[0]) * (size_t)n);
	g_social_event_count = 0;
	pthread_mutex_unlock(&g_lists_lock);
	return n;
}

bool psn_account(char* out, size_t cap)
{
	pthread_mutex_lock(&g_lists_lock);
	bool have = g_account[0] != 0 && strlen(g_account) < cap;
	if (have) {
		/* The kept account, with the presence read since, before its closing brace. */
		Buf b;
		buf_init(&b, out, cap);
		buf_addf(&b, "%.*s", (int)strlen(g_account) - 1, g_account);
		social_fields(&b);
		buf_addf(&b, "}");
		have = !b.truncated;
	}
	pthread_mutex_unlock(&g_lists_lock);
	return have;
}

int psn_kept_trophies(const char* set, psn_trophy* out, int cap, long long* read_at)
{
	int n = 0, free_slot = -1;
	*read_at = 0;
	pthread_mutex_lock(&g_lists_lock);
	for (int i = 0; i < PSN_KEPT_SETS; i++) {
		if (!g_kept[i].set[0] && free_slot < 0) free_slot = i;
		if (strcmp(g_kept[i].set, set) != 0) continue;
		n = g_kept[i].count < cap ? g_kept[i].count : cap;
		if (n) memcpy(out, g_kept[i].trophies, sizeof(psn_trophy) * (size_t)n);
		*read_at = g_kept[i].at;
		free_slot = -2;
		break;
	}
	/* Asked for the first time: the set is wanted from now on. */
	if (free_slot >= 0) snprintf(g_kept[free_slot].set, sizeof(g_kept[free_slot].set), "%s", set);
	pthread_mutex_unlock(&g_lists_lock);
	return n;
}

void* psn_keep_fresh(void* unused)
{
	(void)unused;
	for (int minute = 0;; minute++) {
		sleep(minute ? 5 : 30); /* the first read soon after the start, once the network is up */
		pthread_mutex_lock(&g_psn);
		load();
		const long long now = (long long)time(NULL);
		/* A failed read is tried again after an hour as well: Sony is not asked every minute for a spent NPSSO. */
		static long long tried;
		if (g.npsso[0] && now - g_lists_at > PSN_KEEP_FRESH_S && now - tried > PSN_KEEP_FRESH_S) {
			tried = now;
			if (read_lists()) {
				/* The account for Home Assistant: read with the lists, into its keep. */
				static char scratch[1024];
				Buf account;
				buf_init(&account, scratch, sizeof(scratch));
				do_overview(&account);
			}
		}
		/* Presence, friends and chats, every PSN_SOCIAL_S once the account is known. */
		static long long social_tried;
		if (g.npsso[0] && g_me && now - social_tried >= PSN_SOCIAL_S) {
			social_tried = now;
			read_social();
		}
		/* The trophies of the wanted sets, when a set is new here or an hour old; one set every five seconds at most: two requests, far below the 300 in 15 minutes Sony allows. */
		char set[16] = "";
		int slot = -1;
		pthread_mutex_lock(&g_lists_lock);
		for (int i = 0; i < PSN_KEPT_SETS && slot < 0; i++)
			if (g_kept[i].set[0] && now - g_kept[i].tried > PSN_KEEP_FRESH_S && kept_is_stale(i, now)) {
				slot = i;
				g_kept[i].tried = now;
				snprintf(set, sizeof(set), "%s", g_kept[i].set);
			}
		pthread_mutex_unlock(&g_lists_lock);
		const int n = slot >= 0 && g.npsso[0] ? read_trophies(set) : -1;
		if (n >= 0) {
			pthread_mutex_lock(&g_lists_lock);
			if (strcmp(g_kept[slot].set, set) == 0) {
				const int count = n < PSN_KEPT_TROPHIES ? n : PSN_KEPT_TROPHIES;
				psn_trophy* copy = count ? malloc(sizeof(psn_trophy) * (size_t)count) : NULL;
				if (copy || !count) {
					if (copy) memcpy(copy, g_scratch, sizeof(psn_trophy) * (size_t)count);
					free(g_kept[slot].trophies);
					g_kept[slot].trophies = copy;
					g_kept[slot].count = count;
					g_kept[slot].at = now;
					snprintf(g_kept[slot].updated, sizeof(g_kept[slot].updated), "%s", set_updated(set));
				}
			}
			pthread_mutex_unlock(&g_lists_lock);
		}
		pthread_mutex_unlock(&g_psn);
	}
	return NULL;
}
