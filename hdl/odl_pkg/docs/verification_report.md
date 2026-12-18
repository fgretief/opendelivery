# odl_pkg: Verification Report

## 1. Test results

Run on 2026-12-16 with GHDL 6.0.0 (mcode) and VUnit 4.7.1: `python run.py "*odl_pkg*"`.

| Test ID | Result |
| --- | --- |
| `test_worked_example` | Pass |
| `test_checksum` | Pass |
| `test_header` | Pass |
| `test_segment` | Pass |
| `test_cancel` | Pass |

## 2. Summary

All 5 test cases pass. Requirements PKG-01 to PKG-05 and PKG-TB-01 are verified. GHDL reported no warning on
`odl_pkg.vhd`, `odl_tb_pdu_pkg.vhd` or `odl_pkg_tb.vhd`.
