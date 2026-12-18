#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Two peers in the config. send --entity 9 finishes. Omitting --entity is refused.
set -eu

root=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
bin=${1:-$root}
. "$root/tests/lib.sh"
work=$(mktemp -d)
pid_a=""
pid_b=""

cleanup() {
	status=$?
	if [ "$status" -ne 0 ]; then
		echo "--- obc-a ---" >&2
		cat "$work/a.err" >&2 2>/dev/null || true
		echo "--- obc-b ---" >&2
		cat "$work/b.err" >&2 2>/dev/null || true
	fi
	if [ -n "$pid_a" ]; then
		kill -KILL "$pid_a" 2>/dev/null || true
		wait "$pid_a" 2>/dev/null || true
	fi
	if [ -n "$pid_b" ]; then
		kill -KILL "$pid_b" 2>/dev/null || true
		wait "$pid_b" 2>/dev/null || true
	fi
	rm -rf "$work"
	exit "$status"
}
trap cleanup EXIT

mkdir -p "$work/a" "$work/b" \
	"$work/conf/etc/fdsd/transports" \
	"$work/conf/etc/fdsd/peers"
printf 'payload' > "$work/a/payload.bin"
unset LISTEN_FDS NOTIFY_SOCKET

cat > "$work/conf/etc/fdsd/fdsd.conf" <<EOF
[Service]
Entity=8
Store=$work/a
EOF
cat > "$work/conf/etc/fdsd/transports/udp0.conf" <<EOF
[Transport]
Name=udp0
Kind=udp
Bind=127.0.0.1:45161
EOF
cat > "$work/conf/etc/fdsd/peers/42-ground.conf" <<EOF
[Peer]
Entity=42
Transport=udp0
Address=127.0.0.1:9
Protocol=2
EOF
cat > "$work/conf/etc/fdsd/peers/09-obc-b.conf" <<EOF
[Peer]
Entity=9
Transport=udp0
Address=127.0.0.1:45162
Protocol=2
EOF

FDSD_ADDRESS="unix:$work/b.varlink" \
FDSD_INTERFACE="$root/org.openspacehdl.fdsd.varlink" \
FDSD_STORE="$work/b" \
FDSD_UDP_BIND="127.0.0.1:45162" \
FDSD_PEER="8@127.0.0.1:45161" \
FDSD_ENTITY=9 \
	"$bin/fdsd" >"$work/b.out" 2>"$work/b.err" &
pid_b=$!

FDSD_ADDRESS="unix:$work/a.varlink" \
FDSD_INTERFACE="$root/org.openspacehdl.fdsd.varlink" \
FDSD_CONF_ROOT="$work/conf" \
	"$bin/fdsd" >"$work/a.out" 2>"$work/a.err" &
pid_a=$!

i=0
while [ "$i" -lt 50 ]; do
	if [ -S "$work/a.varlink" ] && [ -S "$work/b.varlink" ]; then
		break
	fi
	i=$((i + 1))
	sleep 0.1
done
if [ ! -S "$work/a.varlink" ] || [ ! -S "$work/b.varlink" ]; then
	echo "fdsd did not listen" >&2
	exit 1
fi

if fdsctl --address "unix:$work/a.varlink" --json send --local payload.bin --remote payload.bin --class 2 --checksum crc32c >/dev/null 2>"$work/omit.err"; then
	echo "send without --entity was accepted" >&2
	exit 1
fi

fdsctl --address "unix:$work/a.varlink" --json send \
	--local payload.bin --remote payload.bin --entity 9 --class 2 --checksum crc32c >/dev/null

list=""
i=0
while [ "$i" -lt 40 ]; do
	list=$(fdsctl --address "unix:$work/a.varlink" --json list || true)
	if printf '%s\n' "$list" | grep -q '"state":"finished"'; then
		break
	fi
	i=$((i + 1))
	sleep 0.1
done
printf '%s\n' "$list" | grep -q '"state":"finished"'
cmp "$work/a/payload.bin" "$work/b/payload.bin"
echo "config peers forwarded to entity 9"
