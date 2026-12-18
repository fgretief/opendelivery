# odl_checksum: Architecture

## 1. Place in the sender

TX-2 and TX-3 carry the segment stream. TX-4 reads the same beats and does not drive `S_Seg_Ready` low. The offset
of a segment stays between TX-2 and TX-3. This block does not need it: the octets arrive in order from offset 0,
and every segment except the file tail has a length that is a multiple of 4 (architecture D8).

```mermaid
flowchart LR
  Start[Start and ChecksumType] --> Acc[Accumulator]
  Seg[Segment stream] --> Acc
  Acc --> Out[Checksum and ChecksumValid]
```

## 2. Ports

| Port | Direction | Meaning |
| --- | --- | --- |
| `Clk`, `Rst` | in | `Rst` is synchronous and high-active |
| `Start` | in | One-cycle pulse. Samples `ChecksumType` and clears the accumulator |
| `ChecksumType` | in | 4-bit type code, held by the session for the transaction |
| `S_Seg_Data`, `S_Seg_Keep` | in | One beat. Lane 0 is bits 7:0 |
| `S_Seg_Valid`, `S_Seg_Ready` | in, out | Accepted when `S_Seg_Valid` is 1. Ready is tied to 1 |
| `S_Seg_Last` | in | Last beat of this segment |
| `S_Seg_FileLast` | in | Sampled with `S_Seg_Last`. The segment ends the file, so a short word is padded |
| `Checksum` | out | The EOF field for the octets accepted since `Start` |
| `ChecksumValid` | out | High for one cycle after a segment's last beat is accepted |

The accepting clock edge writes the new checksum. `ChecksumValid` is high during the following cycle. The EOF
builder waits for that cycle (architecture section 6).

## 3. Accumulator

One `TwoProcess_r` record holds the running value, the open modular word, how many octets are in that word, the
sampled type, and the valid bit.

Type 0 adds a word when the fourth octet arrives. The word is big-endian: the earliest octet is bits 31:24. On
the file's last beat, a word of 1, 2 or 3 octets is added with the remaining octets zero. The carry out of bit 31
is discarded (CFDP 4.2.5).

Type 2 keeps the CRC residue before the final inversion. Each accepted octet is applied least-significant bit
first, with the reflected polynomial `82F63B78` hex. `Checksum` is the residue inverted, so the value after
`Start` and before any octet is zero, which is CRC-32C of an empty input. The step is the Castagnoli
algorithm of `Crc32_Iscsi_c` in Open Logic, written out here because `olo_base_crc` clears its register
on `In_Last` and publishes `Out_Valid` only then. A cancel has to read the residue at a segment boundary
and then, if the file continues, keep accumulating. At `DataOctets_g` 8 the residue is eight data-dependent
byte steps in one clock.

Type 15 and every other code leave the stored value at zero and do not consume the octets into either algorithm.

`Start` and a valid beat on the same edge are applied in that order: the beat belongs to the new transaction.
