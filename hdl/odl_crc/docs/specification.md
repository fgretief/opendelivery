# odl_crc: Specification

## 1. Overview

`odl_crc` is TX-5, the PDU CRC. It sits on the PDU stream after `odl_pdu`. When `Crc_g` is false the beat
passes through. When `Crc_g` is true the block appends the two-octet Telecommand CRC of CFDP 4.1.3. The
data field length already counts those two octets. This block does not rewrite the header.

## 2. Requirements

| ID | Requirement | CFDP |
| --- | --- | --- |
| CRC-01 | `DataOctets_g` shall be 1, 2, 4 or 8. Lane 0 is the earliest octet and occupies bits 7 downto 0. `S_Pdu_Keep` is a prefix of ones from lane 0. A keep bit may be 0 only on the last beat of the PDU. | architecture D8, P6 |
| CRC-02 | When `Crc_g` is false, `M_Pdu` shall be `S_Pdu`. Data, keep, last and user are unchanged. | 4.1.1 |
| CRC-03 | When `Crc_g` is true, the CRC-16 shall cover the kept octets in lane order. The polynomial is `1021` hex, the register starts at `FFFF` hex, each octet enters most significant bit first, and the result is not inverted. The two CRC octets are appended, most significant octet first. `M_Pdu_Last` is 1 on the beat that carries the second CRC octet and 0 on every earlier beat. `M_Pdu_User` is copied from the PDU onto the CRC beats. A PDU that includes its CRC leaves a zero remainder. | 4.1.3 |
| CRC-04 | `M_Pdu_Ready` low shall hold the current output beat. `S_Pdu_Ready` is 0 while that beat is held, and while a CRC beat is waiting to be sent. | architecture P2 |

## 3. Error conditions

A `DataOctets_g` other than 1, 2, 4 or 8 fails an assertion. A keep pattern that is not a prefix of ones, or a
keep bit of 0 before the last beat, fails an assertion on the accepted beat. Both are producer errors.

## 4. Configuration parameters

| Generic | Legal values | Meaning |
| --- | --- | --- |
| `DataOctets_g` | 1, 2, 4, 8 | Octets per beat |
| `Crc_g` | true or false | Append the Telecommand CRC, or pass the PDU through |
