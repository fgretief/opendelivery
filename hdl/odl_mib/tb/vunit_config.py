# ---------------------------------------------------------------------------------------------------
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 by Francois Retief
# Authors: Francois Retief
# ---------------------------------------------------------------------------------------------------
"""Beat width for odl_mib_tb. Entity, sequence, CRC, and name width stay fixed."""


def configure(lib):
    tb = lib.test_bench("odl_mib_tb")
    for name, width in (("d1", 1), ("d4", 4)):
        tb.add_config(
            name=name,
            generics={
                "DataOctets_g": width,
                "EntityIdOctets_g": 1,
                "SeqOctets_g": 1,
                "Crc_g": False,
                "NameOctets_g": 8,
            },
        )
