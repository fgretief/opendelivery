# OpenDelivery Architecture

Version 0.5, 2026-12-18. This file is the reference for the architecture and is versioned
with the code. The Class 1 sender it describes is the VHDL in `hdl/`.

## 1 Purpose, scope and references

This document defines the architecture of OpenDelivery, a CFDP sending entity for a file
that already exists as an octet stream in hardware. Together with CCSDS 727.0-B-5 it is the
basis for the implementation: it fixes the building blocks, their interfaces, the clauses
each block owns and the Open Logic entities each block is built from.

The first user of the core is a Solid State Mass Memory. A flash controller reads a session
and presents the bytes in order. The downlink that carries the result runs at hundreds of
megabytes per second, on a serial link such as a GTX with Aurora, so the encapsulation of
that stream cannot be a software task on a processor. The core turns that octet stream into
one Class 1 CFDP transaction. A ground CFDP entity writes the file data of each PDU at the
offset carried in that PDU, then checks the file size and the checksum in the EOF PDU.

The same core is the hardware sender for every host in section 12. Linux, Zephyr, FreeRTOS
and a bare-metal image differ in where the octets come from and in how much of CFDP they
implement beside the core. Those hosts are in scope as architecture. Their software is not
part of the VHDL described in sections 6 to 10.

Class 1 is unacknowledged. The sender transmits the file once and does not keep it for
retransmission (CFDP 2.3.1, 4.6.3). That matches a stream that is produced from flash as it
is sent: there is no second copy to read from, and there is no time in the datapath to hold
a transaction of many gigabytes.

### In scope

- One Class 1 (unacknowledged) Copy File procedure at the sending entity (CFDP 4.6.1.1,
  4.6.3.1, 4.6.3.2.1): a Metadata PDU, zero or more File Data PDUs, and one EOF PDU.
- The fixed PDU header of CFDP version 2 (CFDP table 5-1, version `001`).
- Unstructured files: an octet string, record boundaries not preserved (CFDP 4.6.1.1.7).
- The file checksum in the EOF PDU (CFDP 4.2.1.2, 4.2.3.1). The core implements three
  algorithms and a transaction selects one. Type 0 is the modular checksum (CFDP 4.2.5).
  Type 2 is CRC-32C (CFDP 4.2.2.5, annex C, RFC 4960 appendix B), the stronger check a
  mission may use instead of the modular sum. Type 15 is the null checksum (CFDP 4.2.2.4).
  The EOF field is 32 bits in every case.
- Small files (32-bit sizes and offsets) and large files (64-bit), including a file whose
  size is learned as it is read (CFDP table 5-1 large-file flag, table 5-9).
- The optional PDU CRC of CFDP 4.1, as a static generic.
- Cancel of the open transaction, reported as an EOF PDU with condition code `1111`
  (CFDP 4.11.2.2).
- One transaction at a time. The transaction sequence number is allocated by the core and
  can be restored from the register file after reset (CFDP 4.4).
- Source and destination file names as opaque LV fields, supplied before the transaction
  starts (CFDP 5.2.5).

### Out of scope of the VHDL core

The items below stay outside the VHDL of sections 6 to 10. Section 12 places each one that
a host needs into software, or records it as an open option.

- The virtual filestore operations (create, delete, rename, append, replace, directories)
  and every TLV option of the Metadata PDU: filestore requests, Messages to User,
  fault-handler overrides, flow label (CFDP 5.4, 3.2). The filestore is local
  (CFDP 2.3.5). For this core the mapping is the file port. Directory operations and the
  TLVs belong to the software filestore of section 12.
- Acknowledged mode in the FPGA: NAK, ACK, Finished, Prompt, Keep Alive,
  positive-acknowledgement timers, and any retransmission buffer (CFDP 4.6.4). Profile D
  in section 12 implements Class 2 in software. A VHDL retransmission store remains
  roadmap phase 6 and is not part of this core.
- Transaction closure. The Closure Requested flag is `0`. The sender issues its Notice of
  Completion when the EOF PDU has been handed to the unitdata layer (CFDP 4.6.3.2.1) and
  does not run the Check timer (CFDP 4.6.3.2.2 to 4.6.3.2.4).
- A receiving entity in the FPGA (CFDP 4.6.1.2, 4.6.3.3). Reassembly and the checksum check
  of a Class 1 dump are the ground entity. A behavioural receiver in the testbench is part
  of the verification architecture (section 9). Profiles E and F receive an upload in
  software (section 12.6). A VHDL receiver remains roadmap phase 5.
- Record continuation state and segment metadata (CFDP 4.6.1.1.5, 5.3).
- Suspend, resume, and link-opportunity freeze (CFDP 4.11.2.4, 4.12). Backpressure on the
  PDU port holds the open PDU until the link takes it.
- Store-and-forward waypoints and the extended procedures. Issue 5 of the standard removes
  the extended procedures.
- The Unitdata Transfer binding itself: Space Packets (CCSDS 133.0-B-2, OpenSPP),
  Encapsulation Packets (CCSDS 133.1-B-3), or a mission frame on the Aurora link. The core
  delivers one CFDP PDU per `TLast` (D2).
- The flash controller: addresses, page size, bad blocks, and the read pipeline.

### Target technology

Vendor-independent VHDL-2008. The file port and the PDU port are AXI4-Stream, with a
generic width of 1, 2, 4 or 8 octets per beat. The management port is AXI4-Lite. The core
runs in one clock domain. At 8 octets per beat and a 200 MHz clock the port rate is
1.6 GB/s, before the PDU headers. The header cost is a few beats per segment (section 6).

### Project

OpenDelivery belongs to the Open Space HDL family (entity prefix `odl_`, VHDL library
`opendelivery`). It builds on the Open Logic fault-tolerant fork for the CRC and the
AXI4-Lite slave. Coding rules are in [conventions.md](conventions.md). The order of work
is in [roadmap.md](roadmap.md).

### References

| Ref | Document |
| --- | --- |
| \[CFDP\] | CCSDS 727.0-B-5, CCSDS File Delivery Protocol, Recommended Standard, Issue 5, July 2020 |
| \[SPP\] | CCSDS 133.0-B-2, Space Packet Protocol, Issue 2, June 2020. The intended unitdata binding, outside this core |
| \[TC\] | CCSDS 232.0-B-3, TC Space Data Link Protocol, Issue 3, September 2015. Referenced by CFDP 4.1.3 for the PDU CRC |
| \[OLO\] | Open Logic VHDL library, fault-tolerant fork |

Clauses of \[CFDP\] are cited as CFDP 4.6.1.1.9. Tables are cited as CFDP table 5-1.

| Term | Meaning |
| --- | --- |
| FDU | File delivery unit: the file, plus the metadata that describes it (CFDP 1.3) |
| PDU | CFDP protocol data unit: header plus data field (CFDP 5.1) |
| Class 1 | Unacknowledged service. One copy of each PDU, no retransmission |
| Transaction | One copy operation, named by the source entity ID and the transaction sequence number |
| FSS | File-size sensitive: a 32-bit integer when the large-file flag is `0`, a 64-bit integer when it is `1` (CFDP 5.1.10) |
| LV | Length-value object: one length octet, then that many value octets (CFDP table 5-2) |
| UT | Unitdata Transfer service, the layer that carries one PDU to the peer entity (CFDP 4.5) |
| Progress | For a bounded send in offset order, the number of file octets placed in File Data PDUs that the UT has accepted |
| SSMM | Solid State Mass Memory. Its flash reader or its Linux host is outside the core |
| Filestore | The local mapping from a file name to octets (CFDP 2.3.5). Upstream of the file port |
| Profile | One host arrangement of section 12: where the octets come from, who builds the PDUs, which unitdata binding carries them |

## 2 Class 1 functional overview

A Class 1 copy sends three kinds of PDU, in this order (CFDP 4.6.1.1):

1. One Metadata PDU (directive code `07` hex). It names the file at both ends, gives the
   file size when the size is known, and names the checksum algorithm.
2. File Data PDUs (PDU type File Data). Each one carries the octet offset of its first file
   octet and the file octets themselves. The sender chooses the segment size. The standard
   does not require the segments to be equal, ordered, or contiguous.
3. One EOF PDU (directive code `04` hex). It carries the condition code, the 32-bit
   checksum of the file, and the number of file octets transmitted.

The ground entity creates the destination file, writes each segment at its offset, and
finishes when the EOF PDU arrives. It recomputes the checksum and compares the file size
(CFDP 4.6.1.2.7, 4.6.1.2.8). A missing segment leaves a hole. Class 1 does not fill the
hole. The checksum comparison is how the ground detects that the file is incomplete. The
sender has already finished: it does not learn about the hole (CFDP 2.3.1).

This core sends the segments in order, starting at offset 0, because the flash reader
produces the file in order. The offsets in the PDUs are still absolute. A lost PDU does
not shift the bytes of the next PDU. The ground reassembles by offset, not by arrival
order and not by assuming equal gaps.

### Service class and flags

Every PDU of a transaction uses the same header flags:

| Field | Value | Reason |
| --- | --- | --- |
| Version | `001` | CFDP version 2, the version of issue 5 (CFDP table 5-1). Issue 4 used version `000` and has no large-file flag, no CRC flag and no checksum type |
| Direction | `0` | Toward the file receiver |
| Transmission mode | `1` | Unacknowledged |
| Segmentation control | `0` | Record boundaries are not preserved. The flag is ignored on a File Directive PDU |
| Segment metadata flag | `0` | No segment metadata, on File Data PDUs as well as on directives |
| Closure requested | `0` | The sender completes on EOF. The flag sits in the Metadata PDU, not in the header |
| Checksum type | `0`, `2` or `15` | Modular checksum, CRC-32C, or the null checksum. Selected per transaction (D7) |

The large-file flag is chosen per transaction (D4). The CRC flag is a static generic (D5).

### PDU header

The header fields are transmitted in the order of CFDP table 5-1. Within an octet the most
significant bit is transmitted first. The first octet is:

| Bits | Field |
| --- | --- |
| 7 to 5 | Version |
| 4 | PDU type: `0` File Directive, `1` File Data |
| 3 | Direction |
| 2 | Transmission mode |
| 1 | CRC flag |
| 0 | Large-file flag |

The next two octets are the PDU data field length, most significant octet first. The length
counts the data field only, in octets, including the CRC when the CRC flag is `1`
(CFDP 4.1.3.2). It does not count the header. The length is 16 bits, so the data field is
at most 65535 octets.

The fourth octet is:

| Bits | Field |
| --- | --- |
| 7 | Segmentation control |
| 6 to 4 | Entity ID length, as the number of octets minus one. `000` means one octet |
| 3 | Segment metadata flag |
| 2 to 0 | Transaction sequence number length, as the number of octets minus one |

Then, with no padding between them: the source entity ID, the transaction sequence number,
and the destination entity ID. Both entity IDs in one PDU have the length given in the
header. The lengths are static generics of the core (D6). They are the same in every PDU
the core sends.

The smallest header, one-octet entity IDs and a one-octet sequence number, is 7 octets.
A flight configuration with one-octet entity IDs and a four-octet sequence number is
10 octets.

### Metadata PDU

The data field starts with directive code `07` hex, then the parameters of CFDP table 5-9,
and nothing after the destination file name. This core sends no option TLVs (D7).

| Field | Size | Content |
| --- | --- | --- |
| Directive code | 8 bits | `07` hex |
| Reserved | 1 bit | `0` |
| Closure requested | 1 bit | `0` |
| Reserved | 2 bits | `00` |
| Checksum type | 4 bits | `0000` modular, `0010` CRC-32C, or `1111` null |
| File size | FSS | Octet length, or all zeroes when the length is not known yet |
| Source file name | LV | Opaque octets. Length 0 omits the value |
| Destination file name | LV | Opaque octets. The name the ground gives the reassembled file |

The two reserved fields and the closure bit share the first parameter octet:
`0000cccc` for checksum type `cccc`.

### File Data PDU

The data field is the offset (FSS) and then the file octets (CFDP table 5-14). The segment
metadata octet is absent because the segment metadata flag is `0`.

The segment size of every PDU except the last is `SegmentOctets`, a register checked
against the limits in section 6. The offset of the first segment is 0. Each following
offset is the previous offset plus the number of file octets in the previous PDU. The last
segment holds the remaining octets and may be shorter. An empty file produces no File Data
PDU (CFDP 4.6.1.1.9, case of a file whose last octet has already been sent, which is true
of a file of length 0 at the start).

`SegmentOctets` is a multiple of 4. Combined with an offset that starts at 0, every segment
except a short tail starts on a 4-octet boundary and has a length that is a multiple of 4.
The modular checksum can then add whole words as the octets go by. The tail, when the file
length is not a multiple of 4, is padded with zero octets in the checksum word only. Those
pad octets are not transmitted (CFDP 4.2.5, note 2). The core does not use the unaligned
case of note 1, because it never starts a segment at an offset that is not a multiple of 4.

### EOF PDU

The data field is CFDP table 5-6. On a successful transaction the condition code is `0000`
(No error), the spare nibble is `0000`, the checksum is the checksum of the file, and the
file size is the number of file octets transmitted. The fault-location TLV is omitted when
the condition code is No error.

On a cancel, the condition code is `1111` (Cancel.request received). The file size is the
progress, counting only File Data PDUs the UT has accepted in full. The checksum covers
those same octets (CFDP 4.11.2.2.2). The fault-location TLV is present and carries the
source entity ID, which is the entity that cancelled the transaction (CFDP table 5-6). The
TLV type is `06` hex (CFDP 5.4.6). Its value has the same length as the entity ID in the
header.

### Checksum

The modular checksum (type 0) is a 32-bit sum (CFDP 4.2.5):

- the accumulator starts at zero;
- the file is taken as big-endian 4-octet words from offset 0;
- the sum is modulo 2^32, so a carry out of the high octet is discarded;
- a final word of 1, 2 or 3 octets is padded with zero octets on the right.

Annex F of the standard is the worked numerical example. For the 15 octets
`00 01 02 03 04 05 06 07 08 09 0a 0b 0c 0d 0e` the four words are `00010203`, `04050607`,
`08090a0b` and `0c0d0e00`, and the sum is `181c2015` hex. A sender that uses a segment
size of 8 octets transmits the first 8 octets at offset 0 and the last 7 at offset 8, and
reaches the same sum. The null checksum (type 15) sets the field to zero and adds nothing.

The checksum is inserted in the EOF PDU (CFDP 4.2.3.1). It is computed as the file octets
pass the core. The file is not read a second time.

### CRC-32C file checksum

CFDP 4.2.2.5 recommends a checksum stronger than the modular sum for the integrity of a
large file. The algorithm this core implements for that recommendation is CRC-32C,
checksum type 2 in the SANA registry that CFDP annex C creates. The procedure is RFC 4960
appendix B: the Castagnoli polynomial `1EDC6F41` hex, reflected, initial register all ones,
result inverted. The input is the file octets in order. A wide beat feeds lane 0 first (P6).
The 32-bit result occupies the same EOF checksum field as the modular sum.

A transaction selects one algorithm. Selecting type 2 means the EOF carries the CRC-32C
and the modular sum is not the value transmitted for that file. Selecting type 0 means the
EOF carries the modular sum of section 2. The core computes the selected one as the octets
pass, so neither choice stores the file (D3). The Metadata checksum-type field and the EOF
field always agree.

This file checksum is not the PDU CRC of section 2. The PDU CRC is two octets appended to
each PDU when `Crc_g` is enabled (CFDP 4.1.3). CRC-32C is one 32-bit word inside the EOF
PDU and covers the reassembled file.

Proximity-1 CRC-32 (type 1) and the IEEE 802.3 CRC-32 (type 3) are the other CRCs in the
same registry. This core does not compute them. A type other than 0, 2 or 15 is rejected
at start.

### CRC

When the CRC generic is enabled, the CRC flag is `1` and each PDU ends with the two-octet
Telecommand CRC of CFDP 4.1.3. The CRC is computed from the first header octet through the
last data octet before the CRC, and its two octets are included in the data field length.
The polynomial, the initial register value and the test vectors are fixed in the
specification of `odl_crc`, from the Telecommand algorithm CFDP 4.1.3 cites. When the
generic is disabled, the flag is `0` and no octets are appended.

The CRC protects one PDU. The file checksum protects the reassembled file. They answer
different losses: a corrupted PDU is discarded by the ground parser, a missing PDU fails
the file checksum.

### What the ground needs

For each transaction the ground needs:

- the destination file name and the checksum type, from the Metadata PDU;
- every File Data segment, stored at its offset;
- the EOF file size and checksum.

The source file name is informational. It identifies the object in the mass memory. The
destination file name is the name of the file the ground writes. Both are opaque octets.
The core does not interpret them as text.

A bounded transaction puts the same length in the Metadata PDU and in the EOF PDU, provided
the read completes. An unbounded transaction puts zero in the Metadata file size, sets the
large-file flag, and puts the counted length in the EOF PDU (CFDP table 5-9, 4.6.1.1.9 c).
The EOF length is the one the ground uses as the file length.

### Worked PDU contents

Informative packing for a 15-octet file, checksum type 0, CRC disabled, small file,
one-octet entity IDs, sequence number `07` hex, source entity `01` hex, destination entity
`02` hex, source name `a`, destination name `b`, segment size 8. The header of a directive
PDU is `24 00 LL 00 01 07 02`, and the header of a File Data PDU is `34 00 LL 00 01 07 02`,
where `LL` is the two-octet data field length. `24` hex is version `001`, directive,
toward the receiver, unacknowledged, no CRC, small file.

| PDU | Data field length | Data field after the header |
| --- | --- | --- |
| Metadata | 10 | `07 00 00 00 00 0f 01 61 01 62` |
| File Data, offset 0 | 12 | `00 00 00 00` then `00 01 02 03 04 05 06 07` |
| File Data, offset 8 | 11 | `00 00 00 08` then `08 09 0a 0b 0c 0d 0e` |
| EOF | 10 | `04 00 18 1c 20 15 00 00 00 0f` |

The Metadata size field is `00 00 00 0f`. The EOF checksum is `18 1c 20 15` hex, from
section 2. The fourth header octet is `00` because both length fields (octets minus one)
are zero and both flags in that octet are zero.

## 3 Design drivers

| Driver | Consequence |
| --- | --- |
| The file is read from flash as it is sent, at the rate of the downlink | The core streams. A bounded file is not stored. An unbounded segment is held until its length is known, and that hold is at most one segment (D3) |
| Class 1 does not retransmit | No retransmission RAM. A lost PDU is the ground's checksum failure |
| The ground must rebuild one file | Every File Data PDU carries an absolute octet offset, and the EOF PDU carries the length and the checksum (D1) |
| The flash reader and the serial link already exist | The core has an octet-stream file port and an octet-stream PDU port. Flash addresses and the Aurora framing are outside (D2) |
| A dump may be longer than 4 GiB, or its length may be known only at the end of the read | Large-file flag and an unbounded mode, selected per transaction (D4) |
| The header is defined in octets and the port is several octets wide | A width generic, with `TKeep` on a short final beat, and segments aligned so the checksum words fall on whole beats (D8) |
| Radiation | The checksum accumulator, the offset and the sequence number are registers. The synthesis tool triplicates them with the rest of the logic. The core instantiates no RAM primitive. The unbounded hold is still an array of `MaxSegmentOctets_g` octets inside the session state, 32768 flip-flops at the default 4096, including in a build that never sets the unbounded bit (D3) |

## 4 Design goals

1. A ground Class 1 entity that implements CFDP issue 5 can reassemble the file from the
   PDU stream alone.
2. With a peer that is always ready, the file port accepts data on every clock except the
   beats that carry a PDU header, a File Data offset, a CRC, or the Metadata and EOF PDUs.
3. The file is read once. The checksum and the CRC are updated as the octets pass.
4. One transaction is one session: parameters, then Metadata, then file data, then EOF.
5. Every clause in section 1 has one owner block (section 10).

## 5 Design principles

| ID | Principle | Rule for the implementation |
| --- | --- | --- |
| P1 | One protocol function per block | A block owns one function of \[CFDP\]. No clause in section 10 has two owners. |
| P2 | Streams | The file port and the PDU port are valid/ready AXI4-Stream. `TLast` ends the file or the PDU. A start, a cancel and a completion are one-cycle pulses. |
| P3 | One clock | Every block uses `Clk`. A flash reader on another clock crosses through an external FIFO before the file port. |
| P4 | One management port | Session parameters, the sequence number and the counters live in one AXI4-Lite register file. |
| P5 | No file buffer | A bounded file is not stored. The file port waits while a header, an offset or a CRC is emitted. An unbounded segment is held only until its length is known, at most one segment (D3). |
| P6 | Octet order on a wide bus | Byte lane 0 of a beat is the earliest octet. A short beat uses `TKeep`, with the kept lanes contiguous from lane 0. |
| P7 | The PDU is the stream packet | `TLast` marks the last octet of one CFDP PDU. The unitdata binding is what turns that into a Space Packet or a link frame. |
| P8 | Complete PDUs only | A PDU is either not started or finished, including its CRC. Cancel and the end of the file take effect at a PDU boundary. |
| P9 | An independent PDU model | Testbenches build the expected PDU in a model that does not instantiate the RTL. The checksum vector of annex F is part of that model. |

## 6 Architecture overview

```mermaid
flowchart LR
  subgraph tx [Class 1 sending entity]
    TX1[TX-1 Session control]
    TX2[TX-2 Segmenter]
    TX4[TX-4 Checksum]
    TX3[TX-3 PDU builder]
    TX5[TX-5 PDU CRC]
    TX1 --> TX2
    TX2 --> TX3
    TX4 --> TX3
    TX3 --> TX5
  end
  FileIn[File octets] --> TX2
  TX2 --> TX4
  TX5 --> PduOut[CFDP PDUs]
  MG[MG-1 Register file] --- TX1
  MG --- TX3
```

TX-1 and TX-2 are the two functions of `odl_send`. TX-1 starts a transaction from the
register file, counts accepted file octets, and walks the sequence Metadata, File Data, EOF.
TX-2 cuts the file stream into segments. TX-4 adds each accepted file octet into the checksum.
TX-3 writes the header and the directive or offset fields. TX-5 appends the CRC when the
generic enables it. The octets of a bounded file are not stored: they move from the file port
to the PDU port through TX-2 and TX-3, and the file port stalls while TX-3 emits octets that
are not file data. An unbounded segment is held in `odl_send` until `SegmentOctets` or `TLast`
makes its length known, and is then drained.

On a successful bounded transaction the sequence is:

1. The registers hold the destination entity ID, both file names, the checksum type, the
   segment size, and the file size. The unbounded bit is 0.
2. A start pulse allocates the transaction sequence number and emits the Metadata PDU.
   The file size in that PDU is the register value. The large-file flag follows D4.
3. The file port is read for exactly that many octets. Each full segment becomes one File
   Data PDU. The last short segment, if any, becomes the last File Data PDU.
4. The EOF PDU carries condition `0000`, the checksum, and the same file size.
5. A one-cycle completion pulse is raised after the UT accepts the last octet of the EOF
   PDU. The sequence number increments.

An unbounded transaction sets the unbounded bit. The Metadata file size is zero and the
large-file flag is `1`. `TLast` on the file port ends the file. The EOF size is the number
of octets accepted.

A cancel pulse takes effect at the next PDU boundary (P8). The core then emits an EOF PDU
with condition `1111`, the progress, and the checksum of the octets already sent in completed
File Data PDUs. A cancel while the core is idle is ignored. A cancel before the first octet
of the Metadata PDU has been accepted sends no PDU. The sequence number is still consumed,
so a transaction ID is never reused (CFDP 4.4.2).

On a bounded file, `TLast` marks the beat that completes the declared length. An earlier
`TLast` is an error at the file port. It does not become a cancel. On an unbounded file,
`TLast` ends the file and the EOF carries the counted length.

A second start while a transaction is open is ignored and counted.

### Port data formats

The file port and the PDU port carry `DataOctets_g` octets per beat. Lane 0 is the earliest
octet. `TKeep` is one bit per lane and is all ones except on a beat that ends a PDU or the
file short of a full beat. `TLast` on the file port marks the last file octet. `TLast` on
the PDU port marks the last octet of one CFDP PDU, which is the last CRC octet when the CRC
is enabled and otherwise the last data octet.

`TUser` of the PDU port is constant for the PDU:

| Bit | Field |
| --- | --- |
| 0 | PDU type: `0` File Directive, `1` File Data |
| 1 | `1` on the EOF PDU that ends the transaction |

The bits are a convenience for the unitdata binding and for the testbench. They repeat
information that is already in the header.

### Architecture decisions

| ID | Decision | Reason |
| --- | --- | --- |
| D1 | The on-wire format is CFDP issue 5, version `001`, Class 1, unstructured file, segments in order from offset 0 | Issue 5 is the issue that defines the large-file flag and the checksum type. Absolute offsets are what a ground entity needs after a loss |
| D2 | The unitdata binding is outside the core. `M_Pdu` carries one CFDP PDU per `TLast`. The intended binding is one Space Packet per PDU, through OpenSPP | CFDP 4.5 delivers a PDU to a UT SAP. The packet header, the APID and the Aurora framing are properties of the link, and they must not be rewritten into the CFDP header |
| D3 | A bounded file is not stored. Emitting a header, an offset or a CRC stalls the file port. An unbounded segment is held, at most one segment, until its data field length is known, and is then drained. A flash reader that cannot pause mid-page places its own FIFO in front of the file port | A file buffer would be a second mass memory. The unbounded hold exists because TX-3 writes the data field length before the file octets. Header insertion is a few beats (P5) |
| D4 | The large-file flag is chosen per transaction. A bounded size that fits in 32 bits uses 32-bit FSS fields. A larger bounded size, and every unbounded transaction, uses 64-bit FSS fields. An unbounded Metadata size is zero; the EOF size is the count | CFDP table 5-1 requires the flag when the size does not fit in 32 bits, and for every unbounded file. One bitstream then dumps both small products and multi-gigabyte images |
| D5 | `Crc_g` is static. Enabled, every PDU has the two-octet CRC and the CRC flag set. Disabled, neither is present | The ground configuration has to match for the whole mission phase. A static generic keeps the length of every PDU a constant function of its file-data length |
| D6 | Entity ID length and transaction sequence number length are generics, from 1 to 8 octets, fixed for a build. The source entity ID is a register. The destination entity ID is a register sampled at start | CFDP 5.1.4. The header of every PDU in a build has the same length, which keeps TX-3 a fixed shift |
| D7 | The Metadata PDU ends after the destination file name. Closure requested is `0`. The checksum type is 0, 2 or 15, chosen per transaction. The EOF checksum field carries the modular sum, the CRC-32C, or zero, and no other value | CFDP 4.2.2.5 recommends a check stronger than the modular sum for a large file. Type 2 is that check. Type 0 stays available for a peer that implements only the mandatory algorithm. Type 15 remains the choice when a mission wants a fixed EOF field. Types 1, 3 and 4 to 14 are outside this core |
| D8 | `DataOctets_g` is 1, 2, 4 or 8. `SegmentOctets` is a multiple of 4 and of `DataOctets_g`, and the resulting data field length, including the offset and the CRC, is at most 65535 | The checksum words then align with beats (section 2). The 16-bit data field length is the limit of CFDP table 5-1 |
| D9 | One transaction at a time. Start while busy is ignored. The sequence number is a register, incremented when the transaction completes or is cancelled, and writable so the integrator can restore it after reset | CFDP 4.4. A dump is one file. The register is the way the numbers survive a reconfiguration |
| D10 | Cancel takes effect at a PDU boundary. The open File Data PDU, if its first beat has been accepted, is finished and counted. The next PDU is the EOF cancel. On a bounded file, `TLast` is legal only on the beat that completes the declared length | P8. A partial PDU on the wire cannot be withdrawn. CFDP 4.11.2.2 defines the EOF the sender issues. An early `TLast` is a producer error, not a cancel |
| D11 | The core has no inactivity timer and no transmission-opportunity freeze. A UT that is not ready holds the current beat | Class 1 without closure has no timer at the sender (CFDP 4.6.3.2.1). The link's ready signal is the flow control the datapath already has |
| D12 | File names are at most `NameOctets_g` octets each, default 64, written to the register file before start. A length of 0 sends an LV with no value | CFDP table 5-2 limits an LV value to 255 octets. 64 covers a dump name without a second memory |

### Clock and reset

`Clk` clocks every block. `Rst` is synchronous and high-active. The integrator synchronises
an asynchronous reset onto `Clk` before the pin. `Rst` returns the session to idle, clears
the checksum and the octet count, and does not change the sequence number, the entity IDs,
the names or the segment size. Those are configuration. A reset during a PDU aborts the PDU
without an EOF: the UT sees a stream that ends only by `TLast`, so the integrator resets
the packet framer as well.

### Segment size

The data field of a File Data PDU is the offset, then the file octets, then two CRC octets
when `Crc_g` is true. The offset is 4 octets for a small file and 8 octets for a large file.
`SegmentOctets` must leave room in the 65535-octet data field in both cases, so the
register file rejects a value above 65535 minus 8 minus 2, and rejects a value that is not
a multiple of 4 and of `DataOctets_g`. The smallest accepted value is the least common
multiple of 4 and `DataOctets_g`, which is 4 when the width is 1, 2 or 4, and 8 when the
width is 8.

With a segment of 4096 octets and an 8-octet bus, the header and the offset are two or
three beats and the CRC is one beat, against 512 beats of file data. The file port is busy
with file octets for more than 99 percent of the clocks while the UT stays ready. Metadata
and EOF are one PDU each per transaction, independent of the file length.

### Internal interfaces

| Interface | Between | Payload | Handshake |
| --- | --- | --- | --- |
| File stream | File port, TX-2 | File octets, `TLast` on the last file octet, `TKeep` on a short tail | AXI4-Stream |
| Segment stream | TX-2, TX-3, TX-4 | The same octets, plus the offset of the first octet of this segment and a last-segment flag | Valid/ready |
| PDU body | TX-3, TX-5 | Header and data field, without the CRC | Valid/ready, `TLast` on the last data octet |
| PDU stream | TX-5, PDU port | Complete PDU, `TLast` on its last octet | AXI4-Stream |
| Session | MG-1, TX-1 | Start, cancel, completion, progress, condition code | Pulses and levels |

TX-4 observes the segment stream. It does not sit in the octet path, so the checksum
addition is not a pipeline stage the file data has to wait for. The EOF PDU is held until
the checksum of the last accepted segment is valid, which is the cycle that segment's last
beat is accepted.

## 7 Building block specifications

Each block lists what it does, the Open Logic entities inside it and the clauses it owns.

### 7.1 Sending path

| ID | Block | Entity | Responsibility | Open Logic | Clauses |
| --- | --- | --- | --- | --- | --- |
| TX-1 | Session control | `odl_send` | Allocates the sequence number, samples the session registers, orders Metadata then segments then EOF, applies cancel at a PDU boundary (D9, D10, D11), raises the completion pulse | none | CFDP 4.4, 4.6.1.1.1, 4.6.1.1.2, 4.6.1.1.9, 4.6.3.1, 4.6.3.2.1, 4.11.2.2 |
| TX-2 | Segmenter | `odl_send` | Cuts the file into `SegmentOctets` segments from offset 0, shorter on the tail. Stalls the file port while TX-3 is not taking file octets. Stops at the declared size. On an unbounded file, holds the segment until `SegmentOctets` or `TLast` | none | CFDP 4.6.1.1.4, 4.6.1.1.5, 4.6.1.1.7 |
| TX-3 | PDU builder | `odl_pdu` | Writes the header of section 2, the Metadata parameter field, the File Data offset, and the EOF parameter field. Emits file octets unchanged between the offset and the end of a File Data PDU | none | CFDP 5.1, 5.2.1, 5.2.2, 5.2.5, 5.3 |
| TX-4 | Checksum | `odl_checksum` | The file checksum selected for the transaction: modular sum of section 2, CRC-32C of section 2, or zero when the type is 15. The modular sum pads the last partial word with zero octets in the sum only | none | CFDP 4.2.2.3, 4.2.2.4, 4.2.2.5, 4.2.3.1, 4.2.5 |
| TX-5 | PDU CRC | `odl_crc` | When `Crc_g` is true, appends the two-octet Telecommand CRC and includes it in the length TX-3 already wrote. When `Crc_g` is false, passes the PDU through | `olo_base_crc` | CFDP 4.1.1, 4.1.3 |

TX-3 writes the data field length in the header before the file octets of that PDU, which
it can do because the segment length, the FSS width and the CRC generic are known before
the first beat.

The fault-location TLV of an EOF cancel is built by TX-3 from the source entity ID. Its
type is `06` hex, its length is the entity ID length, and its value is the entity ID
(CFDP 5.4.6, table 5-6).

### 7.2 Management

| ID | Block | Entity | Responsibility | Open Logic | Clauses |
| --- | --- | --- | --- | --- | --- |
| MG-1 | Register file | `odl_mib` | Source and destination entity IDs, sequence number, file size, unbounded bit, checksum type, segment size, the two file names and their lengths, start and cancel, status, progress, last checksum, last condition, PDU count, rejected-start count | `olo_axi_lite_slave` | CFDP 4.3, 4.5.2 |

CFDP defines a large MIB (section 8 of the standard) for timers, NAK modes and remote-entity
tables. Those parameters belong to the procedures this core does not implement. MG-1 holds
the parameters of one Class 1 send. The UT address of the destination entity is not a CFDP
field. The packet framer or the link map owns it (CFDP 4.5.2, D2). The register description
is [hdl/odl_mib/regs/odl_regs.yml](../hdl/odl_mib/regs/odl_regs.yml). `python tools/regmap.py`
writes the VHDL package `odl_regs_pkg`, the
[register map](../hdl/odl_mib/docs/register_map.md), and `sw/odl_regs.h`.

Registers sampled at start, and held for the transaction: destination entity ID, file size,
unbounded bit, checksum type, segment size, both names. A write during a transaction is
stored and takes effect at the next start. The sequence number and the source entity ID may
be written only while the session is idle.

Status to the integrator, which is the hardware form of the service indications:

| Port or register | CFDP primitive it stands in for |
| --- | --- |
| Sequence number, valid from the start pulse until the next start | Transaction.indication (CFDP 4.4.3) |
| Completion pulse, condition `0000` | Transaction-Finished.indication, Completed (CFDP 4.11.1.1.3) |
| Completion pulse, condition `1111` | Transaction-Finished.indication, Canceled |
| Progress register | Transmission progress (CFDP 1.3) |

### Modules

A module is one group of blocks. Each module has a specification, an architecture note, a
verification plan and a verification report under `hdl/<module>/docs/`. The reports record
the GHDL runs.

| Module | Blocks | Entities |
| --- | --- | --- |
| `odl_pkg` | Field positions, directive codes, condition codes, FSS widths, CRC constants | `odl_pkg` |
| `odl_checksum` | TX-4 | `odl_checksum` |
| `odl_crc` | TX-5 | `odl_crc` |
| `odl_pdu` | TX-3 | `odl_pdu` |
| `odl_send` | TX-1, TX-2 | `odl_send` |
| `odl_mib` | MG-1 | `odl_mib` |
| `odl_core` | Top level | `odl_core` |

TX-1 and TX-2 are functions of one entity, `odl_send`. They are not separate sources.
`odl_core` connects the register file, `odl_send`, `odl_checksum`, `odl_pdu` and `odl_crc`.
The file port and the PDU port are ports of `odl_core`.

## 8 Open Logic usage

| Open Logic entity | Used in | Purpose |
| --- | --- | --- |
| `olo_base_crc` | TX-5 | The two-octet Telecommand CRC |
| `olo_axi_lite_slave` | MG-1 | Register file |

### Gaps in Open Logic

| Gap | Resolution |
| --- | --- |
| No CFDP header, no LV file name, no FSS width selection | TX-3 |
| No modulo 2^32 file checksum | TX-4 |
| CRC is computed over a byte stream and appended as two octets of the same stream | `odl_crc` around `olo_base_crc` |
| No CFDP session sequence | TX-1 |

The core does not need a packet FIFO, an arbiter or a width converter. The file width and
the PDU width are the same generic.

## 9 Verification architecture

The core follows the seven-phase module workflow of [conventions.md](conventions.md). Each
module has completed that workflow through its verification report. The reports are
simulation evidence. There is no timing closure and no laboratory transfer. The clauses
the specifications cite are section 10.

| Level | Scope | What is checked |
| --- | --- | --- |
| Model | `odl_pkg` and the shared PDU model | The worked example of section 2, octet for octet. The annex F sum `181c2015` hex. A large-file header with 64-bit FSS fields. A data field length that includes the CRC |
| Unit | `odl_checksum`, `odl_crc`, `odl_pdu`, `odl_send` | Aligned segments, a 1-octet tail, a segment size the register file must reject, Metadata with a zero-length name, EOF cancel with the fault-location TLV |
| Core | `odl_core` | Empty file (Metadata and EOF, no File Data). Bounded file whose `TLast` falls on the last octet. Unbounded file ended by `TLast`, Metadata size 0, EOF size equal to the count. Cancel before Metadata, cancel mid-file at a PDU boundary, second start ignored. Back-to-back beats with a ready peer: file-port stalls only on header, offset and CRC beats |
| Reassembly | Behavioural receiver in the testbench, fed by the PDU port | File bytes written at the PDU offsets, checksum recomputed, compared with the EOF field. One dropped File Data PDU fails the comparison and does not shift the following bytes |

The behavioural receiver is a testbench model. It is the acceptance check for the ground
procedure, and it is not synthesized. Renode co-simulation of the embedded examples, and
the Yamcs ground peer, are in the roadmap. They exercise the software and the core
together and do not replace the levels in the table.

## 10 Requirement traceability matrix

Every clause in section 1 has one owner. "Later" means a block that a later phase of the
[roadmap](roadmap.md) would add. "Ground" means the receiving CFDP entity. "User" means the
mass-memory reader and the register-file programmer. "Binding" means the unitdata layer
outside the core. Decisions D1 to D12 are in section 6. Decisions D13 to D19 are in
section 12.7.

| Clause | Title | Owner | Also involved |
| --- | --- | --- | --- |
| CFDP 2.3.1 | Unacknowledged mode does not repair losses | TX-1 | Ground detects the loss with the checksum |
| CFDP 2.3.5 | Virtual filestore mapping is a local matter | User | D14. The file port is the mapping. Filestore requests are profile D (section 12) |
| CFDP 4.1.1, 4.1.3 | PDU CRC on transmission | TX-5 | D5. Reception check is Ground |
| CFDP 4.2.2.3, 4.2.5 | Modular checksum | TX-4 | D7. Used when the transaction selects type 0 |
| CFDP 4.2.2.4 | Null checksum | TX-4 | D7 |
| CFDP 4.2.2.5 | CRC-32C, checksum type 2 | TX-4 | D7. The stronger file checksum. Placed in the EOF field in place of the modular sum |
| CFDP 4.2.2.5, 4.2.2.8 | Checksum types 1, 3 and 4 to 14 | Later | D7. A start that names one of these types is rejected |
| CFDP 4.2.3 | Insert the checksum in the EOF PDU | TX-3 | TX-4 computes it |
| CFDP 4.3 | Put.request starts the copy | MG-1 | TX-1. The start pulse is the primitive |
| CFDP 4.4 | Transaction identifier | TX-1 | MG-1 holds the sequence number (D9) |
| CFDP 4.5 | PDU forwarding and the UT SAP | Binding | D2. TX-5 presents the PDU |
| CFDP 4.6.1.1.1, 4.6.3.1 | Unacknowledged procedures at the sender | TX-1 | |
| CFDP 4.6.1.1.2, 4.6.1.1.3 | Metadata PDU contents | TX-3 | Names and size from MG-1. No option TLVs (D7) |
| CFDP 4.6.1.1.4, 4.6.1.1.5 | File Data PDUs and offsets | TX-2 | TX-3 writes the offset |
| CFDP 4.6.1.1.5.1 to 4.6.1.1.6 | Record boundaries and segment metadata | Later | Segmentation control and the segment metadata flag are `0` |
| CFDP 4.6.1.1.7 | Unstructured segmentation | TX-2 | D8 |
| CFDP 4.6.1.1.8 | Invalid file structure | Later | No record structure is observed, so the fault cannot occur |
| CFDP 4.6.1.1.9 | EOF after the data | TX-1 | TX-3 builds the EOF PDU |
| CFDP 4.6.1.1.10 | Flow label | Later | D7 |
| CFDP 4.6.1.2, 4.6.3.3 | Procedures at the receiving entity | Ground | Section 9 checks the sender with a model. Profiles E and F implement the receiver in software (section 12.6) |
| CFDP 4.6.3.2.1 | Notice of Completion on EOF when closure is not requested | TX-1 | |
| CFDP 4.6.3.2.2 to 4.6.3.2.4 | Check timer and Finished PDU | Later | Closure requested is `0`, so these clauses do not apply to this sender |
| CFDP 4.6.4 | Acknowledged mode | Later | Profile D implements it in software (section 12, D17). A VHDL store is roadmap phase 6 |
| CFDP 4.11.1.1 | Notice of Completion at the sender | TX-1 | There is no retransmission buffer to release |
| CFDP 4.11.2.2 | Cancel at the sender, EOF (cancel) | TX-1 | TX-3, D10 |
| CFDP 4.11.2.4, 4.12 | Suspend and link opportunities | Later | D11. Backpressure holds the open beat |
| CFDP 5.1 | PDU header | TX-3 | |
| CFDP 5.2.1, table 5-4, table 5-5 | Directive codes and condition codes | TX-3 | Codes other than Metadata, EOF, No error and Cancel.request are Later |
| CFDP 5.2.2, table 5-6 | EOF PDU | TX-3 | |
| CFDP 5.2.3 to 5.2.4, 5.2.6 to 5.2.8 | Finished, ACK, NAK, Prompt, Keep Alive | Later | Not produced in Class 1 without closure |
| CFDP 5.2.5, table 5-9 | Metadata PDU | TX-3 | |
| CFDP 5.3, table 5-14 | File Data PDU | TX-3 | TX-2 supplies the octets and the offset |
| CFDP 5.4 | TLV parameters | TX-3 | Only the entity-ID TLV of an EOF cancel. Other TLVs are Later |
| CFDP section 8 | MIB parameters of the full protocol | MG-1 | Only the Class 1 send parameters of section 7.2 |

## 11 Development plan

The Class 1 sender is implemented. `odl_pkg`, `odl_checksum`, `odl_pdu`, `odl_crc`,
`odl_send`, `odl_mib` and `odl_core` each have RTL and a verification report. Those reports
are the simulation evidence for the worked example in section 2. Later phases, including a
link binding and a laboratory transfer, are in [roadmap.md](roadmap.md). Host profiles, the
virtual filestore and the UDP binding are section 12. They add no VHDL to the Class 1 core.

## 12 Hosts, filestore and unitdata

The core has three ports. Each port is a boundary, and each host chooses what sits on the
outside of it.

| Port | Direction | Crossing |
| --- | --- | --- |
| File port, `S_File` | Into the core | One file as an octet stream. `TLast` ends the file. This is the filestore mapping (CFDP 2.3.5, D14) |
| Management port | Host to core | AXI4-Lite register file MG-1. Names, size, checksum type, segment size, start, cancel, progress, completion |
| PDU port, `M_Pdu` | Out of the core | One CFDP PDU per `TLast`. The unitdata binding is whatever consumes this port (CFDP 4.5, D2, D18) |

### This release

`odl_core` is the Class 1 sender of profiles A, B and C, and it is in this repository with
its verification reports. The Linux service is `fdsd`, with the control program `fdsctl`,
in `sw/fds`. `fdsd` is the software entity of profiles D and E on UDP. It builds its own
PDUs. It does not yet write MG-1 or start a transaction in `odl_core`.

The kernel module in `sw/linux` registers `/dev/fds`, holds one regular file, and reads it
with `kernel_read()`. It does not yet present those octets on `S_File`.

Profiles C and F, and the Zephyr, FreeRTOS and bare-metal drivers, are the host architecture
below. Their source is not in this release.

### Hardware layout

OpenDelivery and OpenLink are neighbours on one data plane. `odl_core` ends at the CFDP
PDU. The unitdata binding wraps that PDU as one Encapsulation Packet (CCSDS 133.1-B-3) or
one Space Packet (CCSDS 133.0-B-2, OpenSPP). OpenLink frames the packet. The radio is the
physical channel under the frame. FDS is the control plane beside this path: it programs
the core and chooses the file, and the file octets do not pass through it.

#### Downlink

The high-rate path is a Class 1 send. File octets enter `S_File`. Complete CFDP PDUs leave
`M_Pdu`, one PDU per `TLast`. Metadata, File Data from offset 0, and EOF are built in the
core, and the checksum is computed as the octets pass. The core does not build an
Encapsulation Packet, a Space Packet, or a transfer frame.

```mermaid
flowchart LR
  octets[File octets, AXI4-Stream S_File] --> core[odl_core, Class 1 sender]
  core --> pdu[CFDP PDU, AXI4-Stream M_Pdu]
  pdu --> pkt[Unitdata, EPP or Space Packet]
  pkt --> link[OpenLink, AOS or TM]
  link --> radio[Radio]
```

The producer of `S_File` is the flash session reader (profile A), the Linux file feed
(profile B), or the virtual-store read function (profile C). All three present the same
AXI4-Stream. An X-band transmitter is this direction only. AOS is the high-rate payload
frame. TM is the same chain when the ground segment expects a TM frame. At 8 octets per
beat and 200 MHz the file port is the rate this chain exists for, about 1.6 GB/s before
PDU headers (section 1).

#### Uplink

An S-band transceiver adds a TC receive path beside the AOS or TM downlink. TC is a second
frame protocol on that radio, not a mode of `odl_core`. OpenLink extracts one packet from
the TC virtual channel. The data field of that packet is one CFDP PDU. The TC packet
service is the uplink book of OpenLink; the RTL in the OpenLink architecture is the AOS
and TM packet service that this downlink uses.

```mermaid
flowchart LR
  radio[S-band transceiver] --> tc[OpenLink TC]
  tc --> pkt[Extracted packet]
  pkt --> pdu[CFDP PDU]
  pdu --> sw[Software entity, profiles E and F]
```

`odl_core` has no receive port. A VHDL receiver remains roadmap phase 5. Uploads, NAK,
Finished, directory listing, and remote put are the software entity of section 12.6.
Class 2 replies leave through the same packet ports, wrapped again as Encapsulation
Packets or Space Packets, and OpenLink frames them on the downlink. A transmitter-only
chain has no uplink, so a Class 1 hardware dump never waits for a NAK (D15).

A TC frame holds at most 1024 octets, so the uplink PDU budget is that packet size minus
the Encapsulation or Space Packet header. The downlink budget is the AOS or TM
virtual-channel packet size, which is larger.

#### Control plane

`fdsd` is the Linux control plane. `fdsctl` and an agent submit work over Varlink. The
service queues transfers, because the core runs one transaction at a time. Callers do not
build PDU headers.

```mermaid
flowchart TB
  agent[fdsctl or an agent] --> fdsd[fdsd]
  fdsd --> mg[AXI4-Lite MG-1]
  fdsd --> feed[File feed into S_File]
  feed --> core[odl_core]
  mg --> core
  core --> chain[EPP or Space Packet, then OpenLink]
  fdsd --> soft[Software PDUs, profiles D, E and F]
  soft --> chain
  soft --> net[Host transports]
```

On the hardware path, `fdsd` is the process that writes MG-1 (destination name, size,
checksum type, segment size, start, cancel) and attaches the octet source. That attachment
is not wired yet. The kernel driver holds the file. The step that pushes the octets into
`S_File` is still open. The flash controller can be the AXI master of `S_File` itself, in
which case the service writes only the registers. In both cases the VHDL builds the PDUs.

Profiles D, E, and F build the PDUs in software and do not instantiate `odl_core`. Their
flight binding writes one wrapped PDU to an OpenLink packet port, which is the `chain`
edge above. Their host transports (UDP, and the further datagram and stream bindings of
the software entity) stay off the radio and off `M_Pdu`. D18 remains the UDP binding for
a PDU the core itself emitted onto an Ethernet lab link.

VHDL owns the Class 1 encapsulation of one octet stream: Metadata, File Data from offset 0,
EOF, the selected file checksum (modular or CRC-32C), and the optional PDU CRC. Software owns the decision of which
octets those are, the name the peer should give the file, and every CFDP procedure that
needs a reply, a directory, or a second read. In this release that software is `sw/fds`
and `sw/linux`, within the limits of the section above. The embedded read function is
specified in section 12.2.

### 12.1 Profiles

Profiles A to C use the core as the sender. Profiles D, E and F are software entities. The
class and the direction are properties of the link the profile is attached to, not a mode
bit inside a shared transaction.

| Profile | File source | Who builds the PDUs | Class and direction | Unitdata |
| --- | --- | --- | --- | --- |
| A, SSMM flash | Flash controller, AXI4-Stream, one session in order | `odl_core` | Class 1, transmit only | Encapsulation Packet or Space Packet, then OpenLink AOS or TM |
| B, SSMM Linux file | Linux driver reads a filesystem object into the file port | `odl_core` | Class 1, transmit only | The same flight chain, or UDP on an Ethernet lab link (D18) |
| C, embedded send | Software read function over a virtual store | `odl_core` | Class 1, transmit. Class 2 send is open option O3 | Encapsulation Packet or Space Packet on OpenLink, or UDP |
| D, Linux entity | Linux filesystem, page cache | Linux software | Class 1 and Class 2 send, user directives | UDP, or a wrapped PDU on an OpenLink packet port |
| E, Linux upload | Linux filesystem, written at the PDU offset | Linux software | Class 1 or Class 2 receive | UDP, or OpenLink TC in and the downlink packet port out |
| F, embedded upload | Virtual store, written at the PDU offset | Embedded software | Class 1 or Class 2 receive | UDP, or an Encapsulation Packet or Space Packet |

Profile A is the flight dump. The flash controller is the master of the file port. Linux,
when the SSMM has it, writes MG-1 (destination name, size when the session length is known,
checksum type, start, cancel) and then leaves the octet path. The core computes the
checksum as the flash stream passes, which is the one-pass rule of section 3. A session
whose length is known only at the end uses the unbounded transaction of section 6.

Profile B is the same core and the same transmit-only Class 1 rules, with the Linux
filesystem as the filestore. The kernel driver resolves a file descriptor to a `struct file`
and reads it with `kernel_read()`. The copy from that read into the file port is not in the
driver yet. Userspace chooses the file, the destination name and the checksum type, starts
the transaction and waits for the completion pulse. Userspace does not build PDUs.
The SSMM transmit interface has no uplink, so this profile has no NAK to serve and no
Finished PDU to wait for. Class 2 on that interface would have nowhere to receive the
reply.

Profile C is the Zephyr, FreeRTOS and bare-metal case. Those hosts often have no
filesystem. Section 12.2 is their filestore. The software writes MG-1 and pushes or DMAs
the octets from the read function into the file port. The PDU bytes are still the core's.
This profile is not implemented in this release.

Profile D is a software CFDP entity on a Linux system that has both directions. It is how
OpenDelivery covers remote put, directory listing and Class 2. It is a second
implementation of the protocol. It follows the same header and PDU fields as `odl_pkg`,
and it does not instantiate `odl_core`. In this release that entity is `fdsd`. Section 12.4
is that split. Putting
Class 2 state into the FPGA is roadmap phase 6, and only after a mission accepts the
memory budget. The header this core emits is a Class 1 header: transmission mode
unacknowledged, closure requested `0`, EOF immediately after the data. Those PDUs are the
whole transaction. They are not the first pass of a Class 2 transaction.

### 12.2 Virtual filestore

CFDP leaves the filestore to the implementation (CFDP 2.3.5, 3.2). On Linux the filestore
is the filesystem, and the driver receives either a file descriptor (profile B) or the
path of a normal file (profile D). On Zephyr the filesystem, when `CONFIG_FILE_SYSTEM` is
enabled, is one backend. On FreeRTOS and on a bare-metal image there is no filestore until
the flight software defines one.

The embedded filestore, when those hosts are added, is a table in software:

| Field | Role |
| --- | --- |
| Name | Opaque octets, the same LV limit as `NameOctets_g`. This is the source file name written to MG-1 |
| Length | Octet count when known. Unknown selects the unbounded transaction |
| `read(ctx, offset, dst, len, nread)` | Absolute offset. A zero count is end of file |
| `write(ctx, offset, src, len)` | Profile F. Places an uploaded segment at an absolute offset. Absent on a send-only entry |
| Backend | A memory image, a flash window, a Zephyr `fs_file_t`, or a FatFs `FIL`. The table entry points at one of these |

Lookup is by name. The result of a lookup is a read function and a context, which the host
stores, and a length, which the host writes to the file-size register when it is known. The
core never sees the table. Create, delete, rename, append and
directory listing are not required to send a Class 1 file. They are profile D operations
(CFDP 5.4, filestore requests). An embedded host that later has to answer a remote listing
adds those operations to this same table. The on-wire TLVs are built by software, because
D7 keeps them out of the core.

Three backends cover the hosts in this section:

| Backend | Where the octets live | Class 1 feed | Random read for a later NAK | Upload write |
| --- | --- | --- | --- | --- |
| Memory image | A contiguous buffer | Copy from `offset` | The same copy | Store at `offset`. Holes stay zero |
| Flash window | Session data in the mass memory | Sequential page reads into the file port, which is profile A when the controller is the AXI master | A software read at the NAK offset, if the controller can read a page by address | Program the page that contains `offset`, when the controller can write by address |
| Filesystem object | Linux, Zephyr fs, FatFs | Sequential read into the file port | `kernel_read`, `fs_seek` plus `fs_read`, or `f_lseek` plus `f_read` | Write at `offset` (`pwrite`, `fs_seek` plus `fs_write`, `f_lseek` plus `f_write`) |

A stream that cannot be read twice, such as an instrument that produces each octet once,
can be a Class 1 unbounded transaction. It cannot be the source of a Class 2 retransmission.
The filestore records that property by offering a length and a read function that ignores
any offset other than the next one, and the host selects Class 1 only.

### 12.3 What each side implements

| Function | VHDL `odl_core` | Software |
| --- | --- | --- |
| Class 1 Metadata, in-order File Data, EOF | Yes | Profile D builds its own PDUs, including Class 1 when no core is in the path |
| File checksum, modular or CRC-32C, and the optional PDU CRC of a hardware transaction | Yes, as the octets pass. The EOF field carries the selected file checksum | Profile D computes the same selected algorithm while it reads the file |
| File names, size, checksum type, segment size, start, cancel | Stored in MG-1, sampled at start | Writes the registers. Profile D keeps the same fields in memory |
| Sequence number across reset | Holds the register (D9) | Restores it after reconfiguration |
| Which session or file is sent | | Resolves the name in the filestore and attaches the octet source |
| Virtual filestore, directories, remote put, remote list | | Profile D. The embedded table of section 12.2 can grow the same operations later |
| Class 2 NAK, ACK, Finished, timers | | Profiles D, E and F (D17, D19) |
| Class 1 or Class 2 upload, write at a PDU offset, checksum of the stored file | | Profiles E and F (section 12.6, D19) |
| Space Packet framing | | OpenSPP, outside the core (D2) |
| UDP framing | | Profile D, and the lab binding of section 12.5 |

The Linux SSMM software splits on the same boundary. The kernel driver owns the two
hardware ports: AXI4-Lite for MG-1, and the DMA into the file port when the source is a
Linux file. One userspace service, `fdsd`, is the only process that opens those ports.
It queues transfers, because the core runs one transaction at a time. Other programs,
including `fdsctl` and an agent, submit work over its Varlink socket. They do not build
PDU headers. The flash-session path uses only the AXI4-Lite half of the driver. The file
descriptor path uses both halves. The service is `sw/fds`. The driver does not yet feed
`S_File`, and `fdsd` does not yet start the core.

The embedded drivers, when written, own the same two ports with the primitives the RTOS
actually has. Zephyr uses a devicetree device and a `struct fs_file_t` when a filesystem is
configured, and the read function when it is not. FreeRTOS and the bare-metal driver have
only the read function. None of the three builds a PDU.

### 12.4 Class 2 and user directives

Class 2 needs an uplink. The sender keeps the file, accepts NAK and Finished, and
retransmits the named extents (CFDP 4.6.4). User directives such as directory listing and
remote put are filestore requests carried as Metadata TLVs, and they need a peer that
answers (CFDP 5.4, 3.2). Both are profile D.

The adopted shape is a Linux userspace entity:

- it reads and writes the Linux filesystem, which is its filestore;
- it builds and parses every PDU, Class 1 and Class 2, from the same field definitions as
  `odl_pkg`;
- it runs the positive-acknowledgement timers, the NAK lists and the Finished handshake;
- it sends and receives datagrams through the unitdata binding of section 12.5.

The kernel is the wrong place for those timers and for directory operations. The profile B
driver stays a Class 1 file feeder.

Two extensions are open, and neither is part of the Class 1 core:

| ID | Option | When it would be worth building |
| --- | --- | --- |
| O2 | A core mode whose File Data PDUs use transmission mode acknowledged, whose EOF is held until software asserts finish, and which accepts one segment request `(offset, length)` | Profile D must retransmit at a line rate the CPU cannot rebuild |
| O3 | The embedded virtual store drives a software Class 2 sender on Zephyr, FreeRTOS or bare metal, and that sender retransmits from `read()` | The processor is the Class 2 sender, and the link rate is within what it can segment. Profile F is the matching receiver and is adopted |

O2 is the only split in which the hardware PDUs are legal Class 2 PDUs. The Class 1 core
emits EOF by itself and marks the transaction unacknowledged, so a NAK that arrived after
that EOF would belong to a transaction the sender has already finished. Until a mission
selects O2, a Class 2 retransmission is a PDU that profile D builds and sends through the
unitdata binding, not a second pass through `odl_core`.

### 12.5 Unitdata, including UDP

CFDP 4.5 asks the unitdata service to carry one PDU to the peer entity. The service is
named by the destination entity, through the MIB, and the contents of the datagram are the
PDU. Three bindings satisfy that. The two packet bindings are the flight chain in the
hardware layout above: OpenLink frames the packet onto AOS, TM, or, in the return
direction, TC. All three sit downstream of `M_Pdu`, or, in profile D, downstream of the
software encoder.

| Binding | Shape | Role |
| --- | --- | --- |
| Space Packet, CCSDS 133.0-B-2 | One CFDP PDU as the packet user data, through OpenSPP | Flight downlink of profiles A, B and C (D2). The APID belongs to the packet. OpenLink frames the packet |
| Encapsulation Packet, CCSDS 133.1-B-3 | One PDU as the encapsulation data field | Alternative flight binding on the same OpenLink packet port. Same boundary as the Space Packet |
| UDP/IP | One PDU as the UDP payload | Profile D, and any lab or Ethernet link (D18). This binding does not enter OpenLink |

UDP preserves the unitdata properties Class 1 and Class 2 rely on: one PDU is one
datagram, and a lost datagram stays lost so that CFDP can see the hole. A TCP connection
would repair the loss below CFDP and would merge PDUs into a byte stream that needs a
second framing rule. The adopted IP binding is UDP. The UDP port and the addresses are
mission parameters of the binding, stored with the entity table, not in `odl_core`.

This design does not authenticate a PDU and does not encrypt it. CFDP over UDP, and any
TCP or MQTT binding a deployment adds around the same PDU, is protected only by whatever
the link already provides: a ground network the mission trusts, IPsec, or link-layer
security. A peer that can inject or modify a datagram can start a transaction, cancel one,
or alter a file image. The flight path is a Space Packet or an Encapsulation Packet on the
spacecraft link, which has the same assumption: the packet layer is not an authentication
boundary.

A PDU can be larger than an Ethernet MTU, because the CFDP data field may be 65535 octets.
The UDP binding sets its own ceiling on `SegmentOctets`: the path MTU, minus the IP header,
the UDP header, the CFDP header, the offset field and the CRC. The core already rejects a
segment that overflows the 16-bit data field (D8). The binding configuration uses the
tighter limit when the path is Ethernet, so the datagram does not depend on IP
fragmentation. Jumbo frames raise that ceiling and do not change the core.

Two ways to reach UDP from a hardware core:

| Path | Who wraps the PDU | Rate |
| --- | --- | --- |
| Software socket | The host DMAs `M_Pdu` into memory and sends one datagram per `TLast` | Limited by the copy into the socket. This is the lab path, and it is how a ground UDP entity receives a dump from the core during development |
| Hardware framer, open option O1 | A block after `M_Pdu` writes a fixed IP and UDP header around each PDU and presents a frame to an Ethernet MAC | Line rate, with the destination address programmed per session. The block is a binding, the same kind of neighbour as OpenSPP, and it is not part of `odl_core` |

Profile A does not need O1. Its high-rate path is the Space Packet on the serial link.
O1 is the corresponding high-rate path when the physical link is Ethernet and the octets
must not cross the processor. Profile D uses the socket, because its PDUs already exist
in memory. Profiles E and F use the same socket or Space Packet path in both directions:
file-data PDUs come in, and Class 2 replies go out.

### 12.6 Upload

An upload is a transaction whose destination is this entity. The peer sends Metadata,
File Data and EOF. This entity writes the file and, in Class 2, asks for the missing
extents. The Class 1 core has no receive port, so both upload profiles are software. They
follow the same header and PDU fields as `odl_pkg`. A VHDL receiver remains roadmap phase 5
and is a different block. Profile E is `fdsd` in this release. Profile F is not.

```mermaid
flowchart LR
  Peer[Peer sender] --> InUT[UDP or Space Packet]
  InUT --> RX[Software receiver]
  RX --> Store[Filesystem or virtual store]
  RX --> Reply[NAK, ACK, Finished]
  Reply --> InUT
```

The receiver accepts a PDU only after the header checks and, when the CRC flag is set,
after the Telecommand CRC matches. A failed check discards that PDU. The transaction
identity is the source entity ID together with the sequence number (CFDP 4.4).

On Metadata (CFDP 4.6.1.2) the receiver creates the destination file. When the Metadata
size is non-zero the file is created at that length and the unwritten octets read as
zero. When the size is zero the file grows to the highest offset written. The source name
is recorded and is not a path lookup.

On each File Data PDU the receiver writes the file octets at the absolute offset in that
PDU. A later PDU at the same offset replaces those octets. The write is `pwrite` on Linux
and `write(ctx, offset, src, len)` on the virtual store.

On EOF the receiver takes the EOF file size as the length (CFDP 4.6.1.2.7, 4.6.1.2.8),
computes the checksum named in the Metadata PDU over the stored image, modular or
CRC-32C, and compares it with the EOF field.
A hole was stored as zeros, so the sum differs from the sender's sum. That mismatch is
the Class 1 indication that the upload is incomplete. Class 1 sends no NAK and no
Finished PDU (CFDP 2.3.1).

Class 2 keeps an interval list of the offsets that have been written. The list starts as
one gap covering the whole file, or, when the Metadata size was zero, as an open extent
that becomes definite at EOF. Each accepted segment punches a hole out of that list. The
receiver sends a NAK naming the gaps that remain, acknowledges the EOF, and sends
Finished with condition No error only when the list is empty and the checksum matches
(CFDP 4.6.4, 4.6.3.3). A checksum mismatch with an empty gap list is a filestore fault,
reported in the Finished condition code. The sender's retransmissions are ordinary File
Data PDUs and take the same write path.

#### Profile E, Linux

Profile E is the receive half of the Linux software entity. It runs in the same userspace
process as profile D. The filestore is the Linux filesystem. The unitdata socket is the
one profile D already uses, UDP or a Space Packet driver, and it is bidirectional.

Userspace owns the interval list, the NAK timer, the Finished handshake and the write to
the destination file. The profile B driver is not involved: that driver only feeds the
Class 1 core, and the core does not accept incoming PDUs. An upload arrives through the
socket, not through the file port.

Class 1 and Class 2 select different procedure sets on the same write path. The
transmission-mode bit in the PDU header is what selects the set (CFDP table 5-1). A Class
1 EOF completes the transaction after the checksum comparison. A Class 2 EOF starts the
NAK and Finished exchange and leaves the transaction open until Finished has been
acknowledged.

#### Profile F, embedded

Profile F is the same receiver on Zephyr, FreeRTOS or a bare-metal image, with no Linux
and with the virtual store of section 12.2 as the filestore. One software implementation
of the receiver is the intent for all three. It is not in this release. The operating
system supplies the task, the lock around the store entry, and the device that carries the
unitdata. It does not supply a different CFDP procedure.

The store entry for an upload has a `write` at an absolute offset and a `read` back of
the same octets, because the checksum is computed from the stored image. A memory-image
backend satisfies that with one buffer. A flash backend satisfies it when the controller
can program and read a page by address. A backend that can only append, or a stream that
cannot be read back, cannot hold an upload. The Metadata size, when known, is the buffer
or the flash window reserved for the transaction. The interval list lives in RAM beside
that window, not in the FPGA.

Class 1 ends when the EOF checksum has been compared. The file remains in the store with
zeros where a PDU was lost, and the condition code is the result of the comparison.
Class 2 keeps the transaction open, emits NAK and Finished on the same binding that
delivered the file data, and applies each retransmission with `write`. The link rate has
to be one the processor can parse. A high-rate SSMM downlink is not this profile. Profile
F is the uplink into a limited processor, over UDP or over Space Packets, at a rate the
software receiver can check and store.

Profile C remains the way that processor sends a file through `odl_core`. A file that
profile F has stored can later be named in the virtual store and sent under profile C as
a Class 1 transaction. Serving a Class 2 retransmission from that store is open option
O3, which is the sender-side counterpart of profile F.

### 12.7 Decisions

| ID | Decision |
| --- | --- |
| D13 | `odl_core` is the Class 1 stream engine for every hardware profile. Filestore operations, Class 2 procedures and user directives are software |
| D14 | The file port is the only octet interface between a filestore and the core. Flash, a Linux file and a virtual-store read function are interchangeable producers of that stream |
| D15 | On the SSMM, the flight producer is the flash controller. The Linux filesystem is a second producer, through the kernel driver. Both are Class 1 and transmit-only, because that interface has no uplink |
| D16 | An embedded host without a filesystem implements the filestore as a software table of named read functions (section 12.2). The VHDL core is the same core as profile A |
| D17 | Class 2 send, directory listing and remote put are the Linux software entity of profile D. They share `odl_pkg` with the core and do not add NAK state to the FPGA |
| D18 | The unitdata binding is outside the core. The flight binding is one Space Packet per PDU. UDP is the binding for profiles D, E and F and for an Ethernet lab: one PDU per datagram, segment size limited to the path MTU |
| D19 | An upload is a software receiver (section 12.6). Class 1 writes each segment at its offset and checks the EOF checksum. Class 2 adds the gap list, NAK and Finished. Linux writes the filesystem (profile E). An embedded host writes the virtual store (profile F). `odl_core` is not on this path |

| ID | Open option, not adopted |
| --- | --- |
| O1 | Hardware UDP framer after `M_Pdu` for a line-rate Ethernet downlink |
| O2 | A Class 2 bulk mode of the core: acknowledged transmission mode, EOF on a software finish pulse, one segment per `(offset, length)` request |
| O3 | A software Class 2 entity on Zephyr, FreeRTOS or bare metal, using the virtual-store read function to serve NAKs |
