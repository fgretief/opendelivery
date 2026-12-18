# odl_pkg: Verification Plan

## 1. Overview

The package is verified against the worked example in the architecture (section 2) and against the checksum words
of CFDP annex F. Those octets are written in the testbench. `tb/odl_tb_pdu_pkg.vhd` builds the same example with
its own header and checksum code and is checked against the same octets.

## 2. Test configuration

- Testbench `odl_pkg_tb` (VUnit runner). There is no harness: the package has no entity.
- Simulator: GHDL, VHDL-2008, through `python run.py "*odl_pkg*"`.
- UVVM is not used. The first module that has a stream port will add it.

## 3. Test cases

| Test ID | Description | Requirements |
| --- | --- | --- |
| `test_worked_example` (TC-PKG-01) | Metadata, two File Data PDUs and EOF for the 15-octet file match the architecture octets. The model matches them too. | PKG-03, PKG-TB-01 |
| `test_checksum` (TC-PKG-02) | The four annex F words sum to `181c2015` hex in the testbench, in `modularChecksum` and in the model. A 1-octet file pads on the right. `ffffffff` hex plus one wraps to zero. | PKG-04 |
| `test_header` (TC-PKG-03) | Byte 0 for directive, file data, CRC, large file, direction and acknowledged mode. Length codes, a 12-octet header, and the decode functions. | PKG-02 |
| `test_segment` (TC-PKG-04) | Maximum segments 65524, 65520 and 65528. Rejected sizes and widths. Directive and condition constants. | PKG-01, PKG-05 |
| `test_cancel` (TC-PKG-05) | EOF cancel with progress 0 matches the hand-built PDU, including TLV `06 01 01`. No error has no TLV. A large-file cancel carries a 64-bit size and the same TLV. | PKG-03 |

## 4. Coverage analysis

Every requirement is covered by at least one test case. The package has no state. A wrong constant or function
fails the corresponding check.

## 5. Functional coverage plan

Not applicable. The stimulus is the worked example, the annex F file and the boundary values of the header and the
segment size.
