#include "procs.h"

#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/param.h>
#include <sys/sysctl.h>
#include <sys/user.h>

#define TABLE_CAP (512 * 1024)

/* One buffer for the process table, on the heap (made once; large static buffers took the console down), shared
   by every thread that asks: whoever holds the lock reads into it. */
static pthread_mutex_t g_table_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned char* g_table;

/* Reads the process table into g_table (the lock held); its size, or 0 when it cannot be read. */
static size_t read_table(void)
{
	if (!g_table) g_table = malloc(TABLE_CAP);
	if (!g_table) return 0;
	int mib[3] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC };
	size_t size = TABLE_CAP;
	/* A short read (ENOMEM) still holds whole records: use what came. */
	int rc = sysctl(mib, 3, g_table, &size, NULL, 0);
	if ((rc != 0 && size == 0) || size < sizeof(struct kinfo_proc)) return 0;
	return size;
}

static int names_locked(char (*names)[20], int cap)
{
	const size_t size = read_table();
	const unsigned char* buf = g_table;
	if (size == 0) return -1;
	/* The PS5's record does not match the SDK header: the kernel's own record size is the stride, and only fields
	   inside it are read (as ps5-exporter does). */
	size_t stride = (size_t)((const struct kinfo_proc*)buf)->ki_structsize;
	if (stride < offsetof(struct kinfo_proc, ki_comm) + COMMLEN + 1 || stride > size) return -1;
	int count = 0;
	for (size_t at = 0; at + stride <= size && count < cap; at += stride) {
		const char* comm = (const char*)(buf + at + offsetof(struct kinfo_proc, ki_comm));
		snprintf(names[count], sizeof(names[count]), "%.*s", COMMLEN, comm);
		if (names[count][0]) count++;
	}
	return count;
}

int procs_names(char (*names)[20], int cap)
{
	pthread_mutex_lock(&g_table_lock);
	const int count = names_locked(names, cap);
	pthread_mutex_unlock(&g_table_lock);
	return count;
}

static long long started_locked(const char* name)
{
	const size_t size = read_table();
	const unsigned char* buf = g_table;
	if (size == 0) return -1;
	size_t stride = (size_t)((const struct kinfo_proc*)buf)->ki_structsize;
	/* ki_start lies inside the PS5's record (offset 336, as Payload Manager reads it). */
	if (stride < offsetof(struct kinfo_proc, ki_start) + sizeof(struct timeval) || stride > size) return -1;
	for (size_t at = 0; at + stride <= size; at += stride) {
		const struct kinfo_proc* k = (const struct kinfo_proc*)(buf + at);
		if (strncmp(k->ki_comm, name, COMMLEN) == 0) return (long long)k->ki_start.tv_sec;
	}
	return -1;
}

long long procs_started(const char* name)
{
	pthread_mutex_lock(&g_table_lock);
	const long long started = started_locked(name);
	pthread_mutex_unlock(&g_table_lock);
	return started;
}

int procs_pid(const char* name)
{
	pthread_mutex_lock(&g_table_lock);
	const size_t size = read_table();
	int pid = -1;
	size_t stride = size ? (size_t)((const struct kinfo_proc*)g_table)->ki_structsize : 0;
	if (stride >= offsetof(struct kinfo_proc, ki_comm) + COMMLEN + 1 && stride <= size)
		for (size_t at = 0; at + stride <= size && pid < 0; at += stride) {
			const struct kinfo_proc* k = (const struct kinfo_proc*)(g_table + at);
			if (strncmp(k->ki_comm, name, COMMLEN) == 0) pid = k->ki_pid;
		}
	pthread_mutex_unlock(&g_table_lock);
	return pid;
}
