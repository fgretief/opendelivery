# odl_core

Class 1 sender. The file port, the AXI4-Lite register file, and the PDU port.

`odl_mib`, `odl_send`, `odl_checksum`, `odl_pdu`, and `odl_crc` are instantiated here and
are not changed.

Tests: `python run.py "*odl_core*"`

| File | Role |
| --- | --- |
| `src/odl_core.vhd` | The entity |
| `tb/odl_core_th.vhd` | Clock, reset, DUT, UVVM engine |
| `tb/odl_core_tb.vhd` | VUnit runner, AXI master, file master, receiver |
| `docs/specification.md` | CORE-01 to CORE-05 |
| `docs/architecture.md` | How the five blocks are connected |
| `docs/verification_plan.md` | Tests and configurations |
| `docs/verification_report.md` | The run |
