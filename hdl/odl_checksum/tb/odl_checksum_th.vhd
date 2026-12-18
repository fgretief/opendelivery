---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- Test harness of odl_checksum. The segment master is the testbench, which drives the ports. The
-- UVVM engine is here so the testbench checks have a logging context.
--
-- Documentation: hdl/odl_checksum/docs/verification_plan.md

---------------------------------------------------------------------------------------------------
-- Libraries
---------------------------------------------------------------------------------------------------
library ieee;
    use ieee.std_logic_1164.all;

library uvvm_vvc_framework;
    use uvvm_vvc_framework.ti_vvc_framework_support_pkg.all;

---------------------------------------------------------------------------------------------------
-- Entity
---------------------------------------------------------------------------------------------------
entity odl_checksum_th is
    generic (
        DataOctets_g : positive
    );
    port (
        Clk            : out   std_logic;
        Rst            : in    std_logic;
        Start          : in    std_logic;
        ChecksumType   : in    std_logic_vector(3 downto 0);
        S_Seg_Data     : in    std_logic_vector(8 * DataOctets_g - 1 downto 0);
        S_Seg_Keep     : in    std_logic_vector(DataOctets_g - 1 downto 0);
        S_Seg_Valid    : in    std_logic;
        S_Seg_Ready    : out   std_logic;
        S_Seg_Last     : in    std_logic;
        S_Seg_FileLast : in    std_logic;
        Checksum       : out   std_logic_vector(31 downto 0);
        ChecksumValid  : out   std_logic
    );
end entity;

---------------------------------------------------------------------------------------------------
-- Architecture
---------------------------------------------------------------------------------------------------
architecture sim of odl_checksum_th is

    signal Clk_i : std_logic := '0';

begin

    Clk_i <= not Clk_i after 5 ns;
    Clk   <= Clk_i;

    i_ti_uvvm_engine : entity uvvm_vvc_framework.ti_uvvm_engine;

    i_dut : entity work.odl_checksum
        generic map (
            DataOctets_g => DataOctets_g
        )
        port map (
            Clk            => Clk_i,
            Rst            => Rst,
            Start          => Start,
            ChecksumType   => ChecksumType,
            S_Seg_Data     => S_Seg_Data,
            S_Seg_Keep     => S_Seg_Keep,
            S_Seg_Valid    => S_Seg_Valid,
            S_Seg_Ready    => S_Seg_Ready,
            S_Seg_Last     => S_Seg_Last,
            S_Seg_FileLast => S_Seg_FileLast,
            Checksum       => Checksum,
            ChecksumValid  => ChecksumValid
        );

end architecture;
