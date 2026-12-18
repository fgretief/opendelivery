# odl_crc

Class 1 PDU CRC (TX-5). Passes the PDU through when `Crc_g` is false. Appends the two-octet Telecommand
CRC when `Crc_g` is true. The length field is already correct when the PDU arrives.

| Document | Content |
| --- | --- |
| [Specification](docs/specification.md) | Requirements |
| [Architecture](docs/architecture.md) | `olo_base_crc` and the appended octets |
| [Verification plan](docs/verification_plan.md) | Test cases |
| [Verification report](docs/verification_report.md) | Results |

Tests: `python run.py "*odl_crc*"`

| File | Content |
| --- | --- |
| `src/odl_crc.vhd` | The entity |
| `tb/odl_crc_th.vhd` | Clock, reset, DUT, UVVM engine |
| `tb/odl_crc_tb.vhd` | VUnit runner |
