# odl_pkg: Architecture

## 1. Contents

| Group | Items |
| --- | --- |
| Octets | `Octet_t`, `OctetVec_t` (index 0 is the first octet transmitted), `Checksum_t`, `NullChecksum_c` |
| Header | `Version_c`, PDU type, direction, transmission mode, `FixedHeaderOctets_c`, entity ID and sequence number limits, `MaxDataFieldOctets_c` (65535), `CrcOctets_c`, FSS widths |
| Codes | Directive codes of CFDP table 5-4, condition codes of table 5-5, `ChecksumModular_c`, `ChecksumCrc32c_c`, `ChecksumNull_c`, `TlvEntityId_c` |
| PDU port | `PduUserWidth_c`, `PduUserType_c`, `PduUserEof_c` |
| Lengths | `headerOctets`, `fssOctets`, `dataWidthOk`, `maxSegmentOctets`, `segmentAllowed` |
| Header | `headerByte0`, `lengthCode`, `headerByte3`, `metadataFlags`, the `hdr*` decode functions, `buildHeader` |
| Fields | `buildMetadata`, `buildFileData`, `buildEof`, `buildPdu` |
| Checksum | `checksumAdd`, `modularChecksum` |

## 2. Header representation

A header or a PDU is an `OctetVec_t` whose range starts at 0. Element 0 is the first octet on the wire. Within an
octet, bit 7 is the first bit transmitted (CFDP table 5-1).

`headerByte0` is `version(3) & pduType & direction & mode & crcFlag & largeFile`. For a Class 1 PDU toward the
receiver the direction bit is `0` and the mode bit is `1`, so a directive PDU with no CRC and a small file begins
with `24` hex, and a File Data PDU with `34` hex.

The length code in the fourth octet is the number of octets minus one (CFDP table 5-1). `buildHeader` writes the
source entity ID, the sequence number and the destination entity ID from the least significant octets of the
`unsigned` arguments, most significant of those octets first.

## 3. Checksum

`checksumAdd` is a 32-bit addition. The carry out of the high octet is discarded (CFDP 4.2.5 d). `modularChecksum`
walks the octets from the left, four at a time. The last 1, 2 or 3 octets become the high octets of the final word
and the remaining octets of that word are zero. Those pad octets are not part of any PDU.

## 4. EOF fault location

`buildEof` appends a TLV of type `06` hex when the condition code is not No error. The value is the fault entity ID
at the same width as the entity IDs in the header (CFDP table 5-6, 5.4.6). The spare nibble beside the condition
code is zero.
