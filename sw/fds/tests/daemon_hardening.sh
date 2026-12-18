#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Notify, watchdog, journal, sequence file, the fds group, and the unit drop.
set -eu

root=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
bin=${1:-$root}
. "$root/tests/lib.sh"
work=$(mktemp -d)
pid=""
hold_pid=""
recv_pid=""
unit=""

cleanup() {
	status=$?
	if [ -n "$pid" ]; then
		kill -KILL "$pid" 2>/dev/null || true
		wait "$pid" 2>/dev/null || true
	fi
	if [ -n "$hold_pid" ]; then
		kill -KILL "$hold_pid" 2>/dev/null || true
		wait "$hold_pid" 2>/dev/null || true
	fi
	if [ -n "$recv_pid" ]; then
		kill -KILL "$recv_pid" 2>/dev/null || true
		wait "$recv_pid" 2>/dev/null || true
	fi
	if [ -n "$unit" ]; then
		sudo -n systemctl stop "$unit" 2>/dev/null || true
		sudo -n systemctl reset-failed "$unit" 2>/dev/null || true
	fi
	rm -rf "$work"
	exit "$status"
}
trap cleanup EXIT

fds_prepare_group

require() {
	grep -q "$2" "$1" || {
		echo "missing $2 in $1" >&2
		exit 1
	}
}

require "$root/fdsd.service" '^Type=notify$'
require "$root/fdsd.service" '^User=fdsd$'
require "$root/fdsd.service" '^Group=fdsd$'
require "$root/fdsd.service" '^SupplementaryGroups=fds$'
require "$root/fdsd.service" '^StateDirectory=fdsd$'
require "$root/fdsd.service" '^RuntimeDirectory=fdsd$'
require "$root/fdsd.service" '^ProtectSystem=strict$'
require "$root/fdsd.service" '^WatchdogSec='
require "$root/fdsd.service" 'RestrictAddressFamilies=AF_UNIX AF_INET AF_INET6'
require "$root/fdsd.service" 'openat2 pread pwrite recvmmsg sendmmsg mq_open mq_send'
require "$root/fdsd.socket" '^SocketGroup=fds$'
require "$root/fdsd.socket" '^SocketMode=0660$'

cat > "$work/helper.py" <<'PY'
import socket, sys, time

cmd = sys.argv[1]
if cmd == "notify":
    name, path, seconds, mode = sys.argv[2], sys.argv[3], float(sys.argv[4]), sys.argv[5]
    sock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    sock.bind("\0" + name)
    sock.settimeout(0.2)
    end = time.time() + seconds
    ready = False
    dog = False
    while time.time() < end:
        try:
            data = sock.recv(512).decode()
        except socket.timeout:
            continue
        with open(path, "a", encoding="utf-8") as out:
            out.write(data.replace("\n", " ") + "\n")
        if "READY=1" in data:
            ready = True
        if "WATCHDOG=1" in data:
            dog = True
        if mode == "both" and ready and dog:
            sys.exit(0)
        if mode == "absent" and ready:
            sys.exit(1)
    if mode == "absent":
        sys.exit(0 if not ready else 1)
    sys.exit(0 if ready and dog else 1)
elif cmd == "hold":
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("127.0.0.1", 0))
    print(sock.getsockname()[1], flush=True)
    time.sleep(float(sys.argv[2]))
elif cmd == "recv":
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("127.0.0.1", 0))
    print(sock.getsockname()[1], flush=True)
    sock.settimeout(0.5)
    path = sys.argv[2]
    end = time.time() + float(sys.argv[3])
    while time.time() < end:
        try:
            data, _addr = sock.recvfrom(65535)
        except socket.timeout:
            continue
        with open(path, "ab") as out:
            out.write(len(data).to_bytes(2, "big") + data)
PY

notify_name="fdsd-notify-$$"
: > "$work/notify"
python3 "$work/helper.py" notify "$notify_name" "$work/notify" 3 both &
hold_pid=$!
sleep 0.2
env -u LISTEN_FDS NOTIFY_SOCKET="@$notify_name" WATCHDOG_USEC=1000000 \
	FDSD_ADDRESS="unix:$work/ready.varlink" \
	FDSD_INTERFACE="$root/org.openspacehdl.fdsd.varlink" \
	FDSD_UDP_BIND="127.0.0.1:0" \
	FDSD_PEER="2@127.0.0.1:9" \
	"$bin/fdsd" &
pid=$!
if ! wait "$hold_pid"; then
	echo "notify socket did not see READY=1 and WATCHDOG=1" >&2
	exit 1
fi
hold_pid=""
grep -q 'READY=1' "$work/notify"
grep -q 'WATCHDOG=1' "$work/notify"
kill -KILL "$pid" 2>/dev/null || true
wait "$pid" 2>/dev/null || true
pid=""

python3 "$work/helper.py" hold 4 > "$work/port" &
hold_pid=$!
sleep 0.2
busy=$(cat "$work/port")
: > "$work/notify-bad"
python3 "$work/helper.py" notify "fdsd-bad-$$" "$work/notify-bad" 1.5 absent &
bad_pid=$!
sleep 0.2
if env -u LISTEN_FDS NOTIFY_SOCKET="@fdsd-bad-$$" \
	FDSD_ADDRESS="unix:$work/bad.varlink" \
	FDSD_INTERFACE="$root/org.openspacehdl.fdsd.varlink" \
	FDSD_UDP_BIND="127.0.0.1:$busy" \
	"$bin/fdsd"; then
	echo "a failed udp bind must not become ready" >&2
	exit 1
fi
if ! wait "$bad_pid"; then
	echo "READY=1 was sent before the transport was open" >&2
	exit 1
fi
kill -KILL "$hold_pid" 2>/dev/null || true
wait "$hold_pid" 2>/dev/null || true
hold_pid=""

token="$work/missing-store"
env -u LISTEN_FDS -u NOTIFY_SOCKET \
	FDSD_ADDRESS="unix:$work/journal.varlink" \
	FDSD_INTERFACE="$root/org.openspacehdl.fdsd.varlink" \
	FDSD_STORE="$token" \
	"$bin/fdsd" >/dev/null 2>"$work/stderr" &
pid=$!
seen=0
i=0
while [ "$i" -lt 30 ]; do
	if journalctl -t fdsd _PID="$pid" -o cat --no-pager 2>/dev/null | grep -q "cannot open filestore $token"; then
		seen=1
		break
	fi
	i=$((i + 1))
	sleep 0.2
done
if [ "$seen" -ne 1 ]; then
	echo "filestore error was not in the journal" >&2
	exit 1
fi
if grep -q "cannot open filestore" "$work/stderr"; then
	echo "filestore error was written to stderr" >&2
	exit 1
fi
kill -KILL "$pid" 2>/dev/null || true
wait "$pid" 2>/dev/null || true
pid=""

mkdir -p "$work/state" "$work/files"
printf 'hello' > "$work/files/hello.bin"
python3 "$work/helper.py" recv "$work/pkts" 20 > "$work/peer-port" &
recv_pid=$!
sleep 0.2
peer=$(cat "$work/peer-port")
start_seq() {
	env -u LISTEN_FDS -u NOTIFY_SOCKET \
		FDSD_ADDRESS="unix:$work/seq.varlink" \
		FDSD_INTERFACE="$root/org.openspacehdl.fdsd.varlink" \
		FDSD_STORE="$work/files" \
		STATE_DIRECTORY="$work/state" \
		FDSD_UDP_BIND="127.0.0.1:0" \
		FDSD_PEER="2@127.0.0.1:$peer" \
		FDSD_ENTITY=1 \
		"$bin/fdsd" &
	pid=$!
	i=0
	while [ "$i" -lt 50 ]; do
		if [ -S "$work/seq.varlink" ]; then
			return
		fi
		i=$((i + 1))
		sleep 0.1
	done
	echo "sequence daemon did not listen" >&2
	exit 1
}
start_seq
fdsctl --address "unix:$work/seq.varlink" --json send --local hello.bin --remote b --class 1 --checksum modular >/dev/null
i=0
while [ "$i" -lt 30 ]; do
	if [ -s "$work/pkts" ]; then
		break
	fi
	i=$((i + 1))
	sleep 0.1
done
kill -KILL "$pid"
wait "$pid" 2>/dev/null || true
pid=""
rm -f "$work/seq.varlink"
seq_now=$(tr -d '[:space:]' < "$work/state/sequence")
if [ "$seq_now" != 2 ]; then
	echo "sequence file is $seq_now after the first transfer" >&2
	exit 1
fi
start_seq
before=$(wc -c < "$work/pkts")
fdsctl --address "unix:$work/seq.varlink" --json send --local hello.bin --remote b --class 1 --checksum modular >/dev/null
i=0
while [ "$i" -lt 30 ]; do
	bytes=$(wc -c < "$work/pkts")
	if [ "$bytes" -gt "$before" ]; then
		break
	fi
	i=$((i + 1))
	sleep 0.1
done
kill -KILL "$pid"
wait "$pid" 2>/dev/null || true
pid=""
seq_now=$(tr -d '[:space:]' < "$work/state/sequence")
if [ "$seq_now" != 3 ]; then
	echo "sequence file is $seq_now after the restart" >&2
	exit 1
fi
orders=$(python3 -c '
import sys
data = open(sys.argv[1], "rb").read()
i = 0
seen = []
while i + 2 <= len(data):
    n = int.from_bytes(data[i:i + 2], "big")
    i += 2
    pkt = data[i:i + n]
    i += n
    if len(pkt) > 5 and pkt[5] not in seen:
        seen.append(pkt[5])
print(" ".join(str(v) for v in seen))
' "$work/pkts")
if [ "$orders" != "1 2" ]; then
	echo "restart reused or skipped a sequence: $orders" >&2
	exit 1
fi
kill -KILL "$recv_pid" 2>/dev/null || true
wait "$recv_pid" 2>/dev/null || true
recv_pid=""

env -u LISTEN_FDS -u NOTIFY_SOCKET \
	FDSD_ADDRESS="unix:$work/auth.varlink" \
	FDSD_INTERFACE="$root/org.openspacehdl.fdsd.varlink" \
	"$bin/fdsd" &
pid=$!
i=0
while [ "$i" -lt 50 ]; do
	if [ -S "$work/auth.varlink" ]; then
		break
	fi
	i=$((i + 1))
	sleep 0.1
done
if sudo -n setpriv --reuid="$(id -u)" --regid="$(id -g)" \
	--groups "$(id -g)" --inh-caps=-all -- \
	"$bin/fdsctl" --address "unix:$work/auth.varlink" --json status >/dev/null 2>&1; then
	echo "a caller outside group fds was accepted" >&2
	exit 1
fi
fdsctl --address "unix:$work/auth.varlink" --json status >/dev/null
kill -KILL "$pid" 2>/dev/null || true
wait "$pid" 2>/dev/null || true
pid=""

if ! id fdsd >/dev/null 2>&1; then
	sudo -n useradd --system --user-group --home-dir /var/lib/fdsd --shell /usr/sbin/nologin fdsd
fi
sudo -n usermod -aG fds fdsd
unit="fdsd-harden-$$"
sudo -n systemd-run --collect --unit="$unit" \
	--property=Type=notify \
	--property=User=fdsd \
	--property=Group=fdsd \
	--property=SupplementaryGroups=fds \
	--property=StateDirectory=fdsd \
	--property=RuntimeDirectory=fdsd \
	--property=ProtectSystem=strict \
	--property=WatchdogSec=2s \
	--property=Environment="FDSD_INTERFACE=$root/org.openspacehdl.fdsd.varlink" \
	--property=Environment="FDSD_ADDRESS=unix:/run/fdsd/harden-$$.varlink" \
	--property=Environment="FDSD_UDP_BIND=127.0.0.1:0" \
	--property=Environment="FDSD_PEER=2@127.0.0.1:9" \
	"$bin/fdsd" >/dev/null
i=0
while [ "$i" -lt 40 ]; do
	if [ "$(systemctl show -p ActiveState --value "$unit")" = active ]; then
		break
	fi
	i=$((i + 1))
	sleep 0.2
done
if [ "$(systemctl show -p ActiveState --value "$unit")" != active ]; then
	echo "systemd did not reach active after READY=1" >&2
	journalctl -u "$unit" --no-pager -n 40 >&2 || true
	exit 1
fi
main=$(systemctl show -p MainPID --value "$unit")
uid=$(awk '/^Uid:/ {print $2}' "/proc/$main/status")
if [ "$uid" != "$(id -u fdsd)" ]; then
	echo "daemon uid is $uid, not user fdsd" >&2
	exit 1
fi
if ! awk '/^Groups:/ {print}' "/proc/$main/status" | tr ' ' '\n' | grep -qx "$FDS_GID"; then
	echo "daemon is missing group fds" >&2
	exit 1
fi
if [ "$(systemctl show -p ProtectSystem --value "$unit")" != strict ]; then
	echo "ProtectSystem was not applied" >&2
	exit 1
fi
if [ "$(systemctl show -p StateDirectory --value "$unit")" != fdsd ]; then
	echo "StateDirectory was not applied" >&2
	exit 1
fi
sleep 3
if [ "$(systemctl show -p ActiveState --value "$unit")" != active ]; then
	echo "watchdog stopped the service" >&2
	exit 1
fi
sudo -n systemctl stop "$unit"
unit=""

echo "fdsd daemon hardening passed"
