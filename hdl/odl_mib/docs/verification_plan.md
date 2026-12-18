# odl_mib: Verification Plan

The testbench is an AXI4-Lite master. It does not instantiate `odl_send`. Expected values
are the words the test writes and the pulses it drives.

* Harness `odl_mib_th`: clock, reset, the DUT, and the UVVM engine.
* Testbench `odl_mib_tb`. UVVM `check_value` compares register reads and the session ports.
* Configurations `d1` and `d4`: data width 1 and 4, entity ID and sequence width 1, CRC off,
  name width 8. Every generic the run uses is set, because a second configuration removes
  the VUnit default.
* Simulator: GHDL, VHDL-2008, through `python run.py "*odl_mib*"`.

| Test | Check |
| --- | --- |
| `test_sample` | ID and generics read back. Names, size, checksum type, unbounded, segment, and destination are on the session ports after start, together with the sequence and source sampled then. Cancel pulses for one clock. |
| `test_during` | While busy, a new size, destination, name, type, and unbounded bit stay off the ports. A sequence or source write is ignored. Two PDU-last pulses count. Completion stores the next sequence, the checksum, and the condition. The next start publishes the stored values. |
| `test_segment` | Segment 3 and segment 65528 are refused and counted. Segment 4 is stored. Reset keeps the sequence, the entity IDs, the names, and the segment, and clears the file size and the counters. |

A read of an unmapped address is not part of this run. The slave would answer it with a
slave error after its read timer.
