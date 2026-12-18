# ---------------------------------------------------------------------------------------------------
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 by Francois Retief
# Authors: Francois Retief
# ---------------------------------------------------------------------------------------------------
"""Beat width, PDU CRC, and file-checksum type for odl_core_tb."""


def configure(lib):
    tb = lib.test_bench("odl_core_tb")
    for name, width, crc, checksum in (
        ("d1", 1, False, 0),
        ("d2", 2, False, 0),
        ("d4", 4, False, 0),
        ("d8", 8, False, 0),
        ("d4c32", 4, False, 2),
        ("d4crc", 4, True, 0),
        ("d8crc", 8, True, 0),
    ):
        tb.add_config(
            name=name,
            generics={
                "DataOctets_g": width,
                "EntityIdOctets_g": 1,
                "SeqOctets_g": 1,
                "Crc_g": crc,
                "NameOctets_g": 8,
                "MaxSegmentOctets_g": 16,
                "ChecksumType_g": checksum,
            },
        )
