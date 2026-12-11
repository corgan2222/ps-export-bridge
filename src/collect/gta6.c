/* GTA VI's completion from the game's stat table, read with mdbg_copyout only: nothing is ever written to the game.
 *
 * The stat manager's pointer sits at 0xE0ECD10 in 01.002.001; its table at manager + 8 is a Swiss table: groups of
 * 0x190 bytes, 16 control bytes (below 0x80: the slot is used) and 16 slots of 24 bytes (key u64, owner u32,
 * padding, object pointer). The object's vtable at + 0xa8 holds the getter that names the type; the value is the
 * word at object + 0x18 XOR that field's address. Before anything else, code bytes at two addresses pin the
 * version. A pass reads about 24 000 slots (1 500 groups) and runs in this thread, never in a scrape. */
#include "gta6.h"

#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <ps5/mdbg.h>

#include "config.h"
#include "gta6_stats.h"
#include "measure.h"
#include "metrics.h"
#include "optional.h"
#include "procs.h"

#define MANAGER 0xE0ECD10ULL
#define GROUP 0x190
#define PASS_EVERY_S 60
#define LOOK_EVERY_S 5
#define INSTALLED_EVERY_S 300

/* Code bytes that pin the version: the stat lookup and the u64 getter. */
static const struct {
	uint64_t address;
	unsigned char bytes[8];
} SIGNATURE[] = {
	{ 0x2073700, { 0x31, 0xc0, 0x80, 0x7f, 0x7d, 0x00, 0x0f, 0x85 } },
	{ 0x730aac0, { 0x48, 0x8d, 0x47, 0x18, 0x48, 0x33, 0x47, 0x18 } },
};

/* The getter at vtable + 0xa8, by type. */
static const struct {
	uint64_t function;
	int type;
} GETTER[] = {
	{ 0x730aac0, GTA6_U64 }, { 0x730f8e0, GTA6_I32 }, { 0x2073a50, GTA6_U32 },
	{ 0x730fc50, GTA6_U16 }, { 0x730fa30, GTA6_U8 },  { 0x730cc30, GTA6_F32 },
};

/* The last values, kept on disk: Home Assistant keeps showing them while GTA VI is closed and after a restart. */
#define SAVED_PATH CONFIG_DIRECTORY "/gta6_last.bin"

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static const char* g_state; /* NULL while the measurement is off, or GTA VI does not run and nothing was read yet */
static bool g_have;         /* g_values holds the last values read, from this run or the file */
static gta6_values g_values;
static bool g_installed;

/* Without v the last values stay: only a pass that reads the table replaces them. */
static void publish(const char* state, const gta6_values* v)
{
	pthread_mutex_lock(&g_lock);
	const bool changed = v && (!g_have || memcmp(&g_values, v, sizeof(*v)) != 0);
	g_state = state;
	if (v) {
		g_values = *v;
		g_have = true;
	}
	pthread_mutex_unlock(&g_lock);
	if (changed) gta6_save(v, SAVED_PATH);
}

static int read_memory(pid_t pid, uint64_t address, void* out, size_t length)
{
	return mdbg_copyout(pid, (intptr_t)address, out, length);
}

/* The pid of GTA VI's eboot.bin, -1 when another game or none runs. */
static pid_t gta6_pid(void)
{
	const int pid = procs_pid("eboot.bin");
	if (pid <= 0) return -1;
	int (*app_info)(int, void*) = OPTIONAL(int (*)(int, void*), sceKernelGetAppInfo);
	unsigned char app[128];
	memset(app, 0, sizeof(app));
	if (!app_info || app_info(pid, app) != 0 || memcmp(app + 0x10, GTA6_TITLE_ID, 9) != 0) return -1;
	return pid;
}

static bool known_version(pid_t pid)
{
	for (size_t i = 0; i < sizeof(SIGNATURE) / sizeof(SIGNATURE[0]); i++) {
		unsigned char b[8];
		if (read_memory(pid, SIGNATURE[i].address, b, 8) != 0 || memcmp(b, SIGNATURE[i].bytes, 8) != 0) return false;
	}
	return true;
}

static int type_of(pid_t pid, uint64_t vtable)
{
	uint64_t function = 0;
	if (read_memory(pid, vtable + 0xa8, &function, 8) != 0) return GTA6_SKIP;
	for (size_t i = 0; i < sizeof(GETTER) / sizeof(GETTER[0]); i++)
		if (GETTER[i].function == function) return GETTER[i].type;
	return GTA6_SKIP;
}

/* One walk over the table, picking the wanted entries and the counters of the checklist groups in lines. False when
   the table is not there (yet). */
static bool walk(pid_t pid, unsigned lines, gta6_raw* raw)
{
	memset(raw, 0, sizeof(*raw));
	uint64_t manager = 0;
	unsigned char head[0x20];
	if (read_memory(pid, MANAGER, &manager, 8) != 0 || !manager || read_memory(pid, manager + 8, head, sizeof(head)) != 0)
		return false;
	uint32_t groups, count;
	uint64_t base;
	memcpy(&groups, head + 0x10, 4);
	memcpy(&count, head + 0x14, 4);
	memcpy(&base, head + 0x18, 8);
	if (!base || !groups || groups > (1u << 14) || (groups & (groups - 1)) || count > groups * 16u) return false;
	static unsigned char group[GROUP];
	int found = 0;
	const int want = gta6_wanted_count(lines);
	for (uint32_t g = 0; g < groups && found < want; g++) {
		if (read_memory(pid, base + (uint64_t)g * GROUP, group, GROUP) != 0) continue;
		for (int i = 0; i < 16; i++) {
			if (group[i] >= 0x80) continue;
			const unsigned char* slot = group + 16 + i * 24;
			uint64_t key, object, o[4];
			uint32_t owner;
			memcpy(&key, slot, 8);
			memcpy(&owner, slot + 8, 4);
			memcpy(&object, slot + 16, 8);
			const int index = gta6_wanted(key, owner, lines);
			if (index < 0 || raw->have[index] || read_memory(pid, object, o, sizeof(o)) != 0) continue;
			const int type = type_of(pid, o[0]);
			gta6_take(raw, index, type, gta6_decode(type, o[3], object));
			found += raw->have[index];
		}
	}
	return true;
}

static void* run(void* unused)
{
	(void)unused;
	static gta6_raw raw;
	pid_t last_pid = -1;
	time_t last_pass = 0, last_look = 0;
	for (;;) {
		/* Installed titles have their metadata folder; a stat every few minutes, so a new install shows within them. */
		if (!last_look || time(NULL) - last_look >= INSTALLED_EVERY_S) {
			struct stat st;
			const bool installed = stat("/system_data/priv/appmeta/" GTA6_TITLE_ID, &st) == 0;
			pthread_mutex_lock(&g_lock);
			g_installed = installed;
			pthread_mutex_unlock(&g_lock);
			last_look = time(NULL);
		}
		const bool on = measure_on(M_GTA6);
		const pid_t pid = on && g_installed ? gta6_pid() : -1;
		if (pid <= 0) {
			publish(on && g_have ? "saved" : NULL, NULL);
			last_pid = -1;
			sleep(LOOK_EVERY_S);
			continue;
		}
		const time_t now = time(NULL);
		if (pid == last_pid && now - last_pass < PASS_EVERY_S) {
			sleep(LOOK_EVERY_S);
			continue;
		}
		if (pid != last_pid) publish("loading", NULL); /* a new start: the last values stay until the table is read */
		last_pid = pid;
		last_pass = now;
		gta6_values v;
		const unsigned lines = gta6_groups();
		if (!known_version(pid)) publish("unsupported_version", NULL);
		else if (walk(pid, lines, &raw) && gta6_summary(&raw, lines, &v)) publish("ok", &v);
		else publish("loading", NULL);
		sleep(LOOK_EVERY_S);
	}
	return NULL;
}

void gta6_start(void)
{
	g_have = gta6_load(&g_values, SAVED_PATH);
	pthread_t thread;
	if (pthread_create(&thread, NULL, run, NULL) == 0) pthread_detach(thread);
}

void metrics_gta6(Buf* b)
{
	pthread_mutex_lock(&g_lock);
	const char* state = g_state;
	const bool have = g_have;
	const gta6_values v = g_values;
	const bool installed = g_installed;
	pthread_mutex_unlock(&g_lock);
	buf_addf(b, "# HELP ps5_gta6_installed Whether GTA VI is installed on this PS5.\n# TYPE ps5_gta6_installed gauge\n"
	            "ps5_gta6_installed %d\n", installed);
	if (state) gta6_metrics(b, state, have ? &v : NULL);
	metrics_note_collector("gta6", have);
}
