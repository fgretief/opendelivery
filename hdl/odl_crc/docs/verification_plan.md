# odl_crc: Verification Plan

## 1. Overview

The bench is the PDU source. Expected octets are the bytes it sent, plus the two CRC octets when `Crc_g`
is true. The CRC model in the testbench is the Telecommand register: polynomial `1021` hex, initial value
`FFFF` hex, no final inversion. It does not instantiate the RTL.

## 2. Test configuration

- Harness `odl_crc_th`: clock, reset, the DUT, and the UVVM engine.
- Testbench `odl_crc_tb`. UVVM `check_value` compares captured octets.
- Configurations: 1-octet and 4-octet beats, each with `Crc_g` false and true.
- Simulator: GHDL, VHDL-2008, through `python run.py "*odl_crc*"`.

## 3. Test cases

| Test ID | Description | Requirements |
| --- | --- | --- |
| `test_pdu` (TC-CRC-01) | The 17-octet architecture Metadata example. With `Crc_g` false the stream is those octets and last falls on the final one. With `Crc_g` true the CRC is appended, last moves to the CRC, the user bits are unchanged, and the frame including the CRC has remainder 0. | CRC-01, CRC-02, CRC-03 |
| `test_known` (TC-CRC-02) | The octets of `123456789`. The appended CRC is `29B1` hex. With `Crc_g` false those nine octets pass through and nothing is appended. | CRC-02, CRC-03 |
| `test_stall` (TC-CRC-03) | `M_Pdu_Ready` low for three clocks holds the first beat and, when the CRC is on, the last beat. The input ready stays low while the beat is held. | CRC-04 |

## 4. Coverage analysis

Every requirement is covered. Width 1 checks a CRC that occupies two beats. Width 4 checks a short last
data beat and a CRC that shares one beat.

## 5. Functional coverage plan

Not applicable. The stimulus is one known PDU, the CRC-16 check value, and a stalled beat.
