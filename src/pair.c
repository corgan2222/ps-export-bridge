#include "pair.h"

#include <stdio.h>
#include <string.h>

void pair_open(pair_state* p, unsigned int random, long long now)
{
	snprintf(p->code, sizeof(p->code), "%06u", random % 1000000u);
	p->expires = now + PAIR_SECONDS;
	p->wrong = 0;
}

int pair_left(const pair_state* p, long long now)
{
	return p->code[0] && now < p->expires ? (int)(p->expires - now) : 0;
}

bool pair_take(pair_state* p, const char* guess, long long now)
{
	if (!pair_left(p, now)) {
		p->code[0] = 0;
		return false;
	}
	if (guess && strlen(guess) == 6 && strcmp(guess, p->code) == 0) {
		p->code[0] = 0;
		return true;
	}
	if (++p->wrong >= PAIR_TRIES) p->code[0] = 0;
	return false;
}
