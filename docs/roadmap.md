# OpenDelivery Roadmap

The development follows the building blocks of the [architecture](architecture.md). A module
is done when its verification report is written and its regression is green. The Class 1
sender modules have those reports. The remaining work is phases 3 to 6.

## Technology readiness

The Class 1 sending behaviour, the PDU formats, and the VHDL blocks are fixed in the
architecture. Each sender module has RTL and a verification report from GHDL. There is no
timing closure and no laboratory transfer.

| Next level | What is needed | State |
| --- | --- | --- |
| TRL 3 | Class 1 sender verified in simulation against an independent PDU model, including the annex F checksum, an empty file, a bounded file, an unbounded stream, a cancel, and a sustained transfer at one beat per clock | The listed file cases are in the module verification reports. A sustained one-beat-per-clock run is not recorded as its own test |
| TRL 4 | Timing closure on a representative FPGA; a laboratory transfer into a ground CFDP entity that reassembles the file and checks the modular checksum; hardware test plan and test report | Open |

## Phases

| Phase | Content | Exit criterion |
| --- | --- | --- |
| 1 Foundations | Repository layout of [conventions.md](conventions.md), regression runner, `odl_pkg` (header positions, directive codes, condition codes, length limits) and a PDU model the testbenches share | The model builds the worked example of the architecture (section 2) and the annex F checksum |
| 2 Class 1 sender | `odl_checksum`, `odl_crc`, `odl_pdu`, `odl_send`, `odl_mib`, `odl_core`. Metadata, File Data and EOF for one transaction. Modular checksum, CRC-32C and the null checksum, one of them selected per transaction and carried in the EOF field. Optional Telecommand CRC. Cancel at a PDU boundary | Two ends in simulation: the core sends, the PDU model checks every field, the behavioural receiver reassembles the file and its checksum matches for both type 0 and type 2 |
| 3 Link binding | One CFDP PDU as the user data of one Space Packet, using OpenSPP, with a segment size large enough that the packet header is a small fraction of the transfer. A file-stream model stands in for the mass-memory reader | A packet capture decodes to the same file the model sent |
| 4 Hardware dump | The mass-memory reader on the file port, the packet stream on the high-rate link, a ground Class 1 receiver. Yamcs, running in a WSL image, is the ground peer for the file transfer, including a remote put and a directory listing | The ground file matches the flash image, octet for octet, for a dump long enough to wrap a 32-bit checksum accumulator at least once. A Yamcs upload and a directory listing complete against the software entity |
| 5 Receive path | On-board Class 1 receiver: accept Metadata, place File Data by offset, check EOF. Only if a later mission needs CFDP reception in the FPGA. The behavioural receiver of phase 2 is the reference | A Class 1 PDU stream is written back to an octet stream with a checksum result |
| 6 Acknowledged mode | Class 2, only with an explicit memory budget for the retransmission store. NAK, ACK, Finished and the positive-acknowledgement timers | Not planned until a mission requires retransmission |

Phase 2 is the core described in the architecture. Phases 5 and 6 change the VHDL and
need their own decisions before any RTL. Host profiles, the software virtual filestore,
the Linux Class 2 entity, the Linux and embedded upload receivers, and CFDP over UDP are
architecture section 12. They sit outside `odl_core`. Phase 5 remains a VHDL receiver, and
phase 6 remains the VHDL retransmission store. Profiles E and F cover upload in software
until a mission selects those VHDL phases.

## Modules

| Module | Blocks (architecture section 7) | Phase | Status |
| --- | --- | --- | --- |
| `odl_pkg` | Directive codes, condition codes, header field positions, FSS widths, checksum | 1 | Simulation report written |
| `odl_checksum` | TX-4 | 2 | Simulation report written |
| `odl_crc` | TX-5 | 2 | Simulation report written |
| `odl_pdu` | TX-3 | 2 | Simulation report written |
| `odl_send` | TX-1, TX-2 | 2 | Simulation report written |
| `odl_mib` | MG-1 | 2 | Simulation report written |
| `odl_core` | Top level | 2 | Simulation report written |

## Co-simulation with Renode

Renode simulates the processor and runs the guest software. It does not simulate the
VHDL. The core runs in an HDL simulator, and Renode's co-simulation plugin connects the
two. The plugin is the C# class `CoSimulated.CoSimulatedPeripheral`. Two transports exist.

| Transport | HDL simulator | How the models meet |
| --- | --- | --- |
| DPI over a TCP socket | Verilator, Questa or VCS | A SystemVerilog wrapper binds the core's pins to Renode's bus interface. Renode can spawn the simulator through `SimulationPath` |
| Verilator C++ library | Verilator only | The HDL is translated to C++ and linked as a shared library, or started as a binary that speaks the same socket protocol |

The buses that plugin implements are AHB, APB3, AXI4 and AXI4-Lite. The Verilator C++
path also implements Wishbone and the CFU interface. AXI4-Lite is the management port of
`odl_core`, so register reads and writes from the example go out as ordinary loads and
stores and arrive as AXI4-Lite cycles on MG-1. Renode is the time master: it advances the
HDL model for the ticks that belong to each transaction.

The file port and the PDU port are AXI4-Stream, which is not one of those buses. A wrapper
beside the core carries `TValid`, `TReady`, `TData`, `TKeep` and `TLast` as an external
interface on the same connection, in the same way the UART example carries `rxd` and
`txd`. The wrapper pushes the example's file octets into `S_File` and collects one PDU
from `M_Pdu` on each `TLast`.

Questa is the VHDL path, because the DPI socket is the integration that accepts a VHDL
simulator this project already uses. The Verilator library path applies once the core has
been elaborated as Verilog. GHDL remains the unit-level simulator of phase 2. It is not a
Renode backend.

Each non-Linux driver gets an example application, compiled for the processor Renode is
emulating, and loaded into a `.repl` machine whose management window is the co-simulated
core:

| Example | What it runs | What the pair proves |
| --- | --- | --- |
| `sw/zephyr/example` | The devicetree device and `odl_set_file` on `/lfs/payload.bin` | The guest's register writes and the file octets produce the PDU stream of the phase 2 model |
| `sw/freertos/example` | `odl_set_source` with a read function over the 15 octets linked into the image | The same PDU stream, with the mutex taken around the source pointer |
| `sw/no-os/example` | The same read function, no lock | The same PDU stream from a freestanding image |

The first examples keep the file bytes in the firmware image. The wrapper's captured PDUs
are compared with the shared PDU model. A later run points the wrapper's PDU output at a
UDP socket so the same example is the source entity that Yamcs receives.

## Yamcs as the ground peer

Yamcs runs in a WSL image and is the ground CFDP entity for laboratory transfers. Its
CFDP service implements Class 1 and Class 2 of CCSDS 727.0-B-5, upload and download,
between a Yamcs bucket and the remote entity. The remote entity is the software profile
under test, or the co-simulation wrapper sending one UDP datagram per PDU.

Two user operations are part of that service and are in the test plan:

| Operation | What Yamcs sends | What the onboard entity returns |
| --- | --- | --- |
| Remote put | A proxy put. The destination path is the name written into the remote filestore | The file, stored by profile E or F, then visible to a later download |
| Directory listing | A listing request for a remote path | The listing file. Yamcs parses it with its file-listing parser |

The reliable option selects Class 2. The default transfer is Class 1. Filestore-request
TLVs, remote suspend and resume, and the other user operations of CFDP chapter 6 are
outside this Yamcs service, so they are not part of the Yamcs test plan.

## Held for a later phase

| Item | Why it waits |
| --- | --- |
| Finished PDU reception and the closure-requested flag | Needs a receive path and the Check timer (CFDP 4.6.3.2). Phase 2 sets closure requested to 0, so the sender completes on EOF |
| Filestore requests, Messages to User, fault-handler overrides, flow label | TLV options in the Metadata PDU. The mass-memory dump carries file names and file data only |
| Record structure and segment metadata | The file is an octet string (CFDP 4.6.1.1.7) |
| Suspend, resume, keep-alive, prompt, NAK | Acknowledged-mode procedures (phase 6) |
| Several transactions at once | One session matches one memory dump. A second start while a session is open is rejected |
| The flash controller | The file port is the boundary. Page layout, bad blocks and the read pipeline stay in the mass-memory reader |
