# ---------------------------------------------------------------------------------------------------
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 by Francois Retief
# Authors: Francois Retief
# ---------------------------------------------------------------------------------------------------
"""Beat width for odl_send_tb. The segment size in the tests is 8 octets."""


def configure(lib):
    tb = lib.test_bench("odl_send_tb")
    for name, width in (("d1", 1), ("d2", 2), ("d4", 4), ("d8", 8)):
        tb.add_config(
            name=name,
            generics={
                "DataOctets_g": width,
                "EntityIdOctets_g": 1,
                "SeqOctets_g": 1,
                "Crc_g": False,
                "NameOctets_g": 8,
                "MaxSegmentOctets_g": 16,
            },
        )
