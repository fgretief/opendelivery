# File Delivery Service architecture

`fdsd` is the Linux File Delivery Service. `fdsctl` is the control program.
They share the Varlink interface `org.openspacehdl.fdsd`. The daemon is the
only process that owns a transfer. Other programs, including `fdsctl`, talk
to the socket `/run/fdsd/fdsd.varlink`. The socket is group `fds` and mode
`0660`. A caller in that group may queue a transfer, cancel a local slot,
list the filestore, and hold a subscription. It does not open `/dev/fds`.

The CFDP work lives in the `cfdp` library linked into the daemon: the PDU
codec, the filestore, four transaction machines, the indication bus, and the
user-message chain. The daemon is the entity. It keeps up to 32 slots, binds
the configured UDP sockets, and steps the machines from one `sd-event` loop.

## Processes

```mermaid
flowchart LR
  subgraph clients [Callers in group fds]
    ctl[fdsctl]
    other[Other Varlink clients]
  end

  subgraph daemon [fdsd]
    loop[sd-event loop]
    slots[32 transfer slots]
    bus[Indication bus]
    cfdp[cfdp library]
  end

  subgraph outside [Outside the protocol]
    sock["/run/fdsd/fdsd.varlink"]
    files[Filestore directory]
    state[State directory]
    udp[UDP peers]
    dev["/dev/fds"]
    cfg[Configuration files]
  end

  ctl --> sock
  other --> sock
  sock --> loop
  loop --> slots
  slots --> cfdp
  cfdp --> bus
  bus --> sock
  cfdp --> files
  slots --> state
  cfdp --> udp
  loop --> dev
  cfg -.-> ctl
  cfg -.-> daemon
```

`fdsctl version` does not connect. It prints the control program's own
feature line. `fdsctl transports` and `fdsctl peers` write configuration
files and do not call the daemon. Every other command is one Varlink method.
`info` also fetches the interface description, then calls `GetStatus`.

Configuration is read when `fdsd` starts. `fdsctl` writes the files. A change
takes effect on the next start of the daemon. Search order is
`/usr/lib/fdsd`, `/usr/local/lib/fdsd`, `/run/fdsd`, `/etc/fdsd`. A file of
the same name in a later directory replaces the earlier one. An empty file
masks a packaged file. `FDSD_CONF_ROOT` prefixes all four directories.
Environment variables replace single keys after the files are loaded.

The daemon opens `/dev/fds` for the life of the process and reports
`driver_present` and `driver_abi` from `GetStatus`. A copy does not use the
driver ioctls. File bytes move through the userspace machines and UDP.

## One event loop

`main` loads the interface file, the sequence number, and the configuration,
opens the filestore and the UDP sockets, restores unfinished transfer
records, then enters `sd_event_loop`. systemd socket activation may pass the
listen fd. Otherwise the daemon binds `FDSD_ADDRESS`, which defaults to
`unix:/run/fdsd/fdsd.varlink`. `READY=1` is sent after the sources are armed.
`SIGTERM` and `SIGINT` leave the loop. `WatchdogSec` is notified from the
same loop.

```mermaid
flowchart TB
  varlink[Varlink fd] --> on_varlink
  udpfd[UDP sockets] --> on_udp
  pump[Defer source] --> on_pump
  hold[Hold timer] --> on_hold
  proto[Protocol timer] --> on_protocol

  on_varlink --> methods[Varlink methods]
  methods --> schedule
  on_udp --> deliver[deliver_pdu]
  deliver --> pump_senders
  on_pump --> pump_senders
  on_hold --> pump_senders
  on_protocol --> pump_senders
  schedule --> pump
  schedule --> hold
  pump_senders --> proto
  pump_senders --> drain[Drain Monitor and user-message calls]
```

`pump_senders` walks the 32 slots. A slot with `message_pending` is armed as
a zero-length put before it is stepped. Each live Class 1 sender, Class 2
sender, or Class 2 receiver is stepped once. The step result schedules the
next turn:

| Step result | What the loop does |
| --- | --- |
| `CFDP_STEP_AGAIN` | Enable the defer source. `FDSD_PACE_MS` from 1 to 1000 inserts that many milliseconds on the hold timer instead. |
| `CFDP_STEP_HELD` | Hold timer in 100 ms. The peer transport is not ready, or its MTU is 0. |
| `CFDP_STEP_BLOCKED` | Hold timer in 10 ms. The same PDU is retried. |
| `CFDP_STEP_WAIT` | Leave the pump off. The protocol timer fires at the soonest Class 2 deadline. |
| `CFDP_STEP_DONE` or a negative result | The slot is terminal. The machine is cleared. The slot stays listed. |

After the steps, the pump drains queued `Monitor` and `SubscribeUserMessages`
replies. A machine never writes a Varlink reply itself.

The running daemon opens UDP only. The library also contains TCP, OpenLink,
MQTT, ZeroMQ, and POSIX message queues, selected at build time. A configured
transport of one of those kinds is logged and the daemon refuses to become
ready. At most four UDP sockets and 16 peer routes are loaded.

## A transfer slot

A slot is one transaction. `StartTransfer` claims a free slot, assigns the
decimal id that `ListTransfers` prints, and arms a machine. That id is not
the CFDP sequence number. The sequence comes from the entity counter and is
stored beside the id.

```mermaid
classDiagram
  class Transfer {
    id
    direction
    local_path
    remote_path
    class
    state
    condition
    last_indication
    sender
    sender2
    receiver
    receiver2
  }

  class Sender1 {
    Class 1 put
    step until EOF is queued
  }

  class Sender2 {
    Class 2 put
    NAK repair until Finished
  }

  class Receiver1 {
    Class 1 file
    input only
  }

  class Receiver2 {
    Class 2 file
    input and timers
  }

  Transfer --> Sender1 : send class 1
  Transfer --> Sender2 : send class 2
  Transfer --> Receiver1 : receive class 1
  Transfer --> Receiver2 : receive class 2
```

One of the four machine pointers is set. The others stay null. Class 1
receive is not in the pump. `deliver_pdu` feeds File Data and EOF straight
into `cfdp_receiver1_input`. Class 2 receive is both: PDUs go to
`cfdp_receiver2_input`, and the pump steps timers.

`fdsctl send` is direction `send`. The method arms a sender before it
returns the id. `fdsctl receive` leaves a slot `queued` with the local path.
When Metadata arrives for that path, the slot is claimed and a receiver is
created. A Metadata PDU with no matching queued slot claims a free slot on
its own. The default class is 1. The checksum is `modular`, `crc32c`, or
`null`.

Filestore paths stay under one directory fd opened with `openat2`. Sends
read with `pread`. Receives create the file, reserve the length, and write
extents with `pwrite`. A machine never opens a path of its own.

On each step and on each accepted PDU the slot writes a text record under
the state directory. A terminal step removes that record. At the next start,
`resume_transfers` rebuilds a sender or a receiver from each remaining
record. A Class 1 sender continues from the stored offset. A Class 2
receiver keeps the gap list it had written. A finished or failed record is
not started again. Resume does not raise Transaction or Metadata-Recv a
second time.

`fdsctl cancel ID` marks that local slot cancelled and releases it. The peer
is not sent an EOF or a Finished PDU.

### Class 2 sender

Class 1 finishes when EOF is queued. Class 2 keeps the slot through NAK
repair. EOF-sent is the moment the phase becomes `wait`. Transaction-Finished
is the moment the slot is released.

```mermaid
stateDiagram-v2
  [*] --> meta: Put accepted
  meta --> data: Metadata queued
  data --> eof: File Data complete
  eof --> wait: EOF queued
  wait --> done: Finished ACK, no error
  wait --> fail: ACK limit, inactivity, or fault
  data --> fail: Inactivity or I/O failure
  done --> [*]: Slot released, success 1
  fail --> [*]: Slot released, success 0
```

ACK, NAK, and inactivity deadlines are milliseconds on the protocol timer.
An ACK limit raises `ack-timer` on each expiry, then `fault`, then
`transaction-finished` with success 0. A NAK limit does the same with
`nak-timer`. Inactivity does the same on both sides. A Finished-ACK
retransmission does not raise `ack-timer`. The limit still raises `fault`.
A generic I/O failure finishes with success 0 and does not raise `fault`.

## PDUs

Outbound PDUs are built by the sender and written with the peer transport's
`sendv`. The machine asks that transport whether it is ready and what MTU
it offers. It does not open the socket.

Inbound datagrams are decoded in `deliver_pdu`. A PDU whose destination is
not this entity is discarded. A PDU toward the sender (Finished, NAK, ACK,
Keep Alive) is delivered to the Class 2 sender with that sequence. A File
Data, EOF, or ACK PDU toward the receiver is delivered to the slot already
claimed for that source and sequence. A Metadata PDU is offered to the
user-message chain and to directory listing and proxy put. If those
procedures do not consume it, a free slot becomes a receiver.

```mermaid
sequenceDiagram
  participant Peer
  participant UDP
  participant Daemon as fdsd
  participant Machine
  participant Store as Filestore

  Peer->>UDP: CFDP PDU
  UDP->>Daemon: on_udp
  Daemon->>Daemon: decode and demux
  alt Metadata for a new file
    Daemon->>Machine: create receiver
    Daemon->>Store: create file
  else File Data or EOF
    Daemon->>Machine: input
    Machine->>Store: pwrite extent
  else Finished, NAK, or ACK
    Daemon->>Machine: sender2 input
  end
  Daemon->>Machine: pump one step
  Machine->>UDP: reply PDU, when one is due
```

Prompt and Keep Alive are implemented. Keep Alive toward the file sender
carries the start of the first missing extent, or the file size when the
gap list is empty, and it resets that sender's inactivity timer. Prompt
toward the file receiver asks for a NAK or a Keep Alive on the next step.
Filestore request TLVs on Metadata are run inside the filestore root.
Class 2 puts one filestore response TLV on Finished for each request.

Directory listing and proxy put are handled in `cfdp_userop_offer` when the
Metadata carries those reserved messages. A listing is answered with a
listing transaction. A proxy put starts a Class 1 send toward a peer that
is already configured on the transport that received the request.
`ListDirectory` on Varlink is the local filestore listing. It is not that
remote listing procedure.

## Indications

Each machine calls `cfdp_indicate` at the end of the step that changed the
event, once per transition. A null bus leaves the step result unchanged.
The daemon registers one in-process subscriber, `remember_indication`, which
stores the condition and the last indication name on the matching slot.
`ListTransfers` returns those fields together with the live offset and file
size. `GetStatus` returns the subscriber count, `indications_dropped`, and
`user_messages_dropped`.

```mermaid
flowchart LR
  machine[Sender or receiver] --> indicate[cfdp_indicate]
  indicate --> remember[remember_indication]
  indicate --> monitors[Monitor queues]
  indicate --> users[User-message subscribers]
  remember --> list[ListTransfers]
  monitors --> drain[Drain after the step]
  users --> drain
  drain --> client[Open Varlink call]
```

`Monitor` is a held-open call. An empty type list is the default set:
transaction, metadata-sent, metadata-recv, eof-sent, eof-recv,
transaction-finished, and fault. File-segment and timer events are delivered
only when the caller names them. Eight calls may be open. The ninth receives
`Busy`. Each call has a queue of 64. A full queue drops file-segment events
first, then timer events, then the oldest kept event. The drop is counted in
`indications_dropped` and journaled once per overflow and once when the
queue later empties. The transfer is not failed.

An in-process subscriber records state. It does not call `cfdp_indicate`,
arm a put, or cancel a slot. Nested raise is refused. Varlink replies are
sent from the drain after the machine has returned.

The names `suspended`, `resumed`, `abandoned`, and `report` are in the
enumeration. The machines do not raise them.

`fdsctl monitor` prints one line per indication until the connection closes.

## Message to User

On an accepted Metadata, EOF, or Finished PDU the daemon walks each Message
to User TLV. File Data is not a carrier. The first consumer that claims a
TLV stops the walk for that TLV.

1. Directory listing, proxy put, and an originating-transaction id that
   belongs to one of those replies stay inside `cfdp_userop_offer`.
2. Other reserved types are not executed. They are journaled once per
   process and copied only to a subscriber that sets `reserved`.
3. Anything else is an application message. The raw TLV value is raised as
   `message-to-user`.

A ring of 32 holds application messages while no `SubscribeUserMessages`
call is open. The first matching subscriber takes the matching backlog. A
full ring drops the oldest message and counts `user_messages_dropped`.
While a subscriber is open, new messages go to the matching calls and are
not stored. `prefix` is the leading octets, in hex. An empty prefix matches
every application message.

`SendUserMessage` does not step a machine inside the method. It checks the
hex, the class, the route, and the peer credential, claims a slot, sets
`message_pending`, and returns the new id. The next pump arms a sender with
file size 0, no filestore descriptor, and both names `.msg`. Class 1 is the
default and finishes when EOF is queued. Class 2 waits for Finished. When
`in_reply_to` names a transaction, the Metadata also carries an
originating-transaction id. `fdsctl tell` is that method. `fdsctl messages`
holds the subscription.

## Control surface

Every method checks `SO_PEERCRED` for group `fds` except where noted.
`GetStatus` reports the driver, the number of used slots, the compile-time
feature line of this daemon, and the indication counters.

| `fdsctl` | Varlink | What it does |
| --- | --- | --- |
| `status` | `GetStatus` | Driver, queue depth, features, drop counters |
| `info` | interface description, then `GetStatus` | Prints the interface, then the status |
| `list` | `ListTransfers` | Slots, including finished ones still in the table |
| `send`, `receive` | `StartTransfer` | Arm a slot and return its decimal id |
| `cancel ID` | `Cancel` | Release that local slot |
| `list-directory PATH` | `ListDirectory` | Names in one filestore directory |
| `monitor` | `Monitor` | Held-open indication stream |
| `messages` | `SubscribeUserMessages` | Held-open application messages |
| `tell` | `SendUserMessage` | Queue a zero-length message put |
| `peers`, `transports` | none | Write configuration files |
| `version` | none | Print the `fdsctl` build |

`StartTransfer` returns `Busy` when all 32 slots are used, and
`InvalidParameter` when the path, class, checksum, or destination is
rejected. A destination needs a configured route.

## What this daemon does not do

Suspend, resume, and abandon are not procedures. Their indication names are
never raised. There is no Report.request. Cancel does not signal the peer.

There is no store-and-forward waypoint and no autosend watcher. Reserved
proxy and store-and-forward messages are not executed. A subscriber that
asks for reserved events still receives a copy.

Immediate NAK, asynchronous NAK, unbounded files, segmentation control, and
a fault-handler table are absent. A fault finishes the transaction with the
condition that detected it. Class 1 Metadata is sent with closure requested
clear, and an incoming Class 1 transfer does not answer with Finished.

The kernel driver is opened so `GetStatus` can report it. The file transfer
itself is the userspace entity on UDP.
