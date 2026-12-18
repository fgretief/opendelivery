# odl_crc: Verification Report

## 1. Test results

Run on 2026-12-17 with GHDL 6.0.0 (mcode) and VUnit 4.7.1: `python run.py "*odl_crc*"`.
Each test ran at four configurations: 1-octet and 4-octet beats, each with `Crc_g` false and true.

| Test ID | Result |
| --- | --- |
| `test_pdu` | Pass |
| `test_known` | Pass |
| `test_stall` | Pass |

## 2. Summary

All 12 runs pass. Requirements CRC-01 to CRC-04 are verified. With `Crc_g` false the architecture Metadata
example and the octets of `123456789` pass through unchanged, and last stays on the final data octet.
With `Crc_g` true the Telecommand CRC is appended, most significant octet first. The CRC of `123456789`
is `29B1` hex. A frame that includes its CRC leaves remainder 0. Width 1 uses two CRC beats. Width 4
puts both CRC octets in one beat after a short last data beat. `M_Pdu_Ready` low holds the beat, and
the input is not accepted while it is held. The user bits are the same on the CRC beats as on the PDU.
