/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Primary DRM GPU enumerator (/dev/dri/card*, boot_vga-first sorting). */
#include "tam_session_internal.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#define DRM_MAJOR 226u

static bool parse_card_name(const char *name, unsigned int *out_num) {
	if (!name || strncmp(name, "card", 4u) != 0 || name[4] == '\0')
		return false;
	unsigned int val = 0;
	for (const char *p = name + 4; *p; ++p) {
		if (*p < '0' || *p > '9')
			return false;
		if (val > 1000u)
			return false;
		val = val * 10u + (unsigned int)(*p - '0');
	}
	*out_num = val;
	return true;
}

static bool read_boot_vga(const char *sys_drm_dir, const char *card_name) {
	if (!sys_drm_dir || !*sys_drm_dir)
		return false;
	char sys_path[256];
	int n = snprintf(sys_path, sizeof(sys_path), "%s/%s/device/boot_vga",
		sys_drm_dir, card_name);
	if (n < 0 || (size_t)n >= sizeof(sys_path))
		return false;
	int fd = open(sys_path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return false;
	char buf[8];
	ssize_t r = read(fd, buf, sizeof(buf) - 1u);
	close(fd);
	if (r <= 0)
		return false;
	buf[r] = '\0';
	return buf[0] == '1';
}

struct gpu_entry {
	struct tam_session_gpu_info info;
	unsigned int card_num;
};

static int compare_gpu_entries(const void *a, const void *b) {
	const struct gpu_entry *ga = (const struct gpu_entry *)a;
	const struct gpu_entry *gb = (const struct gpu_entry *)b;
	if (ga->info.boot_vga != gb->info.boot_vga)
		return ga->info.boot_vga ? -1 : 1;
	if (ga->card_num < gb->card_num)
		return -1;
	if (ga->card_num > gb->card_num)
		return 1;
	return 0;
}

enum tam_session_result tam_session_find_gpus_at(
	const char *dev_dri_dir, const char *sys_drm_dir,
	struct tam_session_gpu_info *out, size_t max_gpus, size_t *out_count,
	struct tam_session_error *err) {
	if (out_count)
		*out_count = 0;
	if (!dev_dri_dir || !*dev_dri_dir || !out_count || (max_gpus > 0 && !out))
		return tam_session_fail(err, TAM_SESSION_INVALID, EINVAL,
			"invalid tam_session_find_gpus arguments");

	DIR *dir = opendir(dev_dri_dir);
	if (!dir)
		return tam_session_fail(err,
			errno == ENOENT ? TAM_SESSION_NOT_FOUND : TAM_SESSION_IO,
			errno, "cannot open DRM device directory");

	struct gpu_entry found[16];
	size_t count = 0;
	struct dirent *de;
	while ((de = readdir(dir)) != NULL && count < 16u) {
		unsigned int card_num = 0;
		if (!parse_card_name(de->d_name, &card_num))
			continue;
		char full[64];
		int n = snprintf(full, sizeof(full), "%s/%s", dev_dri_dir, de->d_name);
		if (n < 0 || (size_t)n >= sizeof(full))
			continue;
		struct stat st;
		if (stat(full, &st) < 0)
			continue;
		uint32_t maj = 0, min = card_num;
		if (S_ISCHR(st.st_mode)) {
			maj = (uint32_t)major(st.st_rdev);
			min = (uint32_t)minor(st.st_rdev);
			if (maj != DRM_MAJOR || min >= 64u)
				continue;
		} else if (strcmp(dev_dri_dir, "/dev/dri") == 0) {
			/* On real /dev/dri, require primary DRM char devices. */
			continue;
		}

		struct gpu_entry *e = &found[count++];
		memset(e, 0, sizeof(*e));
		snprintf(e->info.path, sizeof(e->info.path), "%s", full);
		e->info.major = maj;
		e->info.minor = min;
		e->info.boot_vga = read_boot_vga(sys_drm_dir, de->d_name);
		e->card_num = card_num;
	}
	closedir(dir);

	if (count > 1u)
		qsort(found, count, sizeof(found[0]), compare_gpu_entries);

	size_t copy = count < max_gpus ? count : max_gpus;
	for (size_t i = 0; i < copy; ++i)
		out[i] = found[i].info;
	*out_count = count;
	return TAM_SESSION_OK;
}

enum tam_session_result tam_session_find_gpus(
	struct tam_session_gpu_info *out, size_t max_gpus, size_t *out_count,
	struct tam_session_error *err) {
	return tam_session_find_gpus_at("/dev/dri", "/sys/class/drm",
		out, max_gpus, out_count, err);
}
