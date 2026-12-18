---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- Testbench of odl_core. The bench is the register master and the file master. Expected PDUs
-- come from the package builders. The receiver that puts octets back at their offsets is here
-- and does not instantiate the RTL. A write response is followed far enough that a one-cycle
-- command pulse is not missed, and a PDU beat is sampled before the edge that accepts it.
--
-- Documentation: hdl/odl_core/docs/verification_plan.md

---------------------------------------------------------------------------------------------------
-- Libraries
---------------------------------------------------------------------------------------------------
library ieee;
    use ieee.std_logic_1164.all;
    use ieee.numeric_std.all;

library uvvm_util;
    context uvvm_util.uvvm_util_context;

library uvvm_vvc_framework;
    use uvvm_vvc_framework.ti_vvc_framework_support_pkg.all;

library vunit_lib;
    context vunit_lib.vunit_context;

library work;
    use work.odl_pkg.all;
    use work.odl_regs_pkg.all;
    use work.odl_tb_pdu_pkg.all;

---------------------------------------------------------------------------------------------------
-- Entity
---------------------------------------------------------------------------------------------------
entity odl_core_tb is
    generic (
        runner_cfg         : string;
        DataOctets_g       : positive;
        EntityIdOctets_g   : positive;
        SeqOctets_g        : positive;
        Crc_g              : boolean;
        NameOctets_g       : positive;
        MaxSegmentOctets_g : positive;
        ChecksumType_g     : natural
    );
end entity;

---------------------------------------------------------------------------------------------------
-- Architecture
---------------------------------------------------------------------------------------------------
architecture sim of odl_core_tb is

    constant File_c : OctetVec_t(0 to 14) := (
        x"00", x"01", x"02", x"03", x"04", x"05", x"06", x"07",
        x"08", x"09", x"0a", x"0b", x"0c", x"0d", x"0e");
    constant Head8_c : OctetVec_t(0 to 7) := (
        x"00", x"01", x"02", x"03", x"04", x"05", x"06", x"07");
    constant NameA_c : OctetVec_t(0 to 0) := (0 => x"61");
    constant NameB_c : OctetVec_t(0 to 0) := (0 => x"62");

    constant OracleMeta_c : integer_vector(0 to 16) := (
        16#24#, 16#00#, 16#0a#, 16#00#, 16#01#, 16#07#, 16#02#,
        16#07#, 16#00#, 16#00#, 16#00#, 16#00#, 16#0f#, 16#01#, 16#61#, 16#01#, 16#62#);
    constant OracleData0_c : integer_vector(0 to 18) := (
        16#34#, 16#00#, 16#0c#, 16#00#, 16#01#, 16#07#, 16#02#,
        16#00#, 16#00#, 16#00#, 16#00#, 16#00#, 16#01#, 16#02#, 16#03#, 16#04#, 16#05#, 16#06#, 16#07#);
    constant OracleData1_c : integer_vector(0 to 17) := (
        16#34#, 16#00#, 16#0b#, 16#00#, 16#01#, 16#07#, 16#02#,
        16#00#, 16#00#, 16#00#, 16#08#, 16#08#, 16#09#, 16#0a#, 16#0b#, 16#0c#, 16#0d#, 16#0e#);
    constant OracleEof_c : integer_vector(0 to 16) := (
        16#24#, 16#00#, 16#0a#, 16#00#, 16#01#, 16#07#, 16#02#,
        16#04#, 16#00#, 16#18#, 16#1c#, 16#20#, 16#15#, 16#00#, 16#00#, 16#00#, 16#0f#);

    signal Clk               : std_logic;
    signal Rst               : std_logic := '1';
    signal S_AxiLite_ArAddr  : std_logic_vector(7 downto 0) := (others => '0');
    signal S_AxiLite_ArValid : std_logic := '0';
    signal S_AxiLite_ArReady : std_logic;
    signal S_AxiLite_AwAddr  : std_logic_vector(7 downto 0) := (others => '0');
    signal S_AxiLite_AwValid : std_logic := '0';
    signal S_AxiLite_AwReady : std_logic;
    signal S_AxiLite_WData   : std_logic_vector(31 downto 0) := (others => '0');
    signal S_AxiLite_WStrb   : std_logic_vector(3 downto 0) := "1111";
    signal S_AxiLite_WValid  : std_logic := '0';
    signal S_AxiLite_WReady  : std_logic;
    signal S_AxiLite_BResp   : std_logic_vector(1 downto 0);
    signal S_AxiLite_BValid  : std_logic;
    signal S_AxiLite_BReady  : std_logic := '1';
    signal S_AxiLite_RData   : std_logic_vector(31 downto 0);
    signal S_AxiLite_RResp   : std_logic_vector(1 downto 0);
    signal S_AxiLite_RValid  : std_logic;
    signal S_AxiLite_RReady  : std_logic := '1';
    signal S_File_Data       : std_logic_vector(8 * DataOctets_g - 1 downto 0) := (others => '0');
    signal S_File_Keep       : std_logic_vector(DataOctets_g - 1 downto 0) := (others => '0');
    signal S_File_Valid      : std_logic := '0';
    signal S_File_Ready      : std_logic;
    signal S_File_Last       : std_logic := '0';
    signal M_Pdu_Data        : std_logic_vector(8 * DataOctets_g - 1 downto 0);
    signal M_Pdu_Keep        : std_logic_vector(DataOctets_g - 1 downto 0);
    signal M_Pdu_Valid       : std_logic;
    signal M_Pdu_Ready       : std_logic := '0';
    signal M_Pdu_Last        : std_logic;
    signal M_Pdu_User        : std_logic_vector(PduUserWidth_c - 1 downto 0);

    type FileMem_t is array (0 to 15) of Octet_t;
    signal FileMem : FileMem_t := (others => (others => '0'));
    signal FileLen : natural := 0;
    signal FeedReq : std_logic := '0';
    signal FeedAck : std_logic := '0';
    signal Taken   : natural := 0;

    function sumType return std_logic_vector is
    begin

        if ChecksumType_g = 2 then
            return ChecksumCrc32c_c;
        end if;

        return ChecksumModular_c;

    end function;

    function pduUser (pduType : std_logic; eof : std_logic) return std_logic_vector is
        variable User_v : std_logic_vector(PduUserWidth_c - 1 downto 0) := (others => '0');
    begin

        User_v(PduUserType_c) := pduType;
        User_v(PduUserEof_c)  := eof;
        return User_v;

    end function;

    function sliceAt (data : OctetVec_t; at : natural; len : natural) return OctetVec_t is
        variable Part_v : OctetVec_t(0 to len - 1);
    begin

        for i in 0 to len - 1 loop
            Part_v(i) := data(data'left + at + i);
        end loop;

        return Part_v;

    end function;

    function fileSum (data : OctetVec_t) return std_logic_vector is
        variable Bytes_v : TbBytes_t(0 to data'length - 1);
    begin

        if ChecksumType_g = 2 then
            for i in 0 to data'length - 1 loop
                Bytes_v(i) := to_integer(unsigned(data(data'left + i)));
            end loop;

            return std_logic_vector(tbCrc32c(Bytes_v));
        end if;

        return modularChecksum(data);

    end function;

    -- Telecommand CRC. A frame that already includes its CRC returns zero.
    function tcCrc (data : OctetVec_t; len : natural) return std_logic_vector is
        variable Crc_v : unsigned(15 downto 0) := x"FFFF";
    begin

        for i in 0 to len - 1 loop
            Crc_v := Crc_v xor (unsigned(data(data'left + i)) & x"00");

            for bit in 1 to 8 loop
                if Crc_v(15) = '1' then
                    Crc_v := (Crc_v(14 downto 0) & '0') xor x"1021";
                else
                    Crc_v := Crc_v(14 downto 0) & '0';
                end if;
            end loop;
        end loop;

        return std_logic_vector(Crc_v);

    end function;

begin

    i_th : entity work.odl_core_th
        generic map (
            DataOctets_g       => DataOctets_g,
            EntityIdOctets_g   => EntityIdOctets_g,
            SeqOctets_g        => SeqOctets_g,
            Crc_g              => Crc_g,
            NameOctets_g       => NameOctets_g,
            MaxSegmentOctets_g => MaxSegmentOctets_g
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

    -- Presents FileMem until FeedReq falls. A cancel that stops the file port must not leave
    -- this process waiting for the octets the session will never take.
    p_feed : process is
        variable At_v   : natural;
        variable N_v    : natural;
        variable Data_v : std_logic_vector(S_File_Data'range);
        variable Keep_v : std_logic_vector(S_File_Keep'range);
    begin

        S_File_Valid <= '0';
        S_File_Last  <= '0';
        FeedAck      <= '0';
        Taken        <= 0;

        loop
            wait until FeedReq = '1';
            At_v  := 0;
            Taken <= 0;

            while At_v < FileLen and FeedReq = '1' loop
                N_v := DataOctets_g;
                if FileLen - At_v < DataOctets_g then
                    N_v := FileLen - At_v;
                end if;

                Data_v := (others => '0');
                Keep_v := (others => '0');

                for lane in 0 to DataOctets_g - 1 loop
                    if lane < N_v then
                        Data_v(8 * lane + 7 downto 8 * lane) := FileMem(At_v + lane);
                        Keep_v(lane) := '1';
                    end if;
                end loop;

                S_File_Data  <= Data_v;
                S_File_Keep  <= Keep_v;
                S_File_Valid <= '1';
                if At_v + N_v = FileLen then
                    S_File_Last <= '1';
                else
                    S_File_Last <= '0';
                end if;

                loop
                    wait until rising_edge(Clk);
                    exit when FeedReq = '0' or S_File_Ready = '1';
                end loop;

                S_File_Valid <= '0';
                S_File_Last  <= '0';
                exit when FeedReq = '0';
                At_v  := At_v + N_v;
                Taken <= At_v;
            end loop;

            FeedAck <= '1';
            wait until FeedReq = '0';
            FeedAck <= '0';
        end loop;

    end process;

    test_runner_watchdog(runner, 50 ms);

    p_main : process is
        variable Got_v   : OctetVec_t(0 to 63);
        variable Len_v   : natural;
        variable Guard_v : natural;
        variable Word_v  : std_logic_vector(31 downto 0);
        variable Image_v : OctetVec_t(0 to 31);

        procedure waitReady(signal ready : in std_logic; msg : string) is
        begin

            Guard_v := 0;

            loop
                wait until rising_edge(Clk);
                Guard_v := Guard_v + 1;
                check_value(Guard_v < 40, error, msg);
                exit when ready = '1';
            end loop;

        end procedure;

        procedure axiWrite(addr : natural; data : std_logic_vector(31 downto 0)) is
        begin

            S_AxiLite_AwAddr  <= std_logic_vector(to_unsigned(addr, 8));
            S_AxiLite_AwValid <= '1';
            S_AxiLite_WData   <= data;
            S_AxiLite_WStrb   <= "1111";
            S_AxiLite_WValid  <= '1';
            S_AxiLite_BReady  <= '1';
            waitReady(S_AxiLite_AwReady, "write address");
            S_AxiLite_AwValid <= '0';
            waitReady(S_AxiLite_WReady, "write data");
            wait until rising_edge(Clk);
            S_AxiLite_WValid <= '0';
            check_value(S_AxiLite_BValid, '1', error, "write response");
            check_value(S_AxiLite_BResp, "00", error, "write response code");
            wait for 1 ns;

        end procedure;

        procedure axiRead(addr : natural; variable data : out std_logic_vector(31 downto 0)) is
        begin

            S_AxiLite_ArAddr  <= std_logic_vector(to_unsigned(addr, 8));
            S_AxiLite_ArValid <= '1';
            S_AxiLite_RReady  <= '1';
            waitReady(S_AxiLite_ArReady, "read address");
            S_AxiLite_ArValid <= '0';
            waitReady(S_AxiLite_RValid, "read data");
            data := S_AxiLite_RData;
            check_value(S_AxiLite_RResp, "00", error, "read response");
            wait for 1 ns;

        end procedure;

        procedure waitClocks (n : natural) is
        begin

            for i in 1 to n loop
                wait until rising_edge(Clk);
            end loop;

            wait for 1 ns;

        end procedure;

        procedure doReset is
        begin

            M_Pdu_Ready <= '0';
            FeedReq     <= '0';
            Rst         <= '1';
            wait until rising_edge(Clk);
            wait until rising_edge(Clk);
            Rst         <= '0';
            wait until rising_edge(Clk);
            wait for 1 ns;

        end procedure;

        procedure loadFile (octets : OctetVec_t) is
        begin

            FileLen <= octets'length;

            for i in 0 to 15 loop
                if i < octets'length then
                    FileMem(i) <= octets(octets'left + i);
                else
                    FileMem(i) <= (others => '0');
                end if;
            end loop;

        end procedure;

        procedure program (
            constant Size_c      : natural;
            constant Unbounded_c : std_logic;
            constant Segment_c   : natural) is
            variable Cfg_v : std_logic_vector(31 downto 0);
        begin

            axiWrite(RegSourceLo_c, x"00000001");
            axiWrite(RegDestLo_c, x"00000002");
            axiWrite(RegSeqLo_c, x"00000007");
            axiWrite(RegSizeLo_c, std_logic_vector(to_unsigned(Size_c, 32)));
            Cfg_v := (others => '0');
            Cfg_v(CfgTypeHi_c downto CfgTypeLo_c) := sumType;
            Cfg_v(CfgUnbounded_c) := Unbounded_c;
            Cfg_v(CfgSrcLenHi_c downto CfgSrcLenLo_c) := x"01";
            Cfg_v(CfgDstLenHi_c downto CfgDstLenLo_c) := x"01";
            axiWrite(RegCfg_c, Cfg_v);
            axiWrite(RegSegment_c, std_logic_vector(to_unsigned(Segment_c, 32)));
            axiWrite(RegSrcNameBase_c, x"00000061");
            axiWrite(RegDstNameBase_c, x"00000062");

        end procedure;

        procedure expectPdu (
            constant PduType_c : std_logic;
            constant Large_c   : std_logic;
            constant Field_c   : OctetVec_t;
            constant User_c    : std_logic_vector(PduUserWidth_c - 1 downto 0);
            constant Hold_c    : natural;
            constant FileOn_c  : boolean) is
            variable Head_v  : natural;
            variable Field_v : natural;
            variable Hdr_v   : OctetVec_t(0 to MaxHeaderOctets_c - 1);
            variable Seen_v  : natural;
            variable CrcBit_v : std_logic;
            variable HoldData_v : std_logic_vector(M_Pdu_Data'range);
            variable FileOpen_v : boolean;
        begin

            Len_v      := 0;
            FileOpen_v := false;
            Head_v     := headerOctets(EntityIdOctets_g, SeqOctets_g);
            Field_v  := Field_c'length;
            CrcBit_v := '0';
            if Crc_g then
                Field_v  := Field_v + CrcOctets_c;
                CrcBit_v := '1';
            end if;
            M_Pdu_Ready <= '1';

            loop
                if M_Pdu_Valid /= '1' then
                    wait until M_Pdu_Valid = '1';
                end if;

                if Hold_c > 0 and Len_v = 0 then
                    HoldData_v  := M_Pdu_Data;
                    M_Pdu_Ready <= '0';

                    for step in 1 to Hold_c loop
                        wait until rising_edge(Clk);
                        wait for 1 ns;
                        check_value(M_Pdu_Valid, '1', error, "held beat stays valid");
                        check_value(M_Pdu_Data, HoldData_v, error, "held beat stays put");
                        check_value(S_File_Ready, '0', error, "file port stalled while held");
                    end loop;

                    M_Pdu_Ready <= '1';
                    wait for 1 ns;
                end if;

                check_value(M_Pdu_User, User_c, error, "pdu user");
                Seen_v := 0;

                for lane in 0 to DataOctets_g - 1 loop
                    if M_Pdu_Keep(lane) = '1' then
                        check_equal(Seen_v, lane, "keep is a prefix from lane 0");
                        Got_v(Len_v) := M_Pdu_Data(8 * lane + 7 downto 8 * lane);
                        Len_v        := Len_v + 1;
                        Seen_v       := Seen_v + 1;
                    end if;
                end loop;

                -- Metadata and EOF never take file octets. A File Data PDU opens the file port
                -- while the header or the offset of that PDU is still leaving, so a beat that
                -- has no file octet yet is not required to stall.
                if PduType_c /= PduFileData_c then
                    check_value(S_File_Ready, '0', error, "file port stalled off a file data PDU");
                elsif FileOn_c and S_File_Ready = '1' then
                    FileOpen_v := true;
                end if;

                exit when M_Pdu_Last = '1';
                wait until rising_edge(Clk);
                wait for 1 ns;
            end loop;

            Hdr_v(0 to Head_v - 1) := buildHeader(
                PduType_c, CrcBit_v, Large_c, Field_v,
                EntityIdOctets_g, SeqOctets_g,
                to_unsigned(1, EntityIdOctets_g * 8),
                to_unsigned(7, SeqOctets_g * 8),
                to_unsigned(2, EntityIdOctets_g * 8));

            if Crc_g then
                check_equal(Len_v, Head_v + Field_c'length + CrcOctets_c, "pdu length");
            else
                check_equal(Len_v, Head_v + Field_c'length, "pdu length");
            end if;

            for i in 0 to Head_v - 1 loop
                check_value(Got_v(i), Hdr_v(i), error, "pdu header");
            end loop;

            for i in 0 to Field_c'length - 1 loop
                check_value(Got_v(Head_v + i), Field_c(Field_c'left + i), error, "pdu field");
            end loop;

            if Crc_g then
                check_value(tcCrc(Got_v, Len_v), x"0000", error, "pdu crc remainder");
            end if;

            if FileOn_c then
                check_value(FileOpen_v, error, "file port opened for file octets");
            end if;

            wait until rising_edge(Clk);
            wait for 1 ns;

        end procedure;

        procedure checkOracle (
            constant Exp_c : integer_vector;
            constant Msg_c : string) is
        begin

            if ChecksumType_g = 0 and not Crc_g then
                check_equal(Len_v, Exp_c'length, Msg_c & " oracle length");

                for i in 0 to Exp_c'length - 1 loop
                    check_value(Got_v(i), std_logic_vector(to_unsigned(Exp_c(Exp_c'left + i), 8)),
                                error, Msg_c & " oracle");
                end loop;
            end if;

        end procedure;

        procedure checkResult (
            constant Seq_c   : natural;
            constant Sum_c   : std_logic_vector(31 downto 0);
            constant Cond_c  : std_logic_vector(3 downto 0);
            constant Count_c : natural;
            constant Prog_c  : natural) is
        begin

            waitClocks(4);
            axiRead(RegSeqLo_c, Word_v);
            check_value(Word_v, std_logic_vector(to_unsigned(Seq_c, 32)), error, "sequence register");
            axiRead(RegLastSum_c, Word_v);
            check_value(Word_v, Sum_c, error, "last checksum");
            axiRead(RegStatus_c, Word_v);
            check_value(Word_v(StatusLastHi_c downto StatusLastLo_c), Cond_c, error, "last condition");
            check_value(Word_v(StatusBusy_c), '0', error, "idle");
            axiRead(RegCounts_c, Word_v);
            check_value(Word_v(CountsPduHi_c downto CountsPduLo_c),
                        std_logic_vector(to_unsigned(Count_c, 16)), error, "pdu count");
            axiRead(RegProgressLo_c, Word_v);
            check_value(Word_v, std_logic_vector(to_unsigned(Prog_c, 32)), error, "progress");

        end procedure;

        -- File octets from the PDU just captured. drop leaves the previous image bytes alone.
        procedure deposit (constant Large_c : std_logic; constant Drop_c : boolean) is
            variable Head_v   : natural;
            variable OffW_v   : natural;
            variable Offset_v : natural;
            variable From_v   : natural;
            variable Count_v  : natural;
        begin

            if Drop_c then
                return;
            end if;

            Head_v := headerOctets(EntityIdOctets_g, SeqOctets_g);
            if Large_c = '1' then
                OffW_v := 8;
            else
                OffW_v := 4;
            end if;

            Offset_v := 0;

            for i in 0 to OffW_v - 1 loop
                Offset_v := Offset_v * 256 + to_integer(unsigned(Got_v(Head_v + i)));
            end loop;

            From_v  := Head_v + OffW_v;
            Count_v := Len_v - From_v;
            if Crc_g then
                Count_v := Count_v - CrcOctets_c;
            end if;

            for i in 0 to Count_v - 1 loop
                Image_v(Offset_v + i) := Got_v(From_v + i);
            end loop;

        end procedure;

    begin

        test_runner_setup(runner, runner_cfg);
        await_uvvm_initialization(VOID);
        disable_log_msg(ID_POS_ACK);

        while test_suite loop
            doReset;
            Image_v := (others => x"FF");

            if run("test_empty") then
                program(0, '0', 8);
                axiWrite(RegCtrl_c, x"00000001");
                waitClocks(4);
                axiRead(RegStatus_c, Word_v);
                check_value(Word_v(StatusBusy_c), '1', error, "busy after start");
                axiWrite(RegSizeLo_c, x"00000063");
                axiWrite(RegCtrl_c, x"00000001");
                expectPdu(PduFileDirective_c, '0',
                          buildMetadata(sumType, '0', to_unsigned(0, 64), NameA_c, NameB_c),
                          pduUser(PduFileDirective_c, '0'), 0, false);
                expectPdu(PduFileDirective_c, '0',
                          buildEof(ConditionNoError_c, x"00000000", '0', to_unsigned(0, 64),
                                   EntityIdOctets_g, to_unsigned(1, EntityIdOctets_g * 8)),
                          pduUser(PduFileDirective_c, '1'), 0, false);
                checkResult(8, x"00000000", ConditionNoError_c, 2, 0);

            elsif run("test_bounded") then
                loadFile(File_c);
                FeedReq <= '1';
                program(15, '0', 8);
                axiWrite(RegCtrl_c, x"00000001");
                expectPdu(PduFileDirective_c, '0',
                          buildMetadata(sumType, '0', to_unsigned(15, 64), NameA_c, NameB_c),
                          pduUser(PduFileDirective_c, '0'), 3, false);
                checkOracle(OracleMeta_c, "metadata");
                expectPdu(PduFileData_c, '0',
                          buildFileData('0', to_unsigned(0, 64), Head8_c),
                          pduUser(PduFileData_c, '0'), 0, true);
                checkOracle(OracleData0_c, "file data 0");
                deposit('0', false);
                expectPdu(PduFileData_c, '0',
                          buildFileData('0', to_unsigned(8, 64), sliceAt(File_c, 8, 7)),
                          pduUser(PduFileData_c, '0'), 0, true);
                checkOracle(OracleData1_c, "file data 1");
                deposit('0', false);
                expectPdu(PduFileDirective_c, '0',
                          buildEof(ConditionNoError_c, fileSum(File_c), '0', to_unsigned(15, 64),
                                   EntityIdOctets_g, to_unsigned(1, EntityIdOctets_g * 8)),
                          pduUser(PduFileDirective_c, '1'), 0, false);
                checkOracle(OracleEof_c, "eof");
                check_value(fileSum(File_c), fileSum(Image_v(0 to 14)), error, "receiver checksum");

                for i in 0 to 14 loop
                    check_value(Image_v(i), File_c(i), error, "receiver file");
                end loop;

                check_equal(Taken, 15, "bounded file read to the end");
                checkResult(8, fileSum(File_c), ConditionNoError_c, 4, 15);

            elsif run("test_unbounded") then
                loadFile(File_c);
                FeedReq <= '1';
                program(0, '1', 8);
                axiWrite(RegCtrl_c, x"00000001");
                expectPdu(PduFileDirective_c, '1',
                          buildMetadata(sumType, '1', to_unsigned(0, 64), NameA_c, NameB_c),
                          pduUser(PduFileDirective_c, '0'), 0, false);
                expectPdu(PduFileData_c, '1',
                          buildFileData('1', to_unsigned(0, 64), Head8_c),
                          pduUser(PduFileData_c, '0'), 0, false);
                deposit('1', false);
                expectPdu(PduFileData_c, '1',
                          buildFileData('1', to_unsigned(8, 64), sliceAt(File_c, 8, 7)),
                          pduUser(PduFileData_c, '0'), 0, false);
                deposit('1', false);
                expectPdu(PduFileDirective_c, '1',
                          buildEof(ConditionNoError_c, fileSum(File_c), '1', to_unsigned(15, 64),
                                   EntityIdOctets_g, to_unsigned(1, EntityIdOctets_g * 8)),
                          pduUser(PduFileDirective_c, '1'), 0, false);
                check_equal(Taken, 15, "unbounded file read to TLast");
                checkResult(8, fileSum(File_c), ConditionNoError_c, 4, 15);

            elsif run("test_cancel_before") then
                program(15, '0', 8);
                axiWrite(RegCtrl_c, x"00000003");
                M_Pdu_Ready <= '1';
                waitClocks(8);

                for hold in 1 to 4 loop
                    check_value(M_Pdu_Valid, '0', error, "cancel before metadata emits nothing");
                    wait until rising_edge(Clk);
                    wait for 1 ns;
                end loop;

                checkResult(8, x"00000000", ConditionCancel_c, 0, 0);

            elsif run("test_cancel_mid") then
                loadFile(File_c);
                FeedReq <= '1';
                program(15, '0', 8);
                axiWrite(RegCtrl_c, x"00000001");
                expectPdu(PduFileDirective_c, '0',
                          buildMetadata(sumType, '0', to_unsigned(15, 64), NameA_c, NameB_c),
                          pduUser(PduFileDirective_c, '0'), 0, false);
                M_Pdu_Ready <= '0';
                axiWrite(RegCtrl_c, x"00000002");
                expectPdu(PduFileData_c, '0',
                          buildFileData('0', to_unsigned(0, 64), Head8_c),
                          pduUser(PduFileData_c, '0'), 0, true);
                expectPdu(PduFileDirective_c, '0',
                          buildEof(ConditionCancel_c, fileSum(Head8_c), '0', to_unsigned(8, 64),
                                   EntityIdOctets_g, to_unsigned(1, EntityIdOctets_g * 8)),
                          pduUser(PduFileDirective_c, '1'), 0, false);

                for hold in 1 to 4 loop
                    wait until rising_edge(Clk);
                    check_equal(Taken, 8, "tail is not read");
                end loop;

                checkResult(8, fileSum(Head8_c), ConditionCancel_c, 3, 8);

            elsif run("test_drop") then
                loadFile(File_c);
                FeedReq <= '1';
                program(15, '0', 8);
                axiWrite(RegCtrl_c, x"00000001");
                expectPdu(PduFileDirective_c, '0',
                          buildMetadata(sumType, '0', to_unsigned(15, 64), NameA_c, NameB_c),
                          pduUser(PduFileDirective_c, '0'), 0, false);
                expectPdu(PduFileData_c, '0',
                          buildFileData('0', to_unsigned(0, 64), Head8_c),
                          pduUser(PduFileData_c, '0'), 0, true);
                deposit('0', true);
                expectPdu(PduFileData_c, '0',
                          buildFileData('0', to_unsigned(8, 64), sliceAt(File_c, 8, 7)),
                          pduUser(PduFileData_c, '0'), 0, true);
                deposit('0', false);
                expectPdu(PduFileDirective_c, '0',
                          buildEof(ConditionNoError_c, fileSum(File_c), '0', to_unsigned(15, 64),
                                   EntityIdOctets_g, to_unsigned(1, EntityIdOctets_g * 8)),
                          pduUser(PduFileDirective_c, '1'), 0, false);
                check_value(Image_v(0), x"FF", error, "dropped prefix stays");
                check_value(Image_v(7), x"FF", error, "dropped tail of the first segment stays");
                check_value(Image_v(8), x"08", error, "second segment keeps its offset");
                check_value(Image_v(14), x"0e", error, "last octet keeps its offset");
                check_value(fileSum(Image_v(0 to 14)) /= fileSum(File_c), error, "receiver checksum disagrees");
            end if;

            FeedReq <= '0';
        end loop;

        test_runner_cleanup(runner);

    end process;

end architecture;
