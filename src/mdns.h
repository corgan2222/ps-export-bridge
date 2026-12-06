/* A small mDNS responder: PS Export Bridge announces itself as _ps-bridge._tcp on the local network, so Home Assistant's
   PS Export Bridge integration finds the console by itself (zeroconf). It answers questions for that service type and its
   own names, and announces at start. The packet work is pure and tested on the host; mdns_start runs the thread. */
#ifndef PS5HA_MDNS_H
#define PS5HA_MDNS_H

#include <stdbool.h>
#include <stddef.h>

#define MDNS_SERVICE "_ps-bridge._tcp.local"

typedef struct {
	char instance[64]; /* the label before the service type, e.g. "PS5 1a2b3c" */
	char host[64];     /* the host label, e.g. "ps-export-bridge-1a2b3c" (".local" added) */
	unsigned short port;
	unsigned char ip[4];
	char txt[4][64]; /* "key=value", "" for none */
} mdns_service;

/* Whether a received packet is a query asking for the service type, the instance or the host. */
bool mdns_wanted(const unsigned char* packet, size_t len, const mdns_service* s);

/* An answer with PTR, SRV, TXT and A records into out; its length, 0 when it does not fit. */
size_t mdns_answer(const mdns_service* s, unsigned char* out, size_t cap);

/* Starts the responder thread; false when the port cannot be had (another responder holds it). */
bool mdns_start(const mdns_service* s);

#endif
