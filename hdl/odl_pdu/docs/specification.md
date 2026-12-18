# odl_pdu: Specification

## 1. Overview

`odl_pdu` is TX-3, the Class 1 PDU builder. It writes the CFDP header, the Metadata parameters, the File Data
offset, and the EOF parameters. File octets pass through unchanged. The PDU CRC is not appended here. When
`Crc_g` is true the data field length includes the two CRC octets, and `M_Pdu_Last` marks the last octet
before those two.

## 2. Requirements

| ID | Requirement | CFDP |
| --- | --- | --- |
| PDU-01 | `DataOctets_g` shall be 1, 2, 4 or 8. Lane 0 is the earliest octet, in bits 7:0. `EntityIdOctets_g` and `SeqOctets_g` shall be 1 to 8. A beat's keep bits are a prefix of ones from lane 0. | architecture D6, D8, P6 |
| PDU-02 | The header shall be version `001`, direction toward the receiver, unacknowledged mode, segmentation control 0, and segment metadata flag 0. The CRC flag follows `Crc_g`. The large-file flag, the entity IDs and the sequence number come from the command. Entity IDs and the sequence number are most significant octet first. | table 5-1, 5.1.4 |
| PDU-03 | The data field length shall be the octets this block emits after the header, plus 2 when `Crc_g` is true. The block shall not emit those two CRC octets. | 4.1.3.2; architecture D5 |
| PDU-04 | A Metadata command shall emit directive `07` hex, closure requested 0, the checksum type, the file size, and the two file names as LV values. A length of 0 emits the length octet and no value. No option TLV is emitted. | table 5-9; architecture D7 |
| PDU-05 | A File Data command shall emit the offset and then `S_Cmd_SegLen` file octets taken from the segment stream. The segment stream is not read during the header or the offset. The octets are not stored. | table 5-14, 5.2.2 |
| PDU-06 | An EOF command shall emit directive `04` hex, the condition, a spare nibble of 0, the checksum and the file size. A condition other than No error shall append TLV type `06` hex whose value is the fault entity ID. `M_Pdu_User` bit 0 is the PDU type and bit 1 is 1 on EOF, both constant for the PDU. | table 5-6, 5.4.6 |
| PDU-07 | `S_Cmd_Ready` is 1 only when the block can accept a command. `M_Pdu_Ready` low holds the current output beat. `M_Pdu_Last` is 1 on the beat that contains the last emitted octet. | architecture P2, P8 |

## 3. Error conditions

An illegal width generic fails an assertion. A file command with `S_Cmd_SegLen` 0 fails an assertion. A name
length above `NameOctets_g`, or a short segment beat while file octets are still required, fails an assertion.
Those are integration errors.

## 4. Configuration parameters

| Generic | Legal values | Meaning |
| --- | --- | --- |
| `DataOctets_g` | 1, 2, 4, 8 | Octets per beat on the segment stream and the PDU stream |
| `EntityIdOctets_g` | 1 to 8 | Source and destination entity ID width |
| `SeqOctets_g` | 1 to 8 | Transaction sequence number width |
| `Crc_g` | true or false | When true, the length counts two CRC octets that this block does not emit |
| `NameOctets_g` | at least 1 | Width of the two file-name ports. The LV length can be 0 |
