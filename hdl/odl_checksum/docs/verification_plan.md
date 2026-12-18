# odl_checksum: Verification Plan

## 1. Overview

The checksum is checked against CFDP annex F and against CRC-32C of the same octets. The annex F file is the 15
octets `00` through `0e`. Its modular sum is `181c2015` hex. Its CRC-32C is `68ef03f6` hex. CRC-32C of the ASCII
string `123456789` is `e3069283` hex. `tb/odl_tb_pdu_pkg.vhd` computes CRC-32C on its own, without calling
`odl_pkg` or this entity, and the testbench checks that value as well as the RTL.

## 2. Test configuration

- Harness `odl_checksum_th`: clock, reset, the DUT, and the UVVM engine.
- Testbench `odl_checksum_tb`: one `run` per test case below. The segment master is a procedure in the testbench.
  It presents beats on the segment ports. UVVM `check_value` compares the checksum.
- `DataOctets_g` is 1, 2, 4 and 8, one VUnit configuration each. The segment size is 8 octets, which is legal for
  every one of those widths.
- Simulator: GHDL, VHDL-2008, through `python run.py "*odl_checksum*"`.

## 3. Test cases

| Test ID | Description | Requirements |
| --- | --- | --- |
| `test_annex_f` (TC-CSUM-01) | Type 0. After the first 8 octets the sum is `0406080a` hex. After the 7-octet tail it is `181c2015` hex, the same value `modularChecksum` returns. `S_Seg_Ready` stays 1. | CSUM-01, CSUM-02, CSUM-03, CSUM-06 |
| `test_crc32c` (TC-CSUM-02) | Type 2 over the annex F file. After 8 octets, `8a2cbc3b` hex. After the tail, `68ef03f6` hex, equal to `tbCrc32c`. A second transaction over `123456789` is `e3069283` hex. | CSUM-02, CSUM-04, CSUM-06 |
| `test_tail` (TC-CSUM-03) | An empty transaction is zero for types 0, 2 and 15, and `ChecksumValid` stays low. One octet `ab` is `ab000000` hex. Two words `ffffffff` and `00000001` sum to zero. | CSUM-03, CSUM-05, CSUM-06 |
| `test_null` (TC-CSUM-04) | Type 15 over the annex F file stays zero, and `ChecksumValid` still marks each segment. Type 1 does the same. | CSUM-05, CSUM-06 |
| `test_restart` (TC-CSUM-05) | A one-octet modular sum, then `Start` with type 2 and `123456789`. The CRC matches `e3069283` hex and does not include the octet from the first transaction. | CSUM-02, CSUM-04 |

## 4. Coverage analysis

Every requirement is covered by at least one test case, at each legal bus width. The padding rule is the 7-octet
tail and the 1-octet file. The wrap of the modular sum is the two-word file in `test_tail`.

## 5. Functional coverage plan

Not applicable. The stimulus is the annex F file, the CRC-32C check string, the empty file, and the one-octet tail.
