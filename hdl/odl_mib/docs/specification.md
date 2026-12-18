# odl_mib: Specification

`odl_mib` is MG-1, the register file of one Class 1 send. Software writes the transaction
parameters on AXI4-Lite. The session ports present the values sampled at start. The full
CFDP section 8 MIB (timers, NAK modes, remote tables) is not in this core.

The register addresses, fields, and the C header come from `hdl/odl_mib/regs/odl_regs.yml`.
`python tools/regmap.py` writes `hdl/odl_pkg/src/odl_regs_pkg.vhd`,
`hdl/odl_mib/docs/register_map.md`, and `sw/odl_regs.h`.

## Behaviour

| Id | Behaviour |
| --- | --- |
| MIB-01 | Destination entity ID, file size, unbounded bit, checksum type, segment size, and both names and lengths are sampled when start is accepted. A write during a transaction is stored and reaches the session ports at the next start. |
| MIB-02 | The sequence number and the source entity ID may be written only while the session is idle. A write while busy is ignored. When the session reports completion, the sequence register becomes the next sequence presented with that pulse. The sequence on the session port stays the value sampled at start until the next start. |
| MIB-03 | Start while the session is busy does not pulse start and does not resample. Cancel pulses for one clock whenever it is written. |
| MIB-04 | A segment size is stored only when `segmentAllowed` accepts it for a large file with the CRC octets reserved (`65535 - 8 - 2`, and a multiple of 4 and of `DataOctets_g`). A refused write leaves the previous value and increments the reject count. A name length above `NameOctets_g` refuses the whole configuration write the same way. |
| MIB-05 | Reset returns the session side to idle. It does not change the sequence number, either entity ID, the file names, or the segment size. File size, the unbounded bit, the checksum type, the name lengths, the counters, and the last checksum and condition return to zero. |
| MIB-06 | Status shows the live busy flag and condition. Progress is the live input. The last checksum and the last condition update when the session completes. The PDU count increments once per accepted PDU. The reject count also increments when the session reports a refused start. |

The power-on segment size is 8 octets, which is legal for data widths 1, 2, 4, and 8.
Names are stored as 64 octets. The name ports present the first `NameOctets_g` octets, with
the earliest octet in bits 7:0.
