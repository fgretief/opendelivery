# odl_checksum: Verification Report

## 1. Test results

Run on 2026-12-17 with GHDL 6.0.0 (mcode) and VUnit 4.7.1: `python run.py "*odl_checksum*"`.
Each test ran at `DataOctets_g` 1, 2, 4 and 8.

| Test ID | Result |
| --- | --- |
| `test_annex_f` | Pass |
| `test_crc32c` | Pass |
| `test_tail` | Pass |
| `test_null` | Pass |
| `test_restart` | Pass |

## 2. Summary

All 20 runs pass. Requirements CSUM-01 to CSUM-06 are verified. The annex F modular sum is `181c2015` hex
and matches `modularChecksum`. CRC-32C of those octets is `68ef03f6` hex, and of `123456789` is `e3069283`
hex. Both match `tbCrc32c`, which does not call `odl_pkg`. `python run.py "*odl_pkg*"` still passes after
`tbCrc32c` was added.
