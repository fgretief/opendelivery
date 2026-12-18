# FreeRTOS Renode example

Guest application for the co-simulation in the roadmap. This example is a work
in progress. A task calls `fds_init()` at `0x40000000` and `fds_set_source()`
with a read function over the 15-octet worked example. It then reads
`ODL_REG_ID`, reads `ODL_REG_SCRATCH`, exclusive-ors `0xA5A55A5A`, and writes
that value back. The result is stored in `fds_example_version`,
`fds_example_scratch`, and `fds_example_status`. After reset the scratch read
is zero, so the stored scratch word is `0xA5A55A5A`. The task then waits. The
transfer itself is not started.

Compile `main.c` and `../fds.c` with the FreeRTOS port for the emulated
processor. The include path needs this driver's directory, `sw/` for
`odl_regs.h`, and the FreeRTOS headers. `configSUPPORT_STATIC_ALLOCATION` is 1.
The scheduler is running before the driver takes its mutex.
