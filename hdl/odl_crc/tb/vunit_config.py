# ---------------------------------------------------------------------------------------------------
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 by Francois Retief
# Authors: Francois Retief
# ---------------------------------------------------------------------------------------------------
"""Beat width and CRC generic for odl_crc_tb."""


def configure(lib):
    tb = lib.test_bench("odl_crc_tb")
    for name, width, crc in (
        ("d1", 1, False),
        ("d4", 4, False),
        ("d1crc", 1, True),
        ("d4crc", 4, True),
    ):
        tb.add_config(
            name=name,
            generics={
                "DataOctets_g": width,
                "Crc_g": crc,
            },
        )
