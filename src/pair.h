/* Pairing: PS Export Bridge's web page shows a six-digit code, and the PS Export Bridge integration trades it for the
   media token, so nobody copies the token by hand. A code lasts PAIR_SECONDS, works once, and dies after
   PAIR_TRIES wrong guesses. Pure: the caller brings the random number and the time. */
#ifndef PS5HA_PAIR_H
#define PS5HA_PAIR_H

#include <stdbool.h>

#define PAIR_SECONDS 300
#define PAIR_TRIES 3

typedef struct {
	char code[7];      /* "" while none is open */
	long long expires; /* unix seconds */
	int wrong;         /* wrong guesses against this code */
} pair_state;

/* Opens a new code from a random number; the old one is gone. */
void pair_open(pair_state* p, unsigned int random, long long now);

/* True when guess is the open code, in time; the code is used up then. A wrong guess counts, and the third
   closes the code. */
bool pair_take(pair_state* p, const char* guess, long long now);

/* Seconds the open code still lasts; 0 when none is open. */
int pair_left(const pair_state* p, long long now);

#endif
