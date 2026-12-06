/* A game's trophy progress from the console's own files, read only (pure; tested on the host).
 *
 * TRPTITLE.DAT (/user/home/<user>/trophy2/nobackup/data/<set>/) starts with "T2PD": a 0x40 byte header, then blocks
 * of 0x400 data bytes each followed by its SHA-256 (stride 0x420). Records lie in the data without the hashes, on
 * 16 byte steps from 0x1c0, each starting with its type and size (big-endian u32): 0x500/0xc0 holds a trophy's id
 * (+0x10) and grade (+0x14: 1 platinum, 2 gold, 3 silver, 4 bronze); 0x800/0x50 its state, id (+0x10), flags
 * (+0x14, 0x11 when earned) and the time (+0x20, microseconds since 0001-01-01). Layout from
 * github.com/kauansilvalopes/trophy (src/t2pd.hpp), checked against a console on firmware 12.20, 2026-12-06.
 *
 * The game's trophy set is named in /system_data/priv/appmeta/<title id>/trophy2/npbind.dat as NPWRnnnnn_00. */
#ifndef TROPHIES_H
#define TROPHIES_H

#include <stdbool.h>
#include <stddef.h>

typedef struct {
	int total;            /* trophies in the set */
	int grade[5];         /* by grade, index 1 platinum ... 4 bronze */
	int earned;
	int earned_grade[5];
	int progress;         /* percent, by trophy points (bronze 15, silver 30, gold 90, platinum 180), rounded down */
	long long last_unix;  /* when the newest earned trophy was earned, 0 when none */
	int last_id;          /* its id, -1 when none */
} trophy_summary;

/* False when it is not a T2PD file or holds no trophies. */
bool trophies_summary(const unsigned char* data, size_t len, trophy_summary* out);
/* The first NPWRnnnnn_nn in an npbind.dat into out. False when there is none. */
bool trophies_set_from_npbind(const unsigned char* data, size_t len, char* out, size_t cap);

#endif
