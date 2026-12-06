/* The console's screenshots, read only (tested on the host with a folder of its own).
 *
 * PS Export Bridge does not know how the console names and sorts them, and does not need to: the newest picture below a
 * folder is the one whose file changed last. */
#ifndef CAPTURES_H
#define CAPTURES_H

#include <stdbool.h>
#include <stddef.h>

/* The newest .jpg, .jpeg or .png below root, at most depth folders down (0: root itself only), into path, with
   the time its file last changed (seconds since the epoch) and its size. Names that start with a dot are left
   out. False when there is none or root is no folder. */
bool captures_newest(const char* root, int depth, char* path, size_t cap, long long* changed, long long* size);

#endif
