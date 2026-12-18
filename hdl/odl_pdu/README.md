# odl_pdu

Class 1 PDU builder (TX-3). Header, Metadata, File Data and EOF. File octets are copied through. The CRC
generic only changes the data field length; `odl_crc` appends the two octets.

| Document | Content |
| --- | --- |
| [Specification](docs/specification.md) | Requirements |
| [Architecture](docs/architecture.md) | Command, header and the pass-through |
| [Verification plan](docs/verification_plan.md) | Test cases |
| [Verification report](docs/verification_report.md) | Results |

Tests: `python run.py "*odl_pdu*"`

| File | Content |
| --- | --- |
| `src/odl_pdu.vhd` | The entity |
| `tb/odl_pdu_th.vhd` | Clock, reset, DUT, UVVM engine |
| `tb/odl_pdu_tb.vhd` | VUnit runner |
