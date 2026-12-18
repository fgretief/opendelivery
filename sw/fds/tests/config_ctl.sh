#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# fdsctl writes peer and transport files. It does not talk to fdsd.
set -eu

root=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
bin=${1:-$root}
work=$(mktemp -d)
mounted=""

cleanup() {
	status=$?
	if [ -n "$mounted" ]; then
		sudo -n umount "$work/root/usr/local" 2>/dev/null || true
		sudo -n umount "$work/root/etc" 2>/dev/null || true
	fi
	rm -rf "$work"
	exit "$status"
}
trap cleanup EXIT

mkdir -p "$work/root/usr/lib/fdsd/peers" "$work/root/usr/lib/fdsd/transports" \
	"$work/etc-src" "$work/local-src" "$work/root/etc" "$work/root/usr/local"
cat > "$work/root/usr/lib/fdsd/transports/udp0.conf" <<'EOF'
[Transport]
Name=udp0
Kind=udp
Bind=0.0.0.0:4001
EOF
cat > "$work/root/usr/lib/fdsd/peers/42-ground.conf" <<'EOF'
[Peer]
Entity=42
Transport=udp0
Address=10.1.1.42:4001
Protocol=2
EOF

export FDSD_CONF_ROOT="$work/root"
ctl() {
	"$bin/fdsctl" "$@"
}

out=$(ctl transports add --name udp1 --kind udp --bind 127.0.0.1:4011)
printf '%s\n' "$out" | grep -q "/etc/fdsd/transports/udp1.conf"
test -s "$work/root/etc/fdsd/transports/udp1.conf"

out=$(ctl peers add --entity 9 --transport udp0 --address 10.1.1.9:4001 --name 09-obc-b)
printf '%s\n' "$out" | grep -q "/etc/fdsd/peers/09-obc-b.conf"
ctl peers | grep -q "9 udp0 10.1.1.9:4001 2 $work/root/etc/fdsd/peers/09-obc-b.conf"
ctl peers | grep -q "42 udp0 10.1.1.42:4001 2 $work/root/usr/lib/fdsd/peers/42-ground.conf"
ctl peers show 9 | grep -q 'Address=10.1.1.9:4001'
ctl transports show udp0 | grep -q 'Bind=0.0.0.0:4001'

if ctl peers add --entity 9 --transport udp0 --address 10.9.9.9:1 >/dev/null 2>"$work/dup.err"; then
	echo "duplicate entity was accepted" >&2
	exit 1
fi
grep -q "already configured" "$work/dup.err"

ctl peers remove 9 | grep -q "removed $work/root/etc/fdsd/peers/09-obc-b.conf"
test ! -e "$work/root/etc/fdsd/peers/09-obc-b.conf"
ctl peers remove 42 | grep -q "masked $work/root/etc/fdsd/peers/42-ground.conf"
test -f "$work/root/etc/fdsd/peers/42-ground.conf"
test ! -s "$work/root/etc/fdsd/peers/42-ground.conf"
if ctl peers | grep -q '^42 '; then
	echo "masked peer is still listed" >&2
	exit 1
fi

out=$(ctl --runtime peers add --entity 7 --transport udp0 --address 10.0.0.7:7)
printf '%s\n' "$out" | grep -q "/run/fdsd/peers/7.conf"
test -s "$work/root/run/fdsd/peers/7.conf"

sudo -n mount --bind "$work/etc-src" "$work/root/etc"
sudo -n mount -o remount,bind,ro "$work/root/etc"
sudo -n mount --bind "$work/local-src" "$work/root/usr/local"
mounted=1

out=$(ctl peers add --entity 11 --transport udp0 --address 10.0.0.11:11 2>"$work/local.err")
printf '%s\n' "$out" | grep -q "/usr/local/lib/fdsd/peers/11.conf"
grep -q "read-only, writing" "$work/local.err"
test -s "$work/local-src/lib/fdsd/peers/11.conf"

sudo -n mount -o remount,bind,ro "$work/root/usr/local"
if ctl peers add --entity 12 --transport udp0 --address 10.0.0.12:12 >/dev/null 2>"$work/ro.err"; then
	echo "write on a read-only root was accepted" >&2
	exit 1
fi
grep -q "Root cannot change these files" "$work/ro.err"
test ! -e "$work/local-src/lib/fdsd/peers/12.conf"

echo "fdsctl config files updated"
