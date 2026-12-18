---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- Test harness of odl_pdu. The command master and the segment master are the testbench. The
-- UVVM engine is here so the testbench checks have a logging context.
--
-- Documentation: hdl/odl_pdu/docs/verification_plan.md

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
entity odl_pdu_th is
    generic (
        DataOctets_g     : positive;
        EntityIdOctets_g : positive;
        SeqOctets_g      : positive;
        Crc_g            : boolean;
        NameOctets_g     : positive
    );
    port (
        Clk                : out   std_logic;
        Rst                : in    std_logic;
        S_Cmd_Valid        : in    std_logic;
        S_Cmd_Ready        : out   std_logic;
        S_Cmd_Kind         : in    std_logic_vector(1 downto 0);
        S_Cmd_LargeFile    : in    std_logic;
        S_Cmd_ChecksumType : in    std_logic_vector(3 downto 0);
        S_Cmd_FileSize     : in    std_logic_vector(63 downto 0);
        S_Cmd_Condition    : in    std_logic_vector(3 downto 0);
        S_Cmd_Checksum     : in    std_logic_vector(31 downto 0);
        S_Cmd_Source       : in    std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
        S_Cmd_Dest         : in    std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
        S_Cmd_Fault        : in    std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
        S_Cmd_Seq          : in    std_logic_vector(8 * SeqOctets_g - 1 downto 0);
        S_Cmd_SrcName      : in    std_logic_vector(8 * NameOctets_g - 1 downto 0);
        S_Cmd_SrcLen       : in    std_logic_vector(7 downto 0);
        S_Cmd_DstName      : in    std_logic_vector(8 * NameOctets_g - 1 downto 0);
        S_Cmd_DstLen       : in    std_logic_vector(7 downto 0);
        S_Cmd_Offset       : in    std_logic_vector(63 downto 0);
        S_Cmd_SegLen       : in    std_logic_vector(15 downto 0);
        S_Seg_Data         : in    std_logic_vector(8 * DataOctets_g - 1 downto 0);
        S_Seg_Keep         : in    std_logic_vector(DataOctets_g - 1 downto 0);
        S_Seg_Valid        : in    std_logic;
        S_Seg_Ready        : out   std_logic;
        M_Pdu_Data         : out   std_logic_vector(8 * DataOctets_g - 1 downto 0);
        M_Pdu_Keep         : out   std_logic_vector(DataOctets_g - 1 downto 0);
        M_Pdu_Valid        : out   std_logic;
        M_Pdu_Ready        : in    std_logic;
        M_Pdu_Last         : out   std_logic;
        M_Pdu_User         : out   std_logic_vector(PduUserWidth_c - 1 downto 0)
    );
end entity;

---------------------------------------------------------------------------------------------------
-- Architecture
---------------------------------------------------------------------------------------------------
architecture sim of odl_pdu_th is

    signal Clk_i : std_logic := '0';

begin

    Clk_i <= not Clk_i after 5 ns;
    Clk   <= Clk_i;

    i_ti_uvvm_engine : entity uvvm_vvc_framework.ti_uvvm_engine;

    i_dut : entity work.odl_pdu
        generic map (
            DataOctets_g     => DataOctets_g,
            EntityIdOctets_g => EntityIdOctets_g,
            SeqOctets_g      => SeqOctets_g,
            Crc_g            => Crc_g,
            NameOctets_g     => NameOctets_g
        )
        port map (
            Clk                => Clk_i,
            Rst                => Rst,
            S_Cmd_Valid        => S_Cmd_Valid,
            S_Cmd_Ready        => S_Cmd_Ready,
            S_Cmd_Kind         => S_Cmd_Kind,
            S_Cmd_LargeFile    => S_Cmd_LargeFile,
            S_Cmd_ChecksumType => S_Cmd_ChecksumType,
            S_Cmd_FileSize     => S_Cmd_FileSize,
            S_Cmd_Condition    => S_Cmd_Condition,
            S_Cmd_Checksum     => S_Cmd_Checksum,
            S_Cmd_Source       => S_Cmd_Source,
            S_Cmd_Dest         => S_Cmd_Dest,
            S_Cmd_Fault        => S_Cmd_Fault,
            S_Cmd_Seq          => S_Cmd_Seq,
            S_Cmd_SrcName      => S_Cmd_SrcName,
            S_Cmd_SrcLen       => S_Cmd_SrcLen,
            S_Cmd_DstName      => S_Cmd_DstName,
            S_Cmd_DstLen       => S_Cmd_DstLen,
            S_Cmd_Offset       => S_Cmd_Offset,
            S_Cmd_SegLen       => S_Cmd_SegLen,
            S_Seg_Data         => S_Seg_Data,
            S_Seg_Keep         => S_Seg_Keep,
            S_Seg_Valid        => S_Seg_Valid,
            S_Seg_Ready        => S_Seg_Ready,
            M_Pdu_Data         => M_Pdu_Data,
            M_Pdu_Keep         => M_Pdu_Keep,
            M_Pdu_Valid        => M_Pdu_Valid,
            M_Pdu_Ready        => M_Pdu_Ready,
            M_Pdu_Last         => M_Pdu_Last,
            M_Pdu_User         => M_Pdu_User
        );

end architecture;
