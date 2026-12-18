#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Class 1 send through fdsd. The slot reaches finished and Varlink still answers.
set -eu

root=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
bin=${1:-$root}
. "$root/tests/lib.sh"
store=$(mktemp -d)
addr="unix:${store}/fdsd.varlink"
pid=""

cleanup() {
	if [ -n "$pid" ]; then
		# strace keeps the child stopped across SIGTERM. Kill both.
		kids=$(ps -o pid= --ppid "$pid" 2>/dev/null || true)
		kill -KILL "$pid" $kids 2>/dev/null || true
		wait "$pid" 2>/dev/null || true
	fi
	rm -rf "$store"
}
trap cleanup EXIT

mkdir -p "$store/files"
printf 'hello' > "$store/files/hello.bin"

unset LISTEN_FDS NOTIFY_SOCKET
set -- \
	env FDSD_ADDRESS="$addr" \
	FDSD_INTERFACE="$root/org.openspacehdl.fdsd.varlink" \
	FDSD_STORE="$store/files" \
	FDSD_UDP_BIND="127.0.0.1:0" \
	FDSD_PEER="2@127.0.0.1:9" \
	FDSD_ENTITY=1 \
	FDSD_PDU_CRC=1 \
	"$bin/fdsd"
if command -v strace >/dev/null 2>&1; then
	strace -f -o "$store/trace" -e trace=openat "$@" &
else
	"$@" &
fi
pid=$!

i=0
while [ "$i" -lt 50 ]; do
	if [ -S "$store/fdsd.varlink" ]; then
		break
	fi
	i=$((i + 1))
	sleep 0.1
done
if [ ! -S "$store/fdsd.varlink" ]; then
	echo "fdsd did not listen" >&2
	exit 1
fi

fdsctl --address "$addr" --json send --local hello.bin --remote b --class 1 --checksum modular >/dev/null
list=$(fdsctl --address "$addr" --json list)
printf '%s\n' "$list"
printf '%s\n' "$list" | grep -q finished
fdsctl --address "$addr" --json status >/dev/null
fdsctl --address "$addr" --json status >/dev/null
if [ -f "$store/trace" ]; then
	opens=$(grep -c '/dev/fds' "$store/trace" || true)
	if [ "$opens" -ne 1 ]; then
		echo "GetStatus path opened /dev/fds $opens times" >&2
		exit 1
	fi
	echo "strace: /dev/fds opened once"
fi
echo "fdsd class 1 send reached finished"
