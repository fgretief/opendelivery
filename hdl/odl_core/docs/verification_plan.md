# odl_core: Verification Plan

The bench is the AXI4-Lite master, the file master, and the PDU sink. It does not instantiate
the blocks inside `odl_core`. Expected PDUs come from `buildHeader`, `buildMetadata`,
`buildFileData`, and `buildEof`. The file checksum for type 2 comes from `tbCrc32c` in the
PDU model. The receiver that puts file octets back at their offsets is in the bench.

- Harness `odl_core_th`: clock, reset, the DUT, and the UVVM engine.
- Configurations: 1, 2, 4 and 8-octet beats with the modular checksum, 4-octet beats with
  CRC-32C, and 4-octet and 8-octet beats with the Telecommand CRC appended. Entity IDs and the
  sequence number are one octet. Names are 8 octets wide. The segment buffer holds 16. The
  8-octet CRC run is the cancel that arrives after the only segment beat and before the PDU
  has finished.
- Simulator: GHDL, VHDL-2008, through `python run.py "*odl_core*"`.

| Test | Check |
| --- | --- |
| `test_empty` | Metadata and EOF only, size 0, checksum 0. A second start and a size write while the PDU port is held do not change that transaction. The sequence number becomes 8. The file port stays stalled. |
| `test_bounded` | Fifteen octets, `TLast` on the last, segment 8. The PDUs match the builders. With the modular checksum and no PDU CRC they also match the architecture example, including `181c2015` hex. The receiver's file matches, and so does its checksum. Holding the first beat does not change it, and the file port is stalled on that beat. |
| `test_unbounded` | The same octets with the unbounded bit. Metadata size is 0 and the large-file flag is set. The EOF size is 15. |
| `test_cancel_before` | Start and cancel in one write. No PDU. The sequence number still becomes 8 and the condition is `1111`. |
| `test_cancel_mid` | Cancel once Metadata has been accepted, while the File Data PDU is held. That 8-octet segment is finished. EOF cancel carries the checksum of those octets and size 8. The tail is not read. |
| `test_drop` | The receiver ignores the first File Data PDU. Octets 0 to 7 stay at the fill value, octets 8 to 14 land at offset 8, and the recomputed checksum does not match the EOF field. |
