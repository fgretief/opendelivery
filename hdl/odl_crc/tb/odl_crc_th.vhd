---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- Test harness of odl_crc. The PDU source is the testbench.
--
-- Documentation: hdl/odl_crc/docs/verification_plan.md

---------------------------------------------------------------------------------------------------
-- Libraries
---------------------------------------------------------------------------------------------------
library ieee;
    use ieee.std_logic_1164.all;

library uvvm_vvc_framework;
    use uvvm_vvc_framework.ti_vvc_framework_support_pkg.all;

library work;
    use work.odl_pkg.all;

---------------------------------------------------------------------------------------------------
-- Entity
---------------------------------------------------------------------------------------------------
entity odl_crc_th is
    generic (
        DataOctets_g : positive;
        Crc_g        : boolean
    );
    port (
        Clk         : out   std_logic;
        Rst         : in    std_logic;
        S_Pdu_Data  : in    std_logic_vector(8 * DataOctets_g - 1 downto 0);
        S_Pdu_Keep  : in    std_logic_vector(DataOctets_g - 1 downto 0);
        S_Pdu_Valid : in    std_logic;
        S_Pdu_Ready : out   std_logic;
        S_Pdu_Last  : in    std_logic;
        S_Pdu_User  : in    std_logic_vector(PduUserWidth_c - 1 downto 0);
        M_Pdu_Data  : out   std_logic_vector(8 * DataOctets_g - 1 downto 0);
        M_Pdu_Keep  : out   std_logic_vector(DataOctets_g - 1 downto 0);
        M_Pdu_Valid : out   std_logic;
        M_Pdu_Ready : in    std_logic;
        M_Pdu_Last  : out   std_logic;
        M_Pdu_User  : out   std_logic_vector(PduUserWidth_c - 1 downto 0)
    );
end entity;

---------------------------------------------------------------------------------------------------
-- Architecture
---------------------------------------------------------------------------------------------------
architecture sim of odl_crc_th is

    signal Clk_i : std_logic := '0';

begin

    Clk_i <= not Clk_i after 5 ns;
    Clk   <= Clk_i;

    i_ti_uvvm_engine : entity uvvm_vvc_framework.ti_uvvm_engine;

    i_dut : entity work.odl_crc
        generic map (
            DataOctets_g => DataOctets_g,
            Crc_g        => Crc_g
        )
        port map (
            Clk         => Clk_i,
            Rst         => Rst,
            S_Pdu_Data  => S_Pdu_Data,
            S_Pdu_Keep  => S_Pdu_Keep,
            S_Pdu_Valid => S_Pdu_Valid,
            S_Pdu_Ready => S_Pdu_Ready,
            S_Pdu_Last  => S_Pdu_Last,
            S_Pdu_User  => S_Pdu_User,
            M_Pdu_Data  => M_Pdu_Data,
            M_Pdu_Keep  => M_Pdu_Keep,
            M_Pdu_Valid => M_Pdu_Valid,
            M_Pdu_Ready => M_Pdu_Ready,
            M_Pdu_Last  => M_Pdu_Last,
            M_Pdu_User  => M_Pdu_User
        );

end architecture;
