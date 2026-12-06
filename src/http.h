/* HTTP/1.0 on loopback: the local API server (127.0.0.1 only) and a client for ShadowMountPlus. */
#ifndef HTTP_H
#define HTTP_H

#include <stddef.h>

/* Fills body (NUL-terminated) and returns the HTTP status. request_body is NUL-terminated, "" when there is none. */
typedef int (*http_handler)(const char* method, const char* path, const char* request_body, char* body, size_t cap);

/* Serves on 127.0.0.1:port (any address: also the network, for the development build) until *stop is set
   (checked between requests and once a second). Returns 0 then, or -1 when the socket can't be opened or becomes
   unusable (rest mode), so the caller can open it again. */
int http_serve(int port, int any_address, http_handler handler, volatile int* stop);

/* The web interface's server: any content type, larger answers, and the request head for header checks. */
typedef struct {
	int code;
	const char* type;       /* Content-Type */
	const char* data;       /* the body: static content, or the scratch buffer the handler filled */
	size_t length;
	const char* file;       /* instead of data: a file sent as it is (images); NULL for none */
	const char* header;     /* one more header line with its \r\n (WWW-Authenticate); NULL for none */
} http_response;

/* head is the request line and headers (up to the blank line); body is NUL-terminated, "" when there is none.
   scratch (cap bytes) may hold the answer; out->data points at it or at static content. */
typedef void (*http_handler_ex)(const char* method, const char* path, const char* head, const char* body, char* scratch,
                                size_t cap, http_response* out);

/* Like http_serve, with http_handler_ex. */
int http_serve_ex(int port, int any_address, http_handler_ex handler, volatile int* stop);

/* The Content-Length of a request head (ending in a blank line) into want; 0 for none. 0 when head and body fit
   into a buffer of cap bytes with a closing NUL, else the status to answer: 400 for a value that is not plain
   digits, 413 for one too large. */
int http_body_length(const char* req, size_t cap, size_t* want);

/* The password of an "Authorization: Basic" header (base64 of user:password) into out; the user is ignored.
   False when there is no such header or it does not decode. */
int http_basic_password(const char* head, char* out, size_t cap);

/* The value of header name (case-insensitive) in a request head into out; false when it is not there. */
int http_header(const char* head, const char* name, char* out, size_t cap);

/* False for a browser's request (it has an Origin or a Sec-Fetch-* header) whose Host is a name outside the home
   network: an IPv4 or bracketed IPv6 address, localhost, a name without a dot, or one ending in .local, .lan, .home,
   .internal, .home.arpa, .localdomain or .fritz.box passes. Requests without those headers pass. */
int http_local_host(const char* head);

/* Sends a request to http://127.0.0.1:port/path (body may be NULL) and stores the response body in out.
   Returns the HTTP status, or a negative value when the service does not answer. */
int http_request(int port, const char* method, const char* path, const char* body, char* out, size_t out_cap,
                 int timeout_ms);

/* Splits http://host[:port]/path (port 80 when left out). False for anything else: https, no host, a host with
   other than letters, digits, dots and hyphens, or parts that do not fit. */
int http_parse_url(const char* url, char* host, size_t host_cap, int* port, char* path, size_t path_cap);

/* Fetches http://host:port/path into a file (written through a temporary file). 0, or -1 when it fails or the
   answer is not 200 or larger than max_bytes. */
int http_download(const char* host, int port, const char* path, const char* file, size_t max_bytes, int timeout_ms);

#endif
