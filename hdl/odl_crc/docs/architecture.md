# odl_crc: Architecture

## 1. Place in the sender

TX-3 emits the PDU and, when `Crc_g` is true, writes a data field length that already includes two CRC
octets. `M_Pdu_Last` from TX-3 marks the last octet before the CRC. This block is TX-5. It appends the CRC
or passes the stream through.

```mermaid
flowchart LR
  Pdu[odl_pdu] --> Crc[odl_crc]
  Crc --> Out[M_Pdu]
```

## 2. CRC

The calculation is `olo_base_crc` with polynomial `1021` hex, initial value `FFFF` hex, `BitOrder_g`
`MSB_FIRST`, `ByteOrder_g` `LSB_FIRST`, no bit flip and no output XOR. `LSB_FIRST` feeds lane 0 first.
`In_Be` is the keep vector, so a short last beat does not enter the register.

`olo_base_crc_append` is not used. Its CRC must fit in one data word, and it has no byte enables. A
1-octet beat is narrower than the 16-bit CRC.

The CRC word is valid the cycle after the last data beat is accepted. The data beat is forwarded with
`M_Pdu_Last` cleared. The two CRC octets then leave in lane order, most significant octet first. A beat
that still has room after the first CRC octet carries the second octet as well, and that beat is last.
A 1-octet bus uses two CRC beats. The user bits of the PDU are copied onto those beats.

## 3. Flow control

The output register holds one beat. `S_Pdu_Ready` is 1 when the register can take a data beat on this
clock: the phase is still the PDU, and the register is empty or `M_Pdu_Ready` is 1. It is 0 while the
CRC octets are being sent. `M_Pdu_Ready` low leaves the registered beat in place.
