# odl_send: Verification Plan

## 1. Overview

The session is checked through `odl_pdu` and `odl_checksum`, which the harness instantiates. Expected
PDUs come from `buildHeader`, `buildMetadata`, `buildFileData` and `buildEof`. The bounded annex F file
is also compared with the architecture example.

## 2. Test configuration

- Harness `odl_send_th`: clock, reset, `odl_send`, `odl_pdu`, `odl_checksum`, and the UVVM engine.
- Testbench `odl_send_tb`. The file master is a procedure. UVVM `check_value` compares captured octets.
- Configurations: 1, 2, 4 and 8-octet beats. Segment size 8. Entity IDs and the sequence number are
  one octet. The CRC generic is false. The 8-octet run is the one where a segment is a single beat, so
  `test_cancel_mid` cancels after that beat has been forwarded and before EOF.
- Simulator: GHDL, VHDL-2008, through `python run.py "*odl_send*"`.

## 3. Test cases

| Test ID | Description | Requirements |
| --- | --- | --- |
| `test_reject` (TC-SEND-01) | Checksum type 1, and a segment size of 3, pulse `BadStart` and do not start a transaction. | SEND-01 |
| `test_empty` (TC-SEND-02) | A second start while the empty transaction is open is ignored. Metadata and EOF only. Sequence number becomes 8. | SEND-02, SEND-03, SEND-04, SEND-08 |
| `test_bounded` (TC-SEND-03) | Fifteen octets, `TLast` on the last, segment size 8. The four PDUs match the architecture example. The file port is stalled during Metadata. | SEND-05, SEND-08 |
| `test_unbounded` (TC-SEND-04) | The same octets with the unbounded bit set. Metadata size is zero, the large-file flag is set, and the EOF size is 15. | SEND-03, SEND-06 |
| `test_cancel_before` (TC-SEND-05) | Cancel on the cycle after start, before Metadata is issued. No PDU. `Done` carries condition `1111` and the sequence number advances. | SEND-07, SEND-08 |
| `test_cancel_mid` (TC-SEND-06) | Cancel once Metadata has been accepted. The 8-octet segment is finished. EOF cancel carries checksum `0406080a` hex and size 8. The tail is not read. | SEND-07 |

## 4. Coverage analysis

Every requirement is covered. Width 4 checks that a segment still leaves the file port in order when a
beat holds several octets. The unbounded case checks the one-segment hold.

## 5. Functional coverage plan

Not applicable. The stimulus is the annex F file, an empty file, a rejected start, and the two cancel points.
