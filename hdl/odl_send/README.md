# odl_send

Class 1 session and segmenter (TX-1, TX-2). Metadata, then File Data from offset 0, then EOF.
Cancel takes effect at a PDU boundary. The checksum block and the PDU builder are the neighbours
in the harness, not inside this entity.

| Document | Content |
| --- | --- |
| [Specification](docs/specification.md) | Requirements |
| [Architecture](docs/architecture.md) | Session order and the segment hold |
| [Verification plan](docs/verification_plan.md) | Test cases |
| [Verification report](docs/verification_report.md) | Results |

Tests: `python run.py "*odl_send*"`

| File | Content |
| --- | --- |
| `src/odl_send.vhd` | The entity |
| `tb/odl_send_th.vhd` | Clock, reset, DUT, PDU builder, checksum, UVVM engine |
| `tb/odl_send_tb.vhd` | VUnit runner |
