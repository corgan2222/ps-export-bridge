/* The game's art for Home Assistant: the system's PNG (often 1920x1080, a few MB) as a small JPEG that fits one
   MQTT message. */
#ifndef ART_H
#define ART_H

#include <stdbool.h>
#include <stddef.h>

#define ART_WIDTH 480

/* Decodes png, shrinks it to at most ART_WIDTH pixels wide (box filter, aspect kept) and writes a JPEG into out,
   lowering the quality until it fits cap. Its size, or 0 when the PNG can't be read or no quality fits. */
size_t art_jpeg(const unsigned char* png, size_t len, unsigned char* out, size_t cap);
/* The same at most width pixels wide (an icon needs less than the game art). */
size_t art_jpeg_width(const unsigned char* png, size_t len, int width, unsigned char* out, size_t cap);
/* A picture (PNG or JPEG) as a square PNG of at most max_side pixels, for a notification's icon (the console shows
   it square and stretches anything else): the whole picture with a black border, or with cover its middle square.
   The PNG (free it) and its size in *out_len, NULL when it can't be read. */
unsigned char* art_png(const unsigned char* data, size_t len, int max_side, bool cover, int* out_len);

/* What Home Assistant shows while no game runs: ART_WIDTH x 270 in the web page's background colour. Its size, or
   0 when it does not fit cap. */
size_t art_placeholder(unsigned char* out, size_t cap);

/* A trophy set's TROPHY.UCP (/user/trophy2/nobackup/conf/<set>/) holds its pictures as plain PNGs: a header of
   0x60 bytes (magic B2 28 C6 0A, the file size, the entry count as a big-endian u32 at 0x10), then 64-byte
   entries of a name (32 bytes, NUL-padded), offset and size (big-endian u64). Seen on firmware 12.20, 2026-12-06. */
#define ART_UCP_HEADER 0x60
#define ART_UCP_ENTRY 64
/* The entry count from the header, -1 when it is not a UCP. */
int art_ucp_count(const unsigned char* header, size_t len);
/* How many trophies the set has: its trop<NNNN>.png entries. */
int art_ucp_trophies(const unsigned char* entries, size_t len);
/* Finds name ("trop0006.png") in the entries, or the first that starts with it when it ends in '*' ("icon0*");
   false when it is not there. */
bool art_ucp_find(const unsigned char* entries, size_t len, const char* name, unsigned long long* offset,
                  unsigned long long* size);

#endif
