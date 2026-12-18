#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Class 2 through two peered fdsd processes. A dropped path is not required:
# both slots finish, the file matches, and an sd-event timer is armed.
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
		echo "--- receiver err ---" >&2
		cat "$work/a.err" >&2 2>/dev/null || true
		echo "--- sender err ---" >&2
		cat "$work/b.err" >&2 2>/dev/null || true
		echo "--- strace ---" >&2
		cat "$work/a.strace" >&2 2>/dev/null || true
	fi
	if [ -n "$pid_a" ]; then
		kids=$(ps -o pid= --ppid "$pid_a" 2>/dev/null || true)
		kill -KILL "$pid_a" $kids 2>/dev/null || true
		wait "$pid_a" 2>/dev/null || true
	fi
	if [ -n "$pid_b" ]; then
		kill -TERM "$pid_b" 2>/dev/null || true
		wait "$pid_b" 2>/dev/null || true
	fi
	rm -rf "$work"
	exit "$status"
}
trap cleanup EXIT

mkdir -p "$work/a" "$work/b"
printf 'hello-class2' > "$work/b/hello.bin"
unset LISTEN_FDS NOTIFY_SOCKET

set -- \
	env FDSD_ADDRESS="unix:$work/a.varlink" \
	FDSD_INTERFACE="$root/org.openspacehdl.fdsd.varlink" \
	FDSD_STORE="$work/a" \
	FDSD_UDP_BIND="127.0.0.1:45141" \
	FDSD_PEER="2@127.0.0.1:45142" \
	FDSD_ENTITY=1 \
	FDSD_ACK_MS=1000 \
	FDSD_NAK_MS=1000 \
	"$bin/fdsd"
if command -v strace >/dev/null 2>&1; then
	strace -f -o "$work/a.strace" -e trace=timerfd_settime "$@" >"$work/a.out" 2>"$work/a.err" &
else
	"$@" >"$work/a.out" 2>"$work/a.err" &
fi
pid_a=$!

FDSD_ADDRESS="unix:$work/b.varlink" \
FDSD_INTERFACE="$root/org.openspacehdl.fdsd.varlink" \
FDSD_STORE="$work/b" \
FDSD_UDP_BIND="127.0.0.1:45142" \
FDSD_PEER="1@127.0.0.1:45141" \
FDSD_ENTITY=2 \
	"$bin/fdsd" >"$work/b.out" 2>"$work/b.err" &
pid_b=$!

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

fdsctl --address "unix:$work/a.varlink" --json receive --local got.bin --remote hello.bin --class 2 --checksum modular >/dev/null
fdsctl --address "unix:$work/b.varlink" --json send --local hello.bin --remote got.bin --class 2 --checksum modular >/dev/null

i=0
while [ "$i" -lt 40 ]; do
	list_a=$(fdsctl --address "unix:$work/a.varlink" --json list || true)
	list_b=$(fdsctl --address "unix:$work/b.varlink" --json list || true)
	if printf '%s\n' "$list_a" | grep -q '"state":"finished"' &&
	   printf '%s\n' "$list_b" | grep -q '"state":"finished"'; then
		break
	fi
	i=$((i + 1))
	sleep 0.1
done
printf '%s\n' "$list_a" | grep -q '"state":"finished"'
printf '%s\n' "$list_b" | grep -q '"state":"finished"'
cmp "$work/b/hello.bin" "$work/a/got.bin"
if command -v strace >/dev/null 2>&1; then
	grep -q timerfd_settime "$work/a.strace"
fi
echo "class 2 receive reached finished"
