# odl_mib

Register file of one Class 1 send (MG-1). AXI4-Lite writes the transaction parameters.
The session ports present the copy sampled at start.

`hdl/odl_mib/regs/odl_regs.yml` is the map. `python tools/regmap.py` writes the VHDL
package, [the register map](docs/register_map.md), and `sw/odl_regs.h`.

Tests: `python run.py "*odl_mib*"`

| File | Role |
| --- | --- |
| `regs/odl_regs.yml` | The register description |
| `src/odl_mib.vhd` | The entity |
| `tb/odl_mib_th.vhd` | Clock, reset, DUT, UVVM engine |
| `tb/odl_mib_tb.vhd` | VUnit runner |
| `docs/specification.md` | MIB-01 to MIB-06 |
| `docs/architecture.md` | Shadow, latch, and the AXI slave |
| `docs/verification_plan.md` | Tests and configurations |
| `docs/verification_report.md` | The run, written after it passes |
