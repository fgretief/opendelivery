# odl_send: Specification

## 1. Overview

`odl_send` is TX-1 and TX-2, the Class 1 session and the segmenter. A start pulse samples the
transaction parameters and then emits Metadata, File Data from offset 0, and EOF. File octets are not
stored for a bounded file: the length of each segment is known from the file size and `SegmentOctets`.
An unbounded file is held only until a full segment or `TLast` makes that length known, and that hold
is at most one segment.

The checksum block and the PDU builder stay outside this module. `odl_send` starts the checksum, feeds
it the segment stream, and waits for the checksum word before the EOF command. `odl_pdu` turns each
command into a PDU.

## 2. Requirements

| ID | Requirement | CFDP |
| --- | --- | --- |
| SEND-01 | `DataOctets_g` is 1, 2, 4 or 8. A start with a checksum type other than 0, 2 or 15, or a segment size `segmentAllowed` rejects, or a segment larger than `MaxSegmentOctets_g`, or a name longer than `NameOctets_g`, pulses `BadStart` and is ignored. The busy flag stays low. | D7, D8 |
| SEND-02 | A start while a transaction is open is ignored and pulses `StartIgnored`. The open transaction is unchanged. A cancel while idle is ignored. | D9 |
| SEND-03 | A start samples the entity IDs, the sequence number, the names, the checksum type, the segment size and the file size. Metadata is first. Its file size is the sampled size, or zero when the file is unbounded. An unbounded file, and a bounded size that does not fit in 32 bits, sets the large-file flag. | 4.6.1.1.2, D4 |
| SEND-04 | An empty bounded file emits Metadata and EOF and no File Data. The EOF condition is No error, the checksum is zero, and the file size is zero. | 4.6.1.1.9 |
| SEND-05 | A bounded file is read for exactly its size. Each segment is `SegmentOctets` except the tail. Offsets start at 0. `TLast` on the last octet completes the file. The EOF carries that size and the checksum of those octets. | 4.6.1.1.4, 4.6.1.1.5 |
| SEND-06 | An unbounded file emits Metadata with size zero and the large-file flag. `TLast` ends the file. The EOF size is the number of file octets placed in completed File Data PDUs. | D4 |
| SEND-07 | Cancel before the Metadata command is accepted emits no PDU. The sequence number is still consumed, and `Done` pulses with condition `1111`. Cancel after a File Data PDU has been started finishes that PDU, counts it, and then emits EOF cancel. The checksum covers those octets. The fault entity is the source. | 4.11.2.2, D10 |
| SEND-08 | `Done` is one cycle, after the UT accepts the last octet of the EOF PDU, or immediately when cancel suppresses every PDU. `SeqNext` is the sampled sequence number plus one. `Progress` counts octets in File Data PDUs the UT has accepted in full. The file port is stalled except while a File Data PDU is taking file octets. | 4.6.3.2.1, P2, P8 |

## 3. Error conditions

A keep pattern that is not a prefix of ones, a file beat that ends a committed bounded segment early, or
a beat that would cross a segment boundary, fails an assertion. Those are producer errors. The assertion
is simulation-only. In hardware the session stays in the file-data state with `Busy` high until reset.
No status bit reports it.

## 4. Configuration parameters

| Generic | Legal values | Meaning |
| --- | --- | --- |
| `DataOctets_g` | 1, 2, 4, 8 | Octets per beat |
| `EntityIdOctets_g` | 1 to 8 | Source and destination width |
| `SeqOctets_g` | 1 to 8 | Sequence number width |
| `Crc_g` | true or false | Passed to `segmentAllowed`. This block does not append the CRC |
| `NameOctets_g` | 1 to 255 | Width of the two file-name ports |
| `MaxSegmentOctets_g` | at least 1 | Largest segment the unbounded hold can keep |
