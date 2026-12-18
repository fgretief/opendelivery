# Zephyr Renode example

Guest application for the co-simulation in the roadmap. This example is a work
in progress. It opens `/lfs/payload.bin` and passes that file to `fds_set_file()`.
The file is the 15-octet worked example. The symbol `fds_example_payload` holds
the same octets so the Renode image can build the littlefs contents from the
firmware. The application then reads `ODL_REG_ID`, reads `ODL_REG_SCRATCH`,
exclusive-ors `0xA5A55A5A`, and writes that value back. The result is stored in
`fds_example_version`, `fds_example_scratch`, and `fds_example_status`. After
reset the scratch read is zero, so the stored scratch word is `0xA5A55A5A`.
The transfer itself is not started.

`app.overlay` places `fds0` at `0x40000000`, the address the Renode repl uses for
the co-simulated management port. The board must provide an `&soc` node. Build
from this directory with `ZEPHYR_BASE` set. The application adds the parent
directory, which is the Zephyr module, to `ZEPHYR_EXTRA_MODULES`.
