# odl_core: Specification

`odl_core` is the Class 1 sender. It has three ports: the file stream in, AXI4-Lite for the
register file, and the PDU stream out. It adds no protocol of its own. The behaviour is the
behaviour of `odl_mib`, `odl_send`, `odl_checksum`, `odl_pdu`, and `odl_crc`.

| Id | Behaviour |
| --- | --- |
| CORE-01 | AXI4-Lite is `odl_mib`. Start, cancel, the sampled parameters, status, progress, and the last checksum and condition are that register file. |
| CORE-02 | `odl_send` is the session. Its file port is the core file port. A segment beat is presented to `odl_pdu` and observed by `odl_checksum` on the same clock. The checksum ready does not stall the beat. |
| CORE-03 | `odl_pdu` builds the PDU without the CRC. `odl_crc` appends the Telecommand CRC when `Crc_g` is true and passes the beat through when it is false. The core PDU port is the output of `odl_crc`. |
| CORE-04 | The session advances when the last beat of that PDU is accepted on the core PDU port, which is the last CRC octet when `Crc_g` is true. That same accepted last beat increments the PDU count. |
| CORE-05 | `MaxSegmentOctets_g` is the largest segment the session will buffer. The register file can store any size `segmentAllowed` accepts for a large file with the CRC reserved. A stored size above `MaxSegmentOctets_g` is refused by the session. The default is 4096 octets. |

The core tests are in `hdl/odl_core/docs/verification_report.md`.
