/* GTA VI's completion, read from the running game's memory (read only) once a minute while the measurement "gta6"
   is on and GTA VI runs. Only version 01.002.001 of PPSA38500 is known; any other gives no values. */
#ifndef GTA6_H
#define GTA6_H

#include "buf.h"

/* Starts the reading thread. */
void gta6_start(void);

/* Appends whether GTA VI is installed, and the last pass's values while it runs. */
void metrics_gta6(Buf* b);

#endif
