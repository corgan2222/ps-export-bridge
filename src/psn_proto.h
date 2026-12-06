/* What ps5-ha says to the PlayStation Network, as text (pure; tested on the host).
 *
 * Every request to Sony is built here from the account's tokens alone. Nothing in this file can see the console:
 * no model, firmware, serial, MAC or address goes into a request, and the tests check that. The requests are the
 * ones the PlayStation App makes, as the open libraries psn-api (achievements-app) and PSNAWP document them:
 * the NPSSO as a cookie gives a code, the code gives an access and a refresh token, the access token reads data. */
#ifndef PSN_PROTO_H
#define PSN_PROTO_H

#include <stdbool.h>
#include <stddef.h>

#define PSN_HEADERS 3

typedef struct {
	bool post;
	char url[512];
	char headers[PSN_HEADERS][4400]; /* "Name: value", "" for none; an access token is a JWT of some kilobytes */
	char body[1024];                 /* form fields of a POST, "" for none */
} psn_request;

typedef struct {
	char access[4096];
	char refresh[512];
	long long access_for;  /* seconds the access token lasts from when it was given */
	long long refresh_for; /* the same for the refresh token */
} psn_tokens;

/* The NPSSO is 64 letters and digits; anything else is refused before it goes anywhere. */
bool psn_npsso_valid(const char* npsso);
/* Step 1: asks for a code. The answer is a redirect whose address carries it. False when the NPSSO is not valid. */
bool psn_request_code(psn_request* r, const char* npsso);
/* The code out of that redirect's address ("...?code=v3.abc&..."); false when it has none. */
bool psn_code_from_redirect(const char* location, char* code, size_t cap);
/* Step 2: the code for tokens; and later the refresh token for new ones. False when the value does not fit. */
bool psn_request_tokens(psn_request* r, const char* code);
bool psn_request_refresh(psn_request* r, const char* refresh_token);
/* The tokens out of the answer to either; false when the answer has none (an error object, or not JSON). */
bool psn_tokens_from_json(const char* json, size_t len, psn_tokens* out);
/* Data: a path below https://m.np.playstation.com/api, e.g. "/trophy/v1/users/me/trophySummary". False when the
   path or the token does not fit, or the path is not a plain one. */
bool psn_request_data(psn_request* r, const char* path, const char* access_token);
/* A whole number of a JSON answer by its key, e.g. "totalItemCount"; fallback when the key is not there. */
long long psn_number(const char* json, const char* key, long long fallback);

#endif
