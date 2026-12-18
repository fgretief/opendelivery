# odl_pdu: Architecture

## 1. Place in the sender

TX-1 issues one command per PDU: Metadata, one File Data segment, or EOF. TX-2 supplies the file octets of a
File Data command. TX-5, which is `odl_crc`, sees `M_Pdu` and appends the CRC when `Crc_g` is true. The
checksum value in an EOF command is the word TX-4 has already finished.

```mermaid
flowchart LR
  Cmd[S_Cmd] --> Pdu[odl_pdu]
  Seg[S_Seg] --> Pdu
  Pdu --> Out[M_Pdu]
```

## 2. Command

`S_Cmd_Kind` is `00` Metadata, `01` File Data, or `10` EOF. The block accepts the command on a clock edge
where `S_Cmd_Ready` is 1, latches the fields, and then emits the PDU. A second command waits until the last
beat of the current PDU has been accepted.

File size, offset and the EOF size are 64-bit values. A small file transmits the least significant 4 octets.
A large file transmits 8. Entity IDs and the sequence number transmit the least significant octets of their
ports, most significant of those octets first.

`S_Cmd_SegLen` is the number of file octets in this File Data PDU. It is known before the first of those
octets, which is what lets the header carry the data field length before any file octet is emitted.

## 3. Emission

The first beat is valid the cycle after the command is accepted. The header and the parameter octets are
generated as they are shifted out. File octets are copied from
`S_Seg` onto the same beat that has room for them, after the offset. A hold of at most one beat keeps input
octets that did not fit in the output beat. Nothing else is stored.

`S_Seg_Ready` is 1 only in a cycle that consumes a segment beat. It stays 0 while the header and the offset
are in progress, and while `M_Pdu_Ready` holds the output.

`M_Pdu_User(0)` is 0 for a directive and 1 for File Data. `M_Pdu_User(1)` is 1 for EOF. Both bits are the
same on every beat of the PDU.

The data field length written in the header is the number of octets after the header, plus 2 when `Crc_g`
is true. `M_Pdu_Last` is set on the last octet this block emits, which is the last octet before the CRC.
