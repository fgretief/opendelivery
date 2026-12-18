/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * One directory file descriptor for the CFDP filestore. Later opens stay
 * inside that directory.
 */

#ifndef CFDP_FILESTORE_H
#define CFDP_FILESTORE_H

#include <stddef.h>
#include <stdint.h>

struct cfdp_filestore {
	int root;
	char root_path[4096];
};

/* Opens path as a directory. Returns 0, or -1 with errno set. */
int cfdp_filestore_open(struct cfdp_filestore *fs, const char *path);

void cfdp_filestore_close(struct cfdp_filestore *fs);

/* Opens name for reading. name may be relative to the root, or an absolute
 * path that begins with the root. On success, *fd is a regular file, *size
 * is its length, and rel receives the path used under the root (at most
 * 255 octets, the CFDP LV limit). Returns 0, or -1 with errno set.
 */
int cfdp_filestore_open_read(struct cfdp_filestore *fs, const char *name, int *fd, uint64_t *size,
			     char *rel, size_t rel_cap);

/* Creates or replaces a regular file and, when size is not zero, reserves
 * that many bytes with fallocate. Holes read back as zero. Returns 0, or
 * -1 with errno set.
 */
int cfdp_filestore_create(struct cfdp_filestore *fs, const char *name, uint64_t size, int *fd,
			  char *rel, size_t rel_cap);

/* Opens an existing regular file for reading and writing. Does not truncate
 * it and does not create it. Returns 0, or -1 with errno set.
 */
int cfdp_filestore_open_modify(struct cfdp_filestore *fs, const char *name, int *fd);

/* Calls visit once per directory entry other than "." and "..". kind is
 * 'd' for a directory and 'f' otherwise. dir NULL or "." is the root.
 * visit returning non-zero stops the walk. Returns 0, or -1 with errno.
 */
int cfdp_filestore_list(struct cfdp_filestore *fs, const char *dir,
			int (*visit)(char kind, const char *name, void *user), void *user);

/* One filestore request value (CCSDS 727.0-B-5 table 5-16). Status codes
 * depend on the action. 15 means the request was not performed.
 */
struct cfdp_fs_result {
	uint8_t action;
	uint8_t status;
	uint8_t first_len;
	uint8_t second_len;
	uint8_t first[256];
	uint8_t second[256];
};

int cfdp_filestore_request(struct cfdp_filestore *fs, const uint8_t *value, size_t len,
			   struct cfdp_fs_result *result);

/* Response value for a Finished TLV. Includes the empty filestore message. */
int cfdp_filestore_response(const struct cfdp_fs_result *result, uint8_t *dst, size_t cap);

#endif
