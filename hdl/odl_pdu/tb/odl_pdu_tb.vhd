---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- Testbench of odl_pdu. Expected PDUs are built with buildHeader and the data-field functions.
-- The captured stream does not include a CRC. When Crc_g is true the length field is two larger
-- than the captured data field. The narrow configuration also matches the architecture example.
--
-- Documentation: hdl/odl_pdu/docs/verification_plan.md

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

---------------------------------------------------------------------------------------------------
-- Entity
---------------------------------------------------------------------------------------------------
entity odl_pdu_tb is
    generic (
        runner_cfg       : string;
        DataOctets_g     : positive;
        EntityIdOctets_g : positive;
        SeqOctets_g      : positive;
        Crc_g            : boolean;
        NameOctets_g     : positive
    );
end entity;

---------------------------------------------------------------------------------------------------
-- Architecture
---------------------------------------------------------------------------------------------------
architecture sim of odl_pdu_tb is

    constant CmdMeta_c : std_logic_vector(1 downto 0) := "00";
    constant CmdFile_c : std_logic_vector(1 downto 0) := "01";
    constant CmdEof_c  : std_logic_vector(1 downto 0) := "10";

    constant File_c : OctetVec_t(0 to 14) := (
        x"00", x"01", x"02", x"03", x"04", x"05", x"06", x"07",
        x"08", x"09", x"0a", x"0b", x"0c", x"0d", x"0e");
    constant NameA_c : OctetVec_t(0 to 0) := (0 => x"61");
    constant NameB_c : OctetVec_t(0 to 0) := (0 => x"62");
    constant NoName_c : OctetVec_t(0 to -1) := (others => (others => '0'));

    -- Architecture section 2, 1-octet entity IDs, 1-octet sequence number, CRC off.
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
    constant OracleCancel_c : integer_vector(0 to 19) := (
        16#24#, 16#00#, 16#0d#, 16#00#, 16#01#, 16#07#, 16#02#,
        16#04#, 16#f0#, 16#00#, 16#00#, 16#00#, 16#00#, 16#00#, 16#00#, 16#00#, 16#00#,
        16#06#, 16#01#, 16#01#);

    signal Clk                : std_logic;
    signal Rst                : std_logic := '1';
    signal S_Cmd_Valid        : std_logic := '0';
    signal S_Cmd_Ready        : std_logic;
    signal S_Cmd_Kind         : std_logic_vector(1 downto 0) := "00";
    signal S_Cmd_LargeFile    : std_logic := '0';
    signal S_Cmd_ChecksumType : std_logic_vector(3 downto 0) := (others => '0');
    signal S_Cmd_FileSize     : std_logic_vector(63 downto 0) := (others => '0');
    signal S_Cmd_Condition    : std_logic_vector(3 downto 0) := (others => '0');
    signal S_Cmd_Checksum     : std_logic_vector(31 downto 0) := (others => '0');
    signal S_Cmd_Source       : std_logic_vector(8 * EntityIdOctets_g - 1 downto 0) := (others => '0');
    signal S_Cmd_Dest         : std_logic_vector(8 * EntityIdOctets_g - 1 downto 0) := (others => '0');
    signal S_Cmd_Fault        : std_logic_vector(8 * EntityIdOctets_g - 1 downto 0) := (others => '0');
    signal S_Cmd_Seq          : std_logic_vector(8 * SeqOctets_g - 1 downto 0) := (others => '0');
    signal S_Cmd_SrcName      : std_logic_vector(8 * NameOctets_g - 1 downto 0) := (others => '0');
    signal S_Cmd_SrcLen       : std_logic_vector(7 downto 0) := (others => '0');
    signal S_Cmd_DstName      : std_logic_vector(8 * NameOctets_g - 1 downto 0) := (others => '0');
    signal S_Cmd_DstLen       : std_logic_vector(7 downto 0) := (others => '0');
    signal S_Cmd_Offset       : std_logic_vector(63 downto 0) := (others => '0');
    signal S_Cmd_SegLen       : std_logic_vector(15 downto 0) := (others => '0');
    signal S_Seg_Data         : std_logic_vector(8 * DataOctets_g - 1 downto 0) := (others => '0');
    signal S_Seg_Keep         : std_logic_vector(DataOctets_g - 1 downto 0) := (others => '0');
    signal S_Seg_Valid        : std_logic := '0';
    signal S_Seg_Ready        : std_logic;
    signal M_Pdu_Data         : std_logic_vector(8 * DataOctets_g - 1 downto 0);
    signal M_Pdu_Keep         : std_logic_vector(DataOctets_g - 1 downto 0);
    signal M_Pdu_Valid        : std_logic;
    signal M_Pdu_Ready        : std_logic := '1';
    signal M_Pdu_Last         : std_logic;
    signal M_Pdu_User         : std_logic_vector(PduUserWidth_c - 1 downto 0);

    type FileMem_t is array (0 to 15) of Octet_t;
    signal FileMem : FileMem_t := (others => (others => '0'));
    signal FileLen : natural := 0;
    signal FeedReq : std_logic := '0';
    signal FeedAck : std_logic := '0';

    function pduUser (pduType : std_logic; eof : std_logic) return std_logic_vector is
        variable User_v : std_logic_vector(PduUserWidth_c - 1 downto 0) := (others => '0');
    begin

        User_v(PduUserType_c) := pduType;
        User_v(PduUserEof_c)  := eof;
        return User_v;

    end function;

    function narrowExample return boolean is
    begin

        return EntityIdOctets_g = 1 and SeqOctets_g = 1 and not Crc_g;

    end function;

begin

    i_th : entity work.odl_pdu_th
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

    -- File octets for one File Data command. The main process sets FileMem before FeedReq.
    p_feed : process is
        variable At_v   : natural;
        variable N_v    : natural;
        variable Data_v : std_logic_vector(S_Seg_Data'range);
        variable Keep_v : std_logic_vector(S_Seg_Keep'range);
    begin

        S_Seg_Valid <= '0';
        FeedAck     <= '0';

        loop
            wait until FeedReq = '1';
            At_v := 0;

            while At_v < FileLen loop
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

                S_Seg_Data  <= Data_v;
                S_Seg_Keep  <= Keep_v;
                S_Seg_Valid <= '1';

                loop
                    wait until rising_edge(Clk);
                    exit when S_Seg_Ready = '1';
                end loop;

                S_Seg_Valid <= '0';
                At_v        := At_v + N_v;
            end loop;

            FeedAck <= '1';
            wait until FeedReq = '0';
            FeedAck <= '0';
        end loop;

    end process;

    test_runner_watchdog(runner, 50 ms);

    p_main : process is
        variable Got_v : OctetVec_t(0 to 63);
        variable Len_v : natural;

        procedure doReset is
        begin

            S_Cmd_Valid <= '0';
            M_Pdu_Ready <= '1';
            FeedReq     <= '0';
            Rst         <= '1';
            wait until rising_edge(Clk);
            wait until rising_edge(Clk);
            Rst         <= '0';
            wait until rising_edge(Clk);
            wait for 1 ns;
            check_value(S_Cmd_Ready, '1', error, "idle accepts a command");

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

        procedure issue (
            constant Kind_c    : std_logic_vector(1 downto 0);
            constant Large_c   : std_logic;
            constant SumType_c : std_logic_vector(3 downto 0);
            constant Size_c    : natural;
            constant Cond_c    : std_logic_vector(3 downto 0);
            constant Sum_c     : std_logic_vector(31 downto 0);
            constant SrcLen_c  : natural;
            constant DstLen_c  : natural;
            constant Src0_c    : std_logic_vector(7 downto 0);
            constant Dst0_c    : std_logic_vector(7 downto 0);
            constant Offset_c  : natural;
            constant SegLen_c  : natural) is
        begin

            S_Cmd_Kind         <= Kind_c;
            S_Cmd_LargeFile    <= Large_c;
            S_Cmd_ChecksumType <= SumType_c;
            S_Cmd_FileSize     <= std_logic_vector(to_unsigned(Size_c, 64));
            S_Cmd_Condition    <= Cond_c;
            S_Cmd_Checksum     <= Sum_c;
            S_Cmd_Source       <= std_logic_vector(to_unsigned(1, S_Cmd_Source'length));
            S_Cmd_Dest         <= std_logic_vector(to_unsigned(2, S_Cmd_Dest'length));
            S_Cmd_Fault        <= std_logic_vector(to_unsigned(1, S_Cmd_Fault'length));
            S_Cmd_Seq          <= std_logic_vector(to_unsigned(7, S_Cmd_Seq'length));
            S_Cmd_SrcName      <= (others => '0');
            S_Cmd_DstName      <= (others => '0');
            S_Cmd_SrcName(7 downto 0) <= Src0_c;
            S_Cmd_DstName(7 downto 0) <= Dst0_c;
            S_Cmd_SrcLen       <= std_logic_vector(to_unsigned(SrcLen_c, 8));
            S_Cmd_DstLen       <= std_logic_vector(to_unsigned(DstLen_c, 8));
            S_Cmd_Offset       <= std_logic_vector(to_unsigned(Offset_c, 64));
            S_Cmd_SegLen       <= std_logic_vector(to_unsigned(SegLen_c, 16));
            S_Cmd_Valid        <= '1';

            loop
                wait until rising_edge(Clk);
                exit when S_Cmd_Ready = '1';
            end loop;

            S_Cmd_Valid <= '0';
            wait for 1 ns;
            check_value(S_Cmd_Ready, '0', error, "busy after a command");

        end procedure;

        procedure capture (
            constant User_c  : std_logic_vector(PduUserWidth_c - 1 downto 0);
            constant Stall_c : boolean;
            constant File_c  : boolean) is
            variable Beat_v  : natural := 0;
            variable Seen_v  : natural;
            variable Last_v  : std_logic;
            variable Data_v  : std_logic_vector(M_Pdu_Data'range);
            variable Keep_v  : std_logic_vector(M_Pdu_Keep'range);
        begin

            Len_v       := 0;
            M_Pdu_Ready <= '1';

            loop
                -- A beat already present must be taken as it stands. wait until would ignore it
                -- until the next event, which is the beat going away.
                if M_Pdu_Valid /= '1' then
                    wait until M_Pdu_Valid = '1';
                end if;

                check_value(M_Pdu_User, User_c, error, "pdu user");

                if not File_c then
                    check_value(S_Seg_Ready, '0', error, "directive does not read the segment stream");
                end if;

                Seen_v := 0;

                for lane in 0 to DataOctets_g - 1 loop
                    if M_Pdu_Keep(lane) = '1' then
                        check_equal(Seen_v, lane, "keep is a prefix from lane 0");
                        Got_v(Len_v) := M_Pdu_Data(8 * lane + 7 downto 8 * lane);
                        Len_v        := Len_v + 1;
                        Seen_v       := Seen_v + 1;
                    end if;
                end loop;

                Last_v := M_Pdu_Last;

                if Stall_c and Beat_v = 2 then
                    Data_v      := M_Pdu_Data;
                    Keep_v      := M_Pdu_Keep;
                    M_Pdu_Ready <= '0';

                    for hold in 1 to 3 loop
                        wait until rising_edge(Clk);
                        check_value(M_Pdu_Valid, '1', error, "stall holds valid");
                        check_value(M_Pdu_Data, Data_v, error, "stall holds data");
                        check_value(M_Pdu_Keep, Keep_v, error, "stall holds keep");
                        check_value(M_Pdu_Last, Last_v, error, "stall holds last");
                        check_value(S_Seg_Ready, '0', error, "stall does not take a segment");
                    end loop;

                    M_Pdu_Ready <= '1';
                end if;

                Beat_v := Beat_v + 1;
                exit when Last_v = '1';
                wait until rising_edge(Clk);
                -- Past this edge the accepted beat has been replaced, or the stream has a gap.
                wait for 1 ns;
            end loop;

            wait until rising_edge(Clk);

        end procedure;

        procedure checkOracle (
            constant Exp_c : integer_vector;
            constant Msg_c : string) is
        begin

            if narrowExample then
                check_equal(Len_v, Exp_c'length, Msg_c & " oracle length");

                for i in 0 to Exp_c'length - 1 loop
                    check_value(Got_v(i), std_logic_vector(to_unsigned(Exp_c(Exp_c'left + i), 8)),
                                error, Msg_c & " oracle");
                end loop;
            end if;

        end procedure;

        procedure checkField (
            constant PduType_c : std_logic;
            constant Large_c   : std_logic;
            constant Field_c   : OctetVec_t;
            constant Msg_c     : string) is
            variable Extra_v : natural := 0;
            variable Flag_v  : std_logic := '0';
            variable Head_v  : natural;
            variable Hdr_v   : OctetVec_t(0 to MaxHeaderOctets_c - 1);
        begin

            if Crc_g then
                Extra_v := CrcOctets_c;
                Flag_v  := '1';
            end if;

            Head_v := headerOctets(EntityIdOctets_g, SeqOctets_g);
            Hdr_v(0 to Head_v - 1) := buildHeader(
                PduType_c, Flag_v, Large_c, Field_c'length + Extra_v,
                EntityIdOctets_g, SeqOctets_g,
                to_unsigned(1, EntityIdOctets_g * 8),
                to_unsigned(7, SeqOctets_g * 8),
                to_unsigned(2, EntityIdOctets_g * 8));

            check_equal(Len_v, Head_v + Field_c'length, Msg_c & " length");
            check_equal(to_integer(unsigned(Got_v(1))) * 256 + to_integer(unsigned(Got_v(2))),
                        Field_c'length + Extra_v, Msg_c & " data field length");

            if Len_v = Head_v + Field_c'length then
                for i in 0 to Head_v - 1 loop
                    check_value(Got_v(i), Hdr_v(i), error, Msg_c & " header");
                end loop;

                for i in 0 to Field_c'length - 1 loop
                    check_value(Got_v(Head_v + i), Field_c(Field_c'left + i), error, Msg_c & " field");
                end loop;
            end if;

        end procedure;

        procedure onePdu (
            constant Kind_c    : std_logic_vector(1 downto 0);
            constant PduType_c : std_logic;
            constant Eof_c     : std_logic;
            constant Large_c   : std_logic;
            constant SumType_c : std_logic_vector(3 downto 0);
            constant Size_c    : natural;
            constant Cond_c    : std_logic_vector(3 downto 0);
            constant Sum_c     : std_logic_vector(31 downto 0);
            constant SrcLen_c  : natural;
            constant DstLen_c  : natural;
            constant Src0_c    : std_logic_vector(7 downto 0);
            constant Dst0_c    : std_logic_vector(7 downto 0);
            constant Offset_c  : natural;
            constant Data_c    : OctetVec_t;
            constant Field_c   : OctetVec_t;
            constant Stall_c   : boolean;
            constant Msg_c     : string) is
        begin

            if Kind_c = CmdFile_c then
                loadFile(Data_c);
                FeedReq <= '1';
            end if;

            issue(Kind_c, Large_c, SumType_c, Size_c, Cond_c, Sum_c,
                  SrcLen_c, DstLen_c, Src0_c, Dst0_c, Offset_c, Data_c'length);
            capture(pduUser(PduType_c, Eof_c), Stall_c, Kind_c = CmdFile_c);
            checkField(PduType_c, Large_c, Field_c, Msg_c);

            if Kind_c = CmdFile_c then
                -- FeedAck is already 1 when the segment stream ended during capture.
                if FeedAck /= '1' then
                    wait until FeedAck = '1';
                end if;
                FeedReq <= '0';
                wait until FeedAck = '0';
            end if;

        end procedure;

    begin

        test_runner_setup(runner, runner_cfg);
        await_uvvm_initialization(VOID);
        disable_log_msg(ID_POS_ACK);

        while test_suite loop
            doReset;

            if run("test_worked") then
                onePdu(CmdMeta_c, PduFileDirective_c, '0', '0', ChecksumModular_c, 15,
                       ConditionNoError_c, x"00000000", 1, 1, x"61", x"62", 0, NoName_c,
                       buildMetadata(ChecksumModular_c, '0', to_unsigned(15, 32), NameA_c, NameB_c),
                       true, "metadata");
                checkOracle(OracleMeta_c, "metadata");

                onePdu(CmdFile_c, PduFileData_c, '0', '0', ChecksumModular_c, 15,
                       ConditionNoError_c, x"00000000", 1, 1, x"61", x"62", 0, File_c(0 to 7),
                       buildFileData('0', to_unsigned(0, 32), File_c(0 to 7)),
                       true, "file data 0");
                checkOracle(OracleData0_c, "file data 0");

                onePdu(CmdFile_c, PduFileData_c, '0', '0', ChecksumModular_c, 15,
                       ConditionNoError_c, x"00000000", 1, 1, x"61", x"62", 8, File_c(8 to 14),
                       buildFileData('0', to_unsigned(8, 32), File_c(8 to 14)),
                       true, "file data 1");
                checkOracle(OracleData1_c, "file data 1");

                onePdu(CmdEof_c, PduFileDirective_c, '1', '0', ChecksumModular_c, 15,
                       ConditionNoError_c, x"181c2015", 1, 1, x"61", x"62", 0, NoName_c,
                       buildEof(ConditionNoError_c, x"181c2015", '0', to_unsigned(15, 32),
                                EntityIdOctets_g, to_unsigned(1, EntityIdOctets_g * 8)),
                       true, "eof");
                checkOracle(OracleEof_c, "eof");

            elsif run("test_empty_name") then
                onePdu(CmdMeta_c, PduFileDirective_c, '0', '0', ChecksumModular_c, 15,
                       ConditionNoError_c, x"00000000", 0, 1, x"00", x"62", 0, NoName_c,
                       buildMetadata(ChecksumModular_c, '0', to_unsigned(15, 32), NoName_c, NameB_c),
                       false, "empty source name");

            elsif run("test_cancel") then
                onePdu(CmdEof_c, PduFileDirective_c, '1', '0', ChecksumModular_c, 0,
                       ConditionNoError_c, x"00000000", 0, 0, x"00", x"00", 0, NoName_c,
                       buildEof(ConditionNoError_c, x"00000000", '0', to_unsigned(0, 32),
                                EntityIdOctets_g, to_unsigned(1, EntityIdOctets_g * 8)),
                       false, "eof no error");
                onePdu(CmdEof_c, PduFileDirective_c, '1', '0', ChecksumModular_c, 0,
                       ConditionCancel_c, x"00000000", 0, 0, x"00", x"00", 0, NoName_c,
                       buildEof(ConditionCancel_c, x"00000000", '0', to_unsigned(0, 32),
                                EntityIdOctets_g, to_unsigned(1, EntityIdOctets_g * 8)),
                       false, "eof cancel");
                checkOracle(OracleCancel_c, "eof cancel");
                onePdu(CmdEof_c, PduFileDirective_c, '1', '1', ChecksumModular_c, 0,
                       ConditionCancel_c, x"00000000", 0, 0, x"00", x"00", 0, NoName_c,
                       buildEof(ConditionCancel_c, x"00000000", '1', to_unsigned(0, 32),
                                EntityIdOctets_g, to_unsigned(1, EntityIdOctets_g * 8)),
                       false, "large eof cancel");

            elsif run("test_crc_length") then
                onePdu(CmdMeta_c, PduFileDirective_c, '0', '0', ChecksumModular_c, 15,
                       ConditionNoError_c, x"00000000", 1, 1, x"61", x"62", 0, NoName_c,
                       buildMetadata(ChecksumModular_c, '0', to_unsigned(15, 32), NameA_c, NameB_c),
                       false, "crc length");

                if Crc_g then
                    check_value(Got_v(0), x"26", error, "crc flag set");
                    check_equal(to_integer(unsigned(Got_v(1))) * 256 + to_integer(unsigned(Got_v(2))),
                                12, "length counts the crc");
                else
                    check_value(Got_v(0)(1), '0', error, "crc flag clear");
                    check_equal(to_integer(unsigned(Got_v(1))) * 256 + to_integer(unsigned(Got_v(2))),
                                10, "length omits the crc");
                end if;

                check_equal(Len_v, headerOctets(EntityIdOctets_g, SeqOctets_g) + 10,
                            "stream stops before the crc");

            end if;

        end loop;

        test_runner_cleanup(runner);

    end process;

end architecture;
