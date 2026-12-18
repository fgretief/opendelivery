#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Kill a Class 1 sender mid-file and resume it from the state directory.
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
		echo "--- receiver ---" >&2
		cat "$work/a.err" >&2 2>/dev/null || true
		echo "--- sender ---" >&2
		cat "$work/b.err" >&2 2>/dev/null || true
		echo "--- state ---" >&2
		find "$work/state" -type f -print -exec cat {} \; >&2 2>/dev/null || true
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

mkdir -p "$work/a" "$work/b" "$work/state" "$work/recv-state"
dd if=/dev/zero of="$work/b/big.bin" bs=100000 count=1 status=none
unset LISTEN_FDS NOTIFY_SOCKET

start_receiver() {
	FDSD_ADDRESS="unix:$work/a.varlink" \
	FDSD_INTERFACE="$root/org.openspacehdl.fdsd.varlink" \
	FDSD_STORE="$work/a" \
	STATE_DIRECTORY="$work/recv-state" \
	FDSD_UDP_BIND="127.0.0.1:45141" \
	FDSD_ENTITY=1 \
		"$bin/fdsd" >"$work/a.out" 2>"$work/a.err" &
	pid_a=$!
}

start_sender() {
	FDSD_ADDRESS="unix:$work/b.varlink" \
	FDSD_INTERFACE="$root/org.openspacehdl.fdsd.varlink" \
	FDSD_STORE="$work/b" \
	STATE_DIRECTORY="$work/state" \
	FDSD_UDP_BIND="127.0.0.1:45142" \
	FDSD_PEER="1@127.0.0.1:45141" \
	FDSD_ENTITY=2 \
	FDSD_MTU=64 \
	FDSD_PACE_MS="${pace:-}" \
		"$bin/fdsd" >"$work/b.out" 2>"$work/b.err" &
	pid_b=$!
}

wait_socket() {
	i=0
	while [ "$i" -lt 50 ]; do
		if [ -S "$1" ]; then
			return 0
		fi
		i=$((i + 1))
		sleep 0.1
	done
	echo "fdsd did not listen on $1" >&2
	return 1
}

pace=20
start_receiver
start_sender
pace=
wait_socket "$work/a.varlink"
wait_socket "$work/b.varlink"

fdsctl --address "unix:$work/a.varlink" --json receive --local got.bin --remote big.bin --class 1 --checksum modular >/dev/null

(fdsctl --address "unix:$work/b.varlink" --json send --local big.bin --remote got.bin --class 1 --checksum modular >/dev/null || true) &
send_pid=$!

state=""
offset=0
i=0
while [ "$i" -lt 200 ]; do
	state=$(find "$work/state/tx" -name state 2>/dev/null | head -n 1 || true)
	if [ -n "$state" ]; then
		offset=$(sed -n 's/^offset //p' "$state")
		if [ -n "$offset" ] && [ "$offset" -gt 0 ] && [ "$offset" -lt 100000 ]; then
			break
		fi
	fi
	i=$((i + 1))
	sleep 0.05
done
if [ -z "$state" ] || [ "$offset" -le 0 ] || [ "$offset" -ge 100000 ]; then
	echo "transfer did not stop mid-file (offset ${offset:-none})" >&2
	exit 1
fi
sequence=$(sed -n 's/^sequence //p' "$state")
next=$(cat "$work/state/sequence")
sleep 0.05
kill -KILL "$pid_b"
wait "$pid_b" 2>/dev/null || true
pid_b=""
wait "$send_pid" 2>/dev/null || true

start_sender
wait_socket "$work/b.varlink"
resumed=$(find "$work/state/tx" -name state 2>/dev/null | head -n 1 || true)
if [ -z "$resumed" ]; then
	echo "resumed sender has no record" >&2
	exit 1
fi
got_seq=$(sed -n 's/^sequence //p' "$resumed")
if [ "$got_seq" != "$sequence" ]; then
	echo "sequence changed from $sequence to $got_seq" >&2
	exit 1
fi
if [ "$(cat "$work/state/sequence")" != "$next" ]; then
	echo "sequence allocator changed" >&2
	exit 1
fi

i=0
while [ "$i" -lt 100 ]; do
	if cmp -s "$work/b/big.bin" "$work/a/got.bin"; then
		break
	fi
	i=$((i + 1))
	sleep 0.1
done
cmp "$work/b/big.bin" "$work/a/got.bin"

i=0
while [ "$i" -lt 50 ]; do
	left=$(find "$work/state/tx" -name state 2>/dev/null | head -n 1 || true)
	if [ -z "$left" ]; then
		break
	fi
	i=$((i + 1))
	sleep 0.1
done
if [ -n "${left:-}" ]; then
	echo "finished transaction record was kept" >&2
	exit 1
fi

kill -TERM "$pid_b"
wait "$pid_b" 2>/dev/null || true
pid_b=""
mkdir -p "$work/state/tx/2-99"
cat > "$work/state/tx/2-99/state" <<'EOF'
role sender
class 1
phase finished
source 2
sequence 99
dest 1
file_size 4
offset 4
checksum modular
local big.bin
remote got.bin
EOF
start_sender
i=0
while [ "$i" -lt 50 ]; do
	if [ ! -e "$work/state/tx/2-99/state" ]; then
		break
	fi
	i=$((i + 1))
	sleep 0.1
done
if [ -e "$work/state/tx/2-99/state" ]; then
	echo "finished record was not removed" >&2
	exit 1
fi
wait_socket "$work/b.varlink"
list=$(fdsctl --address "unix:$work/b.varlink" --json list || true)
if printf '%s\n' "$list" | grep -q '"state":"active"'; then
	echo "finished record was started again" >&2
	printf '%s\n' "$list" >&2
	exit 1
fi
echo "persisted transfer resumed"
