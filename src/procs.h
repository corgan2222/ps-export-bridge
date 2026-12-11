/* The names of the running processes (p_comm, at most 19 characters), read from the kernel. On the console only. */
#ifndef PROCS_H
#define PROCS_H

#define PROCS_MAX 512

/* Fills names; returns the count, or -1 when the process table cannot be read. */
int procs_names(char (*names)[20], int cap);
/* When the first process with this name started, in seconds since the epoch; -1 when none runs. */
long long procs_started(const char* name);
/* The pid of the first process with this name; -1 when none runs. */
int procs_pid(const char* name);

#endif
