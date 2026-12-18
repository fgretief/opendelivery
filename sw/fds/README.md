# File Delivery Service

`fdsd` is the OpenDelivery File Delivery Service. The short name is FDS. The
daemon is `fdsd` and the control program is `fdsctl`, the same split as
`networkd` and `networkctl`. The Varlink interface is `org.openspacehdl.fdsd`.

The kernel driver runs one Class 1 transaction at a time, and only the process
that opened the file descriptor may use it. `fdsd` is that process. Every other
program, including several users and an agent, talks to the service. The socket
`/run/fdsd/fdsd.varlink` is group `fds` and mode `0660`. Membership of that
group is the authorization. Callers do not open `/dev/fds`.

A transfer is queued. `send` is this entity transmitting a local file (profile B,
and later the software entity). `receive` is a peer upload written to a local
path (profile E). The default class is 1 and the default checksum is `crc32c`.
`modular` and `null` remain selectable. `ListDirectory` is in the interface and
returns `NotImplemented` until the software entity can answer a listing.

The queue is the skeleton. `fdsd` opens `/dev/fds` for its whole life and
`GetStatus` reports the driver ABI. A `send` still runs in the daemon over UDP.
It does not call `FDS_IOC_SET_FILE` or `FDS_IOC_START`.

## Build

On a Linux machine with `libvarlink`, `libsystemd`, and CMake:

```shell
cd sw/fds
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

UDP is always compiled. TCP, OpenLink, MQTT, and POSIX message queues are on
by default and can be left out: `-DFDSD_WITH_TCP=OFF`,
`-DFDSD_WITH_OPENLINK=OFF`, `-DFDSD_WITH_MQTT=OFF`,
`-DFDSD_WITH_MQUEUE=OFF`. ZeroMQ is on only when `pkg-config` finds `libzmq`.
`-DFDSD_WITH_ZMQ=ON` without that library fails the configure step.
`-DFDSD_WITH_ZMQ=OFF` leaves it out even when the library is installed. The
MQTT transport is the in-tree client. It has no extra package, and the switch
still exists so an image can omit it. `-DFDSD_WITH_AUTOSEND=ON` is refused
until the watch-folder sender is in the tree. The default is off.

`ctest -L unit` runs the codec, sender, and receiver programs. `ctest -L integration` runs the two `fdsd` sessions. The build directory is `build/`.

The interface file must be readable. The daemon uses
`/usr/share/fdsd/org.openspacehdl.fdsd.varlink`, then
`./org.openspacehdl.fdsd.varlink`. `FDSD_INTERFACE` overrides both.

## Run

```shell
sudo groupadd --system --force fds
sudo useradd --system --user-group --home-dir /var/lib/fdsd --shell /usr/sbin/nologin fdsd
sudo usermod -aG fds fdsd
sudo install -D -m 0644 org.openspacehdl.fdsd.varlink /usr/share/fdsd/org.openspacehdl.fdsd.varlink
sudo install -m 0755 fdsd /usr/libexec/fdsd
sudo install -m 0755 fdsctl /usr/bin/fdsctl
sudo cp fdsd.socket fdsd.service /etc/systemd/system/
sudo systemctl enable --now fdsd.socket
```

`/dev/fds` should be group `fds` as well, so the service can open it after a
deployment drops root. A udev rule does that:

```
KERNEL=="fds", GROUP="fds", MODE="0660"
```

## With the kernel driver

Load `fds.ko` first. The misc device allows one open, and the node from
`misc_register` is mode `0600`, owned by root. `fdsd` has to be that opener, so
run it as root and do not leave an ioctl test sitting on `/dev/fds`. If the
open fails, the daemon still listens and `GetStatus` reports `driver_present`
false.

On the Fedora WSL image, from `sw/fds`, with the module already inserted:

```shell
sudo dnf install -y libvarlink-devel systemd-devel cmake
cmake -S . -B build
cmake --build build --target fdsd fdsctl

store=$(mktemp -d)
mkdir -p "$store/files"
printf 'hello' > "$store/files/hello.bin"

sudo env \
  FDSD_ADDRESS="unix:$store/fdsd.varlink" \
  FDSD_INTERFACE="$PWD/org.openspacehdl.fdsd.varlink" \
  FDSD_STORE="$store/files" \
  FDSD_UDP_BIND="127.0.0.1:0" \
  FDSD_PEER="2@127.0.0.1:9" \
  FDSD_ENTITY=1 \
  ./build/fdsd
```

In another shell:

```shell
./build/fdsctl --address "unix:$store/fdsd.varlink" --json status
```

The reply is `driver_present` true, `driver_abi` 1, `queued` 0, and `features`.
`features` is the compile line of the running daemon. That is the driver
check. `send` and `list` still exercise the userspace Class 1 sender, not the
driver's file and start ioctls.

`fdsctl version` does not connect. It prints the control program and the same
style of line `systemctl --version` uses. A leading `+` is compiled in. A
leading `-` is compiled out:

```text
fdsctl 0.1.0
+UDP +TCP +OPENLINK +MQTT +ZMQ +MQUEUE -AUTOSEND
```

`fdsctl --json version` prints `version` and `features`. `GetStatus` returns
that `features` string from the daemon, so a client sees the service build
rather than the build of the `fdsctl` it happened to run. `fdsctl transports
add --kind mqtt` is refused when that kind was compiled out.

Stop `fdsd` before `sudo rmmod fds`. Closing `/dev/fds` is what releases the
single open.

## Control

```shell
fdsctl version
fdsctl info
fdsctl status
fdsctl send --local image.bin --remote downlink/image.bin --entity 48 --class 2 --checksum crc32c
fdsctl receive --local /data/uplink.bin --remote uplink/image.bin --class 2
fdsctl list
fdsctl cancel 1
fdsctl monitor [--type NAME]... [--reserved]
fdsctl messages [--prefix HEX] [--reserved]
fdsctl tell --entity 48 --octets 6869 [--class 1] [--in-reply-to 2-9]
fdsctl list-directory /
```

`--json` prints the Varlink reply object instead of a status line. `--address`
selects another socket. The default is `unix:/run/fdsd/fdsd.varlink`.
`--entity` selects the destination when more than one peer is configured.
With one peer, omitting it uses that peer.

## Configuration

`fdsd` only reads configuration. `fdsctl` writes it, as root, and prints the
path. The search order is `/usr/lib/fdsd`, `/usr/local/lib/fdsd`, `/run/fdsd`,
`/etc/fdsd`. A file of the same name in a higher directory replaces the lower
one. An empty file masks a packaged file of that name.

```shell
sudo fdsctl transports add --name udp0 --kind udp --bind 0.0.0.0:4001
sudo fdsctl peers add --entity 9 --transport udp0 --address 10.1.1.9:4001
fdsctl peers
fdsctl peers show 9
sudo fdsctl peers remove 9
```

When `/etc` is writable the file goes there. When `/etc` is read-only and
`/usr/local` is writable, the same command writes `/usr/local/lib/fdsd` and
says so. When both are read-only, `fdsctl` stops and warns that root cannot
change the file. `--runtime` writes `/run/fdsd`, which is gone on reboot.
Restart `fdsd` after a change. Group `fds` can queue a transfer. It does not
rewrite these files. A one-shot run can override the files with the variables
in the next section. `FDSD_CONF_ROOT` moves the whole configuration tree.

## Environment variables

`fdsd` reads these when it starts. An unset variable leaves the value from
the configuration files. A set variable replaces that one key. `fdsctl` reads
`FDSD_CONF_ROOT` only. It finds the daemon with `--address`.

A home-directory run keeps the real `/etc`, `/run`, and `/var` untouched:

```shell
root=$HOME/fds-root
mkdir -p "$root/store" "$root/state"
export FDSD_CONF_ROOT="$root"
export FDSD_STORE="$root/store"
export STATE_DIRECTORY="$root/state"
export FDSD_ADDRESS="unix:$root/fdsd.varlink"
fdsctl transports add --name udp0 --kind udp --bind 127.0.0.1:4001
fdsctl peers add --entity 9 --transport udp0 --address 127.0.0.1:4002
fdsd
fdsctl --address "unix:$root/fdsd.varlink" peers
```

### Where the process lives

**`FDSD_CONF_ROOT`** is a prefix for the four configuration directories, the
same idea as CMake `DESTDIR`. Leave it unset and `fdsd` and `fdsctl` use
`/usr/lib/fdsd`, `/usr/local/lib/fdsd`, `/run/fdsd`, and `/etc/fdsd`. Set it
to an absolute directory and both programs use `$FDSD_CONF_ROOT/usr/lib/fdsd`,
`$FDSD_CONF_ROOT/usr/local/lib/fdsd`, `$FDSD_CONF_ROOT/run/fdsd`, and
`$FDSD_CONF_ROOT/etc/fdsd`. Writes from `fdsctl` stay inside that tree.

**`FDSD_STORE`** is the filestore root. `send --local` and `receive --local`
are paths inside this directory. The daemon opens them with `openat2` and
will not follow a symlink out of the root. The same key in `fdsd.conf` is
`Store=`. An empty store means the daemon listens, and a transfer that needs
a file fails until a store is set.

**`STATE_DIRECTORY`** is where the sequence counter and the persisted transfer
records live: `$STATE_DIRECTORY/sequence` and
`$STATE_DIRECTORY/tx/<source>-<sequence>/state`. systemd sets this from
`StateDirectory=fdsd` in the service unit, which means `/var/lib/fdsd`. If
the value contains a colon, the first directory is the one that is used.
Unset, the daemon uses `/var/lib/fdsd`.

**`FDSD_ADDRESS`** is the Varlink listen address. The default is
`unix:/run/fdsd/fdsd.varlink`. A home-directory run uses a socket under the
prefix, for example `unix:$HOME/fds-root/fdsd.varlink`. `fdsctl` does not
read this variable. Pass the same address to `fdsctl --address`.

**`FDSD_INTERFACE`** is the path of the Varlink interface file. The default
is `/usr/share/fdsd/org.openspacehdl.fdsd.varlink`. If that file is missing
and this variable is unset, the daemon tries
`./org.openspacehdl.fdsd.varlink`.

**`LISTEN_FDS`** is set by systemd socket activation. When it is greater than
zero, `fdsd` accepts the listening socket systemd already opened on file
descriptor 3. Leave it to `fdsd.socket`.

### This entity

These replace the `[Service]` keys. A value that is not a number, or that is
outside the range below, is logged and the daemon does not become ready.

**`FDSD_ENTITY`** is this spacecraft's CFDP entity id. The default is `1`.
The file key is `Entity=`.

**`FDSD_ENTITY_OCTETS`** is the width of an entity id on the wire, from 1 to
8. The default is `1`. The file key is `EntityOctets=`.

**`FDSD_SEQ_OCTETS`** is the width of a sequence number on the wire, from 1
to 8. The default is `1`. The file key is `SeqOctets=`.

**`FDSD_PDU_CRC`** turns the PDU CRC on or off. `0` and `no` disable it. Any
other set value enables it. The default is off. The file key is `PduCrc=`.

**`FDSD_YAMCS_LISTING`** selects the directory-listing shape. `1` and `yes`
put the listing request on the listing file's own metadata, which is the
Yamcs form. Any other set value uses the strict form: a Class 1 file, then a
second metadata-only transaction. The default is the strict form. The file
key is `YamcsListing=`.

### One UDP peer for a single run

Use these when the configuration files are absent, or to replace the first
UDP hop for one start. A lasting peer belongs in a file under `peers/`.

**`FDSD_UDP_BIND`** sets `Bind=` on the first transport whose `Kind=` is
`udp`. The form is `host:port`, for example `127.0.0.1:4001`. Port `0` asks
the kernel for an ephemeral port. If no UDP transport exists, the variable
creates one named `udp`.

**`FDSD_PEER`** adds or replaces one peer on that UDP transport. The form is
`entity@host:port`, for example `9@127.0.0.1:4002`. An existing peer with
that entity id is replaced. The peer's protocol becomes version 2.

**`FDSD_PEER_VERSION`** applies only together with `FDSD_PEER`. The value `1`
selects CFDP version 1 for that peer. Any other value, and an unset
variable, leaves the peer at version 2.

### Timers

Times are milliseconds. A value that is not a number prevents the daemon
from becoming ready. The limit keys must be from 1 to 1000.

**`FDSD_INACTIVITY_MS`** is how long a transfer may sit without a PDU before
it fails. The default is `30000`. `0` disables the timer. The file key is
`InactivityMs=`.

**`FDSD_ACK_MS`** is the gap between ACK retransmissions. The default is
`1000`. The file key is `AckMs=`.

**`FDSD_NAK_MS`** is the gap between NAK retransmissions. The default is
`1000`. The file key is `NakMs=`.

**`FDSD_ACK_LIMIT`** is how many times an ACK is sent before the transfer
fails. The default is `5`. The file key is `AckLimit=`.

**`FDSD_NAK_LIMIT`** is how many times a NAK is sent before the transfer
fails. The default is `5`. The file key is `NakLimit=`.

### UDP size and pacing

These are read on the UDP path. A bad value is ignored and the built-in
behavior stays in force.

**`FDSD_MTU`** caps a UDP payload, in octets. The transport otherwise uses
the path MTU. Loopback reports a very large MTU, so a small file fits in one
datagram. Set this to force several File Data PDUs. A value below `32`, or
anything that is not a number, is ignored.

**`FDSD_PACE_MS`** waits that many milliseconds between PDUs. The range is
`0` to `1000`. `0`, an unset variable, and a value above `1000` send as fast
as the event loop can. A non-zero pace is what a test uses to stop the
daemon while a transfer record is still mid-file.

## CFDP features not implemented

`fdsd` copies files in Class 1 and Class 2. Class 2 repairs loss with a NAK
after EOF. Prompt, Keep Alive, the filestore directives, directory listing,
and a proxy put to a configured peer are implemented. The procedures below
are part of CCSDS 727.0-B-5 and are absent.

**Other NAK modes.** Immediate NAK and asynchronous NAK are absent. A Prompt
PDU that asks for a NAK still produces one NAK. The prompted-NAK recovery
mode, which uses that exchange to repair the file throughout the transfer, is
absent.

**Cancel.** The codec can encode condition `1111`. The sender and the receiver
never send it. `fdsctl cancel` marks the local slot cancelled and releases it.
The peer receives no EOF and no Finished.

**Suspend, resume, and store-and-forward.** Suspend and Resume, the suspend
condition, and the remote suspend and remote resume messages are absent.
There is no store-and-forward waypoint. The SFO reserved messages are not
executed:
request, report, filestore request, filestore response, flow label,
fault-handler override, and message to user. A subscriber that asks for
reserved `message-to-user` still receives a copy. A PDU whose destination is
not this entity is discarded.

**File shape.** Every file is bounded. The size is known when Metadata is
sent. Unbounded files are rejected by omission: nothing accepts a size that is
unknown at the start. File Data PDUs carry no segment metadata, and record
boundaries are not observed. Segmentation control is not a put option. Flow
labels are ignored.

**Fault handling.** A fault ends the transaction with the condition that
detected it: ACK limit, NAK limit, inactivity, checksum failure, or file size.
There is no fault-handler table, and a remote fault-handler override is
ignored. The actions cancel, suspend, ignore, and abandon cannot be selected.
These condition codes are never produced: keep alive limit reached, invalid
transmission mode, filestore rejection, invalid file structure, check limit
reached, unsupported checksum type, suspend, and cancel. File checksums are
the modular sum (type 0), CRC-32C (type 2), and the null checksum (type 15).
CRC-32 (type 1) and every other type are not computed. Keep Alive resets the
sender inactivity timer. A keep-alive limit is not counted.

**Closure on Class 1.** A Class 1 Metadata is sent with closure requested
clear. An incoming Class 1 transfer does not answer with Finished, including
when the sender set the closure bit.

**User messages and proxy options.** Directory listing and proxy put still run
inside the daemon. Any other application Message to User TLV is delivered to
`SubscribeUserMessages` and to a `Monitor` call that asks for
`message-to-user`. The octets are hex. A ring of 32 holds those messages
while no subscriber is connected, and a full ring counts
`user_messages_dropped`. `fdsctl messages` prints them. `fdsctl tell` sends a
zero-length transaction named `.msg`, and adds an originating-transaction id
when `--in-reply-to` is set. There is no report primitive, prompted report,
periodic report, or remote status report. These reserved proxy messages are
not executed: message to user, filestore request, fault-handler override,
transmission mode, flow label, segmentation control, put response, filestore
response, put cancel, and closure request. A call that passes `--reserved`
still receives a copy, and the journal records that type once. A proxy put
starts a Class 1 send to an entity that is already a peer on the transport
that received the request. The transmission mode inside the request is not
applied. A destination that needs another transport is not reached.

**Indications.** The machines raise the CFDP user indications on an in-process
bus. `fdsctl monitor` holds `Monitor` and prints each event. An empty type
list is transaction, metadata-sent, metadata-recv, eof-sent, eof-recv,
transaction-finished, and fault. File-segment and timer events arrive only
when the caller names them. `ListTransfers` also returns offset, file size,
condition, and the last indication. `GetStatus` adds the subscriber count,
`indications_dropped`, and `user_messages_dropped`. Suspended, resumed,
abandoned, and report are named and never raised. The layout is
`docs/architecture.md`.

**Limits.** Thirty-two transactions can be open at once. A Class 2 receiver
keeps at most 64 gaps, and a NAK carries at most 32 extents. A longer hole
list is cut off. The running daemon opens UDP only. TCP, OpenLink, MQTT,
ZeroMQ, and POSIX message queues are compiled when their CMake option is on,
and `fdsd` does not start them. A kind that was compiled out is reported as
not compiled. A kind that was compiled and is not UDP is reported as not open.

## Yamcs lab

`tools/yamcs/` starts a Yamcs container with `wslc` and runs Class 1, Class 2,
directory listing, and remote put against `fdsd` over UDP. The spacecraft port
stays on the host. It is not published into the container. See
`tools/yamcs/README.md`.

## Agents

An agent does not need `fdsctl`. It connects to the socket and calls
`org.varlink.service.GetInterfaceDescription` with `interface` set to
`org.openspacehdl.fdsd`. That returns this directory's `.varlink` file, which is
the whole contract: method names, fields, and the errors `InvalidParameter`,
`NotFound`, `Busy`, `NotImplemented` and `Io`. The same methods are what
`fdsctl --json` prints.
