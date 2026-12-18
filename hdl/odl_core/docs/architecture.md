# odl_core: Architecture

```mermaid
flowchart LR
  File[S_File] --> Send[odl_send]
  Axi[AXI4-Lite] --> Mib[odl_mib]
  Mib --> Send
  Send --> Sum[odl_checksum]
  Send --> Pdu[odl_pdu]
  Sum --> Send
  Pdu --> Crc[odl_crc]
  Crc --> Out[M_Pdu]
  Crc --> Send
  Send --> Mib
```

`odl_mib` holds the shadow and the latch. `odl_send` consumes the latch on start and drives
busy, done, the condition, progress, and the next sequence back. The checksum word goes to
both the session, for the EOF, and the register file, which stores it when the session completes.

The segment stream is one set of signals. `odl_send` raises valid only while the builder is
ready, so `odl_checksum` adds the octets of a beat that is actually accepted. Its ready is
anded into the session ready and is tied high inside `odl_checksum`.

`odl_pdu` stops at the last data octet. `odl_crc` is the block the link sees. The session's
PDU-finished input is that output, so a CRC beat is still part of the open PDU.
