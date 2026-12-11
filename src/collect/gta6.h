/* GTA VI's completion, read from the running game's memory (read only) once a minute while the measurement "gta6"
   is on and GTA VI runs. The last values stay, on disk too, until a later pass replaces them. Only version 01.002.001
   of PPSA38500 is known; any other gives no new values. */
#ifndef GTA6_H
#define GTA6_H

#include "buf.h"

/* Starts the reading thread. */
void gta6_start(void);

/* Appends whether GTA VI is installed, and the last values read with the state. */
void metrics_gta6(Buf* b);

#endif
