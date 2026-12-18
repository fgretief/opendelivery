/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * /etc replaces a packaged file of the same name. Drop-ins apply in lexical
 * order. Two peers can name one UDP transport. A set FDSD_* variable wins.
 */

#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cfdp/config.h"

static int failures;

static void expect(int cond, const char *msg)
{
	if (!cond) {
		fprintf(stderr, "fail: %s\n", msg);
		failures++;
	}
}

static int load_dirs(struct cfdp_conf *conf, const char *first, const char *second)
{
	const char *dirs[2];
	int n = 0;

	if (first != NULL && first[0] != '\0') {
		dirs[n++] = first;
	}
	if (second != NULL && second[0] != '\0') {
		dirs[n++] = second;
	}
	return cfdp_conf_load(conf, dirs, n);
}

static void write_file(const char *path, const char *text)
{
	FILE *file = fopen(path, "w");

	expect(file != NULL, "open config file");
	if (file == NULL) {
		return;
	}
	expect(fputs(text, file) >= 0, "write config file");
	fclose(file);
}

static void test_files(const char *root)
{
	struct cfdp_conf conf;
	char usr[512];
	char etc[512];
	int rc;

	snprintf(usr, sizeof(usr), "%s/usr/lib/fdsd", root);
	snprintf(etc, sizeof(etc), "%s/etc/fdsd", root);
	expect(mkdir(root, 0755) == 0 || 1, "root");
	{
		char path[640];

		snprintf(path, sizeof(path), "%s/usr", root);
		mkdir(path, 0755);
		snprintf(path, sizeof(path), "%s/usr/lib", root);
		mkdir(path, 0755);
		mkdir(usr, 0755);
		snprintf(path, sizeof(path), "%s/usr/lib/fdsd/fdsd.conf.d", root);
		mkdir(path, 0755);
		snprintf(path, sizeof(path), "%s/usr/lib/fdsd/transports", root);
		mkdir(path, 0755);
		snprintf(path, sizeof(path), "%s/usr/lib/fdsd/peers", root);
		mkdir(path, 0755);
		snprintf(path, sizeof(path), "%s/etc", root);
		mkdir(path, 0755);
		mkdir(etc, 0755);
		snprintf(path, sizeof(path), "%s/etc/fdsd/fdsd.conf.d", root);
		mkdir(path, 0755);
		snprintf(path, sizeof(path), "%s/etc/fdsd/transports", root);
		mkdir(path, 0755);
		snprintf(path, sizeof(path), "%s/etc/fdsd/peers", root);
		mkdir(path, 0755);
		snprintf(path, sizeof(path), "%s/etc/fdsd/peers/09-obc-b.conf.d", root);
		mkdir(path, 0755);
	}
	snprintf(usr, sizeof(usr), "%s/usr/lib/fdsd", root);
	snprintf(etc, sizeof(etc), "%s/etc/fdsd", root);

	{
		char path[640];

		snprintf(path, sizeof(path), "%s/fdsd.conf", usr);
		write_file(path, "[Service]\nEntity=1\nChecksum=crc32c\nStore=/usr/store\n");
		snprintf(path, sizeof(path), "%s/fdsd.conf", etc);
		write_file(path, "[Service]\nEntity=8\nChecksum=crc32c\n");
		snprintf(path, sizeof(path), "%s/fdsd.conf.d/10-sum.conf", etc);
		write_file(path, "Checksum=modular\n");
		snprintf(path, sizeof(path), "%s/fdsd.conf.d/20-sum.conf", etc);
		write_file(path, "Checksum=null\n");
		snprintf(path, sizeof(path), "%s/transports/udp0.conf", usr);
		write_file(path, "[Transport]\nName=udp0\nKind=udp\nBind=0.0.0.0:1\n");
		snprintf(path, sizeof(path), "%s/transports/udp0.conf", etc);
		write_file(path, "[Transport]\nName=udp0\nKind=udp\nBind=0.0.0.0:4001\n");
		snprintf(path, sizeof(path), "%s/peers/42-ground.conf", etc);
		write_file(path, "[Peer]\nEntity=42\nTransport=udp0\nAddress=10.1.1.42:4001\n");
		snprintf(path, sizeof(path), "%s/peers/09-obc-b.conf", etc);
		write_file(path, "[Peer]\nEntity=9\nTransport=udp0\nAddress=10.0.0.1:9\nProtocol=2\n");
		snprintf(path, sizeof(path), "%s/peers/09-obc-b.conf.d/10-address.conf", etc);
		write_file(path, "Address=10.1.1.9:4001\n");
	}
	rc = load_dirs(&conf, usr, etc);
	expect(rc == 0, conf.error[0] ? conf.error : "load");
	expect(conf.entity == 8, "etc service replaces usr entity");
	expect(strcmp(conf.checksum, "null") == 0, "later drop-in wins");
	expect(conf.store[0] == '\0', "etc file replaces the packaged service file");
	expect(conf.transport_n == 1, "one transport after mask");
	expect(strcmp(conf.transports[0].bind, "0.0.0.0:4001") == 0, "etc bind replaces usr bind");
	expect(conf.peer_n == 2, "two peers");
	expect(conf.peers[0].entity == 9 && strcmp(conf.peers[0].address, "10.1.1.9:4001") == 0,
	       "peer drop-in address");
	expect(conf.peers[1].entity == 42, "ground peer");

	{
		char path[640];

		snprintf(path, sizeof(path), "%s/peers/also-42.conf", etc);
		write_file(path, "[Peer]\nEntity=42\nTransport=udp0\nAddress=10.9.9.9:1\n");
	}
	rc = load_dirs(&conf, usr, etc);
	expect(rc != 0, "duplicate entity is an error");
	expect(strstr(conf.error, "duplicate entity") != NULL, conf.error);
}

static void test_env(const char *root)
{
	struct cfdp_conf conf;
	char etc[512];
	char path[640];

	snprintf(etc, sizeof(etc), "%s/etc/fdsd", root);
	snprintf(path, sizeof(path), "%s/peers/also-42.conf", etc);
	unlink(path);
	snprintf(path, sizeof(path), "%s/fdsd.conf", etc);
	write_file(path, "[Service]\nEntity=8\nStore=/etc/store\n");
	expect(load_dirs(&conf, NULL, etc) == 0, "reload for env");
	setenv("FDSD_ENTITY", "3", 1);
	setenv("FDSD_STORE", "/env/store", 1);
	setenv("FDSD_UDP_BIND", "127.0.0.1:4008", 1);
	setenv("FDSD_PEER", "9@127.0.0.1:4009", 1);
	expect(cfdp_conf_apply_env(&conf) == 0, conf.error);
	expect(conf.entity == 3, "env entity overrides the file");
	expect(strcmp(conf.store, "/env/store") == 0, "env store overrides the file");
	expect(conf.transport_n == 1 && strcmp(conf.transports[0].bind, "127.0.0.1:4008") == 0,
	       "env replaces the udp bind");
	expect(conf.peer_n == 2, "file peers remain");
	expect((conf.peers[0].entity == 9 && strcmp(conf.peers[0].address, "127.0.0.1:4009") == 0) ||
		       (conf.peers[1].entity == 9 && strcmp(conf.peers[1].address, "127.0.0.1:4009") == 0),
	       "env peer replaces that entity");
	unsetenv("FDSD_ENTITY");
	unsetenv("FDSD_STORE");
	unsetenv("FDSD_UDP_BIND");
	unsetenv("FDSD_PEER");
}

static void test_rank(const char *root)
{
	struct cfdp_conf conf;
	char usr[512];
	char local[512];
	char etc[512];
	char path[640];
	const char *dirs[3];

	snprintf(usr, sizeof(usr), "%s/rank/usr/lib/fdsd", root);
	snprintf(local, sizeof(local), "%s/rank/usr/local/lib/fdsd", root);
	snprintf(etc, sizeof(etc), "%s/rank/etc/fdsd", root);
	snprintf(path, sizeof(path), "%s/rank/usr/lib/fdsd/peers", root);
	mkdir(path, 0755);
	snprintf(path, sizeof(path), "%s/rank", root);
	mkdir(path, 0755);
	snprintf(path, sizeof(path), "%s/rank/usr", root);
	mkdir(path, 0755);
	snprintf(path, sizeof(path), "%s/rank/usr/lib", root);
	mkdir(path, 0755);
	snprintf(path, sizeof(path), "%s/rank/usr/lib/fdsd", root);
	mkdir(path, 0755);
	snprintf(path, sizeof(path), "%s/rank/usr/lib/fdsd/peers", root);
	mkdir(path, 0755);
	snprintf(path, sizeof(path), "%s/rank/usr/local", root);
	mkdir(path, 0755);
	snprintf(path, sizeof(path), "%s/rank/usr/local/lib", root);
	mkdir(path, 0755);
	snprintf(path, sizeof(path), "%s/rank/usr/local/lib/fdsd", root);
	mkdir(path, 0755);
	snprintf(path, sizeof(path), "%s/rank/usr/local/lib/fdsd/peers", root);
	mkdir(path, 0755);
	snprintf(path, sizeof(path), "%s/rank/etc", root);
	mkdir(path, 0755);
	snprintf(path, sizeof(path), "%s/rank/etc/fdsd", root);
	mkdir(path, 0755);
	snprintf(path, sizeof(path), "%s/rank/etc/fdsd/peers", root);
	mkdir(path, 0755);
	snprintf(path, sizeof(path), "%s/peers/42.conf", usr);
	write_file(path, "[Peer]\nEntity=42\nTransport=udp0\nAddress=1.1.1.1:1\n");
	snprintf(path, sizeof(path), "%s/peers/42.conf", local);
	write_file(path, "[Peer]\nEntity=42\nTransport=udp0\nAddress=2.2.2.2:1\n");
	dirs[0] = usr;
	dirs[1] = local;
	dirs[2] = etc;
	expect(cfdp_conf_load(&conf, dirs, 3) == 0, "local replaces image");
	expect(conf.peer_n == 1 && strcmp(conf.peers[0].address, "2.2.2.2:1") == 0, "local address");
	expect(strstr(conf.peers[0].source, "/usr/local/") != NULL, "source is the local file");
	snprintf(path, sizeof(path), "%s/peers/42.conf", etc);
	write_file(path, "");
	expect(cfdp_conf_load(&conf, dirs, 3) == 0, "empty mask loads");
	expect(conf.peer_n == 0, "empty file masks the peer");
	unlink(path);
	expect(symlink("/dev/null", path) == 0, "symlink mask");
	expect(cfdp_conf_load(&conf, dirs, 3) == 0, "symlink mask loads");
	expect(conf.peer_n == 0, "symlink to /dev/null masks the peer");
	expect(cfdp_conf_writable("/tmp") == 1, "/tmp is writable");
}

int main(void)
{
	char root[] = "/tmp/cfdp-confXXXXXX";

	if (mkdtemp(root) == NULL) {
		perror("mkdtemp");
		return 1;
	}
	test_files(root);
	test_env(root);
	test_rank(root);
	if (failures != 0) {
		fprintf(stderr, "%d config checks failed\n", failures);
		return 1;
	}
	printf("cfdp config tests passed\n");
	return 0;
}
