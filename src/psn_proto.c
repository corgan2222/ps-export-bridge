#include "psn_proto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "json.h"

/* The PlayStation App's public client, as psn-api and PSNAWP carry it. */
#define AUTH "https://ca.account.sony.com/api/authz/v3/oauth"
#define CLIENT_ID "09515159-7237-4370-9b40-3806e67c0891"
#define CLIENT_BASIC "MDk1MTUxNTktNzIzNy00MzcwLTliNDAtMzgwNmU2N2MwODkxOnVjUGprYTV0bnRCMktxc1A="
#define REDIRECT "com.scee.psxandroid.scecompcall%3A%2F%2Fredirect"
#define SCOPE "psn%3Amobile.v2.core%20psn%3Aclientapp"
#define FORM "Content-Type: application/x-www-form-urlencoded"

static void clear(psn_request* r, bool post)
{
	memset(r, 0, sizeof(*r));
	r->post = post;
}

/* Letters, digits and the few signs a token or code is made of: nothing that could end a header or a form field. */
static bool token_text(const char* s, size_t max)
{
	size_t n = 0;
	for (; s[n]; n++) {
		const char c = s[n];
		const bool fine = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' ||
		                  c == '_' || c == '~';
		if (!fine || n >= max) return false;
	}
	return n > 0;
}

bool psn_npsso_valid(const char* npsso)
{
	return npsso && strlen(npsso) == 64 && token_text(npsso, 64);
}

bool psn_request_code(psn_request* r, const char* npsso)
{
	clear(r, false);
	if (!psn_npsso_valid(npsso)) return false;
	/* The encoded values carry percent signs: they go in as values, never as part of the format. */
	snprintf(r->url, sizeof(r->url), "%s",
	         AUTH "/authorize?access_type=offline&client_id=" CLIENT_ID "&redirect_uri=" REDIRECT "&response_type=code&scope=" SCOPE);
	snprintf(r->headers[0], sizeof(r->headers[0]), "Cookie: npsso=%s", npsso);
	return true;
}

bool psn_code_from_redirect(const char* location, char* code, size_t cap)
{
	const char* at = location ? strstr(location, "code=") : NULL;
	/* "code=" as a field of its own, not the end of another field's name. */
	while (at && at != location && at[-1] != '?' && at[-1] != '&') at = strstr(at + 1, "code=");
	if (!at) return false;
	at += 5;
	const size_t n = strcspn(at, "&#");
	if (n == 0 || n >= cap) return false;
	memcpy(code, at, n);
	code[n] = 0;
	return token_text(code, cap);
}

bool psn_request_tokens(psn_request* r, const char* code)
{
	clear(r, true);
	if (!code || !token_text(code, 256)) return false;
	snprintf(r->url, sizeof(r->url), AUTH "/token");
	snprintf(r->headers[0], sizeof(r->headers[0]), FORM);
	snprintf(r->headers[1], sizeof(r->headers[1]), "Authorization: Basic " CLIENT_BASIC);
	snprintf(r->body, sizeof(r->body), "code=%s&redirect_uri=%s&grant_type=authorization_code&token_format=jwt", code, REDIRECT);
	return true;
}

bool psn_request_refresh(psn_request* r, const char* refresh_token)
{
	clear(r, true);
	if (!refresh_token || !token_text(refresh_token, sizeof(((psn_tokens*)0)->refresh) - 1)) return false;
	snprintf(r->url, sizeof(r->url), AUTH "/token");
	snprintf(r->headers[0], sizeof(r->headers[0]), FORM);
	snprintf(r->headers[1], sizeof(r->headers[1]), "Authorization: Basic " CLIENT_BASIC);
	snprintf(r->body, sizeof(r->body), "refresh_token=%s&grant_type=refresh_token&token_format=jwt&scope=%s", refresh_token, SCOPE);
	return true;
}

bool psn_tokens_from_json(const char* json, size_t len, psn_tokens* out)
{
	static json_document doc; /* the web server's one thread asks; the tests ask one at a time */
	memset(out, 0, sizeof(*out));
	if (!json_parse(&doc, json, len) || doc.nodes[0].type != JSON_OBJECT) return false;
	const json_node* access = json_member(&doc, &doc.nodes[0], "access_token");
	const json_node* refresh = json_member(&doc, &doc.nodes[0], "refresh_token");
	const json_node* access_for = json_member(&doc, &doc.nodes[0], "expires_in");
	const json_node* refresh_for = json_member(&doc, &doc.nodes[0], "refresh_token_expires_in");
	if (!access || access->type != JSON_STRING || access->length == 0 || access->length >= sizeof(out->access)) return false;
	if (!refresh || refresh->type != JSON_STRING || refresh->length == 0 || refresh->length >= sizeof(out->refresh)) return false;
	memcpy(out->access, access->text, access->length);
	memcpy(out->refresh, refresh->text, refresh->length);
	out->access_for = access_for && access_for->type == JSON_NUMBER ? access_for->number : 0;
	out->refresh_for = refresh_for && refresh_for->type == JSON_NUMBER ? refresh_for->number : 0;
	return token_text(out->access, sizeof(out->access)) && token_text(out->refresh, sizeof(out->refresh));
}

bool psn_request_data(psn_request* r, const char* path, const char* access_token)
{
	clear(r, false);
	if (!path || path[0] != '/' || strlen(path) > 300 || !access_token || !token_text(access_token, sizeof(((psn_tokens*)0)->access) - 1))
		return false;
	/* A plain path with a query: nothing that could start another address or a header. */
	for (const char* c = path; *c; c++) {
		const bool fine = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || strchr("/._-?=&,", *c);
		if (!fine) return false;
	}
	snprintf(r->url, sizeof(r->url), "https://m.np.playstation.com/api%s", path);
	snprintf(r->headers[0], sizeof(r->headers[0]), "Authorization: Bearer %s", access_token);
	return true;
}

long long psn_number(const char* json, const char* key, long long fallback)
{
	char needle[80];
	snprintf(needle, sizeof(needle), "\"%s\":", key);
	const char* at = json ? strstr(json, needle) : NULL;
	if (!at) return fallback;
	at += strlen(needle);
	/* Sony writes some numbers as text ("trophyLevel":"205"). */
	while (*at == ' ' || *at == '"') at++;
	char* end = NULL;
	const long long value = strtoll(at, &end, 10);
	return end != at ? value : fallback;
}
