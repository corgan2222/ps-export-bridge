#include "measure.h"

#include <stdio.h>
#include <string.h>

const char* const measure_names[M_COUNT] = { "info", "temperatures", "cpu_frequency", "uptime", "direct_memory",
	"memory", "filesystems", "network", "shadowmount", "page_tables", "processes", "fan", "power", "clocks",
	"device_power", "lifetime", "cpu_load", "fps", "gta6", "gta6_lines_story", "gta6_lines_tasks", "gta6_lines_exploration",
	"gta6_lines_activities", "gta6_lines_discovery" };

static volatile unsigned g_mask = MEASURE_SAFE;

bool measure_parse(const char* csv, size_t length, unsigned* mask)
{
	unsigned m = 0;
	size_t i = 0;
	while (i < length) {
		size_t start = i;
		while (i < length && csv[i] != ',') i++;
		size_t n = i - start;
		if (n > 0) {
			int found = -1;
			for (int k = 0; k < M_COUNT; k++)
				if (strlen(measure_names[k]) == n && strncmp(csv + start, measure_names[k], n) == 0) found = k;
			if (found < 0) return false;
			m |= 1u << found;
		}
		i++;
	}
	*mask = m;
	return true;
}

void measure_csv(unsigned mask, char* out, size_t cap)
{
	size_t used = 0;
	if (cap) out[0] = 0;
	for (int k = 0; k < M_COUNT; k++) {
		if (!(mask & (1u << k))) continue;
		int n = snprintf(out + used, cap - used, "%s%s", used ? "," : "", measure_names[k]);
		if (n < 0 || (size_t)n >= cap - used) break;
		used += (size_t)n;
	}
}

void measure_set(unsigned mask)
{
	g_mask = mask;
}

bool measure_on(int id)
{
	return (g_mask >> id) & 1u;
}
