#include "captures.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static bool is_picture(const char* name)
{
	const char* dot = strrchr(name, '.');
	return dot && (strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0 || strcasecmp(dot, ".png") == 0);
}

/* Walks one folder; best holds the newest picture found so far. */
static void walk(const char* folder, int depth, char* best, size_t cap, long long* changed, long long* size)
{
	DIR* d = opendir(folder);
	if (!d) return;
	struct dirent* e;
	while ((e = readdir(d)) != NULL) {
		char path[512];
		struct stat st;
		if (e->d_name[0] == '.') continue;
		if ((size_t)snprintf(path, sizeof(path), "%s/%s", folder, e->d_name) >= sizeof(path) || stat(path, &st) != 0) continue;
		if (S_ISDIR(st.st_mode)) {
			if (depth > 0) walk(path, depth - 1, best, cap, changed, size);
		} else if (S_ISREG(st.st_mode) && is_picture(e->d_name) && (long long)st.st_mtime > *changed && strlen(path) < cap) {
			snprintf(best, cap, "%s", path);
			*changed = (long long)st.st_mtime;
			*size = (long long)st.st_size;
		}
	}
	closedir(d);
}

bool captures_newest(const char* root, int depth, char* path, size_t cap, long long* changed, long long* size)
{
	if (cap) path[0] = 0;
	*changed = 0;
	*size = 0;
	if (!root || !cap) return false;
	walk(root, depth, path, cap, changed, size);
	return path[0] != 0;
}
