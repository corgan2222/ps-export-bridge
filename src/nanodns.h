/* Reads nanoDNS' configuration (github.com/drakmor/nanoDNS, /data/nanodns/nanodns.ini), read only (pure; tested
 * on the host). nanoDNS is the DNS proxy many consoles run: its [overrides] send names to an address, usually
 * 0.0.0.0 to block them, its [exceptions] let names through, both with shell-style masks. PS Export Bridge only wants to
 * know whether a name it needs is caught, and which servers the console's owner trusts for lookups. */
#ifndef NANODNS_H
#define NANODNS_H

#include <stdbool.h>
#include <stddef.h>

#define NANODNS_PATH "/data/nanodns/nanodns.ini"

/* True when an override catches the host and no exception frees it; rule gets the line, e.g.
   "*.playstation.com=0.0.0.0". Masks and names compare without regard to case. */
bool nanodns_override(const char* ini, const char* host, char* rule, size_t cap);
/* The first [upstream] server that also answers DNS over HTTPS at its address, as a URL such as
   "https://1.1.1.1/dns-query"; NULL when the list has none (or there is no list). */
const char* nanodns_doh(const char* ini);

#endif
