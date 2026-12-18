# odl_send: Architecture

## 1. Place in the sender

TX-1 walks Metadata, File Data, EOF. TX-2 cuts the file port into segments. TX-4, which is
`odl_checksum`, observes the segment stream. TX-3, which is `odl_pdu`, accepts one command per PDU.
This module is both TX-1 and TX-2. The register file is still `odl_mib`; the ports here are the values
it samples at start.

```mermaid
flowchart LR
  File[S_File] --> Send[odl_send]
  Send --> Cmd[S_Cmd]
  Send --> Seg[S_Seg]
  Seg --> Pdu[odl_pdu]
  Cmd --> Pdu
  Seg --> Sum[odl_checksum]
  Sum --> Send
  Pdu --> Out[M_Pdu]
```

## 2. Session

`Start` while idle latches the parameters and pulses `ChecksumStart` for one cycle. An illegal start pulses `BadStart` instead and stays idle. The following cycle
either accepts a cancel, which ends the transaction with no PDU, or issues Metadata. `Start` while busy
pulses `StartIgnored`.

`Cancel` is sticky until `Done`. Before the Metadata command is accepted it suppresses every PDU. After
a File Data command has been accepted, that segment is finished and counted, and the next PDU is EOF
with condition `1111`. `SeqNext` advances in both cases.

`Done` pulses on the cycle the UT accepts the last octet of EOF. `M_Pdu_Valid`, `M_Pdu_Ready` and
`M_Pdu_Last` are that acceptance. Completion is not inferred from the command ready flag, because that
flag rises while the last beat is still on the bus.

## 3. Segments

A bounded segment length is `min(SegmentOctets, file size - progress)` and is known before the command.
The file port is ready only when `odl_pdu` is ready for file octets. The last beat of every segment is
marked `S_Seg_Last`, which makes `odl_checksum` snapshot the octets so far. `S_Seg_FileLast` is set on
that beat only when the segment ends the file or the segment is being closed by cancel, and that is the
beat that pads a short modular word. EOF waits for the snapshot when any file octet was sent. A cancel
that arrives after the segment beat has already been forwarded, while the PDU is still leaving, finds
that snapshot already stored. An empty file does not wait: the checksum is zero.

An unbounded segment is filled from the file port until `SegmentOctets` or `TLast`. Those octets are the
hold that lets the header carry the data field length. The hold is then drained into the segment stream.
Fill and drain do not overlap, so an unbounded transaction moves one octet per two clocks while both
sides are ready. A cancel while the hold is not empty still emits it, so octets already taken from the
file port are not dropped, and then emits EOF cancel.

The hold is `Buf` in the session state, `MaxSegmentOctets_g` octets, elaborated for every build. The
default 4096 is 32768 flip-flops, and the same generic refuses a larger segment on a bounded transaction
as well. The array is copied with the rest of the state record, so a synthesis tool keeps it in
flip-flops. The core instantiates no RAM primitive. A bounded flight build that never sets the unbounded
bit still pays for the hold.
