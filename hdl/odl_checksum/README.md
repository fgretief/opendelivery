# odl_checksum

File checksum of one Class 1 transaction (TX-4). Modular sum, CRC-32C, or the null checksum, selected when the
transaction starts.

| Document | Content |
| --- | --- |
| [Specification](docs/specification.md) | Requirements |
| [Architecture](docs/architecture.md) | Ports and the accumulator |
| [Verification plan](docs/verification_plan.md) | Test cases |
| [Verification report](docs/verification_report.md) | Results |

Tests: `python run.py "*odl_checksum*"`

| File | Content |
| --- | --- |
| `src/odl_checksum.vhd` | The entity |
| `tb/odl_checksum_th.vhd` | Clock, reset, DUT, UVVM engine |
| `tb/odl_checksum_tb.vhd` | VUnit runner |
