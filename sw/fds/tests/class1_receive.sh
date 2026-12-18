#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Class 1 receive through two fdsd processes. The receiver slot reaches finished.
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
	fi
	if [ -n "$pid_a" ]; then
		kill -TERM "$pid_a" 2>/dev/null || true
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
printf 'hello-cfdp' > "$work/b/hello.bin"
unset LISTEN_FDS NOTIFY_SOCKET

FDSD_ADDRESS="unix:$work/a.varlink" \
FDSD_INTERFACE="$root/org.openspacehdl.fdsd.varlink" \
FDSD_STORE="$work/a" \
FDSD_UDP_BIND="127.0.0.1:45121" \
FDSD_ENTITY=1 \
	"$bin/fdsd" >"$work/a.out" 2>"$work/a.err" &
pid_a=$!

FDSD_ADDRESS="unix:$work/b.varlink" \
FDSD_INTERFACE="$root/org.openspacehdl.fdsd.varlink" \
FDSD_STORE="$work/b" \
FDSD_UDP_BIND="127.0.0.1:45122" \
FDSD_PEER="1@127.0.0.1:45121" \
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
	echo "--- a ---" >&2
	cat "$work/a.err" >&2 || true
	echo "--- b ---" >&2
	cat "$work/b.err" >&2 || true
	exit 1
fi

fdsctl --address "unix:$work/a.varlink" --json receive --local got.bin --remote hello.bin --class 1 --checksum modular >/dev/null
fdsctl --address "unix:$work/b.varlink" --json send --local hello.bin --remote got.bin --class 1 --checksum modular >/dev/null

list=""
i=0
while [ "$i" -lt 20 ]; do
	list=$(fdsctl --address "unix:$work/a.varlink" --json list || true)
	if printf '%s\n' "$list" | grep -q '"state":"finished"'; then
		break
	fi
	i=$((i + 1))
	sleep 0.05
done
printf '%s\n' "$list"
printf '%s\n' "$list" | grep -q '"state":"finished"'
cmp "$work/b/hello.bin" "$work/a/got.bin"
echo "fdsd class 1 receive reached finished"
