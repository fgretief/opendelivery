/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * MQTT 3.1.1, QoS 0. One publish is one CFDP PDU. The topic is cfdp/<entity>.
 */

#ifndef CFDP_MQTT_H
#define CFDP_MQTT_H

#include <stddef.h>
#include <stdint.h>

#include "../transport.h"

struct cfdp_mqtt;

/* max_packet is the broker packet ceiling. The PDU MTU is that ceiling
 * minus the topic the client has to put on each publish.
 */
int cfdp_mqtt_open(struct cfdp_mqtt **out, const char *host, uint16_t port, uint64_t local_entity,
		   uint64_t peer_entity, size_t max_packet);
void cfdp_mqtt_close(struct cfdp_mqtt *mqtt);

struct cfdp_transport *cfdp_mqtt_transport(struct cfdp_mqtt *mqtt);

int cfdp_mqtt_pump(struct cfdp_mqtt *mqtt);

/* One CFDP PDU from a publish. 0 and *n set, or -1 with EAGAIN. */
int cfdp_mqtt_recv(struct cfdp_mqtt *mqtt, uint8_t *buf, size_t cap, size_t *n);

#endif
