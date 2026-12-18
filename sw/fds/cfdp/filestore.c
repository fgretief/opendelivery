/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * The filestore root is opened once. Every later name is opened with
 * openat2 and RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS, so a path cannot
 * leave the root through ".." or a symbolic link.
 */

#define _GNU_SOURCE

#include "filestore.h"

#include "pdu.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/openat2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#ifndef RESOLVE_NO_SYMLINKS
#define RESOLVE_NO_SYMLINKS 0x04u
#endif
#ifndef RESOLVE_BENEATH
#define RESOLVE_BENEATH 0x08u
#endif

int cfdp_filestore_open(struct cfdp_filestore *fs, const char *path)
{
	int fd;

	if (fs == NULL || path == NULL || path[0] == '\0') {
		errno = EINVAL;
		return -1;
	}
	memset(fs, 0, sizeof(*fs));
	fs->root = -1;
	if (realpath(path, fs->root_path) == NULL) {
		return -1;
	}
	fd = open(fs->root_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (fd < 0) {
		fs->root_path[0] = '\0';
		return -1;
	}
	fs->root = fd;
	return 0;
}

void cfdp_filestore_close(struct cfdp_filestore *fs)
{
	if (fs == NULL) {
		return;
	}
	if (fs->root >= 0) {
		close(fs->root);
		fs->root = -1;
	}
	fs->root_path[0] = '\0';
}

/* Copies the path that openat2 will see into rel. Absolute names are
 * accepted only when they sit under the stored root.
 */
static int relative_name(const struct cfdp_filestore *fs, const char *name, char *rel, size_t rel_cap)
{
	const char *use = name;
	size_t root_len;
	size_t n;

	if (name == NULL || name[0] == '\0' || rel == NULL || rel_cap < 2) {
		errno = EINVAL;
		return -1;
	}
	root_len = strlen(fs->root_path);
	if (name[0] == '/') {
		if (strncmp(name, fs->root_path, root_len) != 0 || name[root_len] != '/') {
			errno = EXDEV;
			return -1;
		}
		use = name + root_len + 1;
	}
	n = strlen(use);
	if (n == 0 || n > 255 || n >= rel_cap) {
		errno = ENAMETOOLONG;
		return -1;
	}
	memcpy(rel, use, n + 1);
	return 0;
}

int cfdp_filestore_open_read(struct cfdp_filestore *fs, const char *name, int *fd, uint64_t *size,
			     char *rel, size_t rel_cap)
{
	struct open_how how;
	struct stat st;
	char stored[256];
	int opened;
	int rc;

	if (fs == NULL || fs->root < 0 || fd == NULL || size == NULL) {
		errno = EINVAL;
		return -1;
	}
	rc = relative_name(fs, name, stored, sizeof(stored));
	if (rc != 0) {
		return -1;
	}
	memset(&how, 0, sizeof(how));
	how.flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW;
	how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS;
	opened = (int)syscall(SYS_openat2, fs->root, stored, &how, sizeof(how));
	if (opened < 0) {
		return -1;
	}
	if (fstat(opened, &st) != 0) {
		int saved = errno;

		close(opened);
		errno = saved;
		return -1;
	}
	if (!S_ISREG(st.st_mode)) {
		close(opened);
		errno = EISDIR;
		return -1;
	}
	if (rel != NULL) {
		if (strlen(stored) >= rel_cap) {
			close(opened);
			errno = ENAMETOOLONG;
			return -1;
		}
		memcpy(rel, stored, strlen(stored) + 1);
	}
	*fd = opened;
	*size = (uint64_t)st.st_size;
	return 0;
}

int cfdp_filestore_open_modify(struct cfdp_filestore *fs, const char *name, int *fd)
{
	struct open_how how;
	struct stat st;
	char stored[256];
	int opened;
	int rc;

	if (fs == NULL || fs->root < 0 || fd == NULL) {
		errno = EINVAL;
		return -1;
	}
	rc = relative_name(fs, name, stored, sizeof(stored));
	if (rc != 0) {
		return -1;
	}
	memset(&how, 0, sizeof(how));
	how.flags = O_RDWR | O_CLOEXEC | O_NOFOLLOW;
	how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS;
	opened = (int)syscall(SYS_openat2, fs->root, stored, &how, sizeof(how));
	if (opened < 0) {
		return -1;
	}
	if (fstat(opened, &st) != 0) {
		int saved = errno;

		close(opened);
		errno = saved;
		return -1;
	}
	if (!S_ISREG(st.st_mode)) {
		close(opened);
		errno = EISDIR;
		return -1;
	}
	*fd = opened;
	return 0;
}

int cfdp_filestore_create(struct cfdp_filestore *fs, const char *name, uint64_t size, int *fd,
			  char *rel, size_t rel_cap)
{
	struct open_how how;
	char stored[256];
	int opened;
	int rc;

	if (fs == NULL || fs->root < 0 || fd == NULL) {
		errno = EINVAL;
		return -1;
	}
	if (size > (uint64_t)INT64_MAX) {
		errno = EFBIG;
		return -1;
	}
	rc = relative_name(fs, name, stored, sizeof(stored));
	if (rc != 0) {
		return -1;
	}
	memset(&how, 0, sizeof(how));
	how.flags = O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW;
	how.mode = 0644;
	how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS;
	opened = (int)syscall(SYS_openat2, fs->root, stored, &how, sizeof(how));
	if (opened < 0) {
		return -1;
	}
	if (size > 0 && fallocate(opened, 0, 0, (off_t)size) != 0) {
		int saved = errno;

		close(opened);
		errno = saved;
		return -1;
	}
	if (rel != NULL) {
		if (strlen(stored) >= rel_cap) {
			close(opened);
			errno = ENAMETOOLONG;
			return -1;
		}
		memcpy(rel, stored, strlen(stored) + 1);
	}
	*fd = opened;
	return 0;
}

int cfdp_filestore_list(struct cfdp_filestore *fs, const char *dir,
			int (*visit)(char kind, const char *name, void *user), void *user)
{
	struct open_how how;
	char stored[256];
	DIR *listing;
	struct dirent *entry;
	int opened;

	if (fs == NULL || fs->root < 0 || visit == NULL) {
		errno = EINVAL;
		return -1;
	}
	if (dir == NULL || dir[0] == '\0' || strcmp(dir, "/") == 0 || strcmp(dir, ".") == 0) {
		stored[0] = '.';
		stored[1] = '\0';
	} else if (relative_name(fs, dir, stored, sizeof(stored)) != 0) {
		return -1;
	}
	memset(&how, 0, sizeof(how));
	how.flags = O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW;
	how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS;
	opened = (int)syscall(SYS_openat2, fs->root, stored, &how, sizeof(how));
	if (opened < 0) {
		return -1;
	}
	listing = fdopendir(opened);
	if (listing == NULL) {
		int saved = errno;

		close(opened);
		errno = saved;
		return -1;
	}
	while ((entry = readdir(listing)) != NULL) {
		char kind;

		if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
			continue;
		}
		kind = entry->d_type == DT_DIR ? 'd' : 'f';
		if (visit(kind, entry->d_name, user) != 0) {
			break;
		}
	}
	closedir(listing);
	return 0;
}

static int components_ok(const char *rel)
{
	const char *p = rel;

	while (*p != '\0') {
		const char *slash = strchr(p, '/');
		size_t n = slash != NULL ? (size_t)(slash - p) : strlen(p);

		if (n == 0 || (n == 1 && p[0] == '.') || (n == 2 && p[0] == '.' && p[1] == '.')) {
			errno = EINVAL;
			return -1;
		}
		if (slash == NULL) {
			break;
		}
		p = slash + 1;
	}
	return 0;
}

/* Opens the directory that holds the last component. *owned is 1 when the
 * caller must close the returned descriptor.
 */
static int open_parent(int root, const char *rel, int *owned, const char **leaf)
{
	const char *slash = strrchr(rel, '/');
	struct open_how how;
	char prefix[256];
	int fd;

	*owned = 0;
	if (slash == NULL) {
		*leaf = rel;
		return root;
	}
	if (slash == rel || slash[1] == '\0' || (size_t)(slash - rel) >= sizeof(prefix)) {
		errno = EINVAL;
		return -1;
	}
	memcpy(prefix, rel, (size_t)(slash - rel));
	prefix[slash - rel] = '\0';
	memset(&how, 0, sizeof(how));
	how.flags = O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW;
	how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS;
	fd = (int)syscall(SYS_openat2, root, prefix, &how, sizeof(how));
	if (fd < 0) {
		return -1;
	}
	*owned = 1;
	*leaf = slash + 1;
	return fd;
}

static int open_leaf(int parent, const char *leaf, uint64_t flags, uint64_t mode)
{
	struct open_how how;

	memset(&how, 0, sizeof(how));
	how.flags = flags | O_CLOEXEC | O_NOFOLLOW;
	how.mode = mode;
	how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS;
	return (int)syscall(SYS_openat2, parent, leaf, &how, sizeof(how));
}

static int copy_fd(int dst, int src)
{
	char buf[4096];

	for (;;) {
		ssize_t n = read(src, buf, sizeof(buf));
		ssize_t off = 0;

		if (n == 0) {
			return 0;
		}
		if (n < 0) {
			return -1;
		}
		while (off < n) {
			ssize_t w = write(dst, buf + off, (size_t)(n - off));

			if (w < 0) {
				return -1;
			}
			off += w;
		}
	}
}

static int take_lv(const uint8_t *p, size_t len, size_t *at, uint8_t *dst, uint8_t *out_len)
{
	size_t n;

	if (*at >= len) {
		return -1;
	}
	n = p[*at];
	if (*at + 1u + n > len || n > 255) {
		return -1;
	}
	memcpy(dst, p + *at + 1u, n);
	dst[n] = '\0';
	*out_len = (uint8_t)n;
	*at += 1u + n;
	return 0;
}

static int needs_second(uint8_t action)
{
	return action == CFDP_FS_RENAME_FILE || action == CFDP_FS_APPEND_FILE ||
	       action == CFDP_FS_REPLACE_FILE;
}

static uint8_t status_missing(uint8_t action, int which)
{
	if (action == CFDP_FS_DELETE_FILE || action == CFDP_FS_CREATE_DIR || action == CFDP_FS_REMOVE_DIR ||
	    action == CFDP_FS_CREATE_FILE) {
		return 1;
	}
	if (action == CFDP_FS_RENAME_FILE) {
		return which == 2 ? 2 : 1;
	}
	if (action == CFDP_FS_APPEND_FILE || action == CFDP_FS_REPLACE_FILE) {
		return which == 2 ? 2 : 1;
	}
	return CFDP_FS_NOT_PERFORMED;
}

int cfdp_filestore_request(struct cfdp_filestore *fs, const uint8_t *value, size_t len,
			   struct cfdp_fs_result *result)
{
	char first[256];
	char second[256];
	char rel_a[256];
	char rel_b[256];
	const char *leaf_a = NULL;
	const char *leaf_b = NULL;
	size_t at = 1;
	int parent_a = -1;
	int parent_b = -1;
	int own_a = 0;
	int own_b = 0;
	int fd_a = -1;
	int fd_b = -1;
	uint8_t action;
	int two;
	int rc;

	if (result == NULL) {
		errno = EINVAL;
		return -1;
	}
	memset(result, 0, sizeof(*result));
	result->status = CFDP_FS_NOT_PERFORMED;
	if (fs == NULL || fs->root < 0 || value == NULL || len < 2) {
		return 0;
	}
	action = (uint8_t)(value[0] >> 4);
	result->action = action;
	if (take_lv(value, len, &at, result->first, &result->first_len) != 0) {
		return 0;
	}
	memcpy(first, result->first, (size_t)result->first_len + 1u);
	two = needs_second(action);
	if (two) {
		if (take_lv(value, len, &at, result->second, &result->second_len) != 0) {
			return 0;
		}
		memcpy(second, result->second, (size_t)result->second_len + 1u);
	}
	if (relative_name(fs, first, rel_a, sizeof(rel_a)) != 0 || components_ok(rel_a) != 0) {
		return 0;
	}
	if (two && (relative_name(fs, second, rel_b, sizeof(rel_b)) != 0 || components_ok(rel_b) != 0)) {
		return 0;
	}
	parent_a = open_parent(fs->root, rel_a, &own_a, &leaf_a);
	if (parent_a < 0) {
		result->status = status_missing(action, 1);
		return 0;
	}
	if (two) {
		parent_b = open_parent(fs->root, rel_b, &own_b, &leaf_b);
		if (parent_b < 0) {
			result->status = status_missing(action, 2);
			goto out;
		}
	}
	rc = 0;
	switch (action) {
	case CFDP_FS_CREATE_FILE:
		fd_a = open_leaf(parent_a, leaf_a, O_CREAT | O_EXCL | O_WRONLY, 0644);
		if (fd_a < 0) {
			result->status = 1;
		} else {
			result->status = 0;
		}
		break;
	case CFDP_FS_DELETE_FILE:
		if (unlinkat(parent_a, leaf_a, 0) != 0) {
			result->status = errno == ENOENT ? 1 : 2;
		} else {
			result->status = 0;
		}
		break;
	case CFDP_FS_RENAME_FILE:
		if (faccessat(parent_b, leaf_b, F_OK, 0) == 0) {
			result->status = 2;
			break;
		}
		if (renameat(parent_a, leaf_a, parent_b, leaf_b) != 0) {
			result->status = errno == ENOENT ? 1 : 3;
		} else {
			result->status = 0;
		}
		break;
	case CFDP_FS_APPEND_FILE:
		fd_a = open_leaf(parent_a, leaf_a, O_WRONLY | O_APPEND, 0);
		fd_b = open_leaf(parent_b, leaf_b, O_RDONLY, 0);
		if (fd_a < 0) {
			result->status = 1;
		} else if (fd_b < 0) {
			result->status = 2;
		} else if (copy_fd(fd_a, fd_b) != 0) {
			result->status = 3;
		} else {
			result->status = 0;
		}
		break;
	case CFDP_FS_REPLACE_FILE:
		fd_b = open_leaf(parent_b, leaf_b, O_RDONLY, 0);
		fd_a = open_leaf(parent_a, leaf_a, O_WRONLY | O_TRUNC, 0);
		if (fd_a < 0) {
			result->status = 1;
		} else if (fd_b < 0) {
			result->status = 2;
		} else if (copy_fd(fd_a, fd_b) != 0) {
			result->status = 3;
		} else {
			result->status = 0;
		}
		break;
	case CFDP_FS_CREATE_DIR:
		if (mkdirat(parent_a, leaf_a, 0755) != 0) {
			result->status = 1;
		} else {
			result->status = 0;
		}
		break;
	case CFDP_FS_REMOVE_DIR:
		if (unlinkat(parent_a, leaf_a, AT_REMOVEDIR) != 0) {
			result->status = errno == ENOENT ? 1 : 2;
		} else {
			result->status = 0;
		}
		break;
	case CFDP_FS_DENY_FILE:
		if (unlinkat(parent_a, leaf_a, 0) != 0 && errno != ENOENT) {
			result->status = 1;
		} else {
			result->status = 0;
		}
		break;
	case CFDP_FS_DENY_DIR:
		if (unlinkat(parent_a, leaf_a, AT_REMOVEDIR) != 0 && errno != ENOENT) {
			result->status = 1;
		} else {
			result->status = 0;
		}
		break;
	default:
		result->status = CFDP_FS_NOT_PERFORMED;
		break;
	}
	(void)rc;
out:
	if (fd_a >= 0) {
		close(fd_a);
	}
	if (fd_b >= 0) {
		close(fd_b);
	}
	if (own_a) {
		close(parent_a);
	}
	if (own_b) {
		close(parent_b);
	}
	return 0;
}

int cfdp_filestore_response(const struct cfdp_fs_result *result, uint8_t *dst, size_t cap)
{
	size_t n;
	size_t at;
	int two;

	if (result == NULL || dst == NULL) {
		return -1;
	}
	two = needs_second(result->action);
	n = 1u + 1u + result->first_len + 1u;
	if (two) {
		n += 1u + result->second_len;
	}
	if (n > cap || n > 255u) {
		return -1;
	}
	at = 0;
	dst[at++] = (uint8_t)((result->action << 4) | (result->status & 0x0fu));
	dst[at++] = result->first_len;
	memcpy(dst + at, result->first, result->first_len);
	at += result->first_len;
	if (two) {
		dst[at++] = result->second_len;
		memcpy(dst + at, result->second, result->second_len);
		at += result->second_len;
	}
	dst[at++] = 0;
	return (int)at;
}
