---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- Test harness of odl_core. The file master, the AXI master, and the PDU sink are the testbench.
--
-- Documentation: hdl/odl_core/docs/verification_plan.md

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
entity odl_core_th is
    generic (
        DataOctets_g       : positive;
        EntityIdOctets_g   : positive;
        SeqOctets_g        : positive;
        Crc_g              : boolean;
        NameOctets_g       : positive;
        MaxSegmentOctets_g : positive
    );
    port (
        Clk               : out   std_logic;
        Rst               : in    std_logic;
        S_AxiLite_ArAddr  : in    std_logic_vector(7 downto 0);
        S_AxiLite_ArValid : in    std_logic;
        S_AxiLite_ArReady : out   std_logic;
        S_AxiLite_AwAddr  : in    std_logic_vector(7 downto 0);
        S_AxiLite_AwValid : in    std_logic;
        S_AxiLite_AwReady : out   std_logic;
        S_AxiLite_WData   : in    std_logic_vector(31 downto 0);
        S_AxiLite_WStrb   : in    std_logic_vector(3 downto 0);
        S_AxiLite_WValid  : in    std_logic;
        S_AxiLite_WReady  : out   std_logic;
        S_AxiLite_BResp   : out   std_logic_vector(1 downto 0);
        S_AxiLite_BValid  : out   std_logic;
        S_AxiLite_BReady  : in    std_logic;
        S_AxiLite_RData   : out   std_logic_vector(31 downto 0);
        S_AxiLite_RResp   : out   std_logic_vector(1 downto 0);
        S_AxiLite_RValid  : out   std_logic;
        S_AxiLite_RReady  : in    std_logic;
        S_File_Data       : in    std_logic_vector(8 * DataOctets_g - 1 downto 0);
        S_File_Keep       : in    std_logic_vector(DataOctets_g - 1 downto 0);
        S_File_Valid      : in    std_logic;
        S_File_Ready      : out   std_logic;
        S_File_Last       : in    std_logic;
        M_Pdu_Data        : out   std_logic_vector(8 * DataOctets_g - 1 downto 0);
        M_Pdu_Keep        : out   std_logic_vector(DataOctets_g - 1 downto 0);
        M_Pdu_Valid       : out   std_logic;
        M_Pdu_Ready       : in    std_logic;
        M_Pdu_Last        : out   std_logic;
        M_Pdu_User        : out   std_logic_vector(PduUserWidth_c - 1 downto 0)
    );
end entity;

---------------------------------------------------------------------------------------------------
-- Architecture
---------------------------------------------------------------------------------------------------
architecture sim of odl_core_th is

    signal Clk_i : std_logic := '0';

begin

    Clk_i <= not Clk_i after 5 ns;
    Clk   <= Clk_i;

    i_ti_uvvm_engine : entity uvvm_vvc_framework.ti_uvvm_engine;

    i_dut : entity work.odl_core
        generic map (
            DataOctets_g       => DataOctets_g,
            EntityIdOctets_g   => EntityIdOctets_g,
            SeqOctets_g        => SeqOctets_g,
            Crc_g              => Crc_g,
            NameOctets_g       => NameOctets_g,
            MaxSegmentOctets_g => MaxSegmentOctets_g
        )
        port map (
            Clk               => Clk_i,
            Rst               => Rst,
            S_AxiLite_ArAddr  => S_AxiLite_ArAddr,
            S_AxiLite_ArValid => S_AxiLite_ArValid,
            S_AxiLite_ArReady => S_AxiLite_ArReady,
            S_AxiLite_AwAddr  => S_AxiLite_AwAddr,
            S_AxiLite_AwValid => S_AxiLite_AwValid,
            S_AxiLite_AwReady => S_AxiLite_AwReady,
            S_AxiLite_WData   => S_AxiLite_WData,
            S_AxiLite_WStrb   => S_AxiLite_WStrb,
            S_AxiLite_WValid  => S_AxiLite_WValid,
            S_AxiLite_WReady  => S_AxiLite_WReady,
            S_AxiLite_BResp   => S_AxiLite_BResp,
            S_AxiLite_BValid  => S_AxiLite_BValid,
            S_AxiLite_BReady  => S_AxiLite_BReady,
            S_AxiLite_RData   => S_AxiLite_RData,
            S_AxiLite_RResp   => S_AxiLite_RResp,
            S_AxiLite_RValid  => S_AxiLite_RValid,
            S_AxiLite_RReady  => S_AxiLite_RReady,
            S_File_Data       => S_File_Data,
            S_File_Keep       => S_File_Keep,
            S_File_Valid      => S_File_Valid,
            S_File_Ready      => S_File_Ready,
            S_File_Last       => S_File_Last,
            M_Pdu_Data        => M_Pdu_Data,
            M_Pdu_Keep        => M_Pdu_Keep,
            M_Pdu_Valid       => M_Pdu_Valid,
            M_Pdu_Ready       => M_Pdu_Ready,
            M_Pdu_Last        => M_Pdu_Last,
            M_Pdu_User        => M_Pdu_User
        );

end architecture;
