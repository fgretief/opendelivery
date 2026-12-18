# OpenDelivery Conventions

OpenDelivery follows the coding conventions of Open Logic and the module development process of the
[architecture](architecture.md). This page lists the rules and the few OpenDelivery-specific additions.

## VHDL coding

- The [Open Logic coding conventions](../open-logic/doc/Conventions.md) apply in full: port names
  `<Interface>_<Signal>`, generics `_g`, constants `_c`, variables `_v`, types `_t`, FSM types `<Name>Fsm_t`
  with states `_s`, functions in `lowerCamelCase`, four spaces of indentation, no tabs, no trailing whitespace.
- Entities are named `odl_<function>` (for example `odl_pdu`). All OpenDelivery sources are compiled into the
  VHDL library `opendelivery`. Open Logic is compiled into the library `olo`.
- Language: VHDL-2008.
- Entities with non-trivial state use the two-process pattern of Open Logic: all registers in one `TwoProcess_r`
  record, signals `r` and `r_next`, a combinational process starting with `v := r;` and ending with
  `r_next <= v;`, a sequential process with `r <= r_next;` and the reset override at its end.
- Resets are synchronous and high-active. Only state registers are reset.
- The actual of a port is a name (signal, constant, index or slice of one), never an expression. Declare a
  signal or constant of the port's subtype and associate it.
- Every data path between blocks is a valid/ready stream (AXI4-Stream handshake semantics). Lane 0 is the
  earliest octet and occupies bits 7 downto 0. `Keep` is a prefix of ones from lane 0.
- Standard functions (FIFOs, CRC, AXI4-Lite slave) are instantiated from Open Logic, never rewritten. Any RAM
  or asynchronous FIFO uses the fault-tolerant `olo_ft_*` entities.
- State machines have a `when others` branch that returns to a defined recovery state. The reset leads to that
  state from any state.
- Comments name the CFDP clause where it helps the reader (for example `-- CFDP 4.2.5`).
- File header: `SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1`, the copyright line and authors, then a
  1 to 2 sentence description that links to the module documentation. Never write "all rights reserved".
- Never use em-dashes in code, comments or documentation. Use UTF-8 only.
- The design is synthesizable without vendor primitives. Simulation-only functions are not used in RTL.
- Traceability: every requirement of a specification traces to a clause of CCSDS 727.0-B-5 or to an
  architecture decision, and is verified by at least one test case of the verification plan. Every clause of
  the traceability matrix (architecture section 10) is covered by the test cases of its requirements.

## Module development process

Every module goes through seven phases:

| Phase | Output |
| --- | --- |
| A Requirements | `hdl/<module>/docs/specification.md`: requirements with IDs |
| B Architecture | `hdl/<module>/docs/architecture.md`: blocks, ports, state machines, data formats |
| C Verification plan | `hdl/<module>/docs/verification_plan.md`: test cases with IDs, requirement coverage |
| D RTL | `hdl/<module>/src/*.vhd` |
| E Testbenches | `hdl/<module>/tb/<entity>_th.vhd` (harness) and `<entity>_tb.vhd` (VUnit runner) |
| F Verification | Regression green, `hdl/<module>/docs/verification_report.md` |
| G Integration | Tests at the next level that cross every seam the module touches |

A module is one group of blocks of the architecture (section 7). `hdl/<module>/README.md` links the four
documents and explains how to run the tests.

## Diagrams

- Every architecture document has a block diagram. State machines and data formats have one where text alone
  is hard to follow.
- Diagrams are draw.io drawings stored as editable SVG with the drawing embedded (`<name>.drawio.svg`) in the
  `img/` folder next to the document. The SVG is the source.
- Blocks: light blue for OpenDelivery logic, light grey for an Open Logic entity drawn inside the block that
  instantiates it. Ports cross the frame of the entity, inputs on the left, outputs on the right where the
  layout allows.
- The top-level architecture may use a Mermaid flowchart until it is redrawn in this form.

## Verification

- VUnit runs every test. UVVM supplies VVCs, BFMs and checks. GHDL is the default simulator.
- The harness (`_th`) contains clocks, reset, the DUT and the VVCs. The testbench (`_tb`) contains one
  `if run("<test id>") then` block per test case of the verification plan. The test IDs of the plan and the
  names in `run(...)` are identical.
- Tests observe ports and the register file only, never internal signals.
- The expected PDU is built by a model in the testbench. The model does not instantiate the RTL.
- Negative tests inject the fault from the bench and check the response on the ports.

## Git

- `main` holds the integrated state. Every module or change is developed on a branch `feature/<module>` or
  `bugfix/<topic>` and merged once its regression is green.
- Commit messages: imperative subject line, body explains what and why.
