/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Control tool for fdsd. The relationship is the one networkctl has to
 * networkd: this program holds no CFDP state. Every command is one Varlink
 * call. --json prints the reply object, which is the same object an agent
 * receives on the socket.
 */

#define _GNU_SOURCE

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cfdp/config.h"
#include "cfdp/features.h"
#include "cfdp/indicate.h"

#include <varlink.h>

#include "fdsd.h"

static bool json_output;
static const char *address = FDSD_ADDRESS;

struct reply {
	bool done;
	char *error;
	VarlinkObject *parameters;
};

static long on_reply(VarlinkConnection *connection, const char *error, VarlinkObject *parameters,
		     uint64_t flags, void *userdata)
{
	struct reply *reply = userdata;

	(void)connection;
	(void)flags;
	reply->done = true;
	if (error != NULL) {
		reply->error = strdup(error);
	} else if (parameters != NULL) {
		reply->parameters = varlink_object_ref(parameters);
	}
	return 0;
}

static int call_method(const char *method, VarlinkObject *parameters)
{
	VarlinkConnection *connection = NULL;
	struct reply reply = {0};
	char qualified[128];
	int rc = 1;

	snprintf(qualified, sizeof(qualified), "%s.%s", FDSD_INTERFACE, method);
	if (parameters == NULL) {
		if (varlink_object_new(&parameters) < 0) {
			return 1;
		}
	} else {
		varlink_object_ref(parameters);
	}
	if (varlink_connection_new(&connection, address) < 0) {
		fprintf(stderr, "fdsctl: cannot connect to %s\n", address);
		varlink_object_unref(parameters);
		return 1;
	}
	if (varlink_connection_call(connection, qualified, parameters, 0, on_reply, &reply) < 0) {
		fprintf(stderr, "fdsctl: call rejected\n");
		varlink_object_unref(parameters);
		varlink_connection_free(connection);
		return 1;
	}

	while (!reply.done) {
		struct pollfd pfd = {
			.fd = varlink_connection_get_fd(connection),
			.events = varlink_connection_get_events(connection),
		};

		if (poll(&pfd, 1, 5000) <= 0) {
			fprintf(stderr, "fdsctl: no reply\n");
			break;
		}
		if (varlink_connection_process_events(connection, pfd.revents) < 0) {
			break;
		}
	}

	if (reply.error != NULL) {
		fprintf(stderr, "fdsctl: %s\n", reply.error);
	} else if (reply.parameters != NULL) {
		char *text = NULL;

		/* libvarlink returns the string length, or a negative error. */
		if (varlink_object_to_json(reply.parameters, &text) >= 0 && text != NULL) {
			if (json_output) {
				printf("%s\n", text);
			}
			free(text);
		}
		rc = 0;
		if (!json_output) {
			printf("%s ok\n", method);
		}
	} else if (reply.done) {
		rc = 0;
		if (!json_output) {
			printf("%s ok\n", method);
		}
	}

	free(reply.error);
	if (reply.parameters != NULL) {
		varlink_object_unref(reply.parameters);
	}
	varlink_object_unref(parameters);
	varlink_connection_free(connection);
	return rc;
}

static int require_value(int argc, char **argv, int *index, const char **value)
{
	if (*index + 1 >= argc) {
		fprintf(stderr, "fdsctl: %s needs a value\n", argv[*index]);
		return -1;
	}
	*index += 1;
	*value = argv[*index];
	return 0;
}

static int command_tell(int argc, char **argv)
{
	const char *octets = NULL;
	const char *reply = "";
	int64_t class = 1;
	int64_t entity = -1;
	int have_entity = 0;
	VarlinkObject *parameters = NULL;
	int i;
	int rc;

	for (i = 0; i < argc; i++) {
		const char *value = NULL;

		if (strcmp(argv[i], "--entity") == 0) {
			char *end = NULL;

			if (require_value(argc, argv, &i, &value) != 0) {
				return 1;
			}
			errno = 0;
			entity = strtoll(value, &end, 10);
			if (end == value || *end != '\0' || errno != 0 || entity < 0) {
				fprintf(stderr, "fdsctl: entity must be a number\n");
				return 1;
			}
			have_entity = 1;
		} else if (strcmp(argv[i], "--octets") == 0) {
			if (require_value(argc, argv, &i, &octets) != 0) {
				return 1;
			}
		} else if (strcmp(argv[i], "--class") == 0) {
			if (require_value(argc, argv, &i, &value) != 0) {
				return 1;
			}
			class = strtoll(value, NULL, 10);
		} else if (strcmp(argv[i], "--in-reply-to") == 0) {
			if (require_value(argc, argv, &i, &reply) != 0) {
				return 1;
			}
		} else {
			fprintf(stderr, "fdsctl: unknown option %s\n", argv[i]);
			return 1;
		}
	}
	if (!have_entity || octets == NULL || octets[0] == '\0') {
		fprintf(stderr, "fdsctl: --entity and --octets are required\n");
		return 1;
	}
	if (varlink_object_new(&parameters) < 0) {
		return 1;
	}
	varlink_object_set_int(parameters, "entity", entity);
	varlink_object_set_string(parameters, "octets", octets);
	varlink_object_set_int(parameters, "class", class);
	varlink_object_set_string(parameters, "in_reply_to", reply);
	rc = call_method("SendUserMessage", parameters);
	varlink_object_unref(parameters);
	return rc;
}

static int command_transfer(int argc, char **argv, const char *direction)
{
	const char *local_path = NULL;
	const char *remote_path = NULL;
	const char *checksum = "crc32c";
	int64_t class = 1;
	int64_t entity = -1;
	int have_entity = 0;
	VarlinkObject *parameters = NULL;
	int i;
	int rc;

	for (i = 0; i < argc; i++) {
		const char *value = NULL;

		if (strcmp(argv[i], "--local") == 0) {
			if (require_value(argc, argv, &i, &value) != 0) {
				return 1;
			}
			local_path = value;
		} else if (strcmp(argv[i], "--remote") == 0) {
			if (require_value(argc, argv, &i, &value) != 0) {
				return 1;
			}
			remote_path = value;
		} else if (strcmp(argv[i], "--class") == 0) {
			if (require_value(argc, argv, &i, &value) != 0) {
				return 1;
			}
			class = strtoll(value, NULL, 10);
		} else if (strcmp(argv[i], "--checksum") == 0) {
			if (require_value(argc, argv, &i, &value) != 0) {
				return 1;
			}
			checksum = value;
		} else if (strcmp(argv[i], "--entity") == 0) {
			char *end = NULL;

			if (require_value(argc, argv, &i, &value) != 0) {
				return 1;
			}
			errno = 0;
			entity = strtoll(value, &end, 10);
			if (end == value || *end != '\0' || errno != 0 || entity < 0) {
				fprintf(stderr, "fdsctl: entity must be a number\n");
				return 1;
			}
			have_entity = 1;
		} else {
			fprintf(stderr, "fdsctl: unknown option %s\n", argv[i]);
			return 1;
		}
	}
	if (local_path == NULL || remote_path == NULL) {
		fprintf(stderr, "fdsctl: --local and --remote are required\n");
		return 1;
	}

	if (varlink_object_new(&parameters) < 0) {
		return 1;
	}
	varlink_object_set_string(parameters, "local_path", local_path);
	varlink_object_set_string(parameters, "remote_path", remote_path);
	varlink_object_set_string(parameters, "direction", direction);
	varlink_object_set_int(parameters, "class", class);
	varlink_object_set_string(parameters, "checksum", checksum);
	varlink_object_set_int(parameters, "entity", have_entity ? entity : (int64_t)-1);
	rc = call_method("StartTransfer", parameters);
	varlink_object_unref(parameters);
	return rc;
}

static int runtime_write;

static void usage(void)
{
	fprintf(stderr,
		"usage: fdsctl [--json] [--address ADDRESS] [--runtime] COMMAND\n"
		"  version\n"
		"  info\n"
		"  status\n"
		"  list\n"
		"  send --local PATH --remote NAME [--entity ID] [--class N] [--checksum KIND]\n"
		"  receive --local PATH --remote NAME [--class N] [--checksum KIND]\n"
		"  cancel ID\n"
		"  monitor [--type NAME]... [--reserved]\n"
		"  messages [--prefix HEX] [--reserved]\n"
		"  tell --entity ID --octets HEX [--class N] [--in-reply-to ID]\n"
		"  list-directory PATH\n"
		"  peers [show ENTITY | add --entity ID --transport NAME --address HOST:PORT | remove ENTITY]\n"
		"  transports [show NAME | add --name NAME --kind KIND --bind ADDR | remove NAME]\n");
}

static int load_disk(struct cfdp_conf *conf)
{
	char storage[CFDP_CONF_ROOTS][CFDP_CONF_PATH];
	const char *dirs[CFDP_CONF_ROOTS];

	memset(conf, 0, sizeof(*conf));
	if (cfdp_conf_roots(storage, dirs) != 0) {
		fprintf(stderr, "fdsctl: configuration root is too long\n");
		return -1;
	}
	if (cfdp_conf_load(conf, dirs, CFDP_CONF_ROOTS) != 0) {
		fprintf(stderr, "fdsctl: %s\n", conf->error[0] != '\0' ? conf->error : "cannot read configuration");
		return -1;
	}
	return 0;
}

static int pick_dest(char *dst, size_t cap)
{
	char storage[CFDP_CONF_ROOTS][CFDP_CONF_PATH];
	const char *dirs[CFDP_CONF_ROOTS];
	const char *chosen;

	if (cfdp_conf_roots(storage, dirs) != 0) {
		fprintf(stderr, "fdsctl: configuration root is too long\n");
		return -1;
	}
	if (runtime_write) {
		if (!cfdp_conf_writable(dirs[2])) {
			fprintf(stderr,
				"fdsctl: %s is on a read-only filesystem. Root cannot change these files.\n",
				dirs[2]);
			return -1;
		}
		chosen = dirs[2];
	} else if (cfdp_conf_writable(dirs[3])) {
		chosen = dirs[3];
	} else if (cfdp_conf_writable(dirs[1])) {
		fprintf(stderr, "fdsctl: %s is read-only, writing %s\n", dirs[3], dirs[1]);
		chosen = dirs[1];
	} else {
		fprintf(stderr,
			"fdsctl: %s and %s are on a read-only filesystem. Root cannot change these files.\n",
			dirs[3], dirs[1]);
		return -1;
	}
	if (strlen(chosen) >= cap) {
		fprintf(stderr, "fdsctl: configuration path is too long\n");
		return -1;
	}
	memcpy(dst, chosen, strlen(chosen) + 1);
	return 0;
}

static int root_index(const char *path)
{
	char storage[CFDP_CONF_ROOTS][CFDP_CONF_PATH];
	const char *dirs[CFDP_CONF_ROOTS];
	int i;

	if (cfdp_conf_roots(storage, dirs) != 0) {
		return -1;
	}
	for (i = CFDP_CONF_ROOTS - 1; i >= 0; i--) {
		size_t n = strlen(dirs[i]);

		if (strncmp(path, dirs[i], n) == 0 && (path[n] == '/' || path[n] == '\0')) {
			return i;
		}
	}
	return -1;
}

static int dest_index(const char *dest)
{
	return root_index(dest);
}

static int mkdir_p(const char *path)
{
	char buf[CFDP_CONF_PATH];
	size_t len;
	size_t i;

	len = strlen(path);
	if (len == 0 || len >= sizeof(buf)) {
		errno = ENAMETOOLONG;
		return -1;
	}
	memcpy(buf, path, len + 1);
	for (i = 1; i < len; i++) {
		if (buf[i] != '/') {
			continue;
		}
		buf[i] = '\0';
		if (mkdir(buf, 0755) != 0 && errno != EEXIST) {
			return -1;
		}
		buf[i] = '/';
	}
	if (mkdir(buf, 0755) != 0 && errno != EEXIST) {
		return -1;
	}
	return 0;
}

static int write_text(const char *path, const char *text)
{
	char tmp[CFDP_CONF_PATH];
	size_t n = strlen(text);
	int fd;
	int written;

	written = snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	if (written < 0 || (size_t)written >= sizeof(tmp)) {
		errno = ENAMETOOLONG;
		return -1;
	}
	fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0) {
		return -1;
	}
	if (write(fd, text, n) != (ssize_t)n || fsync(fd) != 0) {
		int saved = errno;

		close(fd);
		unlink(tmp);
		errno = saved;
		return -1;
	}
	if (close(fd) != 0) {
		unlink(tmp);
		return -1;
	}
	if (rename(tmp, path) != 0) {
		int saved = errno;

		unlink(tmp);
		errno = saved;
		return -1;
	}
	return 0;
}

static int safe_conf_name(const char *name, char *out, size_t cap)
{
	size_t n;
	size_t i;

	if (name == NULL || name[0] == '\0') {
		return -1;
	}
	n = strlen(name);
	for (i = 0; i < n; i++) {
		unsigned char c = (unsigned char)name[i];

		if (!isalnum(c) && c != '.' && c != '_' && c != '-') {
			return -1;
		}
	}
	if (n >= 5 && strcmp(name + n - 5, ".conf") == 0) {
		if (n >= cap) {
			return -1;
		}
		memcpy(out, name, n + 1);
		return 0;
	}
	if (n + 5 >= cap) {
		return -1;
	}
	memcpy(out, name, n);
	memcpy(out + n, ".conf", 6);
	return 0;
}

static void warn_write(const char *path)
{
	if (errno == EROFS) {
		fprintf(stderr, "fdsctl: %s is on a read-only filesystem. Root cannot change these files.\n",
			path);
		return;
	}
	fprintf(stderr, "fdsctl: cannot write %s: %s\n", path, strerror(errno));
}

static int list_peers(void)
{
	struct cfdp_conf conf;
	int i;

	if (load_disk(&conf) != 0) {
		return 1;
	}
	for (i = 0; i < conf.peer_n; i++) {
		printf("%llu %s %s %u %s\n", (unsigned long long)conf.peers[i].entity,
		       conf.peers[i].transport, conf.peers[i].address, conf.peers[i].protocol,
		       conf.peers[i].source);
	}
	return 0;
}

static int show_peer(const char *text)
{
	struct cfdp_conf conf;
	char *end = NULL;
	unsigned long long entity;
	FILE *file;
	char buf[512];
	int slot;

	errno = 0;
	entity = strtoull(text, &end, 10);
	if (end == text || *end != '\0' || errno != 0) {
		fprintf(stderr, "fdsctl: entity must be a number\n");
		return 1;
	}
	if (load_disk(&conf) != 0) {
		return 1;
	}
	for (slot = 0; slot < conf.peer_n; slot++) {
		if (conf.peers[slot].entity == (uint64_t)entity) {
			break;
		}
	}
	if (slot == conf.peer_n) {
		fprintf(stderr, "fdsctl: unknown entity %s\n", text);
		return 1;
	}
	if (strcmp(conf.peers[slot].source, "FDSD_PEER") == 0) {
		fprintf(stderr, "fdsctl: entity %s comes from FDSD_PEER\n", text);
		return 1;
	}
	file = fopen(conf.peers[slot].source, "r");
	if (file == NULL) {
		fprintf(stderr, "fdsctl: cannot read %s\n", conf.peers[slot].source);
		return 1;
	}
	printf("# %s\n", conf.peers[slot].source);
	while (fgets(buf, sizeof(buf), file) != NULL) {
		fputs(buf, stdout);
	}
	fclose(file);
	return 0;
}

static int add_peer(int argc, char **argv)
{
	struct cfdp_conf conf;
	const char *transport = NULL;
	const char *address = NULL;
	const char *name = NULL;
	unsigned long long entity = 0;
	int have_entity = 0;
	unsigned protocol = 2;
	char dest[CFDP_CONF_PATH];
	char filename[256];
	char dir[CFDP_CONF_PATH];
	char path[CFDP_CONF_PATH];
	char body[512];
	int i;

	for (i = 0; i < argc; i++) {
		const char *value;

		if (strcmp(argv[i], "--entity") == 0 || strcmp(argv[i], "--transport") == 0 ||
		    strcmp(argv[i], "--address") == 0 || strcmp(argv[i], "--protocol") == 0 ||
		    strcmp(argv[i], "--name") == 0) {
			if (i + 1 >= argc) {
				usage();
				return 1;
			}
			value = argv[++i];
		} else {
			usage();
			return 1;
		}
		if (strcmp(argv[i - 1], "--entity") == 0) {
			char *end = NULL;

			errno = 0;
			entity = strtoull(value, &end, 10);
			if (end == value || *end != '\0' || errno != 0) {
				fprintf(stderr, "fdsctl: entity must be a number\n");
				return 1;
			}
			have_entity = 1;
		} else if (strcmp(argv[i - 1], "--transport") == 0) {
			transport = value;
		} else if (strcmp(argv[i - 1], "--address") == 0) {
			address = value;
		} else if (strcmp(argv[i - 1], "--protocol") == 0) {
			if (strcmp(value, "1") != 0 && strcmp(value, "2") != 0) {
				fprintf(stderr, "fdsctl: protocol must be 1 or 2\n");
				return 1;
			}
			protocol = (unsigned)(value[0] - '0');
		} else {
			name = value;
		}
	}
	if (!have_entity || transport == NULL || address == NULL) {
		usage();
		return 1;
	}
	if (load_disk(&conf) != 0) {
		return 1;
	}
	for (i = 0; i < conf.peer_n; i++) {
		if (conf.peers[i].entity == (uint64_t)entity) {
			fprintf(stderr, "fdsctl: entity %llu is already configured in %s\n", entity,
				conf.peers[i].source);
			return 1;
		}
	}
	for (i = 0; i < conf.transport_n; i++) {
		if (strcmp(conf.transports[i].name, transport) == 0) {
			break;
		}
	}
	if (i == conf.transport_n) {
		fprintf(stderr, "fdsctl: unknown transport %s\n", transport);
		return 1;
	}
	if (name == NULL) {
		snprintf(filename, sizeof(filename), "%llu.conf", entity);
	} else if (safe_conf_name(name, filename, sizeof(filename)) != 0) {
		fprintf(stderr, "fdsctl: peer name must be a file name\n");
		return 1;
	}
	if (pick_dest(dest, sizeof(dest)) != 0) {
		return 1;
	}
	if (snprintf(dir, sizeof(dir), "%s/peers", dest) >= (int)sizeof(dir) ||
	    snprintf(path, sizeof(path), "%s/peers/%s", dest, filename) >= (int)sizeof(path) ||
	    snprintf(body, sizeof(body), "[Peer]\nEntity=%llu\nTransport=%s\nAddress=%s\nProtocol=%u\n",
		     entity, transport, address, protocol) >= (int)sizeof(body)) {
		fprintf(stderr, "fdsctl: configuration path is too long\n");
		return 1;
	}
	if (mkdir_p(dir) != 0 || write_text(path, body) != 0) {
		warn_write(path);
		return 1;
	}
	printf("%s\n", path);
	return 0;
}

static int remove_config(const char *leaf, const char *source)
{
	char dest[CFDP_CONF_PATH];
	char path[CFDP_CONF_PATH];
	const char *base;
	int src;
	int dst;

	if (strcmp(source, "FDSD_PEER") == 0) {
		fprintf(stderr, "fdsctl: this entry comes from FDSD_PEER\n");
		return 1;
	}
	if (pick_dest(dest, sizeof(dest)) != 0) {
		return 1;
	}
	src = root_index(source);
	dst = dest_index(dest);
	base = strrchr(source, '/');
	base = base == NULL ? source : base + 1;
	if (snprintf(path, sizeof(path), "%s/%s/%s", dest, leaf, base) >= (int)sizeof(path)) {
		fprintf(stderr, "fdsctl: configuration path is too long\n");
		return 1;
	}
	if (src == 2 && !runtime_write) {
		fprintf(stderr, "fdsctl: %s is lost on reboot. Pass --runtime to remove it.\n", source);
		return 1;
	}
	if (src == dst) {
		if (unlink(path) != 0) {
			warn_write(path);
			return 1;
		}
		printf("removed %s\n", path);
		return 0;
	}
	if (src >= 0 && src < dst) {
		char dir[CFDP_CONF_PATH];

		if (snprintf(dir, sizeof(dir), "%s/%s", dest, leaf) >= (int)sizeof(dir)) {
			fprintf(stderr, "fdsctl: configuration path is too long\n");
			return 1;
		}
		if (mkdir_p(dir) != 0 || write_text(path, "") != 0) {
			warn_write(path);
			return 1;
		}
		printf("masked %s\n", path);
		return 0;
	}
	fprintf(stderr, "fdsctl: %s is above %s and cannot be masked from there\n", source, dest);
	return 1;
}

static int remove_peer(const char *text)
{
	struct cfdp_conf conf;
	char *end = NULL;
	unsigned long long entity;
	int slot;

	errno = 0;
	entity = strtoull(text, &end, 10);
	if (end == text || *end != '\0' || errno != 0) {
		fprintf(stderr, "fdsctl: entity must be a number\n");
		return 1;
	}
	if (load_disk(&conf) != 0) {
		return 1;
	}
	for (slot = 0; slot < conf.peer_n; slot++) {
		if (conf.peers[slot].entity == (uint64_t)entity) {
			return remove_config("peers", conf.peers[slot].source);
		}
	}
	fprintf(stderr, "fdsctl: unknown entity %s\n", text);
	return 1;
}

static int command_peers(int argc, char **argv)
{
	if (argc == 0) {
		return list_peers();
	}
	if (strcmp(argv[0], "show") == 0 && argc == 2) {
		return show_peer(argv[1]);
	}
	if (strcmp(argv[0], "add") == 0) {
		return add_peer(argc - 1, argv + 1);
	}
	if (strcmp(argv[0], "remove") == 0 && argc == 2) {
		return remove_peer(argv[1]);
	}
	usage();
	return 1;
}

static int list_transports(void)
{
	struct cfdp_conf conf;
	int i;

	if (load_disk(&conf) != 0) {
		return 1;
	}
	for (i = 0; i < conf.transport_n; i++) {
		printf("%s %s %s %s\n", conf.transports[i].name, conf.transports[i].kind,
		       conf.transports[i].bind, conf.transports[i].source);
	}
	return 0;
}

static int show_transport(const char *name)
{
	struct cfdp_conf conf;
	FILE *file;
	char buf[512];
	int slot;

	if (load_disk(&conf) != 0) {
		return 1;
	}
	for (slot = 0; slot < conf.transport_n; slot++) {
		if (strcmp(conf.transports[slot].name, name) == 0) {
			break;
		}
	}
	if (slot == conf.transport_n) {
		fprintf(stderr, "fdsctl: unknown transport %s\n", name);
		return 1;
	}
	file = fopen(conf.transports[slot].source, "r");
	if (file == NULL) {
		fprintf(stderr, "fdsctl: cannot read %s\n", conf.transports[slot].source);
		return 1;
	}
	printf("# %s\n", conf.transports[slot].source);
	while (fgets(buf, sizeof(buf), file) != NULL) {
		fputs(buf, stdout);
	}
	fclose(file);
	return 0;
}

static int add_transport(int argc, char **argv)
{
	struct cfdp_conf conf;
	const char *name = NULL;
	const char *kind = NULL;
	const char *bind = NULL;
	char dest[CFDP_CONF_PATH];
	char filename[256];
	char dir[CFDP_CONF_PATH];
	char path[CFDP_CONF_PATH];
	char body[512];
	int i;

	for (i = 0; i < argc; i++) {
		const char *value;

		if (strcmp(argv[i], "--name") == 0 || strcmp(argv[i], "--kind") == 0 ||
		    strcmp(argv[i], "--bind") == 0) {
			if (i + 1 >= argc) {
				usage();
				return 1;
			}
			value = argv[++i];
		} else {
			usage();
			return 1;
		}
		if (strcmp(argv[i - 1], "--name") == 0) {
			name = value;
		} else if (strcmp(argv[i - 1], "--kind") == 0) {
			kind = value;
		} else {
			bind = value;
		}
	}
	if (name == NULL || kind == NULL || bind == NULL) {
		usage();
		return 1;
	}
	if (strcmp(kind, "udp") != 0 && strcmp(kind, "tcp") != 0 && strcmp(kind, "openlink") != 0 &&
	    strcmp(kind, "mqtt") != 0 && strcmp(kind, "zmq") != 0 && strcmp(kind, "mqueue") != 0) {
		fprintf(stderr, "fdsctl: transport Kind is unknown\n");
		return 1;
	}
	if (!cfdp_transport_compiled(kind)) {
		fprintf(stderr, "fdsctl: transport kind %s is not compiled in this build\n", kind);
		return 1;
	}
	if (load_disk(&conf) != 0) {
		return 1;
	}
	for (i = 0; i < conf.transport_n; i++) {
		if (strcmp(conf.transports[i].name, name) == 0) {
			fprintf(stderr, "fdsctl: transport %s is already configured in %s\n", name,
				conf.transports[i].source);
			return 1;
		}
	}
	if (safe_conf_name(name, filename, sizeof(filename)) != 0) {
		fprintf(stderr, "fdsctl: transport name must be a file name\n");
		return 1;
	}
	if (pick_dest(dest, sizeof(dest)) != 0) {
		return 1;
	}
	if (snprintf(dir, sizeof(dir), "%s/transports", dest) >= (int)sizeof(dir) ||
	    snprintf(path, sizeof(path), "%s/transports/%s", dest, filename) >= (int)sizeof(path) ||
	    snprintf(body, sizeof(body), "[Transport]\nName=%s\nKind=%s\nBind=%s\n", name, kind, bind) >=
		    (int)sizeof(body)) {
		fprintf(stderr, "fdsctl: configuration path is too long\n");
		return 1;
	}
	if (mkdir_p(dir) != 0 || write_text(path, body) != 0) {
		warn_write(path);
		return 1;
	}
	printf("%s\n", path);
	return 0;
}

static int remove_transport(const char *name)
{
	struct cfdp_conf conf;
	int slot;

	if (load_disk(&conf) != 0) {
		return 1;
	}
	for (slot = 0; slot < conf.transport_n; slot++) {
		if (strcmp(conf.transports[slot].name, name) == 0) {
			return remove_config("transports", conf.transports[slot].source);
		}
	}
	fprintf(stderr, "fdsctl: unknown transport %s\n", name);
	return 1;
}

static int command_transports(int argc, char **argv)
{
	if (argc == 0) {
		return list_transports();
	}
	if (strcmp(argv[0], "show") == 0 && argc == 2) {
		return show_transport(argv[1]);
	}
	if (strcmp(argv[0], "add") == 0) {
		return add_transport(argc - 1, argv + 1);
	}
	if (strcmp(argv[0], "remove") == 0 && argc == 2) {
		return remove_transport(argv[1]);
	}
	usage();
	return 1;
}

static const char *reply_string(VarlinkObject *object, const char *field)
{
	const char *value = NULL;

	if (object == NULL || varlink_object_get_string(object, field, &value) < 0 || value == NULL) {
		return "";
	}
	return value;
}

struct stream_reply {
	int stop;
	char *error;
};

static void print_indication(VarlinkObject *parameters)
{
	VarlinkObject *indication = NULL;
	int64_t class = 0;
	int64_t offset = 0;
	int64_t file_size = 0;
	bool success = false;
	char *text = NULL;

	if (json_output) {
		if (parameters != NULL && varlink_object_to_json(parameters, &text) >= 0 && text != NULL) {
			printf("%s\n", text);
			free(text);
		}
		return;
	}
	if (parameters == NULL || varlink_object_get_object(parameters, "indication", &indication) < 0 ||
	    indication == NULL) {
		return;
	}
	varlink_object_get_int(indication, "class", &class);
	varlink_object_get_int(indication, "offset", &offset);
	varlink_object_get_int(indication, "file_size", &file_size);
	varlink_object_get_bool(indication, "success", &success);
	printf("type=%s id=%s direction=%s class=%lld offset=%lld file_size=%lld condition=%s "
	       "success=%s carrier=%s octets=%s local_path=%s remote_path=%s\n",
	       reply_string(indication, "type"), reply_string(indication, "id"),
	       reply_string(indication, "direction"), (long long)class, (long long)offset,
	       (long long)file_size, reply_string(indication, "condition"), success ? "true" : "false",
	       reply_string(indication, "carrier"), reply_string(indication, "octets"),
	       reply_string(indication, "local_path"), reply_string(indication, "remote_path"));
	fflush(stdout);
}

static long on_monitor(VarlinkConnection *connection, const char *error, VarlinkObject *parameters,
		       uint64_t flags, void *userdata)
{
	struct stream_reply *reply = userdata;

	(void)connection;
	if (error != NULL) {
		reply->error = strdup(error);
		reply->stop = 1;
		return 0;
	}
	print_indication(parameters);
	if ((flags & VARLINK_REPLY_CONTINUES) == 0) {
		reply->stop = 1;
	}
	return 0;
}

static void print_user(VarlinkObject *parameters)
{
	VarlinkObject *message = NULL;
	int64_t entity = 0;
	char *text = NULL;

	if (json_output) {
		if (parameters != NULL && varlink_object_to_json(parameters, &text) >= 0 && text != NULL) {
			printf("%s\n", text);
			free(text);
		}
		return;
	}
	if (parameters == NULL || varlink_object_get_object(parameters, "message", &message) < 0 ||
	    message == NULL) {
		return;
	}
	varlink_object_get_int(message, "entity", &entity);
	printf("id=%s entity=%lld direction=%s carrier=%s octets=%s\n", reply_string(message, "id"),
	       (long long)entity, reply_string(message, "direction"), reply_string(message, "carrier"),
	       reply_string(message, "octets"));
	fflush(stdout);
}

static long on_messages(VarlinkConnection *connection, const char *error, VarlinkObject *parameters,
			uint64_t flags, void *userdata)
{
	struct stream_reply *reply = userdata;

	(void)connection;
	if (error != NULL) {
		fprintf(stderr, "fdsctl: %s\n", error);
		reply->stop = 1;
		return 0;
	}
	print_user(parameters);
	if ((flags & VARLINK_REPLY_CONTINUES) == 0) {
		reply->stop = 1;
	}
	return 0;
}

static int command_messages(int argc, char **argv)
{
	const char *prefix = "";
	VarlinkConnection *connection = NULL;
	VarlinkObject *parameters = NULL;
	struct stream_reply reply = {0};
	char qualified[128];
	int reserved = 0;
	int i;
	int rc = 1;

	for (i = 0; i < argc; i++) {
		if (strcmp(argv[i], "--reserved") == 0) {
			reserved = 1;
			continue;
		}
		if (strcmp(argv[i], "--prefix") != 0) {
			fprintf(stderr, "fdsctl: unknown option %s\n", argv[i]);
			return 1;
		}
		if (require_value(argc, argv, &i, &prefix) != 0) {
			return 1;
		}
	}
	if (varlink_object_new(&parameters) < 0) {
		return 1;
	}
	varlink_object_set_string(parameters, "prefix", prefix);
	varlink_object_set_bool(parameters, "reserved", reserved ? true : false);
	snprintf(qualified, sizeof(qualified), "%s.SubscribeUserMessages", FDSD_INTERFACE);
	if (varlink_connection_new(&connection, address) < 0) {
		fprintf(stderr, "fdsctl: cannot connect to %s\n", address);
		varlink_object_unref(parameters);
		return 1;
	}
	if (varlink_connection_call(connection, qualified, parameters, VARLINK_CALL_MORE, on_messages, &reply) <
	    0) {
		fprintf(stderr, "fdsctl: call rejected\n");
		varlink_object_unref(parameters);
		varlink_connection_free(connection);
		return 1;
	}
	while (!reply.stop) {
		struct pollfd pfd = {
			.fd = varlink_connection_get_fd(connection),
			.events = varlink_connection_get_events(connection),
		};
		int waited;

		waited = poll(&pfd, 1, -1);
		if (waited < 0) {
			if (errno == EINTR) {
				continue;
			}
			fprintf(stderr, "fdsctl: no reply\n");
			break;
		}
		if (varlink_connection_process_events(connection) < 0) {
			fprintf(stderr, "fdsctl: no reply\n");
			break;
		}
		rc = 0;
	}
	varlink_object_unref(parameters);
	varlink_connection_free(connection);
	return rc;
}

static int command_monitor(int argc, char **argv)
{
	const char *types[CFDP_IND_COUNT];
	size_t ntypes = 0;
	VarlinkConnection *connection = NULL;
	VarlinkObject *parameters = NULL;
	VarlinkArray *list = NULL;
	struct stream_reply reply = {0};
	char qualified[128];
	int reserved = 0;
	int i;
	int rc = 1;

	for (i = 0; i < argc; i++) {
		const char *value = NULL;

		if (strcmp(argv[i], "--reserved") == 0) {
			reserved = 1;
			continue;
		}
		if (strcmp(argv[i], "--type") != 0) {
			fprintf(stderr, "fdsctl: unknown option %s\n", argv[i]);
			return 1;
		}
		if (require_value(argc, argv, &i, &value) != 0) {
			return 1;
		}
		if (cfdp_indication_parse(value) < 0) {
			fprintf(stderr, "fdsctl: unknown indication %s\n", value);
			return 1;
		}
		if (ntypes >= CFDP_IND_COUNT) {
			fprintf(stderr, "fdsctl: too many types\n");
			return 1;
		}
		types[ntypes++] = value;
	}
	if (varlink_object_new(&parameters) < 0) {
		return 1;
	}
	if (varlink_array_new(&list) < 0) {
		varlink_object_unref(parameters);
		return 1;
	}
	for (i = 0; i < (int)ntypes; i++) {
		if (varlink_array_append_string(list, types[i]) < 0) {
			varlink_array_unref(list);
			varlink_object_unref(parameters);
			return 1;
		}
	}
	varlink_object_set_array(parameters, "types", list);
	varlink_object_set_bool(parameters, "reserved", reserved ? true : false);
	varlink_array_unref(list);
	snprintf(qualified, sizeof(qualified), "%s.Monitor", FDSD_INTERFACE);
	if (varlink_connection_new(&connection, address) < 0) {
		fprintf(stderr, "fdsctl: cannot connect to %s\n", address);
		varlink_object_unref(parameters);
		return 1;
	}
	if (varlink_connection_call(connection, qualified, parameters, VARLINK_CALL_MORE, on_monitor,
				    &reply) < 0) {
		fprintf(stderr, "fdsctl: call rejected\n");
		varlink_object_unref(parameters);
		varlink_connection_free(connection);
		return 1;
	}
	while (!reply.stop) {
		struct pollfd pfd = {
			.fd = varlink_connection_get_fd(connection),
			.events = varlink_connection_get_events(connection),
		};
		int waited;

		waited = poll(&pfd, 1, -1);
		if (waited < 0) {
			if (errno == EINTR) {
				continue;
			}
			fprintf(stderr, "fdsctl: no reply\n");
			break;
		}
		if (varlink_connection_process_events(connection, pfd.revents) < 0) {
			break;
		}
	}
	if (reply.error != NULL) {
		fprintf(stderr, "fdsctl: %s\n", reply.error);
	} else {
		rc = 0;
	}
	free(reply.error);
	varlink_object_unref(parameters);
	varlink_connection_free(connection);
	return rc;
}

static int command_version(void)
{
	if (json_output) {
		printf("{\"version\":\"%s\",\"features\":\"%s\"}\n", FDSD_VERSION, cfdp_feature_line());
		return 0;
	}
	printf("fdsctl %s\n%s\n", FDSD_VERSION, cfdp_feature_line());
	return 0;
}

int main(int argc, char **argv)
{
	int i = 1;

	while (i < argc && strncmp(argv[i], "--", 2) == 0) {
		if (strcmp(argv[i], "--json") == 0) {
			json_output = true;
			i++;
		} else if (strcmp(argv[i], "--address") == 0 && i + 1 < argc) {
			address = argv[i + 1];
			i += 2;
		} else if (strcmp(argv[i], "--runtime") == 0) {
			runtime_write = 1;
			i++;
		} else {
			usage();
			return 1;
		}
	}
	if (i >= argc) {
		usage();
		return 1;
	}
	if (strcmp(argv[i], "version") == 0) {
		return command_version();
	}
	if (strcmp(argv[i], "status") == 0) {
		return call_method("GetStatus", NULL);
	}
	if (strcmp(argv[i], "list") == 0) {
		return call_method("ListTransfers", NULL);
	}
	if (strcmp(argv[i], "monitor") == 0) {
		return command_monitor(argc - i - 1, argv + i + 1);
	}
	if (strcmp(argv[i], "messages") == 0) {
		return command_messages(argc - i - 1, argv + i + 1);
	}
	if (strcmp(argv[i], "tell") == 0) {
		return command_tell(argc - i - 1, argv + i + 1);
	}
	if (strcmp(argv[i], "send") == 0) {
		return command_transfer(argc - i - 1, argv + i + 1, "send");
	}
	if (strcmp(argv[i], "receive") == 0) {
		return command_transfer(argc - i - 1, argv + i + 1, "receive");
	}
	if (strcmp(argv[i], "cancel") == 0 && i + 1 < argc) {
		VarlinkObject *parameters = NULL;
		int rc;

		varlink_object_new(&parameters);
		varlink_object_set_string(parameters, "id", argv[i + 1]);
		rc = call_method("Cancel", parameters);
		varlink_object_unref(parameters);
		return rc;
	}
	if (strcmp(argv[i], "list-directory") == 0 && i + 1 < argc) {
		VarlinkObject *parameters = NULL;
		int rc;

		varlink_object_new(&parameters);
		varlink_object_set_string(parameters, "remote_path", argv[i + 1]);
		rc = call_method("ListDirectory", parameters);
		varlink_object_unref(parameters);
		return rc;
	}
	if (strcmp(argv[i], "peers") == 0) {
		return command_peers(argc - i - 1, argv + i + 1);
	}
	if (strcmp(argv[i], "transports") == 0) {
		return command_transports(argc - i - 1, argv + i + 1);
	}
	if (strcmp(argv[i], "info") == 0) {
		VarlinkConnection *connection = NULL;
		VarlinkObject *parameters = NULL;
		struct reply reply = {0};

		if (varlink_connection_new(&connection, address) < 0) {
			fprintf(stderr, "fdsctl: cannot connect to %s\n", address);
			return 1;
		}
		varlink_object_new(&parameters);
		varlink_object_set_string(parameters, "interface", FDSD_INTERFACE);
		varlink_connection_call(connection, "org.varlink.service.GetInterfaceDescription",
					parameters, 0, on_reply, &reply);
		while (!reply.done) {
			struct pollfd pfd = {
				.fd = varlink_connection_get_fd(connection),
				.events = varlink_connection_get_events(connection),
			};

			if (poll(&pfd, 1, 5000) <= 0) {
				break;
			}
			varlink_connection_process_events(connection, pfd.revents);
		}
		if (reply.parameters != NULL) {
			const char *description = NULL;

			if (varlink_object_get_string(reply.parameters, "description", &description) == 0) {
				fputs(description, stdout);
				if (!json_output) {
					fputc('\n', stdout);
				}
			}
			varlink_object_unref(reply.parameters);
		}
		free(reply.error);
		varlink_object_unref(parameters);
		varlink_connection_free(connection);
		return call_method("GetStatus", NULL);
	}
	usage();
	return 1;
}
