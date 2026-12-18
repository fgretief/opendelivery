# Bare-metal Renode example

Guest application for the co-simulation in [docs/renode.md](../../../docs/renode.md).
This example is a work in progress.

`main` calls `fds_init()` at `0x40000000` and `fds_set_source()` with a read
function over the 15-octet worked example. It then reads `ODL_REG_ID`, reads
`ODL_REG_SCRATCH`, exclusive-ors `0xA5A55A5A`, and writes that value back.
The result is stored in `fds_example_version`, `fds_example_scratch`, and
`fds_example_status`. After reset the scratch read is zero, so the stored
scratch word is `0xA5A55A5A`.

`tools/renode/build.ps1` compiles this file with `fds.c`, the reset code, and
the UART. It finds Renode, the RISC-V compiler, Questa, and Visual Studio from
`RENODE_DIR`, `SOFTCONSOLE_HOME`, `QUESTA_DIR`, and `VCVARS_BAT`, or from the tools
already on `PATH`. A freestanding build of `main.c` and `fds.c` alone still
stores the three words. `fds_board_puts` is weak and is left out of that build.
