---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- Class 1 session and segmenter. One start emits Metadata, File Data from offset 0, and EOF.
-- A bounded segment length is known from the file size. An unbounded segment is held until it
-- is full or TLast names its length. The checksum block and the PDU builder are outside.
--
-- Documentation: hdl/odl_send/docs/specification.md

---------------------------------------------------------------------------------------------------
-- Libraries
---------------------------------------------------------------------------------------------------
library ieee;
    use ieee.std_logic_1164.all;
    use ieee.numeric_std.all;

library work;
    use work.odl_pkg.all;

---------------------------------------------------------------------------------------------------
-- Entity
---------------------------------------------------------------------------------------------------
entity odl_send is
    generic (
        DataOctets_g       : positive;
        EntityIdOctets_g   : positive;
        SeqOctets_g        : positive;
        Crc_g              : boolean;
        NameOctets_g       : positive;
        MaxSegmentOctets_g : positive
    );
    port (
        Clk                : in    std_logic;
        Rst                : in    std_logic;
        Start              : in    std_logic;
        Cancel             : in    std_logic;
        Busy               : out   std_logic;
        Done               : out   std_logic;
        StartIgnored       : out   std_logic;
        BadStart             : out   std_logic;
        Condition          : out   std_logic_vector(3 downto 0);
        Progress           : out   std_logic_vector(63 downto 0);
        SeqNext            : out   std_logic_vector(8 * SeqOctets_g - 1 downto 0);
        SourceId           : in    std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
        DestId             : in    std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
        Seq                : in    std_logic_vector(8 * SeqOctets_g - 1 downto 0);
        FileSize           : in    std_logic_vector(63 downto 0);
        Unbounded          : in    std_logic;
        ChecksumType       : in    std_logic_vector(3 downto 0);
        SegmentOctets      : in    std_logic_vector(15 downto 0);
        SrcName            : in    std_logic_vector(8 * NameOctets_g - 1 downto 0);
        SrcLen             : in    std_logic_vector(7 downto 0);
        DstName            : in    std_logic_vector(8 * NameOctets_g - 1 downto 0);
        DstLen             : in    std_logic_vector(7 downto 0);
        S_File_Data        : in    std_logic_vector(8 * DataOctets_g - 1 downto 0);
        S_File_Keep        : in    std_logic_vector(DataOctets_g - 1 downto 0);
        S_File_Valid       : in    std_logic;
        S_File_Ready       : out   std_logic;
        S_File_Last        : in    std_logic;
        ChecksumStart      : out   std_logic;
        Checksum           : in    std_logic_vector(31 downto 0);
        ChecksumValid      : in    std_logic;
        S_Cmd_Valid        : out   std_logic;
        S_Cmd_Ready        : in    std_logic;
        S_Cmd_Kind         : out   std_logic_vector(1 downto 0);
        S_Cmd_LargeFile    : out   std_logic;
        S_Cmd_ChecksumType : out   std_logic_vector(3 downto 0);
        S_Cmd_FileSize     : out   std_logic_vector(63 downto 0);
        S_Cmd_Condition    : out   std_logic_vector(3 downto 0);
        S_Cmd_Checksum     : out   std_logic_vector(31 downto 0);
        S_Cmd_Source       : out   std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
        S_Cmd_Dest         : out   std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
        S_Cmd_Fault        : out   std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
        S_Cmd_Seq          : out   std_logic_vector(8 * SeqOctets_g - 1 downto 0);
        S_Cmd_SrcName      : out   std_logic_vector(8 * NameOctets_g - 1 downto 0);
        S_Cmd_SrcLen       : out   std_logic_vector(7 downto 0);
        S_Cmd_DstName      : out   std_logic_vector(8 * NameOctets_g - 1 downto 0);
        S_Cmd_DstLen       : out   std_logic_vector(7 downto 0);
        S_Cmd_Offset       : out   std_logic_vector(63 downto 0);
        S_Cmd_SegLen       : out   std_logic_vector(15 downto 0);
        S_Seg_Data         : out   std_logic_vector(8 * DataOctets_g - 1 downto 0);
        S_Seg_Keep         : out   std_logic_vector(DataOctets_g - 1 downto 0);
        S_Seg_Valid        : out   std_logic;
        S_Seg_Ready        : in    std_logic;
        S_Seg_Last         : out   std_logic;
        S_Seg_FileLast     : out   std_logic;
        M_Pdu_Valid        : in    std_logic;
        M_Pdu_Ready        : in    std_logic;
        M_Pdu_Last         : in    std_logic
    );
end entity;

---------------------------------------------------------------------------------------------------
-- Architecture
---------------------------------------------------------------------------------------------------
architecture rtl of odl_send is

    constant CmdMeta_c : std_logic_vector(1 downto 0) := "00";
    constant CmdFile_c : std_logic_vector(1 downto 0) := "01";
    constant CmdEof_c  : std_logic_vector(1 downto 0) := "10";

    type Phase_t is (PhIdle, PhArm, PhFill, PhCmd, PhWait, PhSum);
    type OctetArr_t is array (natural range <>) of Octet_t;

    type TwoProcess_r is record
        Phase        : Phase_t;
        Source       : unsigned(63 downto 0);
        Dest         : unsigned(63 downto 0);
        Seq          : unsigned(63 downto 0);
        FileSize     : unsigned(63 downto 0);
        Unbounded    : std_logic;
        Large        : std_logic;
        SumType      : std_logic_vector(3 downto 0);
        Segment      : natural range 0 to 65535;
        SrcName      : OctetArr_t(0 to NameOctets_g - 1);
        DstName      : OctetArr_t(0 to NameOctets_g - 1);
        SrcLen       : natural range 0 to 255;
        DstLen       : natural range 0 to 255;
        Progress     : unsigned(63 downto 0);
        Offset       : unsigned(63 downto 0);
        CancelPend   : std_logic;
        EndFile      : std_logic;
        NeedSum      : std_logic;
        HaveSum      : std_logic;
        Sum          : std_logic_vector(31 downto 0);
        CmdKind      : std_logic_vector(1 downto 0);
        CmdSize      : unsigned(63 downto 0);
        CmdCond      : std_logic_vector(3 downto 0);
        CmdSum       : std_logic_vector(31 downto 0);
        SegLen       : natural range 0 to 65535;
        SegLeft      : natural range 0 to 65535;
        Forward      : std_logic;
        Buf          : OctetArr_t(0 to MaxSegmentOctets_g - 1);
        BufCount     : natural range 0 to MaxSegmentOctets_g;
        BufIndex     : natural range 0 to MaxSegmentOctets_g;
        Done         : std_logic;
        StartIgnored : std_logic;
        BadStart       : std_logic;
        SumStart     : std_logic;
        SeqNext      : unsigned(63 downto 0);
        Condition    : std_logic_vector(3 downto 0);
    end record;

    constant Reset_c : TwoProcess_r := (
        Phase        => PhIdle,
        Source       => (others => '0'),
        Dest         => (others => '0'),
        Seq          => (others => '0'),
        FileSize     => (others => '0'),
        Unbounded    => '0',
        Large        => '0',
        SumType      => (others => '0'),
        Segment      => 0,
        SrcName      => (others => (others => '0')),
        DstName      => (others => (others => '0')),
        SrcLen       => 0,
        DstLen       => 0,
        Progress     => (others => '0'),
        Offset       => (others => '0'),
        CancelPend   => '0',
        EndFile      => '0',
        NeedSum      => '0',
        HaveSum      => '0',
        Sum          => (others => '0'),
        CmdKind      => CmdMeta_c,
        CmdSize      => (others => '0'),
        CmdCond      => (others => '0'),
        CmdSum       => (others => '0'),
        SegLen       => 0,
        SegLeft      => 0,
        Forward      => '0',
        Buf          => (others => (others => '0')),
        BufCount     => 0,
        BufIndex     => 0,
        Done         => '0',
        StartIgnored => '0',
        BadStart       => '0',
        SumStart     => '0',
        SeqNext      => (others => '0'),
        Condition    => (others => '0')
    );

    signal r      : TwoProcess_r := Reset_c;
    signal r_next : TwoProcess_r;

    function keepOk (keep : std_logic_vector) return boolean is
        variable SeenZero_v : boolean := false;
    begin

        for lane in keep'reverse_range loop
            if keep(lane) = '0' then
                SeenZero_v := true;
            elsif SeenZero_v then
                return false;
            end if;
        end loop;

        return true;

    end function;

    function keepCount (keep : std_logic_vector) return natural is
        variable N_v : natural := 0;
    begin

        for lane in 0 to DataOctets_g - 1 loop
            if keep(lane) = '1' then
                N_v := N_v + 1;
            end if;
        end loop;

        return N_v;

    end function;

    function crcFlag return std_logic is
    begin

        if Crc_g then
            return '1';
        end if;

        return '0';

    end function;

    function typeOk (kind : std_logic_vector(3 downto 0)) return boolean is
    begin

        return kind = ChecksumModular_c or kind = ChecksumCrc32c_c or kind = ChecksumNull_c;

    end function;

begin

    assert dataWidthOk(DataOctets_g)
        report "odl_send: DataOctets_g must be 1, 2, 4 or 8"
        severity failure;
    assert EntityIdOctets_g >= 1 and EntityIdOctets_g <= MaxEntityIdOctets_c
        report "odl_send: EntityIdOctets_g must be 1 to 8"
        severity failure;
    assert SeqOctets_g >= 1 and SeqOctets_g <= MaxSeqOctets_c
        report "odl_send: SeqOctets_g must be 1 to 8"
        severity failure;
    assert NameOctets_g >= 1 and NameOctets_g <= MaxLvOctets_c
        report "odl_send: NameOctets_g must be 1 to 255"
        severity failure;

    Busy          <= '0' when r.Phase = PhIdle else '1';
    Done          <= r.Done;
    StartIgnored  <= r.StartIgnored;
    BadStart        <= r.BadStart;
    Condition     <= r.Condition;
    Progress      <= std_logic_vector(r.Progress);
    SeqNext       <= std_logic_vector(r.SeqNext(8 * SeqOctets_g - 1 downto 0));
    ChecksumStart <= r.SumStart;

    p_comb : process (r, Rst, Start, Cancel, Checksum, ChecksumValid, SourceId, DestId, Seq, FileSize,
                      Unbounded, ChecksumType, SegmentOctets, SrcName, SrcLen, DstName, DstLen,
                      S_File_Data, S_File_Keep, S_File_Valid, S_File_Last, S_Cmd_Ready, S_Seg_Ready,
                      M_Pdu_Valid, M_Pdu_Ready, M_Pdu_Last) is
        variable v         : TwoProcess_r;
        variable Kept_v    : natural;
        variable Room_v    : natural;
        variable Beat_v    : natural;
        variable NextLen_v : natural;
        variable Large_v   : std_logic;
        variable Crc_v     : std_logic;
        variable SegIn_v   : natural;
        variable Remain_v  : unsigned(63 downto 0);

        procedure finish (cond : std_logic_vector(3 downto 0)) is
        begin

            v.Phase     := PhIdle;
            v.Done      := '1';
            v.Condition := cond;
            v.SeqNext   := v.Seq + 1;
            v.CancelPend := '0';

        end procedure;

        procedure issueMeta is
        begin

            v.Phase   := PhCmd;
            v.CmdKind := CmdMeta_c;
            v.CmdCond := ConditionNoError_c;
            v.CmdSum  := (others => '0');
            v.SegLen  := 0;
            v.Forward := '0';

            if v.Unbounded = '1' then
                v.CmdSize := (others => '0');
            else
                v.CmdSize := v.FileSize;
            end if;

        end procedure;

        procedure issueFile (
            len      : natural;
            end_file : std_logic;
            forward  : std_logic) is
        begin

            v.Phase   := PhCmd;
            v.CmdKind := CmdFile_c;
            v.CmdSize := v.FileSize;
            v.CmdCond := ConditionNoError_c;
            v.CmdSum  := (others => '0');
            v.SegLen  := len;
            v.SegLeft := len;
            v.EndFile := end_file;
            v.Forward := forward;
            v.BufIndex := 0;

        end procedure;

        procedure issueEof (cond : std_logic_vector(3 downto 0); size : unsigned(63 downto 0)) is
        begin

            v.Phase   := PhCmd;
            v.CmdKind := CmdEof_c;
            v.CmdCond := cond;
            v.CmdSize := size;
            v.SegLen  := 0;
            v.Forward := '0';

            if v.HaveSum = '1' then
                v.CmdSum := v.Sum;
            else
                v.CmdSum := (others => '0');
            end if;

        end procedure;

        procedure afterFile is
        begin

            v.Progress := v.Progress + to_unsigned(v.SegLen, 64);
            v.Offset   := v.Offset + to_unsigned(v.SegLen, 64);
            v.NeedSum  := '1';

            if v.EndFile = '1' or v.CancelPend = '1' then
                v.Phase := PhSum;
            elsif v.Unbounded = '1' then
                v.Phase    := PhFill;
                v.BufCount := 0;
            else
                Remain_v := v.FileSize - v.Progress;
                if Remain_v = 0 then
                    v.Phase := PhSum;
                else
                    NextLen_v := v.Segment;
                    if Remain_v < to_unsigned(v.Segment, 64) then
                        NextLen_v := to_integer(Remain_v);
                    end if;
                    if v.Progress + to_unsigned(NextLen_v, 64) = v.FileSize then
                        issueFile(NextLen_v, '1', '1');
                    else
                        issueFile(NextLen_v, '0', '1');
                    end if;
                end if;
            end if;

        end procedure;

        procedure latchStart is
        begin

            v.Source    := resize(unsigned(SourceId), 64);
            v.Dest      := resize(unsigned(DestId), 64);
            v.Seq       := resize(unsigned(Seq), 64);
            v.FileSize  := unsigned(FileSize);
            v.Unbounded := Unbounded;
            v.SumType   := ChecksumType;
            v.Segment   := to_integer(unsigned(SegmentOctets));
            v.SrcLen    := to_integer(unsigned(SrcLen));
            v.DstLen    := to_integer(unsigned(DstLen));
            v.Progress  := (others => '0');
            v.Offset    := (others => '0');
            v.CancelPend := '0';
            v.EndFile   := '0';
            v.NeedSum   := '0';
            v.HaveSum   := '0';
            v.Sum       := (others => '0');
            v.BufCount  := 0;
            v.BufIndex  := 0;

            if Unbounded = '1' or unsigned(FileSize(63 downto 32)) /= 0 then
                v.Large := '1';
            else
                v.Large := '0';
            end if;

            for i in 0 to NameOctets_g - 1 loop
                v.SrcName(i) := SrcName(8 * i + 7 downto 8 * i);
                v.DstName(i) := DstName(8 * i + 7 downto 8 * i);
            end loop;

        end procedure;

    begin

        v              := r;
        v.Done         := '0';
        v.StartIgnored := '0';
        v.BadStart       := '0';
        v.SumStart     := '0';

        if ChecksumValid = '1' then
            v.Sum     := Checksum;
            v.HaveSum := '1';
            v.CmdSum  := Checksum;
        end if;

        if Rst = '1' then
            v := Reset_c;
        else
            if Start = '1' and r.Phase /= PhIdle then
                v.StartIgnored := '1';
            end if;

            if Cancel = '1' and r.Phase /= PhIdle then
                v.CancelPend := '1';
            end if;

            case r.Phase is

                when PhIdle =>
                    if Start = '1' then
                        SegIn_v := to_integer(unsigned(SegmentOctets));
                        Large_v := '0';
                        if Unbounded = '1' or unsigned(FileSize(63 downto 32)) /= 0 then
                            Large_v := '1';
                        end if;
                        Crc_v := crcFlag;

                        if not typeOk(ChecksumType)
                           or not segmentAllowed(SegIn_v, DataOctets_g, Large_v, Crc_v)
                           or SegIn_v > MaxSegmentOctets_g
                           or to_integer(unsigned(SrcLen)) > NameOctets_g
                           or to_integer(unsigned(DstLen)) > NameOctets_g then
                            v.BadStart := '1';
                        else
                            latchStart;
                            v.SumStart := '1';
                            if Cancel = '1' then
                                finish(ConditionCancel_c);
                            else
                                v.Phase := PhArm;
                            end if;
                        end if;
                    end if;

                when PhArm =>
                    if v.CancelPend = '1' then
                        finish(ConditionCancel_c);
                    else
                        issueMeta;
                    end if;

                when PhFill =>
                    if S_File_Valid = '1' then
                        assert keepOk(S_File_Keep)
                            report "odl_send: S_File_Keep must be contiguous from lane 0"
                            severity failure;

                        Kept_v := keepCount(S_File_Keep);
                        Room_v := r.Segment - r.BufCount;

                        assert Kept_v > 0 and Kept_v <= Room_v
                            report "odl_send: file beat crosses a segment boundary"
                            severity failure;

                        for lane in 0 to DataOctets_g - 1 loop
                            if S_File_Keep(lane) = '1' then
                                v.Buf(v.BufCount) := S_File_Data(8 * lane + 7 downto 8 * lane);
                                v.BufCount        := v.BufCount + 1;
                            end if;
                        end loop;

                        if S_File_Last = '1' or v.BufCount = r.Segment or v.CancelPend = '1' then
                            if S_File_Last = '1' or v.CancelPend = '1' then
                                issueFile(v.BufCount, '1', '0');
                            else
                                issueFile(v.BufCount, '0', '0');
                            end if;
                        end if;
                    elsif v.CancelPend = '1' then
                        if r.BufCount = 0 then
                            if r.NeedSum = '1' then
                                v.Phase := PhSum;
                            else
                                issueEof(ConditionCancel_c, v.Progress);
                            end if;
                        else
                            issueFile(r.BufCount, '1', '0');
                        end if;
                    end if;

                when PhCmd =>
                    if S_Cmd_Ready = '1' then
                        v.Phase   := PhWait;
                        v.SegLeft := r.SegLen;
                        v.BufIndex := 0;
                    end if;

                when PhWait =>
                    if r.CmdKind = CmdFile_c and r.Forward = '1' and r.SegLeft > 0
                       and S_Seg_Ready = '1' and S_File_Valid = '1' then
                        assert keepOk(S_File_Keep)
                            report "odl_send: S_File_Keep must be contiguous from lane 0"
                            severity failure;

                        Kept_v := keepCount(S_File_Keep);

                        -- A beat that has just been accepted can still be visible in the delta
                        -- where SegLeft updates. Count it only while it fits the open segment.
                        if Kept_v > 0 and Kept_v <= r.SegLeft then
                            v.SegLeft := r.SegLeft - Kept_v;
                        end if;
                    end if;

                    if r.CmdKind = CmdFile_c and r.Forward = '0' and r.BufIndex < r.BufCount
                       and S_Seg_Ready = '1' then
                        Beat_v := DataOctets_g;
                        if r.BufCount - r.BufIndex < DataOctets_g then
                            Beat_v := r.BufCount - r.BufIndex;
                        end if;
                        v.BufIndex := r.BufIndex + Beat_v;
                    end if;

                    if M_Pdu_Valid = '1' and M_Pdu_Ready = '1' and M_Pdu_Last = '1' then
                        if r.CmdKind = CmdMeta_c then
                            if v.CancelPend = '1' then
                                issueEof(ConditionCancel_c, (others => '0'));
                            elsif r.Unbounded = '0' and r.FileSize = 0 then
                                issueEof(ConditionNoError_c, (others => '0'));
                            elsif r.Unbounded = '1' then
                                v.Phase    := PhFill;
                                v.BufCount := 0;
                            else
                                NextLen_v := r.Segment;
                                if r.FileSize < to_unsigned(r.Segment, 64) then
                                    NextLen_v := to_integer(r.FileSize);
                                end if;
                                if to_unsigned(NextLen_v, 64) = r.FileSize then
                                    issueFile(NextLen_v, '1', '1');
                                else
                                    issueFile(NextLen_v, '0', '1');
                                end if;
                            end if;
                        elsif r.CmdKind = CmdFile_c then
                            afterFile;
                        else
                            finish(r.CmdCond);
                        end if;
                    end if;

                when PhSum =>
                    if v.HaveSum = '1' or ChecksumValid = '1' then
                        if ChecksumValid = '1' then
                            v.CmdSum := Checksum;
                        end if;

                        if v.CancelPend = '1' then
                            issueEof(ConditionCancel_c, v.Progress);
                        elsif v.Unbounded = '1' then
                            issueEof(ConditionNoError_c, v.Progress);
                        else
                            issueEof(ConditionNoError_c, v.FileSize);
                        end if;
                    end if;

            end case;
        end if;

        r_next <= v;

        S_Cmd_Valid        <= '0';
        S_Cmd_Kind         <= r.CmdKind;
        S_Cmd_LargeFile    <= r.Large;
        S_Cmd_ChecksumType <= r.SumType;
        S_Cmd_FileSize     <= std_logic_vector(r.CmdSize);
        S_Cmd_Condition    <= r.CmdCond;
        S_Cmd_Checksum     <= r.CmdSum;
        S_Cmd_Source       <= std_logic_vector(r.Source(8 * EntityIdOctets_g - 1 downto 0));
        S_Cmd_Dest         <= std_logic_vector(r.Dest(8 * EntityIdOctets_g - 1 downto 0));
        S_Cmd_Fault        <= std_logic_vector(r.Source(8 * EntityIdOctets_g - 1 downto 0));
        S_Cmd_Seq          <= std_logic_vector(r.Seq(8 * SeqOctets_g - 1 downto 0));
        S_Cmd_SrcLen       <= std_logic_vector(to_unsigned(r.SrcLen, 8));
        S_Cmd_DstLen       <= std_logic_vector(to_unsigned(r.DstLen, 8));
        S_Cmd_Offset       <= std_logic_vector(r.Offset);
        S_Cmd_SegLen       <= std_logic_vector(to_unsigned(r.SegLen, 16));
        S_File_Ready       <= '0';
        S_Seg_Valid        <= '0';
        S_Seg_Last         <= '0';
        S_Seg_FileLast     <= '0';
        S_Seg_Data         <= (others => '0');
        S_Seg_Keep         <= (others => '0');

        for i in 0 to NameOctets_g - 1 loop
            S_Cmd_SrcName(8 * i + 7 downto 8 * i) <= r.SrcName(i);
            S_Cmd_DstName(8 * i + 7 downto 8 * i) <= r.DstName(i);
        end loop;

        if r.Phase = PhCmd then
            S_Cmd_Valid <= '1';
        end if;

        if r.Phase = PhFill then
            S_File_Ready <= '1';
        end if;

        if r.Phase = PhWait and r.CmdKind = CmdFile_c and r.Forward = '1' and r.SegLeft > 0 then
            S_File_Ready <= S_Seg_Ready;

            if S_File_Valid = '1' and S_Seg_Ready = '1' then
                S_Seg_Valid <= '1';
                S_Seg_Data  <= S_File_Data;
                S_Seg_Keep  <= S_File_Keep;

                -- Every segment ends with Last, so the checksum block snapshots the octets
                -- already forwarded. FileLast is only the file tail or a cancel: that is
                -- what pads a short modular word. A cancel that arrives after this beat,
                -- while the PDU CRC is still leaving, then finds the snapshot in PhSum.
                if keepCount(S_File_Keep) >= r.SegLeft then
                    S_Seg_Last <= '1';

                    if r.EndFile = '1' or r.CancelPend = '1' or Cancel = '1' then
                        S_Seg_FileLast <= '1';
                    end if;
                end if;
            end if;
        end if;

        if r.Phase = PhWait and r.CmdKind = CmdFile_c and r.Forward = '0'
           and r.BufIndex < r.BufCount and S_Seg_Ready = '1' then
            Beat_v := DataOctets_g;
            if r.BufCount - r.BufIndex < DataOctets_g then
                Beat_v := r.BufCount - r.BufIndex;
            end if;

            S_Seg_Valid <= '1';

            for lane in 0 to DataOctets_g - 1 loop
                if lane < Beat_v then
                    S_Seg_Data(8 * lane + 7 downto 8 * lane) <= r.Buf(r.BufIndex + lane);
                    S_Seg_Keep(lane) <= '1';
                end if;
            end loop;

            if r.BufIndex + Beat_v = r.BufCount then
                S_Seg_Last <= '1';

                if r.EndFile = '1' or r.CancelPend = '1' then
                    S_Seg_FileLast <= '1';
                end if;
            end if;
        end if;

    end process;

    p_seq : process (Clk) is
    begin

        if rising_edge(Clk) then
            if Rst = '0' and r.Phase = PhWait and r.CmdKind = CmdFile_c and r.Forward = '1'
               and r.SegLeft > 0 and S_Seg_Ready = '1' and S_File_Valid = '1' then
                assert keepCount(S_File_Keep) <= r.SegLeft
                    report "odl_send: file beat does not fit the open segment"
                    severity failure;

                if S_File_Last = '1' then
                    assert keepCount(S_File_Keep) = r.SegLeft
                        report "odl_send: TLast before the bounded segment is full"
                        severity failure;
                end if;
            end if;

            r <= r_next;
            if Rst = '1' then
                r <= Reset_c;
            end if;
        end if;

    end process;

end architecture;
