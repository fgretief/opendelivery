# odl_send: Verification Report

## 1. Test results

Run on 2026-12-18 with GHDL 6.0.0 (mcode) and VUnit 5.0.0.dev16: `python run.py "*odl_send*"`.
Each test ran at 1, 2, 4 and 8-octet beats. The segment size is 8 octets.
Entity IDs and the sequence number are one octet. The CRC generic is false.

| Test ID | Result |
| --- | --- |
| `test_reject` | Pass |
| `test_empty` | Pass |
| `test_bounded` | Pass |
| `test_unbounded` | Pass |
| `test_cancel_before` | Pass |
| `test_cancel_mid` | Pass |

## 2. Summary

All 24 runs pass. Requirements SEND-01 to SEND-08 are verified. The harness instantiates `odl_pdu` and
`odl_checksum`, and the bench compares the PDU stream with `buildHeader`, `buildMetadata`, `buildFileData`
and `buildEof`.

An illegal checksum type and a segment size of 3 pulse `BadStart` and leave the session idle. An empty
file emits Metadata and EOF only. A second start while that transaction is open pulses `StartIgnored`,
and the sequence number advances once, from 7 to 8. The bounded annex F file matches the architecture
example octet for octet, including checksum `181c2015` hex. The file port stays stalled through Metadata.
The same octets with the unbounded bit set use a zero Metadata size, the large-file flag, and an EOF size
of 15. Cancel on the cycle after start emits no PDU, pulses `Done` with condition `1111`, and still
consumes the sequence number. Cancel after Metadata keeps the first 8-octet segment and finishes with
EOF cancel, checksum `0406080a` hex and size 8. The remaining 7 octets are not read.
At 8 octets that segment is one beat, so the cancel lands after the beat has been forwarded.
