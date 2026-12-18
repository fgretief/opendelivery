# odl_pkg

Common package of OpenDelivery: directive codes, condition codes and header fields of CCSDS 727.0-B-5, and the
functions that build a Class 1 PDU, the modular checksum and the CRC-32C checksum type.

| Document | Content |
| --- | --- |
| [Specification](docs/specification.md) | Requirements |
| [Architecture](docs/architecture.md) | Contents of the package |
| [Verification plan](docs/verification_plan.md) | Test cases |
| [Verification report](docs/verification_report.md) | Results |

Tests: `python run.py "*odl_pkg*"`

| File | Content |
| --- | --- |
| `src/odl_pkg.vhd` | The package |
| `tb/odl_pkg_tb.vhd` | Package and the PDU model against the worked example |
