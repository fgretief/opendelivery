---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- Testbench of odl_send. Expected PDUs come from buildHeader and the data-field functions.
-- The bounded file is also compared with the architecture example. The harness supplies the
-- PDU builder and the checksum. This bench is the file master.
--
-- Documentation: hdl/odl_send/docs/verification_plan.md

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
entity odl_send_tb is
    generic (
        runner_cfg         : string;
        DataOctets_g       : positive;
        EntityIdOctets_g   : positive;
        SeqOctets_g        : positive;
        Crc_g              : boolean;
        NameOctets_g       : positive;
        MaxSegmentOctets_g : positive
    );
end entity;

---------------------------------------------------------------------------------------------------
-- Architecture
---------------------------------------------------------------------------------------------------
architecture sim of odl_send_tb is

    constant File_c : OctetVec_t(0 to 14) := (
        x"00", x"01", x"02", x"03", x"04", x"05", x"06", x"07",
        x"08", x"09", x"0a", x"0b", x"0c", x"0d", x"0e");
    constant Head8_c : OctetVec_t(0 to 7) := (
        x"00", x"01", x"02", x"03", x"04", x"05", x"06", x"07");
    constant NameA_c : OctetVec_t(0 to 0) := (0 => x"61");
    constant NameB_c : OctetVec_t(0 to 0) := (0 => x"62");

    -- Architecture example, 1-octet entity IDs, 1-octet sequence number, CRC off.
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

    signal Clk           : std_logic;
    signal Rst           : std_logic := '1';
    signal Start         : std_logic := '0';
    signal Cancel        : std_logic := '0';
    signal Busy          : std_logic;
    signal Done          : std_logic;
    signal StartIgnored  : std_logic;
    signal BadStart        : std_logic;
    signal Condition     : std_logic_vector(3 downto 0);
    signal Progress      : std_logic_vector(63 downto 0);
    signal SeqNext       : std_logic_vector(8 * SeqOctets_g - 1 downto 0);
    signal SourceId      : std_logic_vector(8 * EntityIdOctets_g - 1 downto 0) := (others => '0');
    signal DestId        : std_logic_vector(8 * EntityIdOctets_g - 1 downto 0) := (others => '0');
    signal Seq           : std_logic_vector(8 * SeqOctets_g - 1 downto 0) := (others => '0');
    signal FileSize      : std_logic_vector(63 downto 0) := (others => '0');
    signal Unbounded     : std_logic := '0';
    signal ChecksumType  : std_logic_vector(3 downto 0) := ChecksumModular_c;
    signal SegmentOctets : std_logic_vector(15 downto 0) := (others => '0');
    signal SrcName       : std_logic_vector(8 * NameOctets_g - 1 downto 0) := (others => '0');
    signal SrcLen        : std_logic_vector(7 downto 0) := (others => '0');
    signal DstName       : std_logic_vector(8 * NameOctets_g - 1 downto 0) := (others => '0');
    signal DstLen        : std_logic_vector(7 downto 0) := (others => '0');
    signal S_File_Data   : std_logic_vector(8 * DataOctets_g - 1 downto 0) := (others => '0');
    signal S_File_Keep   : std_logic_vector(DataOctets_g - 1 downto 0) := (others => '0');
    signal S_File_Valid  : std_logic := '0';
    signal S_File_Ready  : std_logic;
    signal S_File_Last   : std_logic := '0';
    signal M_Pdu_Data    : std_logic_vector(8 * DataOctets_g - 1 downto 0);
    signal M_Pdu_Keep    : std_logic_vector(DataOctets_g - 1 downto 0);
    signal M_Pdu_Valid   : std_logic;
    signal M_Pdu_Ready   : std_logic := '1';
    signal M_Pdu_Last    : std_logic;
    signal M_Pdu_User    : std_logic_vector(PduUserWidth_c - 1 downto 0);

    type FileMem_t is array (0 to 15) of Octet_t;
    signal FileMem : FileMem_t := (others => (others => '0'));
    signal FileLen : natural := 0;
    signal FeedReq : std_logic := '0';
    signal FeedAck : std_logic := '0';
    signal Taken   : natural := 0;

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

begin

    i_th : entity work.odl_send_th
        generic map (
            DataOctets_g       => DataOctets_g,
            EntityIdOctets_g   => EntityIdOctets_g,
            SeqOctets_g        => SeqOctets_g,
            Crc_g              => Crc_g,
            NameOctets_g       => NameOctets_g,
            MaxSegmentOctets_g => MaxSegmentOctets_g
        )
        port map (
            Clk           => Clk,
            Rst           => Rst,
            Start         => Start,
            Cancel        => Cancel,
            Busy          => Busy,
            Done          => Done,
            StartIgnored  => StartIgnored,
            BadStart        => BadStart,
            Condition     => Condition,
            Progress      => Progress,
            SeqNext       => SeqNext,
            SourceId      => SourceId,
            DestId        => DestId,
            Seq           => Seq,
            FileSize      => FileSize,
            Unbounded     => Unbounded,
            ChecksumType  => ChecksumType,
            SegmentOctets => SegmentOctets,
            SrcName       => SrcName,
            SrcLen        => SrcLen,
            DstName       => DstName,
            DstLen        => DstLen,
            S_File_Data   => S_File_Data,
            S_File_Keep   => S_File_Keep,
            S_File_Valid  => S_File_Valid,
            S_File_Ready  => S_File_Ready,
            S_File_Last   => S_File_Last,
            M_Pdu_Data    => M_Pdu_Data,
            M_Pdu_Keep    => M_Pdu_Keep,
            M_Pdu_Valid   => M_Pdu_Valid,
            M_Pdu_Ready   => M_Pdu_Ready,
            M_Pdu_Last    => M_Pdu_Last,
            M_Pdu_User    => M_Pdu_User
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
        variable Got_v : OctetVec_t(0 to 63);
        variable Len_v : natural;

        procedure doReset is
        begin

            Start       <= '0';
            Cancel      <= '0';
            M_Pdu_Ready <= '1';
            FeedReq     <= '0';
            Rst         <= '1';
            wait until rising_edge(Clk);
            wait until rising_edge(Clk);
            Rst         <= '0';
            wait until rising_edge(Clk);
            wait for 1 ns;
            check_value(Busy, '0', error, "idle after reset");
            check_value(Done, '0', error, "done clear after reset");
            check_value(BadStart, '0', error, "reject clear after reset");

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

        procedure armTransaction (
            constant Size_c      : natural;
            constant Unbounded_c : std_logic;
            constant SumType_c   : std_logic_vector(3 downto 0);
            constant Segment_c   : natural) is
        begin

            SourceId      <= std_logic_vector(to_unsigned(1, SourceId'length));
            DestId        <= std_logic_vector(to_unsigned(2, DestId'length));
            Seq           <= std_logic_vector(to_unsigned(7, Seq'length));
            FileSize      <= std_logic_vector(to_unsigned(Size_c, 64));
            Unbounded     <= Unbounded_c;
            ChecksumType  <= SumType_c;
            SegmentOctets <= std_logic_vector(to_unsigned(Segment_c, 16));
            SrcName       <= (others => '0');
            DstName       <= (others => '0');
            SrcName(7 downto 0) <= x"61";
            DstName(7 downto 0) <= x"62";
            SrcLen        <= std_logic_vector(to_unsigned(1, 8));
            DstLen        <= std_logic_vector(to_unsigned(1, 8));
            wait until rising_edge(Clk);

        end procedure;

        procedure expectPdu (
            constant PduType_c : std_logic;
            constant Large_c   : std_logic;
            constant Field_c   : OctetVec_t;
            constant User_c    : std_logic_vector(PduUserWidth_c - 1 downto 0);
            constant Ready0_c  : boolean) is
            variable Head_v : natural;
            variable Hdr_v  : OctetVec_t(0 to MaxHeaderOctets_c - 1);
            variable Seen_v : natural;
        begin

            Len_v := 0;

            loop
                -- A beat already present must be taken as it stands. wait until would ignore it
                -- until the next event, which is the beat going away.
                if M_Pdu_Valid /= '1' then
                    wait until M_Pdu_Valid = '1';
                end if;

                check_value(M_Pdu_User, User_c, error, "pdu user");

                if Ready0_c then
                    check_value(S_File_Ready, '0', error, "file port stalled");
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

                exit when M_Pdu_Last = '1';
                wait until rising_edge(Clk);
                wait for 1 ns;
            end loop;

            Head_v := headerOctets(EntityIdOctets_g, SeqOctets_g);
            Hdr_v(0 to Head_v - 1) := buildHeader(
                PduType_c, '0', Large_c, Field_c'length,
                EntityIdOctets_g, SeqOctets_g,
                to_unsigned(1, EntityIdOctets_g * 8),
                to_unsigned(7, SeqOctets_g * 8),
                to_unsigned(2, EntityIdOctets_g * 8));

            check_equal(Len_v, Head_v + Field_c'length, "pdu length");

            for i in 0 to Head_v - 1 loop
                check_value(Got_v(i), Hdr_v(i), error, "pdu header");
            end loop;

            for i in 0 to Field_c'length - 1 loop
                check_value(Got_v(Head_v + i), Field_c(Field_c'left + i), error, "pdu field");
            end loop;

            -- This edge accepts the last beat. The following nanosecond lets the next PDU,
            -- or idle, replace it before the next capture.
            wait until rising_edge(Clk);
            wait for 1 ns;

        end procedure;

        procedure checkOracle (
            constant Exp_c : integer_vector;
            constant Msg_c : string) is
        begin

            check_equal(Len_v, Exp_c'length, Msg_c & " oracle length");

            for i in 0 to Exp_c'length - 1 loop
                check_value(Got_v(i), std_logic_vector(to_unsigned(Exp_c(Exp_c'left + i), 8)),
                            error, Msg_c & " oracle");
            end loop;

        end procedure;

        procedure checkDone (
            constant Cond_c : std_logic_vector(3 downto 0);
            constant Seq_c  : natural;
            constant Prog_c : natural) is
        begin

            check_value(Done, '1', error, "transaction done");
            check_value(Condition, Cond_c, error, "condition");
            check_value(SeqNext, std_logic_vector(to_unsigned(Seq_c, SeqNext'length)), error, "next sequence");
            check_value(Progress, std_logic_vector(to_unsigned(Prog_c, 64)), error, "progress");
            check_value(Busy, '0', error, "idle when done");

        end procedure;

    begin

        test_runner_setup(runner, runner_cfg);
        await_uvvm_initialization(VOID);
        disable_log_msg(ID_POS_ACK);

        doReset;

        if run("test_reject") then
            armTransaction(15, '0', "0001", 8);
            Start <= '1';
            wait until rising_edge(Clk);
            wait for 1 ns;
            check_value(BadStart, '1', error, "illegal checksum type");
            check_value(Busy, '0', error, "rejected start stays idle");
            check_value(M_Pdu_Valid, '0', error, "rejected start emits nothing");
            Start <= '0';
            wait until rising_edge(Clk);
            wait for 1 ns;
            check_value(BadStart, '0', error, "reject is a pulse");

            armTransaction(15, '0', ChecksumModular_c, 3);
            Start <= '1';
            wait until rising_edge(Clk);
            wait for 1 ns;
            check_value(BadStart, '1', error, "illegal segment size");
            check_value(Busy, '0', error, "illegal segment stays idle");
            check_value(SeqNext, std_logic_vector(to_unsigned(0, SeqNext'length)), error, "reject does not take a sequence number");
            Start <= '0';

        elsif run("test_empty") then
            armTransaction(0, '0', ChecksumModular_c, 8);
            Start <= '1';
            wait until rising_edge(Clk);
            wait until rising_edge(Clk);
            wait for 1 ns;
            check_value(StartIgnored, '1', error, "second start is ignored");
            check_value(Busy, '1', error, "the first start is still open");
            Start <= '0';

            expectPdu(PduFileDirective_c, '0',
                      buildMetadata(ChecksumModular_c, '0', to_unsigned(0, 64), NameA_c, NameB_c),
                      pduUser(PduFileDirective_c, '0'), true);
            expectPdu(PduFileDirective_c, '0',
                      buildEof(ConditionNoError_c, x"00000000", '0', to_unsigned(0, 64),
                               EntityIdOctets_g, to_unsigned(1, EntityIdOctets_g * 8)),
                      pduUser(PduFileDirective_c, '1'), true);
            checkDone(ConditionNoError_c, 8, 0);

        elsif run("test_bounded") then
            loadFile(File_c);
            FeedReq <= '1';
            armTransaction(15, '0', ChecksumModular_c, 8);
            Start <= '1';
            wait until rising_edge(Clk);
            Start <= '0';

            expectPdu(PduFileDirective_c, '0',
                      buildMetadata(ChecksumModular_c, '0', to_unsigned(15, 64), NameA_c, NameB_c),
                      pduUser(PduFileDirective_c, '0'), true);
            checkOracle(OracleMeta_c, "metadata");

            expectPdu(PduFileData_c, '0',
                      buildFileData('0', to_unsigned(0, 64), Head8_c),
                      pduUser(PduFileData_c, '0'), false);
            checkOracle(OracleData0_c, "file data 0");

            expectPdu(PduFileData_c, '0',
                      buildFileData('0', to_unsigned(8, 64), sliceAt(File_c, 8, 7)),
                      pduUser(PduFileData_c, '0'), false);
            checkOracle(OracleData1_c, "file data 1");

            expectPdu(PduFileDirective_c, '0',
                      buildEof(ConditionNoError_c, x"181c2015", '0', to_unsigned(15, 64),
                               EntityIdOctets_g, to_unsigned(1, EntityIdOctets_g * 8)),
                      pduUser(PduFileDirective_c, '1'), false);
            checkOracle(OracleEof_c, "eof");
            checkDone(ConditionNoError_c, 8, 15);
            check_equal(Taken, 15, "bounded file read to the end");

        elsif run("test_unbounded") then
            loadFile(File_c);
            FeedReq <= '1';
            armTransaction(0, '1', ChecksumModular_c, 8);
            Start <= '1';
            wait until rising_edge(Clk);
            Start <= '0';

            expectPdu(PduFileDirective_c, '1',
                      buildMetadata(ChecksumModular_c, '1', to_unsigned(0, 64), NameA_c, NameB_c),
                      pduUser(PduFileDirective_c, '0'), true);
            expectPdu(PduFileData_c, '1',
                      buildFileData('1', to_unsigned(0, 64), Head8_c),
                      pduUser(PduFileData_c, '0'), false);
            expectPdu(PduFileData_c, '1',
                      buildFileData('1', to_unsigned(8, 64), sliceAt(File_c, 8, 7)),
                      pduUser(PduFileData_c, '0'), false);
            expectPdu(PduFileDirective_c, '1',
                      buildEof(ConditionNoError_c, modularChecksum(File_c), '1', to_unsigned(15, 64),
                               EntityIdOctets_g, to_unsigned(1, EntityIdOctets_g * 8)),
                      pduUser(PduFileDirective_c, '1'), false);
            check_value(modularChecksum(File_c), x"181c2015", error, "annex F modular sum");
            checkDone(ConditionNoError_c, 8, 15);
            check_equal(Taken, 15, "unbounded file read to TLast");

        elsif run("test_cancel_before") then
            armTransaction(15, '0', ChecksumModular_c, 8);
            Start <= '1';
            wait until rising_edge(Clk);
            Start  <= '0';
            Cancel <= '1';
            wait until rising_edge(Clk);
            wait for 1 ns;
            checkDone(ConditionCancel_c, 8, 0);
            check_value(M_Pdu_Valid, '0', error, "cancel before metadata emits nothing");
            Cancel <= '0';

            for hold in 1 to 8 loop
                wait until rising_edge(Clk);
                check_value(M_Pdu_Valid, '0', error, "no pdu after the early cancel");
            end loop;

            check_value(SeqNext, std_logic_vector(to_unsigned(8, SeqNext'length)), error, "sequence stays consumed");

        elsif run("test_cancel_mid") then
            loadFile(File_c);
            FeedReq <= '1';
            armTransaction(15, '0', ChecksumModular_c, 8);
            Start <= '1';
            wait until rising_edge(Clk);
            Start <= '0';

            expectPdu(PduFileDirective_c, '0',
                      buildMetadata(ChecksumModular_c, '0', to_unsigned(15, 64), NameA_c, NameB_c),
                      pduUser(PduFileDirective_c, '0'), true);
            checkOracle(OracleMeta_c, "metadata");

            Cancel <= '1';
            wait until rising_edge(Clk);
            wait for 1 ns;
            Cancel <= '0';

            expectPdu(PduFileData_c, '0',
                      buildFileData('0', to_unsigned(0, 64), Head8_c),
                      pduUser(PduFileData_c, '0'), false);
            checkOracle(OracleData0_c, "file data kept");

            expectPdu(PduFileDirective_c, '0',
                      buildEof(ConditionCancel_c, x"0406080a", '0', to_unsigned(8, 64),
                               EntityIdOctets_g, to_unsigned(1, EntityIdOctets_g * 8)),
                      pduUser(PduFileDirective_c, '1'), false);
            checkDone(ConditionCancel_c, 8, 8);

            for hold in 1 to 4 loop
                wait until rising_edge(Clk);
                check_equal(Taken, 8, "tail is not read");
            end loop;

        end if;

        FeedReq <= '0';
        test_runner_cleanup(runner);

    end process;

end architecture;
