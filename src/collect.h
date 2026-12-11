/* The console's values, measured inside PS Export Bridge with the collectors from ps5-exporter (src/collect/), so the
   separate ps5-exporter payload is not needed. The result is Prometheus text, the same that ps5-exporter serves. */
#ifndef COLLECT_H
#define COLLECT_H

#include <stddef.h>

/* Starts the sampling threads (CPU load, frame rate, GTA VI). Call once. */
void collect_start(void);
/* Copies the current Prometheus text into out (NUL-terminated); measured again when the last one is older than
   max_age_ms. Returns the length, or -1 when it did not fit or nothing could be measured. Thread-safe. */
long collect_snapshot(char* out, size_t cap, int max_age_ms);

#endif
