---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- Register file of one Class 1 send. The shadow is what AXI reads and writes. The latch drives
-- the session ports and updates when start is accepted. Reset keeps the sequence number, the
-- entity IDs, the file names, and the segment size.
--
-- Documentation: hdl/odl_mib/docs/specification.md

---------------------------------------------------------------------------------------------------
-- Libraries
---------------------------------------------------------------------------------------------------
library ieee;
    use ieee.std_logic_1164.all;
    use ieee.numeric_std.all;

library olo;

library work;
    use work.odl_pkg.all;
    use work.odl_regs_pkg.all;

---------------------------------------------------------------------------------------------------
-- Entity
---------------------------------------------------------------------------------------------------
entity odl_mib is
    generic (
        DataOctets_g     : positive := 4;
        EntityIdOctets_g : positive := 1;
        SeqOctets_g      : positive := 1;
        Crc_g            : boolean  := false;
        NameOctets_g     : positive := 64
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
architecture rtl of odl_mib is

    type OctetArr_t is array (0 to 63) of std_logic_vector(7 downto 0);

    type Cfg_r is record
        Seq       : unsigned(63 downto 0);
        Source    : unsigned(63 downto 0);
        Dest      : unsigned(63 downto 0);
        Size      : unsigned(63 downto 0);
        Checksum  : std_logic_vector(3 downto 0);
        Unbounded : std_logic;
        SrcLen    : unsigned(7 downto 0);
        DstLen    : unsigned(7 downto 0);
        Segment   : unsigned(15 downto 0);
        SrcName   : OctetArr_t;
        DstName   : OctetArr_t;
    end record;

    type TwoProcess_r is record
        Shadow   : Cfg_r;
        Latched  : Cfg_r;
        LastSum  : std_logic_vector(31 downto 0);
        LastCond : std_logic_vector(3 downto 0);
        PduCount : unsigned(15 downto 0);
        Refused  : unsigned(15 downto 0);
        Start    : std_logic;
        Cancel   : std_logic;
        Scratch  : std_logic_vector(31 downto 0);
        RdData   : std_logic_vector(31 downto 0);
        RdValid  : std_logic;
    end record;

    function initCfg return Cfg_r is
        variable Cfg_v : Cfg_r;
    begin

        Cfg_v.Seq       := (others => '0');
        Cfg_v.Source    := (others => '0');
        Cfg_v.Dest      := (others => '0');
        Cfg_v.Size      := (others => '0');
        Cfg_v.Checksum  := (others => '0');
        Cfg_v.Unbounded := '0';
        Cfg_v.SrcLen    := (others => '0');
        Cfg_v.DstLen    := (others => '0');
        Cfg_v.Segment   := unsigned(RegSegmentReset_c(SegmentOctetsHi_c downto SegmentOctetsLo_c));
        Cfg_v.SrcName   := (others => (others => '0'));
        Cfg_v.DstName   := (others => (others => '0'));
        return Cfg_v;

    end function;

    constant InitCfg_c : Cfg_r := initCfg;

    function satInc(value : unsigned(15 downto 0)) return unsigned is
    begin

        if value = x"FFFF" then
            return value;
        end if;

        return value + 1;

    end function;

    function applyBytes(
        old  : std_logic_vector(31 downto 0);
        data : std_logic_vector(31 downto 0);
        ena  : std_logic_vector(3 downto 0)) return std_logic_vector is
        variable Word_v : std_logic_vector(31 downto 0);
    begin

        Word_v := old;

        for b in 0 to 3 loop
            if ena(b) = '1' then
                Word_v(8 * b + 7 downto 8 * b) := data(8 * b + 7 downto 8 * b);
            end if;
        end loop;

        return Word_v;

    end function;

    function cfgWord(cfg : Cfg_r) return std_logic_vector is
        variable Word_v : std_logic_vector(31 downto 0) := (others => '0');
    begin

        Word_v(CfgTypeHi_c downto CfgTypeLo_c)       := cfg.Checksum;
        Word_v(CfgUnbounded_c)                       := cfg.Unbounded;
        Word_v(CfgSrcLenHi_c downto CfgSrcLenLo_c)   := std_logic_vector(cfg.SrcLen);
        Word_v(CfgDstLenHi_c downto CfgDstLenLo_c)   := std_logic_vector(cfg.DstLen);
        return Word_v;

    end function;

    function nameWord(name : OctetArr_t; index : natural) return std_logic_vector is
        variable Word_v : std_logic_vector(31 downto 0);
    begin

        for b in 0 to 3 loop
            Word_v(8 * b + 7 downto 8 * b) := name(index * 4 + b);
        end loop;

        return Word_v;

    end function;

    procedure storeWord(
        variable name : inout OctetArr_t;
        index         : natural;
        word          : std_logic_vector(31 downto 0)) is
    begin

        for b in 0 to 3 loop
            name(index * 4 + b) := word(8 * b + 7 downto 8 * b);
        end loop;

    end procedure;

    function inWindow(addr : natural; base : natural; count : natural; stride : natural) return boolean is
    begin

        return addr >= base and addr < base + count * stride;

    end function;

    signal Rb_Addr    : std_logic_vector(7 downto 0);
    signal Rb_Wr      : std_logic;
    signal Rb_ByteEna : std_logic_vector(3 downto 0);
    signal Rb_WrData  : std_logic_vector(31 downto 0);
    signal Rb_Rd      : std_logic;
    signal Rb_RdData  : std_logic_vector(31 downto 0);
    signal Rb_RdValid : std_logic;

    signal r      : TwoProcess_r := (
        Shadow   => InitCfg_c,
        Latched  => InitCfg_c,
        LastSum  => (others => '0'),
        LastCond => (others => '0'),
        PduCount => (others => '0'),
        Refused  => (others => '0'),
        Start    => '0',
        Cancel   => '0',
        Scratch  => (others => '0'),
        RdData   => (others => '0'),
        RdValid  => '0');
    signal r_next : TwoProcess_r;

begin

    assert dataWidthOk(DataOctets_g)
        report "odl_mib: DataOctets_g must be 1, 2, 4, or 8"
        severity failure;
    assert EntityIdOctets_g <= 8
        report "odl_mib: EntityIdOctets_g must be 1 to 8"
        severity failure;
    assert SeqOctets_g <= 8
        report "odl_mib: SeqOctets_g must be 1 to 8"
        severity failure;
    assert NameOctets_g <= 64
        report "odl_mib: NameOctets_g must be 1 to 64"
        severity failure;

    i_axi : entity olo.olo_axi_lite_slave
        generic map (
            AxiAddrWidth_g => 8,
            AxiDataWidth_g => 32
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
            S_AxiLite_BReady => S_AxiLite_BReady,
            S_AxiLite_RData   => S_AxiLite_RData,
            S_AxiLite_RResp   => S_AxiLite_RResp,
            S_AxiLite_RValid  => S_AxiLite_RValid,
            S_AxiLite_RReady  => S_AxiLite_RReady,
            Rb_Addr           => Rb_Addr,
            Rb_Wr             => Rb_Wr,
            Rb_ByteEna        => Rb_ByteEna,
            Rb_WrData         => Rb_WrData,
            Rb_Rd             => Rb_Rd,
            Rb_RdData         => Rb_RdData,
            Rb_RdValid        => Rb_RdValid
        );

    Rb_RdData  <= r.RdData;
    Rb_RdValid <= r.RdValid;

    Start         <= r.Start;
    Cancel        <= r.Cancel;
    SourceId      <= std_logic_vector(r.Latched.Source(SourceId'range));
    DestId        <= std_logic_vector(r.Latched.Dest(DestId'range));
    Seq           <= std_logic_vector(r.Latched.Seq(Seq'range));
    FileSize      <= std_logic_vector(r.Latched.Size);
    Unbounded     <= r.Latched.Unbounded;
    ChecksumType  <= r.Latched.Checksum;
    SegmentOctets <= std_logic_vector(r.Latched.Segment);
    SrcLen        <= std_logic_vector(r.Latched.SrcLen);
    DstLen        <= std_logic_vector(r.Latched.DstLen);

    g_name : for i in 0 to NameOctets_g - 1 generate
        SrcName(8 * i + 7 downto 8 * i) <= r.Latched.SrcName(i);
        DstName(8 * i + 7 downto 8 * i) <= r.Latched.DstName(i);
    end generate;

    p_comb : process (r, Rb_Addr, Rb_Wr, Rb_ByteEna, Rb_WrData, Rb_Rd, Busy, Done, BadStart, PduLast, Condition, Progress, SeqNext, Checksum) is
        variable v       : TwoProcess_r;
        variable Addr_v  : natural := 0;
        variable Index_v : natural := 0;
        variable Word_v  : std_logic_vector(31 downto 0);
        variable Wide_v  : unsigned(63 downto 0);
        variable Known_v : boolean;
    begin

        v         := r;
        v.Start   := '0';
        v.Cancel  := '0';
        v.RdValid := '0';

        if Rb_Wr = '1' then
            Addr_v := to_integer(unsigned(Rb_Addr));

            if Addr_v = RegCtrl_c then
                if Rb_ByteEna(0) = '1' and Rb_WrData(CtrlStart_c) = '1' and Busy = '0' then
                    v.Latched := v.Shadow;
                    v.Start   := '1';
                end if;

                if Rb_ByteEna(0) = '1' and Rb_WrData(CtrlCancel_c) = '1' then
                    v.Cancel := '1';
                end if;

            elsif Addr_v = RegSeqLo_c and Busy = '0' then
                Word_v := applyBytes(std_logic_vector(r.Shadow.Seq(31 downto 0)), Rb_WrData, Rb_ByteEna);
                Wide_v := v.Shadow.Seq;
                Wide_v(31 downto 0) := unsigned(Word_v);
                v.Shadow.Seq := Wide_v;

            elsif Addr_v = RegSeqHi_c and Busy = '0' then
                Word_v := applyBytes(std_logic_vector(r.Shadow.Seq(63 downto 32)), Rb_WrData, Rb_ByteEna);
                Wide_v := v.Shadow.Seq;
                Wide_v(63 downto 32) := unsigned(Word_v);
                v.Shadow.Seq := Wide_v;

            elsif Addr_v = RegSourceLo_c and Busy = '0' then
                Word_v := applyBytes(std_logic_vector(r.Shadow.Source(31 downto 0)), Rb_WrData, Rb_ByteEna);
                Wide_v := v.Shadow.Source;
                Wide_v(31 downto 0) := unsigned(Word_v);
                v.Shadow.Source := Wide_v;

            elsif Addr_v = RegSourceHi_c and Busy = '0' then
                Word_v := applyBytes(std_logic_vector(r.Shadow.Source(63 downto 32)), Rb_WrData, Rb_ByteEna);
                Wide_v := v.Shadow.Source;
                Wide_v(63 downto 32) := unsigned(Word_v);
                v.Shadow.Source := Wide_v;

            elsif Addr_v = RegDestLo_c then
                Word_v := applyBytes(std_logic_vector(r.Shadow.Dest(31 downto 0)), Rb_WrData, Rb_ByteEna);
                Wide_v := v.Shadow.Dest;
                Wide_v(31 downto 0) := unsigned(Word_v);
                v.Shadow.Dest := Wide_v;

            elsif Addr_v = RegDestHi_c then
                Word_v := applyBytes(std_logic_vector(r.Shadow.Dest(63 downto 32)), Rb_WrData, Rb_ByteEna);
                Wide_v := v.Shadow.Dest;
                Wide_v(63 downto 32) := unsigned(Word_v);
                v.Shadow.Dest := Wide_v;

            elsif Addr_v = RegSizeLo_c then
                Word_v := applyBytes(std_logic_vector(r.Shadow.Size(31 downto 0)), Rb_WrData, Rb_ByteEna);
                Wide_v := v.Shadow.Size;
                Wide_v(31 downto 0) := unsigned(Word_v);
                v.Shadow.Size := Wide_v;

            elsif Addr_v = RegSizeHi_c then
                Word_v := applyBytes(std_logic_vector(r.Shadow.Size(63 downto 32)), Rb_WrData, Rb_ByteEna);
                Wide_v := v.Shadow.Size;
                Wide_v(63 downto 32) := unsigned(Word_v);
                v.Shadow.Size := Wide_v;

            elsif Addr_v = RegCfg_c then
                Word_v := applyBytes(cfgWord(r.Shadow), Rb_WrData, Rb_ByteEna);

                if to_integer(unsigned(Word_v(CfgSrcLenHi_c downto CfgSrcLenLo_c))) <= NameOctets_g
                   and to_integer(unsigned(Word_v(CfgDstLenHi_c downto CfgDstLenLo_c))) <= NameOctets_g then
                    v.Shadow.Checksum  := Word_v(CfgTypeHi_c downto CfgTypeLo_c);
                    v.Shadow.Unbounded := Word_v(CfgUnbounded_c);
                    v.Shadow.SrcLen    := unsigned(Word_v(CfgSrcLenHi_c downto CfgSrcLenLo_c));
                    v.Shadow.DstLen    := unsigned(Word_v(CfgDstLenHi_c downto CfgDstLenLo_c));
                else
                    v.Refused := satInc(v.Refused);
                end if;

            elsif Addr_v = RegSegment_c then
                Word_v := (others => '0');
                Word_v(SegmentOctetsHi_c downto SegmentOctetsLo_c) := std_logic_vector(r.Shadow.Segment);
                Word_v := applyBytes(Word_v, Rb_WrData, Rb_ByteEna);

                -- Large file and the CRC reserved, so one stored value fits every transaction.
                if segmentAllowed(
                    to_integer(unsigned(Word_v(SegmentOctetsHi_c downto SegmentOctetsLo_c))),
                    DataOctets_g, '1', '1') then
                    v.Shadow.Segment := unsigned(Word_v(SegmentOctetsHi_c downto SegmentOctetsLo_c));
                else
                    v.Refused := satInc(v.Refused);
                end if;

            elsif Addr_v = RegScratch_c then
                v.Scratch := applyBytes(r.Scratch, Rb_WrData, Rb_ByteEna);

            elsif Addr_v = RegCounts_c then
                v.PduCount := (others => '0');
                v.Refused  := (others => '0');

            elsif inWindow(Addr_v, RegSrcNameBase_c, RegSrcNameCount_c, RegSrcNameStride_c) then
                Index_v := (Addr_v - RegSrcNameBase_c) / RegSrcNameStride_c;
                Word_v  := applyBytes(nameWord(r.Shadow.SrcName, Index_v), Rb_WrData, Rb_ByteEna);
                storeWord(v.Shadow.SrcName, Index_v, Word_v);

            elsif inWindow(Addr_v, RegDstNameBase_c, RegDstNameCount_c, RegDstNameStride_c) then
                Index_v := (Addr_v - RegDstNameBase_c) / RegDstNameStride_c;
                Word_v  := applyBytes(nameWord(r.Shadow.DstName, Index_v), Rb_WrData, Rb_ByteEna);
                storeWord(v.Shadow.DstName, Index_v, Word_v);
            end if;
        end if;

        if Done = '1' then
            Wide_v           := (others => '0');
            Wide_v(SeqNext'range) := unsigned(SeqNext);
            v.Shadow.Seq     := Wide_v;
            v.LastSum        := Checksum;
            v.LastCond       := Condition;
        end if;

        if BadStart = '1' then
            v.Refused := satInc(v.Refused);
        end if;

        if PduLast = '1' then
            v.PduCount := satInc(v.PduCount);
        end if;

        if Rb_Rd = '1' then
            Addr_v  := to_integer(unsigned(Rb_Addr));
            Word_v  := (others => '0');
            Known_v := true;

            if Addr_v = RegId_c then
                Word_v := RegMapId_c;
            elsif Addr_v = RegCtrl_c then
                Word_v := (others => '0');
            elsif Addr_v = RegStatus_c then
                Word_v(StatusBusy_c) := Busy;
                Word_v(StatusConditionHi_c downto StatusConditionLo_c) := Condition;
                Word_v(StatusLastHi_c downto StatusLastLo_c) := r.LastCond;
            elsif Addr_v = RegProgressLo_c then
                Word_v := Progress(31 downto 0);
            elsif Addr_v = RegProgressHi_c then
                Word_v := Progress(63 downto 32);
            elsif Addr_v = RegSeqLo_c then
                Word_v := std_logic_vector(r.Shadow.Seq(31 downto 0));
            elsif Addr_v = RegSeqHi_c then
                Word_v := std_logic_vector(r.Shadow.Seq(63 downto 32));
            elsif Addr_v = RegSourceLo_c then
                Word_v := std_logic_vector(r.Shadow.Source(31 downto 0));
            elsif Addr_v = RegSourceHi_c then
                Word_v := std_logic_vector(r.Shadow.Source(63 downto 32));
            elsif Addr_v = RegDestLo_c then
                Word_v := std_logic_vector(r.Shadow.Dest(31 downto 0));
            elsif Addr_v = RegDestHi_c then
                Word_v := std_logic_vector(r.Shadow.Dest(63 downto 32));
            elsif Addr_v = RegSizeLo_c then
                Word_v := std_logic_vector(r.Shadow.Size(31 downto 0));
            elsif Addr_v = RegSizeHi_c then
                Word_v := std_logic_vector(r.Shadow.Size(63 downto 32));
            elsif Addr_v = RegCfg_c then
                Word_v := cfgWord(r.Shadow);
            elsif Addr_v = RegSegment_c then
                Word_v(SegmentOctetsHi_c downto SegmentOctetsLo_c) := std_logic_vector(r.Shadow.Segment);
            elsif Addr_v = RegLastSum_c then
                Word_v := r.LastSum;
            elsif Addr_v = RegCounts_c then
                Word_v(CountsPduHi_c downto CountsPduLo_c) := std_logic_vector(r.PduCount);
                Word_v(CountsRejectHi_c downto CountsRejectLo_c) := std_logic_vector(r.Refused);
            elsif Addr_v = RegScratch_c then
                Word_v := r.Scratch;
            elsif Addr_v = RegGenerics_c then
                Word_v(GenericsDataHi_c downto GenericsDataLo_c) := std_logic_vector(to_unsigned(DataOctets_g, 8));
                Word_v(GenericsEntityHi_c downto GenericsEntityLo_c) := std_logic_vector(to_unsigned(EntityIdOctets_g, 4));
                Word_v(GenericsSeqHi_c downto GenericsSeqLo_c) := std_logic_vector(to_unsigned(SeqOctets_g, 4));
                Word_v(GenericsNameHi_c downto GenericsNameLo_c) := std_logic_vector(to_unsigned(NameOctets_g, 8));
                if Crc_g then
                    Word_v(GenericsCrc_c) := '1';
                end if;
            elsif inWindow(Addr_v, RegSrcNameBase_c, RegSrcNameCount_c, RegSrcNameStride_c) then
                Index_v := (Addr_v - RegSrcNameBase_c) / RegSrcNameStride_c;
                Word_v  := nameWord(r.Shadow.SrcName, Index_v);
            elsif inWindow(Addr_v, RegDstNameBase_c, RegDstNameCount_c, RegDstNameStride_c) then
                Index_v := (Addr_v - RegDstNameBase_c) / RegDstNameStride_c;
                Word_v  := nameWord(r.Shadow.DstName, Index_v);
            else
                Known_v := false;
            end if;

            if Known_v then
                v.RdData  := Word_v;
                v.RdValid := '1';
            end if;
        end if;

        r_next <= v;

    end process;

    p_seq : process (Clk) is
    begin

        if rising_edge(Clk) then
            r <= r_next;

            if Rst = '1' then
                r.Shadow.Size       <= (others => '0');
                r.Shadow.Checksum   <= (others => '0');
                r.Shadow.Unbounded  <= '0';
                r.Shadow.SrcLen     <= (others => '0');
                r.Shadow.DstLen     <= (others => '0');
                r.Latched.Size      <= (others => '0');
                r.Latched.Checksum  <= (others => '0');
                r.Latched.Unbounded <= '0';
                r.Latched.SrcLen    <= (others => '0');
                r.Latched.DstLen    <= (others => '0');
                r.LastSum           <= (others => '0');
                r.LastCond          <= (others => '0');
                r.PduCount          <= (others => '0');
                r.Refused           <= (others => '0');
                r.Start             <= '0';
                r.Cancel            <= '0';
                r.Scratch           <= (others => '0');
                r.RdValid           <= '0';
            end if;
        end if;

    end process;

end architecture;
