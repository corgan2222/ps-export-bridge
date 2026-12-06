/* The one HTTP call the collectors copied from ps5-exporter need (shadowmount.c), mapped onto PS Export Bridge's loopback
   client. Only 127.0.0.1 is supported, which is all ShadowMountPlus uses. */
#ifndef COLLECT_HTTP_H
#define COLLECT_HTTP_H

#include <stddef.h>

int http_post_json(const char* host, int port, const char* path, const char* json, char* out, size_t out_cap,
                   int timeout_ms);

#endif
