# odl_pdu: Verification Plan

## 1. Overview

The builder is checked against the worked example in the architecture (section 2) and against `buildHeader`,
`buildMetadata`, `buildFileData` and `buildEof`. Those functions are the same ones `odl_pkg` already checks.
The stream the testbench captures does not include a CRC. When `Crc_g` is true the length field is two
larger than the captured data field.

## 2. Test configuration

- Harness `odl_pdu_th`: clock, reset, the DUT, and the UVVM engine.
- Testbench `odl_pdu_tb`. The command master and the segment master are procedures. UVVM `check_value`
  compares captured octets.
- Configurations: 1-octet beats, 4-octet beats, 1-octet beats with `Crc_g` true, and entity IDs of 2 octets
  with a 4-octet sequence number.
- Simulator: GHDL, VHDL-2008, through `python run.py "*odl_pdu*"`.

## 3. Test cases

| Test ID | Description | Requirements |
| --- | --- | --- |
| `test_worked` (TC-PDU-01) | Metadata for file `a` to `b`, size 15, then 8 octets at offset 0 and 7 at offset 8, then EOF with checksum `181c2015` hex. With 1-octet entity IDs, a 1-octet sequence number and `Crc_g` false, the octets are the architecture example. `M_Pdu_Ready` low holds the first beat. | PDU-01, PDU-02, PDU-03, PDU-04, PDU-05, PDU-06, PDU-07 |
| `test_empty_name` (TC-PDU-02) | Metadata whose source name length is 0 and whose destination name is `b`. | PDU-04 |
| `test_cancel` (TC-PDU-03) | EOF with No error has no TLV. EOF with Cancel and a zero size carries TLV `06` and the source entity ID. A large-file cancel uses an 8-octet size. | PDU-02, PDU-06 |
| `test_crc_length` (TC-PDU-04) | The captured body length equals the header plus the data field without the CRC. The length field equals that data field plus 2 when `Crc_g` is true, and plus 0 otherwise. | PDU-03 |

## 4. Coverage analysis

Every requirement is covered. The wide-bus configurations check that a beat mixes the end of a header with
the following octets and still comes out in order. The wide-identifier configuration checks the length codes
and the big-endian padding of the IDs.

## 5. Functional coverage plan

Not applicable. The stimulus is the worked example, an empty name, an EOF cancel, and the CRC length.
