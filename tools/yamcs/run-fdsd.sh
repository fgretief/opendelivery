#!/bin/sh
# Start fdsd as entity 1 for the Yamcs lab. Run this inside Fedora WSL.
#   run-fdsd.sh /tmp/fds-build <peer-host>
# peer-host is the Windows gateway. transfer.ps1 relays UDP 40103 there
# into the published port 40102, which WSL cannot reach directly.
set -eu

bin=${1:-}
peer=${2:-127.0.0.1}
if [ -z "$bin" ] || [ ! -x "$bin/fdsd" ]; then
	echo "usage: run-fdsd.sh FDSD_BUILD_DIR PEER_HOST" >&2
	echo "FDSD_BUILD_DIR must contain fdsd" >&2
	exit 1
fi

root=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
work=/tmp/opendelivery-yamcs
conf=$work/conf
store=$work/store
state=$work/state

rm -rf "$work"
mkdir -p "$conf/etc/fdsd/transports" "$conf/etc/fdsd/peers" "$store" "$state"
printf 'payload-from-obc\n' > "$store/payload.bin"

cat > "$conf/etc/fdsd/fdsd.conf" <<EOF
[Service]
Entity=1
EntityOctets=2
SeqOctets=4
Store=$store
Checksum=modular
YamcsListing=yes
InactivityMs=60000
AckMs=1000
NakMs=1000
AckLimit=5
NakLimit=5
EOF
cat > "$conf/etc/fdsd/transports/udp0.conf" <<EOF
[Transport]
Name=udp0
Kind=udp
Bind=0.0.0.0:40101
EOF
cat > "$conf/etc/fdsd/peers/02-yamcs.conf" <<EOF
[Peer]
Entity=2
Transport=udp0
Address=${peer}:40103
Protocol=2
EOF

export FDSD_CONF_ROOT="$conf"
export FDSD_ADDRESS="unix:/tmp/opendelivery-fdsd.varlink"
export STATE_DIRECTORY="$state"
export FDSD_INTERFACE="$root/../../sw/fds/org.openspacehdl.fdsd.varlink"
echo $$ > "$root/run/fdsd.pid"
exec "$bin/fdsd"
