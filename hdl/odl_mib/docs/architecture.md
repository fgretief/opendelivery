# odl_mib: Architecture

One clock. `olo_axi_lite_slave` turns AXI4-Lite into one register write or one register read
per cycle. The address is 8 bits and the data is 32 bits, which covers the two 64-octet
name windows.

```mermaid
flowchart LR
  Axi[AXI4-Lite] --> Slave[olo_axi_lite_slave]
  Slave --> Bank[register bank]
  Bank --> Ports[session ports]
  Session[odl_send] --> Bank
```

The bank keeps two copies of the transaction parameters.

* The shadow is what a read returns, and what a write updates.
* The latch drives the session ports. Start copies the shadow into the latch and pulses
  `Start` for one clock, and only when `Busy` is low.

`Done` writes `SeqNext` into the shadow sequence, and latches `Checksum` and `Condition`.
The latch sequence is left alone, so the open transaction still presents the sequence it
started with. `BadStart` and a refused segment or name-length write increment the reject
count. `PduLast` increments the PDU count. Either count saturates at 65535. A write to
`COUNTS` clears both, and a pulse in that same clock is counted after the clear.

Source ID and sequence writes are dropped while `Busy` is high. Destination, size,
configuration, segment, and the names are accepted into the shadow at any time.

The segment check calls `work.odl_pkg.segmentAllowed` with a large file and the CRC
reserved, whatever the current size and `Crc_g` are. A value that fits a small file and
fails a large file with a CRC is refused, which is the rule in the architecture: room for
`65535 - 8 - 2` in both cases.

Reset is synchronous and high-active. The reset branch clears the session results and the
parameters that are not configuration. It does not assign the sequence, the entity IDs,
the names, or the segment size, in the shadow or in the latch.

`odl_core` will connect these ports to `odl_send`. This module does not instantiate the
session. The testbench drives `Busy`, `Done`, `BadStart`, `PduLast`, `Condition`,
`Progress`, `SeqNext`, and `Checksum`, and watches the sampled ports.
