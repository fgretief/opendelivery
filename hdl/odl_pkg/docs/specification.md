# odl_pkg: Specification

## 1. Overview

`odl_pkg` is the common package of OpenDelivery. It holds the directive codes, condition codes and header fields of
CCSDS 727.0-B-5 that the Class 1 sender uses, and the functions that build a PDU header, a Metadata field, a File
Data field, an EOF field and the modular checksum. Every later module and the testbenches take these definitions
from this package. The independent PDU model in `tb/odl_tb_pdu_pkg.vhd` is part of the verification environment.

## 2. Requirements

| ID | Requirement | CFDP |
| --- | --- | --- |
| PKG-01 | The package shall define version `001`, PDU type, direction and transmission mode, the directive codes of table 5-4, the condition codes of table 5-5, checksum types 0, 2 and 15, and TLV type `06` hex. | 5.1, table 5-4, table 5-5, 4.2.2.3, 4.2.2.4, 4.2.2.5, 5.4.6 |
| PKG-02 | `headerByte0` shall place version, PDU type, direction, transmission mode, CRC flag and large-file flag in that order, with the most significant bit of the octet transmitted first. `buildHeader` shall then place the 16-bit data field length, the length codes (octet count minus one), and the source entity ID, transaction sequence number and destination entity ID, each most significant octet first. The decode functions shall return those fields. | table 5-1, 5.1.4, 5.1.10 |
| PKG-03 | `buildMetadata` shall encode directive `07` hex, closure requested `0`, the checksum type, the file size (32 or 64 bits) and the two file names as LV objects. `buildFileData` shall encode the offset and then the file octets. `buildEof` shall encode directive `04` hex, the condition code, a spare nibble of zero, the checksum and the file size, and shall append an entity-ID TLV only when the condition is other than No error. `buildPdu` shall prefix the header whose data field length equals the field. | table 5-6, table 5-9, table 5-14, 5.2.2, 5.2.5, 5.3 |
| PKG-04 | `modularChecksum` shall be the sum, modulo 2^32, of the big-endian 4-octet words of the file from offset 0. A final word of 1, 2 or 3 octets shall be padded with zero octets on the right. The empty file shall sum to zero. `checksumAdd` shall be one word of that sum. | 4.2.5 |
| PKG-05 | `maxSegmentOctets` shall be the largest multiple of 4, and of 8 when the port is 8 octets, that leaves room in a 65535-octet data field for the offset and, when enabled, the two CRC octets. `segmentAllowed` shall reject 0, a width other than 1, 2, 4 or 8, and a segment that is not that multiple or does not fit. | table 5-1, 5.1.10; architecture D8 |
| PKG-TB-01 | The PDU model shall build the worked example of the architecture (section 2) and the annex F checksum without calling `odl_pkg`. | 4.2.5; architecture section 2 |

## 3. Error conditions

The functions are pure. An illegal segment size is reported by `segmentAllowed` returning false. A file name longer
than 255 octets is outside the LV encoding (CFDP table 5-2); the caller does not present one.

## 4. Configuration parameters

None.
