/* Experimental: whether the console reaches the PlayStation Network's servers over HTTPS. */
#ifndef PSN_H
#define PSN_H

#include "buf.h"

/* Asks a few HTTPS addresses once, without signing in, and writes as JSON how far each request got: curl's
   result, the HTTP status, the address the name resolved to and the time taken. Blocks for up to about half a
   minute when nothing answers. address_given (an IPv4 address, or "" or NULL) adds a request to the trophy server
   at that address instead of the one the console looks up. */
void psn_probe(Buf* out, const char* address_given);

#endif
