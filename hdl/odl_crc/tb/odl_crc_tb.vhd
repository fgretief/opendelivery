---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- Testbench of odl_crc. The expected CRC is the Telecommand register: polynomial 1021 hex,
-- initial value FFFF hex, no final inversion. The model does not instantiate the RTL.
--
-- Documentation: hdl/odl_crc/docs/verification_plan.md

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
entity odl_crc_tb is
    generic (
        runner_cfg   : string;
        DataOctets_g : positive;
        Crc_g        : boolean
    );
end entity;

---------------------------------------------------------------------------------------------------
-- Architecture
---------------------------------------------------------------------------------------------------
architecture sim of odl_crc_tb is

    -- Architecture Metadata example, without a CRC.
    constant Meta_c : OctetVec_t(0 to 16) := (
        x"24", x"00", x"0a", x"00", x"01", x"07", x"02",
        x"07", x"00", x"00", x"00", x"00", x"0f", x"01", x"61", x"01", x"62");

    -- CRC-16/IBM-3740 check value of the ASCII digits.
    constant Digits_c : OctetVec_t(0 to 8) := (
        x"31", x"32", x"33", x"34", x"35", x"36", x"37", x"38", x"39");

    constant Stall_c : OctetVec_t(0 to 4) := (
        x"10", x"11", x"12", x"13", x"14");

    constant User_c : std_logic_vector(PduUserWidth_c - 1 downto 0) := "10";

    signal Clk         : std_logic;
    signal Rst         : std_logic := '1';
    signal S_Pdu_Data  : std_logic_vector(8 * DataOctets_g - 1 downto 0) := (others => '0');
    signal S_Pdu_Keep  : std_logic_vector(DataOctets_g - 1 downto 0) := (others => '0');
    signal S_Pdu_Valid : std_logic := '0';
    signal S_Pdu_Ready : std_logic;
    signal S_Pdu_Last  : std_logic := '0';
    signal S_Pdu_User  : std_logic_vector(PduUserWidth_c - 1 downto 0) := (others => '0');
    signal M_Pdu_Data  : std_logic_vector(8 * DataOctets_g - 1 downto 0);
    signal M_Pdu_Keep  : std_logic_vector(DataOctets_g - 1 downto 0);
    signal M_Pdu_Valid : std_logic;
    signal M_Pdu_Ready : std_logic := '1';
    signal M_Pdu_Last  : std_logic;
    signal M_Pdu_User  : std_logic_vector(PduUserWidth_c - 1 downto 0);

    type Mem_t is array (0 to 31) of Octet_t;
    signal Mem     : Mem_t := (others => (others => '0'));
    signal MemLen  : natural := 0;
    signal FeedReq : std_logic := '0';
    signal FeedAck : std_logic := '0';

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

    i_th : entity work.odl_crc_th
        generic map (
            DataOctets_g => DataOctets_g,
            Crc_g        => Crc_g
        )
        port map (
            Clk         => Clk,
            Rst         => Rst,
            S_Pdu_Data  => S_Pdu_Data,
            S_Pdu_Keep  => S_Pdu_Keep,
            S_Pdu_Valid => S_Pdu_Valid,
            S_Pdu_Ready => S_Pdu_Ready,
            S_Pdu_Last  => S_Pdu_Last,
            S_Pdu_User  => S_Pdu_User,
            M_Pdu_Data  => M_Pdu_Data,
            M_Pdu_Keep  => M_Pdu_Keep,
            M_Pdu_Valid => M_Pdu_Valid,
            M_Pdu_Ready => M_Pdu_Ready,
            M_Pdu_Last  => M_Pdu_Last,
            M_Pdu_User  => M_Pdu_User
        );

    p_feed : process is
        variable At_v   : natural;
        variable N_v    : natural;
        variable Data_v : std_logic_vector(S_Pdu_Data'range);
        variable Keep_v : std_logic_vector(S_Pdu_Keep'range);
    begin

        S_Pdu_Valid <= '0';
        S_Pdu_Last  <= '0';
        FeedAck     <= '0';

        loop
            wait until FeedReq = '1';
            At_v := 0;

            while At_v < MemLen loop
                N_v := DataOctets_g;
                if MemLen - At_v < DataOctets_g then
                    N_v := MemLen - At_v;
                end if;

                Data_v := (others => '0');
                Keep_v := (others => '0');

                for lane in 0 to DataOctets_g - 1 loop
                    if lane < N_v then
                        Data_v(8 * lane + 7 downto 8 * lane) := Mem(At_v + lane);
                        Keep_v(lane) := '1';
                    end if;
                end loop;

                S_Pdu_Data  <= Data_v;
                S_Pdu_Keep  <= Keep_v;
                S_Pdu_User  <= User_c;
                S_Pdu_Valid <= '1';

                if At_v + N_v = MemLen then
                    S_Pdu_Last <= '1';
                else
                    S_Pdu_Last <= '0';
                end if;

                loop
                    wait until rising_edge(Clk);
                    exit when S_Pdu_Ready = '1';
                end loop;

                S_Pdu_Valid <= '0';
                S_Pdu_Last  <= '0';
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

            M_Pdu_Ready <= '1';
            FeedReq     <= '0';
            Rst         <= '1';
            wait until rising_edge(Clk);
            wait until rising_edge(Clk);
            Rst         <= '0';
            wait until rising_edge(Clk);
            wait for 1 ns;

        end procedure;

        procedure load (octets : OctetVec_t) is
        begin

            MemLen <= octets'length;

            for i in 0 to 31 loop
                if i < octets'length then
                    Mem(i) <= octets(octets'left + i);
                else
                    Mem(i) <= (others => '0');
                end if;
            end loop;

        end procedure;

        procedure capture (stall : boolean) is
            variable Beat_v : natural := 0;
            variable Seen_v : natural;
            variable Last_v : std_logic;
            variable Data_v : std_logic_vector(M_Pdu_Data'range);
            variable Keep_v : std_logic_vector(M_Pdu_Keep'range);
        begin

            -- Ready stays low until this beat has been checked. A wire-through PDU would
            -- otherwise be replaced on the same edge that presents it.
            Len_v       := 0;
            M_Pdu_Ready <= '0';

            loop
                if M_Pdu_Valid /= '1' then
                    wait until M_Pdu_Valid = '1';
                end if;

                check_value(M_Pdu_User, User_c, error, "pdu user");
                Data_v := M_Pdu_Data;
                Keep_v := M_Pdu_Keep;
                Last_v := M_Pdu_Last;
                Seen_v := 0;

                for lane in 0 to DataOctets_g - 1 loop
                    if M_Pdu_Keep(lane) = '1' then
                        check_equal(Seen_v, lane, "keep is a prefix from lane 0");
                        Got_v(Len_v) := M_Pdu_Data(8 * lane + 7 downto 8 * lane);
                        Len_v        := Len_v + 1;
                        Seen_v       := Seen_v + 1;
                    end if;
                end loop;

                if stall and (Beat_v = 0 or Last_v = '1') then
                    for hold in 1 to 3 loop
                        wait until rising_edge(Clk);
                        check_value(M_Pdu_Valid, '1', error, "stall holds valid");
                        check_value(M_Pdu_Data, Data_v, error, "stall holds data");
                        check_value(M_Pdu_Keep, Keep_v, error, "stall holds keep");
                        check_value(M_Pdu_Last, Last_v, error, "stall holds last");
                        check_value(S_Pdu_Ready, '0', error, "stall does not take a beat");
                    end loop;
                end if;

                M_Pdu_Ready <= '1';
                wait until rising_edge(Clk);
                M_Pdu_Ready <= '0';
                Beat_v      := Beat_v + 1;
                exit when Last_v = '1';
                wait for 1 ns;
            end loop;

            wait for 1 ns;

        end procedure;

        procedure checkPacket (octets : OctetVec_t; msg : string) is
            variable Word_v : std_logic_vector(15 downto 0);
            variable Exp_v  : natural;
        begin

            Exp_v := octets'length;
            if Crc_g then
                Exp_v := Exp_v + 2;
            end if;

            check_equal(Len_v, Exp_v, msg & " length");

            for i in 0 to octets'length - 1 loop
                check_value(Got_v(i), octets(octets'left + i), error, msg & " data");
            end loop;

            if Crc_g and Len_v = octets'length + 2 then
                Word_v := tcCrc(octets, octets'length);
                check_value(Got_v(octets'length), Word_v(15 downto 8), error, msg & " crc high");
                check_value(Got_v(octets'length + 1), Word_v(7 downto 0), error, msg & " crc low");
                check_value(tcCrc(Got_v, Len_v), x"0000", error, msg & " remainder");
            end if;

        end procedure;

        procedure runPacket (octets : OctetVec_t; stall : boolean; msg : string) is
        begin

            load(octets);
            FeedReq <= '1';
            capture(stall);

            if FeedAck /= '1' then
                wait until FeedAck = '1';
            end if;

            FeedReq <= '0';
            wait until FeedAck = '0';
            checkPacket(octets, msg);

        end procedure;

    begin

        test_runner_setup(runner, runner_cfg);
        await_uvvm_initialization(VOID);
        disable_log_msg(ID_POS_ACK);
        check_value(tcCrc(Digits_c, Digits_c'length), x"29B1", error, "known crc of 123456789");

        while test_suite loop
            doReset;

            if run("test_pdu") then
                runPacket(Meta_c, false, "metadata");
            elsif run("test_known") then
                runPacket(Digits_c, false, "digits");
            elsif run("test_stall") then
                runPacket(Stall_c, true, "stall");
            end if;

        end loop;

        test_runner_cleanup(runner);

    end process;

end architecture;
