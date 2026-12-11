#include "collect.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "buf.h"
#include "collect/cpuload.h"
#include "collect/fps.h"
#include "collect/gta6.h"
#include "collect/metrics.h"
#include "collect/sensors.h"
#include "collect/shadowmount.h"
#include "measure.h"

#define COLLECT_CAP (256 * 1024)

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_text[COLLECT_CAP];
static size_t g_length;
static long long g_taken_ms = -1;
static unsigned long g_scrapes;

static long long now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

void collect_start(void)
{
	cpuload_start();
	fps_start();
	gta6_start();
}

/* One measurement, as ps5-exporter's /metrics does it: every group, then the timing and self metrics. */
static void shadowmount(Buf* b)
{
	if (measure_on(M_SHADOWMOUNT)) metrics_shadowmount(b);
}

static int measure(void)
{
	static const char* const groups[] = { "system", "sensors", "cpu_load", "fps", "shadowmount", "gta6" };
	void (*const collect[])(Buf*) = { metrics_system, metrics_sensors, metrics_cpuload, metrics_fps, shadowmount, metrics_gta6 };
	enum { GROUPS = sizeof(groups) / sizeof(groups[0]) };
	Buf b;
	buf_init(&b, g_text, sizeof(g_text));
	double took[GROUPS], total = 0.0;
	for (int g = 0; g < GROUPS; g++) {
		long long started = now_ms();
		collect[g](&b);
		took[g] = (now_ms() - started) / 1000.0;
		total += took[g];
	}
	buf_addf(&b, "# HELP ps5_exporter_scrape_seconds Time this measurement took.\n# TYPE ps5_exporter_scrape_seconds gauge\n"
	             "ps5_exporter_scrape_seconds %.4f\n", total);
	buf_addf(&b, "# HELP ps5_exporter_collect_seconds Time per group of collectors.\n# TYPE ps5_exporter_collect_seconds gauge\n");
	for (int g = 0; g < GROUPS; g++) buf_addf(&b, "ps5_exporter_collect_seconds{group=\"%s\"} %.4f\n", groups[g], took[g]);
	metrics_self(&b, ++g_scrapes, "PS Export Bridge " HA_VERSION);
	if (b.truncated) {
		g_length = 0;
		return -1;
	}
	g_length = strlen(g_text);
	return 0;
}

long collect_snapshot(char* out, size_t cap, int max_age_ms)
{
	pthread_mutex_lock(&g_lock);
	long long now = now_ms();
	int ok = 0;
	if (g_taken_ms < 0 || now - g_taken_ms > max_age_ms) {
		ok = measure();
		g_taken_ms = now;
	} else {
		ok = g_length > 0 ? 0 : -1;
	}
	long result = -1;
	if (ok == 0 && g_length + 1 <= cap) {
		memcpy(out, g_text, g_length + 1);
		result = (long)g_length;
	}
	pthread_mutex_unlock(&g_lock);
	return result;
}
