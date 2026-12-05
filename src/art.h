/* The game's art for Home Assistant: the system's PNG (often 1920x1080, a few MB) as a small JPEG that fits one
   MQTT message. */
#ifndef ART_H
#define ART_H

#include <stddef.h>

#define ART_WIDTH 480

/* Decodes png, shrinks it to at most ART_WIDTH pixels wide (box filter, aspect kept) and writes a JPEG into out,
   lowering the quality until it fits cap. Its size, or 0 when the PNG can't be read or no quality fits. */
size_t art_jpeg(const unsigned char* png, size_t len, unsigned char* out, size_t cap);
/* What Home Assistant shows while no game runs: ART_WIDTH x 270 in the web page's background colour. Its size, or
   0 when it does not fit cap. */
size_t art_placeholder(unsigned char* out, size_t cap);

#endif
