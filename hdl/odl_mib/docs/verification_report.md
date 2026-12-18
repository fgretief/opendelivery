# odl_mib: Verification Report

## 1. Test results

Run on 2026-12-17 with GHDL 6.0.0 (mcode) and VUnit 4.7.1: `python run.py "*odl_mib*"`.
Each test ran at two configurations: 1-octet and 4-octet data width, entity ID and sequence
width 1, CRC off, name width 8.

| Test ID | Result |
| --- | --- |
| `test_sample` | Pass |
| `test_during` | Pass |
| `test_segment` | Pass |

## 2. Summary

All 6 runs pass. Requirements MIB-01 to MIB-06 are verified.

The ID register reads `0D110001` hex. After start, the session ports show source 1, destination 2,
sequence 7, size 15, checksum type 2, segment 8, and the names `a` and `b`. A write of size,
destination, name, type, and the unbounded bit while the session is busy stays off those ports
until the next start. A sequence or source write while busy is ignored. Completion stores sequence
8, checksum `181C2015` hex, and condition `1111`. Two PDU-last pulses count as 2.

Segment 3 and segment 65528 are refused, the previous value stays, and the reject count is 2.
Segment 4 is stored. Reset keeps that segment, the sequence, both entity IDs, and the source name,
and clears the file size, the configuration register, and the counters.
