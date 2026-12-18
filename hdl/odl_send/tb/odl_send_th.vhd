---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- Test harness of odl_send. The PDU builder and the checksum sit beside the session, which is
-- how odl_core will connect them. The file master is the testbench.
--
-- Documentation: hdl/odl_send/docs/verification_plan.md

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
entity odl_send_th is
    generic (
        DataOctets_g       : positive;
        EntityIdOctets_g   : positive;
        SeqOctets_g        : positive;
        Crc_g              : boolean;
        NameOctets_g       : positive;
        MaxSegmentOctets_g : positive
    );
    port (
        Clk            : out   std_logic;
        Rst            : in    std_logic;
        Start          : in    std_logic;
        Cancel         : in    std_logic;
        Busy           : out   std_logic;
        Done           : out   std_logic;
        StartIgnored   : out   std_logic;
        BadStart         : out   std_logic;
        Condition      : out   std_logic_vector(3 downto 0);
        Progress       : out   std_logic_vector(63 downto 0);
        SeqNext        : out   std_logic_vector(8 * SeqOctets_g - 1 downto 0);
        SourceId       : in    std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
        DestId         : in    std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
        Seq            : in    std_logic_vector(8 * SeqOctets_g - 1 downto 0);
        FileSize       : in    std_logic_vector(63 downto 0);
        Unbounded      : in    std_logic;
        ChecksumType   : in    std_logic_vector(3 downto 0);
        SegmentOctets  : in    std_logic_vector(15 downto 0);
        SrcName        : in    std_logic_vector(8 * NameOctets_g - 1 downto 0);
        SrcLen         : in    std_logic_vector(7 downto 0);
        DstName        : in    std_logic_vector(8 * NameOctets_g - 1 downto 0);
        DstLen         : in    std_logic_vector(7 downto 0);
        S_File_Data    : in    std_logic_vector(8 * DataOctets_g - 1 downto 0);
        S_File_Keep    : in    std_logic_vector(DataOctets_g - 1 downto 0);
        S_File_Valid   : in    std_logic;
        S_File_Ready   : out   std_logic;
        S_File_Last    : in    std_logic;
        M_Pdu_Data     : out   std_logic_vector(8 * DataOctets_g - 1 downto 0);
        M_Pdu_Keep     : out   std_logic_vector(DataOctets_g - 1 downto 0);
        M_Pdu_Valid    : out   std_logic;
        M_Pdu_Ready    : in    std_logic;
        M_Pdu_Last     : out   std_logic;
        M_Pdu_User     : out   std_logic_vector(PduUserWidth_c - 1 downto 0)
    );
end entity;

---------------------------------------------------------------------------------------------------
-- Architecture
---------------------------------------------------------------------------------------------------
architecture sim of odl_send_th is

    signal Clk_i           : std_logic := '0';
    signal ChecksumStart   : std_logic;
    signal Checksum        : std_logic_vector(31 downto 0);
    signal ChecksumValid   : std_logic;
    signal S_Cmd_Valid     : std_logic;
    signal S_Cmd_Ready     : std_logic;
    signal S_Cmd_Kind      : std_logic_vector(1 downto 0);
    signal S_Cmd_LargeFile : std_logic;
    signal S_Cmd_SumType   : std_logic_vector(3 downto 0);
    signal S_Cmd_FileSize  : std_logic_vector(63 downto 0);
    signal S_Cmd_Condition : std_logic_vector(3 downto 0);
    signal S_Cmd_Checksum  : std_logic_vector(31 downto 0);
    signal S_Cmd_Source    : std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
    signal S_Cmd_Dest      : std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
    signal S_Cmd_Fault     : std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
    signal S_Cmd_Seq       : std_logic_vector(8 * SeqOctets_g - 1 downto 0);
    signal S_Cmd_SrcName   : std_logic_vector(8 * NameOctets_g - 1 downto 0);
    signal S_Cmd_SrcLen    : std_logic_vector(7 downto 0);
    signal S_Cmd_DstName   : std_logic_vector(8 * NameOctets_g - 1 downto 0);
    signal S_Cmd_DstLen    : std_logic_vector(7 downto 0);
    signal S_Cmd_Offset    : std_logic_vector(63 downto 0);
    signal S_Cmd_SegLen    : std_logic_vector(15 downto 0);
    signal S_Seg_Data      : std_logic_vector(8 * DataOctets_g - 1 downto 0);
    signal S_Seg_Keep      : std_logic_vector(DataOctets_g - 1 downto 0);
    signal S_Seg_Valid     : std_logic;
    signal S_Seg_Ready     : std_logic;
    signal S_Seg_Last      : std_logic;
    signal S_Seg_FileLast  : std_logic;
    signal SumReady        : std_logic;
    signal M_Pdu_Valid_i   : std_logic;
    signal M_Pdu_Last_i    : std_logic;

begin

    Clk_i <= not Clk_i after 5 ns;
    Clk   <= Clk_i;

    M_Pdu_Valid <= M_Pdu_Valid_i;
    M_Pdu_Last  <= M_Pdu_Last_i;

    i_ti_uvvm_engine : entity uvvm_vvc_framework.ti_uvvm_engine;

    i_send : entity work.odl_send
        generic map (
            DataOctets_g       => DataOctets_g,
            EntityIdOctets_g   => EntityIdOctets_g,
            SeqOctets_g        => SeqOctets_g,
            Crc_g              => Crc_g,
            NameOctets_g       => NameOctets_g,
            MaxSegmentOctets_g => MaxSegmentOctets_g
        )
        port map (
            Clk                => Clk_i,
            Rst                => Rst,
            Start              => Start,
            Cancel             => Cancel,
            Busy               => Busy,
            Done               => Done,
            StartIgnored       => StartIgnored,
            BadStart             => BadStart,
            Condition          => Condition,
            Progress           => Progress,
            SeqNext            => SeqNext,
            SourceId           => SourceId,
            DestId             => DestId,
            Seq                => Seq,
            FileSize           => FileSize,
            Unbounded          => Unbounded,
            ChecksumType       => ChecksumType,
            SegmentOctets      => SegmentOctets,
            SrcName            => SrcName,
            SrcLen             => SrcLen,
            DstName            => DstName,
            DstLen             => DstLen,
            S_File_Data        => S_File_Data,
            S_File_Keep        => S_File_Keep,
            S_File_Valid       => S_File_Valid,
            S_File_Ready       => S_File_Ready,
            S_File_Last        => S_File_Last,
            ChecksumStart      => ChecksumStart,
            Checksum           => Checksum,
            ChecksumValid      => ChecksumValid,
            S_Cmd_Valid        => S_Cmd_Valid,
            S_Cmd_Ready        => S_Cmd_Ready,
            S_Cmd_Kind         => S_Cmd_Kind,
            S_Cmd_LargeFile    => S_Cmd_LargeFile,
            S_Cmd_ChecksumType => S_Cmd_SumType,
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
            S_Seg_Last         => S_Seg_Last,
            S_Seg_FileLast     => S_Seg_FileLast,
            M_Pdu_Valid        => M_Pdu_Valid_i,
            M_Pdu_Ready        => M_Pdu_Ready,
            M_Pdu_Last         => M_Pdu_Last_i
        );

    i_pdu : entity work.odl_pdu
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
            S_Cmd_ChecksumType => S_Cmd_SumType,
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
            M_Pdu_Valid        => M_Pdu_Valid_i,
            M_Pdu_Ready        => M_Pdu_Ready,
            M_Pdu_Last         => M_Pdu_Last_i,
            M_Pdu_User         => M_Pdu_User
        );

    i_checksum : entity work.odl_checksum
        generic map (
            DataOctets_g => DataOctets_g
        )
        port map (
            Clk            => Clk_i,
            Rst            => Rst,
            Start          => ChecksumStart,
            ChecksumType   => ChecksumType,
            S_Seg_Data     => S_Seg_Data,
            S_Seg_Keep     => S_Seg_Keep,
            S_Seg_Valid    => S_Seg_Valid,
            S_Seg_Ready    => SumReady,
            S_Seg_Last     => S_Seg_Last,
            S_Seg_FileLast => S_Seg_FileLast,
            Checksum       => Checksum,
            ChecksumValid  => ChecksumValid
        );

end architecture;
