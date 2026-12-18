# ---------------------------------------------------------------------------------------------------
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 by Francois Retief
# Authors: Francois Retief
# ---------------------------------------------------------------------------------------------------
"""One configuration of odl_checksum_tb for each legal beat width."""


def configure(lib):
    tb = lib.test_bench("odl_checksum_tb")
    for width in (1, 2, 4, 8):
        tb.add_config(name=f"octets_{width}", generics={"DataOctets_g": width})
