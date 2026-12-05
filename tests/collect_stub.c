/* Host tests: no console to measure. sources_read then reports no measurement, as before without ps5-exporter. */
#include "../src/collect.h"

void collect_start(void) {}

long collect_snapshot(char* out, size_t cap, int max_age_ms)
{
	(void)out;
	(void)cap;
	(void)max_age_ms;
	return -1;
}
