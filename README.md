# OpenDelivery

OpenDelivery is an open implementation of the CCSDS File Delivery Protocol
([CCSDS 727.0-B-5](https://public.ccsds.org/Pubs/727x0b5.pdf)) that is based on the
Open Logic VHDL Library.

It implements a Class 1 (unacknowledged) sending entity for a file that already exists
as an octet stream, such as a sequential read from a Solid State Mass Memory. The core
sends one Metadata PDU, File Data PDUs from offset 0, and one EOF PDU. A ground entity
writes each segment at the offset carried in its PDU, then checks the file size and the
checksum. The sender keeps no copy of the file for retransmission and does not wait for
an acknowledgement. The file port and the PDU port are AXI4-Stream, 1, 2, 4 or 8 octets
wide. The management port is AXI4-Lite. The PDU CRC and the AXI4-Lite slave are the
fault-tolerant entities of [Open Logic](https://github.com/open-space-hdl/open-logic-ft)
in `open-logic/`.

Class 2, the virtual filestore and reception of an upload are software beside the core.
`fdsd` in `sw/fds` is the Linux entity. It speaks CFDP over UDP and does not yet start
`odl_core`.

## Status

The Class 1 sender is implemented in VHDL. Each module under `hdl/` has a specification,
a verification plan and a verification report. The reports record passing GHDL runs: the
worked example and the annex F checksum, an empty file, a bounded file, an unbounded
stream, and cancel at a PDU boundary. A sustained transfer at one beat per clock is not
recorded as its own test. There is no timing closure and no laboratory transfer. The core
has no flight heritage. The next steps are in the [roadmap](docs/roadmap.md).

## Documentation

| Document | Content |
| --- | --- |
| [docs/overview.md](docs/overview.md) | Why a spacecraft carries CFDP, and where this core sits |
| [docs/architecture.md](docs/architecture.md) | Scope, Class 1 PDUs, VHDL blocks, interfaces, clause ownership |
| [docs/conventions.md](docs/conventions.md) | Coding, verification and repository conventions |
| [docs/roadmap.md](docs/roadmap.md) | Development phases and module status |
| [hdl/odl_mib/docs/register_map.md](hdl/odl_mib/docs/register_map.md) | Register map of the management port (generated; C header `sw/odl_regs.h`) |
| [sw/fds/README.md](sw/fds/README.md) | Linux File Delivery Service (`fdsd`, `fdsctl`) |
| [sw/linux/README.md](sw/linux/README.md) | Out-of-tree Linux driver |
| [tools/yamcs/README.md](tools/yamcs/README.md) | Yamcs lab against `fdsd` over UDP |
| `hdl/<module>/docs/` | Specification, architecture, verification plan and verification report of each module |

## Repository structure

```text
opendelivery/
|-- docs/             Top-level documentation
|-- hdl/<module>/     One folder per module: src/, tb/, docs/ (odl_mib also regs/)
|-- sw/               Host software
|   |-- fds/          File Delivery Service (fdsd, fdsctl)
|   |-- linux/        Out-of-tree Linux kernel module
|   `-- odl_regs.h    C header of the register map (generated)
|-- tools/            Register-map generator, Yamcs lab
|-- open-logic/       Git submodule: Open Logic, fault-tolerant fork
|-- uvvm/             Git submodule: UVVM verification framework
|-- component_list.txt  Modules in dependency order
|-- requirements.txt  Python packages for the regression
`-- run.py            VUnit regression runner
```

## Running the tests

Prerequisites: Python 3, [GHDL](https://github.com/ghdl/ghdl) on the `PATH`, and the Python
packages in `requirements.txt`. If `ghdl` is not on the `PATH`, set `GHDL_HOME` to the
GHDL installation directory, the one that contains `bin`.

```shell
git submodule update --init
python -m pip install -r requirements.txt
python run.py "*odl_pkg*"       # one module
python run.py "*odl_core*"      # the Class 1 sender
```

`run.py` compiles Open Logic into the VHDL library `olo`, the UVVM components used by the
testbenches into their own libraries, and the OpenDelivery sources into the library
`opendelivery`. GHDL is the simulator. The testbench name selects the run, as in the
examples above.

The register description is `hdl/odl_mib/regs/odl_regs.yml`. `python tools/regmap.py`
rewrites the VHDL package, the register-map page and `sw/odl_regs.h`.
`python tools/regmap.py --check` fails when those files have drifted.

## Licence

`hdl/` is the Apache License, Version 2.0, together with the
[Solderpad Hardware License v2.1](https://solderpad.org/licenses/SHL-2.1/). Solderpad
extends Apache 2.0 to a hardware design, including an FPGA bitstream. A recipient may
instead treat any file in `hdl/` as Apache 2.0 alone. The SPDX identifier is
`Apache-2.0 WITH SHL-2.1`. The Apache text is [LICENSE.txt](LICENSE.txt).

`sw/` is the Apache License, Version 2.0, except `sw/linux`, which is GPL-2.0-only
because it is a Linux kernel module. The GPL text is
[sw/linux/COPYING.txt](sw/linux/COPYING.txt).

The rest of this repository is the Apache License, Version 2.0. See [LICENSE.txt](LICENSE.txt).

`open-logic/` and `uvvm/` are submodules and keep their own licences:
[open-logic/License.txt](open-logic/License.txt) (PSI HDL Library License, Version 1.0)
and [uvvm/LICENSE](uvvm/LICENSE) (Apache License, Version 2.0).
