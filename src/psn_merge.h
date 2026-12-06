/* The console's games and the account's, as one list (pure; tested on the host).
 *
 * One row per trophy set (NPWRnnnnn_nn), the ID both sides use. The console knows what was earned offline and
 * which title belongs to a set; the network knows every set of the account, also of games that are gone from
 * the console, and the play time on every console. Play time joins through the title ID, else through the name. */
#ifndef PSN_MERGE_H
#define PSN_MERGE_H

#include "buf.h"
#include "psn_proto.h"
#include "trophies.h"

/* {"games":[...],"played_without_trophies":[...]} into out. platforms limits both lists: "PS5", "PS4,PS5", or
   "" or NULL for every platform. A row's "status" says which side is ahead: "same", "console ahead",
   "psn ahead", "console only" or "psn only". */
void psn_merge_json(const trophy_game* console, int console_count, const psn_set* sets, int set_count,
                    const psn_played* played, int played_count, const char* platforms, Buf* out);
/* Fills a game's psn_ fields from the account's lists, as the rows above join them; leaves them 0 when the
   account does not know the game. */
void psn_merge_game(trophy_game* game, const psn_set* sets, int set_count, const psn_played* played, int played_count);
/* {"set":"...","trophies":[{"id","grade","name","detail","icon","hidden","earned","earned_at","rate"}]}. */
void psn_trophies_json(const char* set, const psn_trophy* trophies, int count, Buf* out);
/* Adds the account's games that are ticked (a comma-separated list of trophy sets and title IDs) and not among
   the count games yet: sets the console does not have, and played titles without a set. Their trophy numbers and
   play time are the account's. The new count, at most cap. */
int psn_merge_account_games(const char* ticked, const psn_set* sets, int set_count, const psn_played* played, int played_count,
                            trophy_game* games, int count, int cap);

#endif
