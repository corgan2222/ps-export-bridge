/* Which measurements run. Each collector from ps5-exporter can be switched on or off (config "measure"), because
   ps5-exporter was only checked on a PS5 Pro with firmware 13.60: on other consoles some calls may crash the
   kernel, which turns the console off. The default runs only reads that are plain system information. */
#ifndef MEASURE_H
#define MEASURE_H

#include <stdbool.h>
#include <stddef.h>

enum {
	M_INFO,          /* model and firmware */
	M_TEMPERATURES,  /* CPU and SoC sensor temperatures */
	M_CPU_FREQUENCY,
	M_UPTIME,
	M_DIRECT_MEMORY, /* direct memory pool size and largest free block */
	M_MEMORY,        /* swap and wired memory (sysctl) */
	M_FILESYSTEMS,   /* size and free space per drive */
	M_NETWORK,       /* bytes per interface, addresses */
	M_SHADOWMOUNT,   /* games and storage from ShadowMountPlus' HTTP API */
	M_PAGE_TABLES,   /* ShellCore's page table counters (a looked-up libkernel function) */
	M_PROCESSES,     /* the process table with resident memory and CPU time */
	M_FAN,
	M_POWER,         /* power rails (sceKernelGetSocPowerConsumption) */
	M_CLOCKS,        /* SoC and per-core clocks */
	M_DEVICE_POWER,  /* USB and disc drive power state (ICC) */
	M_LIFETIME,      /* power-on time and power cycles (ICC) */
	M_CPU_LOAD,      /* a thread that reads every thread's run time every 2 seconds */
	M_FPS,           /* a thread that reads the display's flip counter every second (ioctl on /dev/dce) */
	M_GTA6,          /* GTA VI's completion, read from the game's memory once a minute while it runs (collect/gta6.c) */
	/* One group of GTA VI's checklist line by line, only while M_GTA6 is on: tasks, exploration and activities
	   publish their lines; all five show the group on the page. */
	M_GTA6_LINES_STORY,
	M_GTA6_LINES_TASKS,
	M_GTA6_LINES_EXPLORATION,
	M_GTA6_LINES_ACTIVITIES,
	M_GTA6_LINES_DISCOVERY,
	M_COUNT
};

/* The default: M_INFO .. M_SHADOWMOUNT. */
#define MEASURE_SAFE ((1u << (M_SHADOWMOUNT + 1)) - 1)

extern const char* const measure_names[M_COUNT];

/* "info,temperatures,..." into a mask; false when a name is unknown. */
bool measure_parse(const char* csv, size_t length, unsigned* mask);
/* The mask as names, comma-separated. */
void measure_csv(unsigned mask, char* out, size_t cap);
/* What runs now; set by the config (main.c), read by the collectors. */
void measure_set(unsigned mask);
bool measure_on(int id);

#endif
