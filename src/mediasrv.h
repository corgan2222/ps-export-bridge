/* The console's screenshots and videos for Home Assistant's media browser, read only.
 *
 * A server of its own on MEDIA_PORT, apart from the web page: a video takes minutes to go out, and the web page's
 * server answers one request after the other. Every request needs the token (header X-PS-Export-Bridge-Token). Files are
 * served from below the captures folder only, with Range, so a player can jump in a video.
 *
 *   GET /media/list               {"items":[{"type","title_id","path","size","time"}]}, newest first
 *   GET /media/file/<path>        the file, 200 or 206 with Range
 *   GET /media/thumb/<path>       a screenshot's small picture the console keeps; 404 for videos
 *
 * <path> is relative to the captures folder: photo/NPXS40087/PPSA38500/1f5/20261206_044343_00969866.jpg. */
#ifndef MEDIASRV_H
#define MEDIASRV_H

#include <stdbool.h>
#include <stddef.h>

#include "buf.h"

#define MEDIA_PORT 9162
#define MEDIA_STREAMS 2 /* at most this many answers at once; a third gets 503 */

/* Whether path is one the server may hand out: below photo/ or video/, letters, digits, '_', '-', '.' and '/',
   no "..", no empty part, ending in .jpg, .jpeg, .webm or .mp4. */
bool media_path_ok(const char* path);
/* The type to send for a file by its ending; "" for one media_path_ok refuses. */
const char* media_type(const char* path);
/* The bytes a Range header asks for, from and to inclusive, for a file of size bytes. No header (NULL or ""):
   the whole file, and *partial false. False when the range cannot be served (the answer is then 416). Only
   one range: "bytes=a-b", "bytes=a-" and "bytes=-n". */
bool media_range(const char* header, long long size, long long* from, long long* to, bool* partial);
/* Every screenshot and video below root (the captures folder) as JSON into out, newest first, at most cap
   items. The count. */
int media_list(const char* root, int cap, Buf* out);

/* Starts the server in threads of its own; root is the captures folder, token what a request must carry. */
void mediasrv_start(const char* root, const char* token);

#endif
