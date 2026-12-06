/* Experimental: the PlayStation Network from the console, over HTTPS with curl and mbedTLS (the console's build
 * only). The requests themselves come from psn_proto.c, which cannot see the console; this file sends them as
 * they are. While an NPSSO is kept, PS Export Bridge reads the account's lists once an hour by itself; everything else runs
 * when the web page asks, and holds the web server's thread for as long as Sony takes to answer. */
#ifndef PSN_H
#define PSN_H

#include <stdbool.h>
#include <stddef.h>

#include "buf.h"
#include "psn_proto.h"
#include "trophies.h"

/* Whether the servers are reachable, without signing in: per request curl's result, the HTTP status, the address
   used and the time taken, as JSON. The trophy server is asked twice: with the console's own name lookup and
   with PS Export Bridge's (DNS over HTTPS), because consoles often block the first. address_given (an IPv4 address, or
   "" or NULL) adds a request to the trophy server at that address. */
void psn_probe(Buf* out, const char* address_given);

/* Keeps the NPSSO (in CONFIG_DIRECTORY/psn.json, mode 0600) and drops tokens of an earlier one. False with a
   reason when it is not 64 letters and digits or cannot be saved. */
bool psn_set_npsso(const char* npsso, char* error, size_t cap);
/* Signs in with the kept NPSSO: a code, then tokens. False with a reason. */
bool psn_sign_in(char* error, size_t cap);
/* Forgets the NPSSO and the tokens and deletes the file. */
void psn_forget(void);
/* Where Home Assistant's relay to Sony is ("" for none) and the token it wants; see psn.c. */
void psn_set_relay(const char* url, const char* token);
/* A test: for the next seconds (0 ends it) Sony counts as out of reach, every request goes through the relay. */
void psn_block_sony(int seconds);
/* The presence events since the last call (friend_online, message), as event payloads; how many, at most cap. */
int psn_take_events(char (*out)[320], int cap);
/* {"npsso_set","signed_in","access_seconds","refresh_days","error"}: never the NPSSO or a token itself. */
void psn_status(Buf* out);
/* The account in short, read with the tokens: trophy level, counts, the number of trophy sets and of played
   games. {"ok":false,"error":"..."} when not signed in or Sony refuses. */
void psn_overview(Buf* out);
/* The account's trophy sets and played games joined with the console's games (psn_merge.h), as
   {"ok":true,"age_seconds","trophy_sets","played_games","error","lists":{"games":[...],"played_without_trophies":[...]}}.
   Sony is asked at most every ten minutes; in between the last answer is joined again. platforms as in
   psn_merge_json. */
void psn_games(Buf* out, const trophy_game* console, int console_count, const char* platforms);
/* A set's trophies as the network has them, with what the account earned and how rare each is:
   {"ok":true,"set","trophies":[...]} (psn_merge.h), or {"ok":false,"error"}. Two requests to Sony each time. */
void psn_trophies(Buf* out, const char* set);
/* A picture from Sony's picture servers (a game's or trophy's icon address from the lists) into out; its size, 0
   when it is another server, does not fit or cannot be had. Sent without the account's token. */
size_t psn_image(const char* url, unsigned char* out, size_t cap);
/* Whether the account's lists were read since the start (or since "Forget"). */
bool psn_lists_read(void);
/* Adds the ticked games only the account has, from the lists read last (psn_merge_account_games); the new count. */
int psn_add_ticked(const char* ticked, trophy_game* games, int count, int cap);
/* The psn_ fields of each game from the lists read last (psn_merge_game); asks nobody. */
void psn_fill(trophy_game* games, int count);
/* A set's trophies as the network had them at the last read, at most cap; the count, 0 while there is none yet,
   with read_at the time of that read (unix seconds, 0 for none). Asks nobody: a set asked for here is read by
   psn_keep_fresh from then on, for up to 80 sets: once, again when the account earned a trophy in it, else once a day. */
int psn_kept_trophies(const char* set, psn_trophy* out, int cap, long long* read_at);
/* The account as psn_overview last read it, for Home Assistant; false while there is none. Asks nobody. */
bool psn_account(char* out, size_t cap);
/* A thread's body: reads the account's lists soon after the start and then once an hour, while an NPSSO is kept. */
void* psn_keep_fresh(void* unused);

#endif
