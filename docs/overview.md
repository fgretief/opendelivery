# OpenDelivery protocol overview

This note covers why a spacecraft carries the CCSDS File Delivery Protocol, which transfers
OpenDelivery is written for, and where this core sits beside the other Open Space HDL cores.
The [architecture](architecture.md) is the design of the Class 1 sender. The
[roadmap](roadmap.md) is the phase list.

## What CFDP is

CFDP, CCSDS 727.0-B-5, moves a named file from one entity's filestore to another's. A
file is an octet string. The sender wraps it in Protocol Data Units: one Metadata PDU
(names, size, checksum type), zero or more File Data PDUs (an offset and the octets),
and one EOF PDU (the condition and the 32-bit file checksum). The receiver writes each
File Data PDU at the offset it carries, then checks the size and the checksum.

Two transmission modes exist. Class 1 is unacknowledged: the file is sent once, and a
loss is detected by the checksum, not repaired. Class 2 is acknowledged: the receiver
reports gaps with NAK PDUs and the sender retransmits those intervals. The same standard
also defines a virtual filestore (create, delete, rename, append, directories) and user
operations such as a remote put and a directory listing. Those are procedures on top of
the copy. They are not part of the octet stream.

The checksum in the EOF field is selected per transaction. Type 0 is the modular sum of
4-octet words. Type 2 is CRC-32C, the stronger check a mission may require for a large
file. Type 15 is the null checksum. The field is 32 bits in every case.

## Why a spacecraft needs it

Housekeeping and payload data already have a path: packets, frames, and a coding layer.
That path delivers octets. It does not name a file, it does not say where in the file an
octet belongs, and it does not give the ground a checksum of the whole product.

CFDP is the procedure that turns a memory dump, a recorded payload, or a software image
into one file a ground entity can reassemble and accept or reject. The offset in each
File Data PDU means a lost PDU leaves a hole instead of shifting every later octet. The
EOF checksum says whether the stored file is the file that was sent.

A designer uses it when the product is a file: a mass-memory session, an image to upload,
a table to put on another entity, or a directory the ground asks to see. A stream of
telemetry frames does not need it.

## Scenarios this core is for

The first scenario is a Solid State Mass Memory dump. A flash controller reads a session
in order and the downlink runs at hundreds of megabytes per second. The encapsulation
cannot be a software task, and the sender has no second copy of the file to keep for a
retry. Class 1 matches that stream: Metadata, the file octets in order from offset 0,
and EOF, with the checksum computed as the octets pass.

The same sender serves a slower host. Linux, Zephyr, FreeRTOS, and a bare-metal image
differ in where the octets come from. A Linux file and a small embedded table are still
one octet stream into the same core, still Class 1, still one transaction at a time. The
embedded drivers are specified in the architecture. `sw/freertos`, `sw/zephyr` and `sw/no-os`
are in the tree and are work in progress: they touch the scratch register and do not yet feed
the file port. The Linux service in this release is `fdsd`, in `sw/fds`. It does not yet start
the core.

A full Class 2 entity, an upload written at a PDU offset, a directory listing, and a
remote put are software beside the core. The FPGA sender does not keep the file and does
not parse an uplink. CFDP over UDP is a binding for a laboratory Ethernet link and for
that software entity: one PDU in one datagram. `fdsd` is that entity on UDP. The flight
binding of the hardware sender is one Space Packet, or one Encapsulation Packet, per PDU.

## Why this core

The core exists so the high-rate dump does not depend on a processor walking every octet.
It takes an octet stream in and produces a stream of CFDP PDUs, one PDU ending on each
`TLast`. File Data PDUs carry an absolute offset. The EOF PDU carries the selected file
checksum. A generic appends the PDU CRC. File names and the checksum type are registers
sampled when the transaction starts. Cancel ends the open transaction with an EOF at the
next PDU boundary.

The procedures that need a stored file, a gap list, or a reply stay in software. That
split is the architecture, section 12.

## Where it sits among the other cores

OpenDelivery stops at the CFDP PDU. The unit that carries the PDU, the frame around
that unit, and the serial link under the frame are other cores.

| Core | What it owns | How OpenDelivery uses it |
| --- | --- | --- |
| OpenSPP | Space Packet Protocol, CCSDS 133.0-B-2 | The flight binding. One CFDP PDU is the user data of one Space Packet |
| OpenLink | TM, AOS, and TC transfer frames | Frames one Encapsulation Packet or one Space Packet per CFDP PDU. The radio chain, and the FDS control plane beside it, are architecture section 12 |
| OpenFibre | SpaceFibre, ECSS-E-ST-50-11C | A high-rate serial link a mission may put under the packets. The PDU port is the boundary |
| OpenWire | SpaceWire | Another link under the packets, used by the reference systems. Same boundary |
| OpenRMAP | Remote memory access over SpaceWire | Reads and writes memory words. A different job from delivering a named file |
| OpenCAN | CANopen | A vehicle bus. Not on the file-delivery path |
| Open Logic | Shared VHDL: CRC, AXI4-Lite slave, fault-tolerant memories | The PDU CRC and the register file. OpenDelivery does not reimplement them |

The register file follows the OpenSPP and OpenFibre route. One YAML description,
`hdl/odl_mib/regs/odl_regs.yml`, is generated into a VHDL package, a register-map
document, and `sw/odl_regs.h`.
