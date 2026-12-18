# ---------------------------------------------------------------------------------------------------
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 by Francois Retief
# Authors: Francois Retief
# ---------------------------------------------------------------------------------------------------
"""Beat width, CRC length and identifier width for odl_pdu_tb."""


def configure(lib):
    tb = lib.test_bench("odl_pdu_tb")
    configs = (
        ("d1", 1, 1, 1, False),
        ("d4", 4, 1, 1, False),
        ("d1crc", 1, 1, 1, True),
        ("wide", 1, 2, 4, False),
    )
    for name, width, entity, seq, crc in configs:
        tb.add_config(
            name=name,
            generics={
                "DataOctets_g": width,
                "EntityIdOctets_g": entity,
                "SeqOctets_g": seq,
                "Crc_g": crc,
                "NameOctets_g": 8,
            },
        )
