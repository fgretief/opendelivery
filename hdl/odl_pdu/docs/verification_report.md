# odl_pdu: Verification Report

## 1. Test results

Run on 2026-12-17 with GHDL 6.0.0 (mcode) and VUnit 4.7.1: `python run.py "*odl_pdu*"`.
Each test ran at four configurations: 1-octet beats, 4-octet beats, 1-octet beats with the CRC generic
set, and 2-octet entity IDs with a 4-octet sequence number.

| Test ID | Result |
| --- | --- |
| `test_worked` | Pass |
| `test_empty_name` | Pass |
| `test_cancel` | Pass |
| `test_crc_length` | Pass |

## 2. Summary

All 16 runs pass. Requirements PDU-01 to PDU-07 are verified. With 1-octet entity IDs, a 1-octet sequence
number and the CRC generic clear, Metadata, both File Data segments and EOF match the architecture example
octet for octet, including checksum `181c2015` hex. The same PDUs match `buildHeader`, `buildMetadata`,
`buildFileData` and `buildEof` at every configuration. A zero-length source name emits the length octet and
no value. EOF with No error has no TLV. EOF cancel carries TLV type `06` hex and the fault entity ID, and
the large-file form uses an 8-octet size. When the CRC generic is set, the header flag is set and the data
field length counts two octets that are not on the stream. Holding `M_Pdu_Ready` low keeps the beat.
