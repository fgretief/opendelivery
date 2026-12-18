# odl_core: Verification Report

## 1. Test results

Run on 2026-12-18 with GHDL 6.0.0 (mcode) and VUnit 5.0.0.dev16: `python run.py "*odl_core*"`.
Each test ran at 1, 2, 4 and 8-octet beats with the modular checksum, at 4-octet beats with
CRC-32C, and at 4-octet and 8-octet beats with the Telecommand CRC appended.

| Test ID | Result |
| --- | --- |
| `test_empty` | Pass |
| `test_bounded` | Pass |
| `test_unbounded` | Pass |
| `test_cancel_before` | Pass |
| `test_cancel_mid` | Pass |
| `test_drop` | Pass |

## 2. Summary

All 42 runs pass. Requirements CORE-01 to CORE-05 are verified.

An empty file emits Metadata and EOF only. A second start, and a size write, while that
transaction is open leave the PDUs at size 0. The sequence register becomes 8. The bounded
15-octet file matches the builders. With the modular checksum and no PDU CRC it also matches
the architecture example, and the EOF checksum is `181c2015` hex. The bench receiver stores
each file octet at the offset carried in the File Data PDU, and its checksum matches. Holding
the first Metadata beat for three clocks does not change it. The file port stays stalled
through Metadata and EOF. The feeder count is 15 for a completed file and 8 after cancel.

The unbounded run sends Metadata with size 0 and the large-file flag, and the EOF size is 15.
Start and cancel in one write emit no PDU, consume the sequence number, and record condition
`1111`. Cancel after Metadata finishes the 8-octet segment and then sends EOF cancel. The
tail is not read. With the Telecommand CRC and an 8-octet beat, that cancel arrives after
the segment beat and before the PDU has finished.

Dropping the first File Data PDU in the receiver leaves octets 0 to 7 at the fill value and
writes octets 8 to 14 at offset 8. The checksum of that image does not match the EOF field.
