#include "http.h"
#include "../http.h"

#include <string.h>

int http_post_json(const char* host, int port, const char* path, const char* json, char* out, size_t out_cap,
                   int timeout_ms)
{
	if (strcmp(host, "127.0.0.1") != 0) return -1;
	return http_request(port, "POST", path, json, out, out_cap, timeout_ms);
}
