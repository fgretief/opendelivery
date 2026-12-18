---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- Test harness of odl_mib. The AXI master and the session side are the testbench.
--
-- Documentation: hdl/odl_mib/docs/verification_plan.md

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
entity odl_mib_th is
    generic (
        DataOctets_g     : positive;
        EntityIdOctets_g : positive;
        SeqOctets_g      : positive;
        Crc_g            : boolean;
        NameOctets_g     : positive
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
        Start             : out   std_logic;
        Cancel            : out   std_logic;
        Busy              : in    std_logic;
        Done              : in    std_logic;
        BadStart          : in    std_logic;
        PduLast           : in    std_logic;
        Condition         : in    std_logic_vector(3 downto 0);
        Progress          : in    std_logic_vector(63 downto 0);
        SeqNext           : in    std_logic_vector(8 * SeqOctets_g - 1 downto 0);
        Checksum          : in    std_logic_vector(31 downto 0);
        SourceId          : out   std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
        DestId            : out   std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
        Seq               : out   std_logic_vector(8 * SeqOctets_g - 1 downto 0);
        FileSize          : out   std_logic_vector(63 downto 0);
        Unbounded         : out   std_logic;
        ChecksumType      : out   std_logic_vector(3 downto 0);
        SegmentOctets     : out   std_logic_vector(15 downto 0);
        SrcLen            : out   std_logic_vector(7 downto 0);
        DstLen            : out   std_logic_vector(7 downto 0);
        SrcName           : out   std_logic_vector(8 * NameOctets_g - 1 downto 0);
        DstName           : out   std_logic_vector(8 * NameOctets_g - 1 downto 0)
    );
end entity;

---------------------------------------------------------------------------------------------------
-- Architecture
---------------------------------------------------------------------------------------------------
architecture sim of odl_mib_th is

    signal Clk_i : std_logic := '0';

begin

    Clk_i <= not Clk_i after 5 ns;
    Clk   <= Clk_i;

    i_ti_uvvm_engine : entity uvvm_vvc_framework.ti_uvvm_engine;

    i_dut : entity work.odl_mib
        generic map (
            DataOctets_g     => DataOctets_g,
            EntityIdOctets_g => EntityIdOctets_g,
            SeqOctets_g      => SeqOctets_g,
            Crc_g            => Crc_g,
            NameOctets_g     => NameOctets_g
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
            S_AxiLite_BReady => S_AxiLite_BReady,
            S_AxiLite_RData   => S_AxiLite_RData,
            S_AxiLite_RResp   => S_AxiLite_RResp,
            S_AxiLite_RValid  => S_AxiLite_RValid,
            S_AxiLite_RReady  => S_AxiLite_RReady,
            Start             => Start,
            Cancel            => Cancel,
            Busy              => Busy,
            Done              => Done,
            BadStart          => BadStart,
            PduLast           => PduLast,
            Condition         => Condition,
            Progress          => Progress,
            SeqNext           => SeqNext,
            Checksum          => Checksum,
            SourceId          => SourceId,
            DestId            => DestId,
            Seq               => Seq,
            FileSize          => FileSize,
            Unbounded         => Unbounded,
            ChecksumType      => ChecksumType,
            SegmentOctets     => SegmentOctets,
            SrcLen            => SrcLen,
            DstLen            => DstLen,
            SrcName           => SrcName,
            DstName           => DstName
        );

end architecture;
