---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- Class 1 PDU builder. A command latches one Metadata, File Data or EOF PDU. Header and parameter
-- octets are generated as they leave. File octets are copied from the segment stream onto the
-- beat that has room for them. When Crc_g is true the data field length counts two CRC octets
-- that this block does not emit.
--
-- Documentation: hdl/odl_pdu/docs/specification.md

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
entity odl_pdu is
    generic (
        DataOctets_g     : positive;
        EntityIdOctets_g : positive;
        SeqOctets_g      : positive;
        Crc_g            : boolean;
        NameOctets_g     : positive
    );
    port (
        Clk               : in    std_logic;
        Rst               : in    std_logic;
        S_Cmd_Valid       : in    std_logic;
        S_Cmd_Ready       : out   std_logic;
        S_Cmd_Kind        : in    std_logic_vector(1 downto 0);
        S_Cmd_LargeFile   : in    std_logic;
        S_Cmd_ChecksumType : in   std_logic_vector(3 downto 0);
        S_Cmd_FileSize    : in    std_logic_vector(63 downto 0);
        S_Cmd_Condition   : in    std_logic_vector(3 downto 0);
        S_Cmd_Checksum    : in    std_logic_vector(31 downto 0);
        S_Cmd_Source      : in    std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
        S_Cmd_Dest        : in    std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
        S_Cmd_Fault       : in    std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
        S_Cmd_Seq         : in    std_logic_vector(8 * SeqOctets_g - 1 downto 0);
        S_Cmd_SrcName     : in    std_logic_vector(8 * NameOctets_g - 1 downto 0);
        S_Cmd_SrcLen      : in    std_logic_vector(7 downto 0);
        S_Cmd_DstName     : in    std_logic_vector(8 * NameOctets_g - 1 downto 0);
        S_Cmd_DstLen      : in    std_logic_vector(7 downto 0);
        S_Cmd_Offset      : in    std_logic_vector(63 downto 0);
        S_Cmd_SegLen      : in    std_logic_vector(15 downto 0);
        S_Seg_Data        : in    std_logic_vector(8 * DataOctets_g - 1 downto 0);
        S_Seg_Keep        : in    std_logic_vector(DataOctets_g - 1 downto 0);
        S_Seg_Valid       : in    std_logic;
        S_Seg_Ready       : out   std_logic;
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
architecture rtl of odl_pdu is

    -- 00 Metadata, 01 File Data, 10 EOF.
    constant CmdMeta_c : std_logic_vector(1 downto 0) := "00";
    constant CmdFile_c : std_logic_vector(1 downto 0) := "01";
    constant CmdEof_c  : std_logic_vector(1 downto 0) := "10";

    type Phase_t is (PhIdle, PhRun);
    type OctetArr_t is array (natural range <>) of Octet_t;

    type TwoProcess_r is record
        Phase        : Phase_t;
        Kind         : std_logic_vector(1 downto 0);
        LargeFile    : std_logic;
        ChecksumType : std_logic_vector(3 downto 0);
        FileSize     : unsigned(63 downto 0);
        Condition    : std_logic_vector(3 downto 0);
        Checksum     : std_logic_vector(31 downto 0);
        Source       : unsigned(63 downto 0);
        Dest         : unsigned(63 downto 0);
        Fault        : unsigned(63 downto 0);
        Seq          : unsigned(63 downto 0);
        SrcName      : OctetArr_t(0 to NameOctets_g - 1);
        DstName      : OctetArr_t(0 to NameOctets_g - 1);
        SrcLen       : natural range 0 to 255;
        DstLen       : natural range 0 to 255;
        Offset       : unsigned(63 downto 0);
        DataFieldLen : natural;
        PrefLen      : natural;
        PrefLeft     : natural;
        FileLeft     : natural;
        Hold         : OctetArr_t(0 to 7);
        HoldCount    : natural range 0 to 7;
        OutData      : std_logic_vector(8 * DataOctets_g - 1 downto 0);
        OutKeep      : std_logic_vector(DataOctets_g - 1 downto 0);
        OutValid     : std_logic;
        OutLast      : std_logic;
        OutUser      : std_logic_vector(PduUserWidth_c - 1 downto 0);
    end record;

    constant Reset_c : TwoProcess_r := (
        Phase        => PhIdle,
        Kind         => CmdMeta_c,
        LargeFile    => '0',
        ChecksumType => (others => '0'),
        FileSize     => (others => '0'),
        Condition    => (others => '0'),
        Checksum     => (others => '0'),
        Source       => (others => '0'),
        Dest         => (others => '0'),
        Fault        => (others => '0'),
        Seq          => (others => '0'),
        SrcName      => (others => (others => '0')),
        DstName      => (others => (others => '0')),
        SrcLen       => 0,
        DstLen       => 0,
        Offset       => (others => '0'),
        DataFieldLen => 0,
        PrefLen      => 0,
        PrefLeft     => 0,
        FileLeft     => 0,
        Hold         => (others => (others => '0')),
        HoldCount    => 0,
        OutData      => (others => '0'),
        OutKeep      => (others => '0'),
        OutValid     => '0',
        OutLast      => '0',
        OutUser      => (others => '0')
    );

    signal r      : TwoProcess_r := Reset_c;
    signal r_next : TwoProcess_r;

    function crcExtra return natural is
    begin

        if Crc_g then
            return CrcOctets_c;
        end if;

        return 0;

    end function;

    -- Least significant `octets` of value. fromMsb 0 is the first of those octets.
    function beByte (
        value   : unsigned(63 downto 0);
        octets  : natural;
        fromMsb : natural) return Octet_t is
        variable Want_v : natural;
        variable Byte_v : Octet_t := (others => '0');
    begin

        Want_v := octets - 1 - fromMsb;

        for i in 0 to 7 loop
            if i = Want_v then
                Byte_v := std_logic_vector(value(8 * i + 7 downto 8 * i));
            end if;
        end loop;

        return Byte_v;

    end function;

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

    -- Octet `index` of the header and the parameter prefix. File octets are not in this function.
    function prefixOctet (st : TwoProcess_r; index : natural) return Octet_t is
        constant Head_c : natural := headerOctets(EntityIdOctets_g, SeqOctets_g);
        variable Rel_v  : natural;
        variable Pay_v  : natural;
        variable Fss_v  : natural;
        variable Name_v : natural;
        variable Type_v : std_logic;
        variable Crc_v  : std_logic;
        variable Byte_v : Octet_t := (others => '0');
    begin

        if index = 0 then
            if st.Kind = CmdFile_c then
                Type_v := PduFileData_c;
            else
                Type_v := PduFileDirective_c;
            end if;

            if Crc_g then
                Crc_v := '1';
            else
                Crc_v := '0';
            end if;

            Byte_v := headerByte0(Type_v, DirectionToReceiver_c, ModeUnacknowledged_c, Crc_v, st.LargeFile);
        elsif index = 1 then
            Byte_v := std_logic_vector(to_unsigned(st.DataFieldLen / 256, 8));
        elsif index = 2 then
            Byte_v := std_logic_vector(to_unsigned(st.DataFieldLen mod 256, 8));
        elsif index = 3 then
            Byte_v := headerByte3(EntityIdOctets_g, SeqOctets_g);
        elsif index < Head_c then
            Rel_v := index - 4;

            if Rel_v < EntityIdOctets_g then
                Byte_v := beByte(st.Source, EntityIdOctets_g, Rel_v);
            elsif Rel_v < EntityIdOctets_g + SeqOctets_g then
                Byte_v := beByte(st.Seq, SeqOctets_g, Rel_v - EntityIdOctets_g);
            else
                Byte_v := beByte(st.Dest, EntityIdOctets_g, Rel_v - EntityIdOctets_g - SeqOctets_g);
            end if;
        else
            Pay_v := index - Head_c;
            Fss_v := fssOctets(st.LargeFile);

            if st.Kind = CmdMeta_c then
                if Pay_v = 0 then
                    Byte_v := DirectiveMetadata_c;
                elsif Pay_v = 1 then
                    Byte_v := metadataFlags(st.ChecksumType);
                elsif Pay_v < 2 + Fss_v then
                    Byte_v := beByte(st.FileSize, Fss_v, Pay_v - 2);
                else
                    Name_v := Pay_v - (2 + Fss_v);

                    if Name_v = 0 then
                        Byte_v := std_logic_vector(to_unsigned(st.SrcLen, 8));
                    elsif Name_v <= st.SrcLen then
                        Byte_v := st.SrcName(Name_v - 1);
                    elsif Name_v = st.SrcLen + 1 then
                        Byte_v := std_logic_vector(to_unsigned(st.DstLen, 8));
                    else
                        Byte_v := st.DstName(Name_v - st.SrcLen - 2);
                    end if;
                end if;
            elsif st.Kind = CmdFile_c then
                Byte_v := beByte(st.Offset, Fss_v, Pay_v);
            else
                if Pay_v = 0 then
                    Byte_v := DirectiveEof_c;
                elsif Pay_v = 1 then
                    Byte_v := st.Condition & "0000";
                elsif Pay_v < 6 then
                    Byte_v := beByte(resize(unsigned(st.Checksum), 64), 4, Pay_v - 2);
                elsif Pay_v < 6 + Fss_v then
                    Byte_v := beByte(st.FileSize, Fss_v, Pay_v - 6);
                elsif Pay_v = 6 + Fss_v then
                    Byte_v := TlvEntityId_c;
                elsif Pay_v = 7 + Fss_v then
                    Byte_v := std_logic_vector(to_unsigned(EntityIdOctets_g, 8));
                else
                    Byte_v := beByte(st.Fault, EntityIdOctets_g, Pay_v - (8 + Fss_v));
                end if;
            end if;
        end if;

        return Byte_v;

    end function;

begin

    assert dataWidthOk(DataOctets_g)
        report "odl_pdu: DataOctets_g must be 1, 2, 4 or 8"
        severity failure;
    assert EntityIdOctets_g >= 1 and EntityIdOctets_g <= MaxEntityIdOctets_c
        report "odl_pdu: EntityIdOctets_g must be 1 to 8"
        severity failure;
    assert SeqOctets_g >= 1 and SeqOctets_g <= MaxSeqOctets_c
        report "odl_pdu: SeqOctets_g must be 1 to 8"
        severity failure;
    assert NameOctets_g >= 1 and NameOctets_g <= MaxLvOctets_c
        report "odl_pdu: NameOctets_g must be 1 to 255"
        severity failure;

    M_Pdu_Data  <= r.OutData;
    M_Pdu_Keep  <= r.OutKeep;
    M_Pdu_Valid <= r.OutValid;
    M_Pdu_Last  <= r.OutLast;
    M_Pdu_User  <= r.OutUser;

    p_comb : process (r, Rst, M_Pdu_Ready, S_Cmd_Valid, S_Cmd_Kind, S_Cmd_LargeFile, S_Cmd_ChecksumType,
                      S_Cmd_FileSize, S_Cmd_Condition, S_Cmd_Checksum, S_Cmd_Source, S_Cmd_Dest,
                      S_Cmd_Fault, S_Cmd_Seq, S_Cmd_SrcName, S_Cmd_SrcLen, S_Cmd_DstName, S_Cmd_DstLen,
                      S_Cmd_Offset, S_Cmd_SegLen, S_Seg_Data, S_Seg_Keep, S_Seg_Valid) is
        variable v          : TwoProcess_r;
        variable Ready_v    : std_logic;
        variable SegReady_v : std_logic;
        variable Body_v     : natural;
        variable Fss_v      : natural;
        variable Tlv_v      : natural;
        variable SrcLen_v   : natural;
        variable DstLen_v   : natural;
        variable SegLen_v   : natural;
        variable Total_v    : natural;
        variable Beat_v     : natural;
        variable PrefUse_v  : natural;
        variable FileNeed_v : natural;
        variable Q_v        : OctetArr_t(0 to 15);
        variable Qn_v       : natural;
        variable Kept_v     : natural;
        variable Emit_v     : boolean;
        variable User_v     : std_logic_vector(PduUserWidth_c - 1 downto 0);
    begin

        v          := r;
        Ready_v    := '0';
        SegReady_v := '0';

        if Rst = '0' and r.Phase = PhIdle and not (r.OutValid = '1' and M_Pdu_Ready = '0') then
            Ready_v := '1';
        end if;

        -- The beat on M_Pdu stays put while the sink is busy, including after the PDU has
        -- already returned to idle.
        if r.OutValid = '1' and M_Pdu_Ready = '0' then
            null;
        elsif r.Phase = PhIdle then
            v.OutValid := '0';

            if Rst = '0' and S_Cmd_Valid = '1' then
                assert S_Cmd_Kind = CmdMeta_c or S_Cmd_Kind = CmdFile_c or S_Cmd_Kind = CmdEof_c
                    report "odl_pdu: S_Cmd_Kind is not Metadata, File Data or EOF"
                    severity failure;

                SrcLen_v := to_integer(unsigned(S_Cmd_SrcLen));
                DstLen_v := to_integer(unsigned(S_Cmd_DstLen));
                SegLen_v := to_integer(unsigned(S_Cmd_SegLen));

                assert SrcLen_v <= NameOctets_g and DstLen_v <= NameOctets_g
                    report "odl_pdu: file name longer than NameOctets_g"
                    severity failure;

                Fss_v := fssOctets(S_Cmd_LargeFile);

                if S_Cmd_Kind = CmdMeta_c then
                    Body_v   := 2 + Fss_v + 2 + SrcLen_v + DstLen_v;
                    SegLen_v := 0;
                elsif S_Cmd_Kind = CmdFile_c then
                    assert SegLen_v > 0
                        report "odl_pdu: File Data command has no file octets"
                        severity failure;
                    Body_v := Fss_v + SegLen_v;
                else
                    Tlv_v := 0;
                    if S_Cmd_Condition /= ConditionNoError_c then
                        Tlv_v := 2 + EntityIdOctets_g;
                    end if;
                    Body_v   := 2 + 4 + Fss_v + Tlv_v;
                    SegLen_v := 0;
                end if;

                assert Body_v + crcExtra <= MaxDataFieldOctets_c
                    report "odl_pdu: data field longer than 65535 octets"
                    severity failure;

                v.Phase        := PhRun;
                v.Kind         := S_Cmd_Kind;
                v.LargeFile    := S_Cmd_LargeFile;
                v.ChecksumType := S_Cmd_ChecksumType;
                v.FileSize     := unsigned(S_Cmd_FileSize);
                v.Condition    := S_Cmd_Condition;
                v.Checksum     := S_Cmd_Checksum;
                v.Source       := resize(unsigned(S_Cmd_Source), 64);
                v.Dest         := resize(unsigned(S_Cmd_Dest), 64);
                v.Fault        := resize(unsigned(S_Cmd_Fault), 64);
                v.Seq          := resize(unsigned(S_Cmd_Seq), 64);
                v.SrcLen       := SrcLen_v;
                v.DstLen       := DstLen_v;
                v.Offset       := unsigned(S_Cmd_Offset);
                v.DataFieldLen := Body_v + crcExtra;
                v.FileLeft     := SegLen_v;
                v.HoldCount    := 0;
                v.OutLast      := '0';

                if S_Cmd_Kind = CmdFile_c then
                    v.PrefLen := headerOctets(EntityIdOctets_g, SeqOctets_g) + Fss_v;
                else
                    v.PrefLen := headerOctets(EntityIdOctets_g, SeqOctets_g) + Body_v;
                end if;

                v.PrefLeft := v.PrefLen;

                for i in 0 to NameOctets_g - 1 loop
                    v.SrcName(i) := S_Cmd_SrcName(8 * i + 7 downto 8 * i);
                    v.DstName(i) := S_Cmd_DstName(8 * i + 7 downto 8 * i);
                end loop;
            end if;
        else
            -- One beat. File octets are taken only when this beat has room past the prefix.
            v.OutValid := '0';
            Total_v    := r.PrefLeft + r.FileLeft;

            assert Total_v > 0
                report "odl_pdu: nothing left to emit"
                severity failure;

            Beat_v := DataOctets_g;
            if Total_v < DataOctets_g then
                Beat_v := Total_v;
            end if;

            PrefUse_v := r.PrefLeft;
            if PrefUse_v > Beat_v then
                PrefUse_v := Beat_v;
            end if;

            FileNeed_v := Beat_v - PrefUse_v;
            Qn_v       := 0;
            Emit_v     := false;

            for i in 0 to 7 loop
                if i < r.HoldCount then
                    Q_v(Qn_v) := r.Hold(i);
                    Qn_v      := Qn_v + 1;
                end if;
            end loop;

            if FileNeed_v > r.HoldCount then
                SegReady_v := '1';

                if S_Seg_Valid = '1' then
                    assert keepOk(S_Seg_Keep)
                        report "odl_pdu: S_Seg_Keep must be contiguous from lane 0"
                        severity failure;

                    Kept_v := keepCount(S_Seg_Keep);

                    assert Kept_v >= FileNeed_v - r.HoldCount
                        report "odl_pdu: segment beat ended while file octets remain"
                        severity failure;

                    for lane in 0 to DataOctets_g - 1 loop
                        if S_Seg_Keep(lane) = '1' then
                            Q_v(Qn_v) := S_Seg_Data(8 * lane + 7 downto 8 * lane);
                            Qn_v      := Qn_v + 1;
                        end if;
                    end loop;

                    Emit_v := true;
                end if;
            else
                Emit_v := true;
            end if;

            if Emit_v then
                assert Qn_v >= FileNeed_v and Qn_v - FileNeed_v < DataOctets_g
                    report "odl_pdu: hold would exceed one beat"
                    severity failure;

                v.OutData := (others => '0');
                v.OutKeep := (others => '0');

                for lane in 0 to DataOctets_g - 1 loop
                    if lane < Beat_v then
                        if lane < PrefUse_v then
                            v.OutData(8 * lane + 7 downto 8 * lane) :=
                                prefixOctet(r, r.PrefLen - r.PrefLeft + lane);
                        else
                            v.OutData(8 * lane + 7 downto 8 * lane) := Q_v(lane - PrefUse_v);
                        end if;
                        v.OutKeep(lane) := '1';
                    end if;
                end loop;

                v.HoldCount := Qn_v - FileNeed_v;

                for i in 0 to 7 loop
                    if i < v.HoldCount then
                        v.Hold(i) := Q_v(FileNeed_v + i);
                    end if;
                end loop;

                v.PrefLeft := r.PrefLeft - PrefUse_v;
                v.FileLeft := r.FileLeft - FileNeed_v;
                v.OutValid := '1';

                User_v := (others => '0');
                if r.Kind = CmdFile_c then
                    User_v(PduUserType_c) := PduFileData_c;
                else
                    User_v(PduUserType_c) := PduFileDirective_c;
                end if;
                if r.Kind = CmdEof_c then
                    User_v(PduUserEof_c) := '1';
                end if;
                v.OutUser := User_v;

                if v.PrefLeft = 0 and v.FileLeft = 0 then
                    v.Phase   := PhIdle;
                    v.OutLast := '1';
                else
                    v.OutLast := '0';
                end if;
            end if;
        end if;

        r_next      <= v;
        S_Cmd_Ready <= Ready_v;
        S_Seg_Ready <= SegReady_v;

    end process;

    p_seq : process (Clk) is
    begin

        if rising_edge(Clk) then
            r <= r_next;
            if Rst = '1' then
                r <= Reset_c;
            end if;
        end if;

    end process;

end architecture;
