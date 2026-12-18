# odl_checksum: Specification

## 1. Overview

`odl_checksum` is TX-4, the file checksum of one Class 1 transaction. It observes the segment stream. It does not
sit in the octet path, so a beat is never stalled by the sum. The selected algorithm is the modular checksum
(CFDP 4.2.5), CRC-32C (CFDP 4.2.2.5, RFC 4960 appendix B), or the null checksum. The 32-bit result is the value
the EOF PDU carries.

## 2. Requirements

| ID | Requirement | CFDP |
| --- | --- | --- |
| CSUM-01 | `DataOctets_g` shall be 1, 2, 4 or 8. Lane 0 is the earliest octet and occupies `S_Seg_Data(7 downto 0)`. Each following lane occupies the next 8 bits. `S_Seg_Keep` is one bit per lane, contiguous from lane 0. | architecture D8, P6 |
| CSUM-02 | `S_Seg_Ready` shall be 1 on every clock. An accepted beat is `S_Seg_Valid`. `Start` samples `ChecksumType` and clears the accumulator before a beat presented on the same clock is added. | architecture section 6; D3 |
| CSUM-03 | Type 0 shall be the sum, modulo 2^32, of the big-endian 4-octet words of the accepted octets from the start of the transaction. A short final word shall be padded with zero octets on the right, and only when `S_Seg_Last` and `S_Seg_FileLast` are both 1. Those pad octets are not part of the stream. | 4.2.5 |
| CSUM-04 | Type 2 shall be CRC-32C over the accepted octets in lane order: polynomial `1EDC6F41` hex, reflected, initial register all ones, result inverted. The reflected update polynomial is `82F63B78` hex. | 4.2.2.5; RFC 4960 appendix B |
| CSUM-05 | Type 15, and any other type code, shall leave the checksum at zero. The block does not reject a type. The session does. | 4.2.2.4; architecture D7 |
| CSUM-06 | After reset, and after `Start` with no octets yet, the checksum shall be zero for types 0, 2 and 15. `ChecksumValid` shall be high for the cycle that follows the clock edge accepting a beat with `S_Seg_Last`. The registered checksum on that cycle shall include the beat. A segment that is not the end of the file shall not be padded. | architecture section 6 |

## 3. Error conditions

A `DataOctets_g` other than 1, 2, 4 or 8 fails an assertion. A `S_Seg_Keep` pattern that is not a prefix of ones
from lane 0 fails an assertion when the beat is valid. Both are integration errors. A checksum type outside 0, 2
and 15 is not an error in this block (CSUM-05).

## 4. Configuration parameters

| Generic | Legal values | Meaning |
| --- | --- | --- |
| `DataOctets_g` | 1, 2, 4, 8 | Octets per beat of the segment stream |
