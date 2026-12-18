---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- Class 1 sender. Connects the register file, the session, the checksum, the PDU builder and
-- the PDU CRC. The file port and the PDU port are the data pins. The management port is AXI4-Lite.
--
-- Documentation: hdl/odl_core/docs/specification.md

---------------------------------------------------------------------------------------------------
-- Libraries
---------------------------------------------------------------------------------------------------
library ieee;
    use ieee.std_logic_1164.all;

library work;
    use work.odl_pkg.all;

---------------------------------------------------------------------------------------------------
-- Entity
---------------------------------------------------------------------------------------------------
entity odl_core is
    generic (
        DataOctets_g       : positive := 4;
        EntityIdOctets_g   : positive := 1;
        SeqOctets_g        : positive := 1;
        Crc_g              : boolean  := false;
        NameOctets_g       : positive := 64;
        MaxSegmentOctets_g : positive := 4096
    );
    port (
        Clk               : in    std_logic;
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
architecture rtl of odl_core is

    signal Start         : std_logic;
    signal Cancel        : std_logic;
    signal Busy          : std_logic;
    signal Done          : std_logic;
    signal BadStart      : std_logic;
    signal Condition     : std_logic_vector(3 downto 0);
    signal Progress      : std_logic_vector(63 downto 0);
    signal SeqNext       : std_logic_vector(8 * SeqOctets_g - 1 downto 0);
    signal SourceId      : std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
    signal DestId        : std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
    signal Seq           : std_logic_vector(8 * SeqOctets_g - 1 downto 0);
    signal FileSize      : std_logic_vector(63 downto 0);
    signal Unbounded     : std_logic;
    signal ChecksumType  : std_logic_vector(3 downto 0);
    signal SegmentOctets : std_logic_vector(15 downto 0);
    signal SrcLen        : std_logic_vector(7 downto 0);
    signal DstLen        : std_logic_vector(7 downto 0);
    signal SrcName       : std_logic_vector(8 * NameOctets_g - 1 downto 0);
    signal DstName       : std_logic_vector(8 * NameOctets_g - 1 downto 0);
    signal SumStart      : std_logic;
    signal SumWord       : std_logic_vector(31 downto 0);
    signal SumValid      : std_logic;
    signal CmdValid      : std_logic;
    signal CmdReady      : std_logic;
    signal CmdKind       : std_logic_vector(1 downto 0);
    signal CmdLarge      : std_logic;
    signal CmdType       : std_logic_vector(3 downto 0);
    signal CmdSize       : std_logic_vector(63 downto 0);
    signal CmdCond       : std_logic_vector(3 downto 0);
    signal CmdSum        : std_logic_vector(31 downto 0);
    signal CmdSource     : std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
    signal CmdDest       : std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
    signal CmdFault      : std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
    signal CmdSeq        : std_logic_vector(8 * SeqOctets_g - 1 downto 0);
    signal CmdSrcName    : std_logic_vector(8 * NameOctets_g - 1 downto 0);
    signal CmdSrcLen     : std_logic_vector(7 downto 0);
    signal CmdDstName    : std_logic_vector(8 * NameOctets_g - 1 downto 0);
    signal CmdDstLen     : std_logic_vector(7 downto 0);
    signal CmdOffset     : std_logic_vector(63 downto 0);
    signal CmdSegLen     : std_logic_vector(15 downto 0);
    signal SegData       : std_logic_vector(8 * DataOctets_g - 1 downto 0);
    signal SegKeep       : std_logic_vector(DataOctets_g - 1 downto 0);
    signal SegValid      : std_logic;
    signal SegReadyPdu   : std_logic;
    signal SegReadySum   : std_logic;
    signal SegReady      : std_logic;
    signal SegLast       : std_logic;
    signal SegFileLast   : std_logic;
    signal BodyData      : std_logic_vector(8 * DataOctets_g - 1 downto 0);
    signal BodyKeep      : std_logic_vector(DataOctets_g - 1 downto 0);
    signal BodyValid     : std_logic;
    signal BodyReady     : std_logic;
    signal BodyLast      : std_logic;
    signal BodyUser      : std_logic_vector(PduUserWidth_c - 1 downto 0);
    signal PduValid      : std_logic;
    signal PduLast       : std_logic;
    signal PduAccepted   : std_logic;
    signal PduUser       : std_logic_vector(PduUserWidth_c - 1 downto 0);

begin

    assert dataWidthOk(DataOctets_g)
        report "odl_core: DataOctets_g must be 1, 2, 4, or 8"
        severity failure;
    assert EntityIdOctets_g <= 8
        report "odl_core: EntityIdOctets_g must be 1 to 8"
        severity failure;
    assert SeqOctets_g <= 8
        report "odl_core: SeqOctets_g must be 1 to 8"
        severity failure;
    assert NameOctets_g <= 64
        report "odl_core: NameOctets_g must be 1 to 64"
        severity failure;
    assert MaxSegmentOctets_g <= 65535
        report "odl_core: MaxSegmentOctets_g must be at most 65535"
        severity failure;

    -- The session presents a segment beat only while the builder is ready. The checksum
    -- watches that same beat and does not stall it.
    SegReady    <= SegReadyPdu and SegReadySum;
    PduAccepted <= PduValid and M_Pdu_Ready and PduLast;
    i_mib : entity work.odl_mib
        generic map (
            DataOctets_g     => DataOctets_g,
            EntityIdOctets_g => EntityIdOctets_g,
            SeqOctets_g      => SeqOctets_g,
            Crc_g            => Crc_g,
            NameOctets_g     => NameOctets_g
        )
        port map (
            Clk               => Clk,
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
            Start             => Start,
            Cancel            => Cancel,
            Busy              => Busy,
            Done              => Done,
            BadStart          => BadStart,
            PduLast           => PduAccepted,
            Condition         => Condition,
            Progress          => Progress,
            SeqNext           => SeqNext,
            Checksum          => SumWord,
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
            Clk                => Clk,
            Rst                => Rst,
            Start              => Start,
            Cancel             => Cancel,
            Busy               => Busy,
            Done               => Done,
            StartIgnored       => open,
            BadStart           => BadStart,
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
            ChecksumStart      => SumStart,
            Checksum           => SumWord,
            ChecksumValid      => SumValid,
            S_Cmd_Valid        => CmdValid,
            S_Cmd_Ready        => CmdReady,
            S_Cmd_Kind         => CmdKind,
            S_Cmd_LargeFile    => CmdLarge,
            S_Cmd_ChecksumType => CmdType,
            S_Cmd_FileSize     => CmdSize,
            S_Cmd_Condition    => CmdCond,
            S_Cmd_Checksum     => CmdSum,
            S_Cmd_Source       => CmdSource,
            S_Cmd_Dest         => CmdDest,
            S_Cmd_Fault        => CmdFault,
            S_Cmd_Seq          => CmdSeq,
            S_Cmd_SrcName      => CmdSrcName,
            S_Cmd_SrcLen       => CmdSrcLen,
            S_Cmd_DstName      => CmdDstName,
            S_Cmd_DstLen       => CmdDstLen,
            S_Cmd_Offset       => CmdOffset,
            S_Cmd_SegLen       => CmdSegLen,
            S_Seg_Data         => SegData,
            S_Seg_Keep         => SegKeep,
            S_Seg_Valid        => SegValid,
            S_Seg_Ready        => SegReady,
            S_Seg_Last         => SegLast,
            S_Seg_FileLast     => SegFileLast,
            M_Pdu_Valid        => PduValid,
            M_Pdu_Ready        => M_Pdu_Ready,
            M_Pdu_Last         => PduLast
        );

    i_checksum : entity work.odl_checksum
        generic map (
            DataOctets_g => DataOctets_g
        )
        port map (
            Clk            => Clk,
            Rst            => Rst,
            Start          => SumStart,
            ChecksumType   => ChecksumType,
            S_Seg_Data     => SegData,
            S_Seg_Keep     => SegKeep,
            S_Seg_Valid    => SegValid,
            S_Seg_Ready    => SegReadySum,
            S_Seg_Last     => SegLast,
            S_Seg_FileLast => SegFileLast,
            Checksum       => SumWord,
            ChecksumValid  => SumValid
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
            Clk                => Clk,
            Rst                => Rst,
            S_Cmd_Valid        => CmdValid,
            S_Cmd_Ready        => CmdReady,
            S_Cmd_Kind         => CmdKind,
            S_Cmd_LargeFile    => CmdLarge,
            S_Cmd_ChecksumType => CmdType,
            S_Cmd_FileSize     => CmdSize,
            S_Cmd_Condition    => CmdCond,
            S_Cmd_Checksum     => CmdSum,
            S_Cmd_Source       => CmdSource,
            S_Cmd_Dest         => CmdDest,
            S_Cmd_Fault        => CmdFault,
            S_Cmd_Seq          => CmdSeq,
            S_Cmd_SrcName      => CmdSrcName,
            S_Cmd_SrcLen       => CmdSrcLen,
            S_Cmd_DstName      => CmdDstName,
            S_Cmd_DstLen       => CmdDstLen,
            S_Cmd_Offset       => CmdOffset,
            S_Cmd_SegLen       => CmdSegLen,
            S_Seg_Data         => SegData,
            S_Seg_Keep         => SegKeep,
            S_Seg_Valid        => SegValid,
            S_Seg_Ready        => SegReadyPdu,
            M_Pdu_Data         => BodyData,
            M_Pdu_Keep         => BodyKeep,
            M_Pdu_Valid        => BodyValid,
            M_Pdu_Ready        => BodyReady,
            M_Pdu_Last         => BodyLast,
            M_Pdu_User         => BodyUser
        );

    i_crc : entity work.odl_crc
        generic map (
            DataOctets_g => DataOctets_g,
            Crc_g        => Crc_g
        )
        port map (
            Clk         => Clk,
            Rst         => Rst,
            S_Pdu_Data  => BodyData,
            S_Pdu_Keep  => BodyKeep,
            S_Pdu_Valid => BodyValid,
            S_Pdu_Ready => BodyReady,
            S_Pdu_Last  => BodyLast,
            S_Pdu_User  => BodyUser,
            M_Pdu_Data  => M_Pdu_Data,
            M_Pdu_Keep  => M_Pdu_Keep,
            M_Pdu_Valid => PduValid,
            M_Pdu_Ready => M_Pdu_Ready,
            M_Pdu_Last  => PduLast,
            M_Pdu_User  => PduUser
        );

    M_Pdu_Valid <= PduValid;
    M_Pdu_Last  <= PduLast;
    M_Pdu_User  <= PduUser;

end architecture;
