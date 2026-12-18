#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# ListDirectory returns the names in the filestore root.
set -eu

root=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
bin=${1:-$root}
. "$root/tests/lib.sh"
work=$(mktemp -d)
pid=""

cleanup() {
	status=$?
	if [ "$status" -ne 0 ]; then
		cat "$work/err" >&2 2>/dev/null || true
	fi
	if [ -n "$pid" ]; then
		kill -TERM "$pid" 2>/dev/null || true
		wait "$pid" 2>/dev/null || true
	fi
	rm -rf "$work"
	exit "$status"
}
trap cleanup EXIT

mkdir -p "$work/store"
: > "$work/store/alpha"
: > "$work/store/beta"
unset LISTEN_FDS NOTIFY_SOCKET

FDSD_ADDRESS="unix:$work/fdsd.varlink" \
FDSD_INTERFACE="$root/org.openspacehdl.fdsd.varlink" \
FDSD_STORE="$work/store" \
	"$bin/fdsd" >"$work/out" 2>"$work/err" &
pid=$!

i=0
while [ "$i" -lt 50 ]; do
	if [ -S "$work/fdsd.varlink" ]; then
		break
	fi
	i=$((i + 1))
	sleep 0.1
done
if [ ! -S "$work/fdsd.varlink" ]; then
	echo "fdsd did not listen" >&2
	exit 1
fi

list=$(fdsctl --address "unix:$work/fdsd.varlink" --json list-directory .)
printf '%s\n' "$list" | grep -q alpha
printf '%s\n' "$list" | grep -q beta
echo "list directory returned filestore names"
