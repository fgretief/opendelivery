---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- Testbench of odl_checksum. Each run name is a test case of the verification plan. The annex F
-- file is sent as an 8-octet segment and a 7-octet tail, at the DataOctets_g of this configuration.
--
-- Documentation: hdl/odl_checksum/docs/verification_plan.md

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
    use work.odl_tb_pdu_pkg.all;

---------------------------------------------------------------------------------------------------
-- Entity
---------------------------------------------------------------------------------------------------
entity odl_checksum_tb is
    generic (
        runner_cfg   : string;
        DataOctets_g : positive
    );
end entity;

---------------------------------------------------------------------------------------------------
-- Architecture
---------------------------------------------------------------------------------------------------
architecture sim of odl_checksum_tb is

    constant FileN_c : integer_vector(0 to 14) := (
        16#00#, 16#01#, 16#02#, 16#03#, 16#04#, 16#05#, 16#06#, 16#07#,
        16#08#, 16#09#, 16#0a#, 16#0b#, 16#0c#, 16#0d#, 16#0e#);
    constant File_c : OctetVec_t(0 to 14) := (
        x"00", x"01", x"02", x"03", x"04", x"05", x"06", x"07",
        x"08", x"09", x"0a", x"0b", x"0c", x"0d", x"0e");
    constant AsciiN_c : integer_vector(0 to 8) := (
        16#31#, 16#32#, 16#33#, 16#34#, 16#35#, 16#36#, 16#37#, 16#38#, 16#39#);
    constant WrapN_c : integer_vector(0 to 7) := (
        16#ff#, 16#ff#, 16#ff#, 16#ff#, 16#00#, 16#00#, 16#00#, 16#01#);

    -- The annex F octets as the independent model sees them.
    constant FileB_c : TbBytes_t(0 to 14) := (
        16#00#, 16#01#, 16#02#, 16#03#, 16#04#, 16#05#, 16#06#, 16#07#,
        16#08#, 16#09#, 16#0a#, 16#0b#, 16#0c#, 16#0d#, 16#0e#);
    constant AsciiB_c : TbBytes_t(0 to 8) := (
        16#31#, 16#32#, 16#33#, 16#34#, 16#35#, 16#36#, 16#37#, 16#38#, 16#39#);

    signal Clk            : std_logic;
    signal Rst            : std_logic := '1';
    signal Start          : std_logic := '0';
    signal ChecksumType   : std_logic_vector(3 downto 0) := (others => '0');
    signal S_Seg_Data     : std_logic_vector(8 * DataOctets_g - 1 downto 0) := (others => '0');
    signal S_Seg_Keep     : std_logic_vector(DataOctets_g - 1 downto 0) := (others => '0');
    signal S_Seg_Valid    : std_logic := '0';
    signal S_Seg_Ready    : std_logic;
    signal S_Seg_Last     : std_logic := '0';
    signal S_Seg_FileLast : std_logic := '0';
    signal Checksum       : std_logic_vector(31 downto 0);
    signal ChecksumValid  : std_logic;

begin

    i_th : entity work.odl_checksum_th
        generic map (
            DataOctets_g => DataOctets_g
        )
        port map (
            Clk            => Clk,
            Rst            => Rst,
            Start          => Start,
            ChecksumType   => ChecksumType,
            S_Seg_Data     => S_Seg_Data,
            S_Seg_Keep     => S_Seg_Keep,
            S_Seg_Valid    => S_Seg_Valid,
            S_Seg_Ready    => S_Seg_Ready,
            S_Seg_Last     => S_Seg_Last,
            S_Seg_FileLast => S_Seg_FileLast,
            Checksum       => Checksum,
            ChecksumValid  => ChecksumValid
        );

    test_runner_watchdog(runner, 10 ms);

    p_main : process is

        procedure doReset is
        begin

            Start          <= '0';
            S_Seg_Valid    <= '0';
            S_Seg_Last     <= '0';
            S_Seg_FileLast <= '0';
            Rst            <= '1';
            wait until rising_edge(Clk);
            wait until rising_edge(Clk);
            Rst            <= '0';
            wait until rising_edge(Clk);
            wait for 1 ns;

        end procedure;

        procedure pulseStart (kind : std_logic_vector(3 downto 0)) is
        begin

            ChecksumType <= kind;
            Start        <= '1';
            wait until rising_edge(Clk);
            Start        <= '0';
            wait for 1 ns;

        end procedure;

        -- One segment. After the last beat, ChecksumValid is high and Checksum includes it.
        procedure sendSegment (
            constant Octets_c  : integer_vector;
            constant FileEnd_c : boolean) is
            variable At_v   : natural := 0;
            variable N_v    : natural;
            variable Data_v : std_logic_vector(S_Seg_Data'range);
            variable Keep_v : std_logic_vector(S_Seg_Keep'range);
        begin

            while At_v < Octets_c'length loop
                N_v := DataOctets_g;
                if Octets_c'length - At_v < DataOctets_g then
                    N_v := Octets_c'length - At_v;
                end if;

                Data_v := (others => '0');
                Keep_v := (others => '0');

                for lane in 0 to DataOctets_g - 1 loop
                    if lane < N_v then
                        Data_v(8 * lane + 7 downto 8 * lane) :=
                            std_logic_vector(to_unsigned(Octets_c(Octets_c'left + At_v + lane), 8));
                        Keep_v(lane) := '1';
                    end if;
                end loop;

                S_Seg_Data <= Data_v;
                S_Seg_Keep <= Keep_v;

                if At_v + N_v = Octets_c'length then
                    S_Seg_Last <= '1';
                    if FileEnd_c then
                        S_Seg_FileLast <= '1';
                    else
                        S_Seg_FileLast <= '0';
                    end if;
                else
                    S_Seg_Last     <= '0';
                    S_Seg_FileLast <= '0';
                end if;

                S_Seg_Valid <= '1';
                wait until rising_edge(Clk);
                check_value(S_Seg_Ready, '1', error, "segment ready");
                S_Seg_Valid    <= '0';
                S_Seg_Last     <= '0';
                S_Seg_FileLast <= '0';
                At_v           := At_v + N_v;
            end loop;

            wait for 1 ns;

        end procedure;

        procedure expectSum (
            constant Expected_c : std_logic_vector(31 downto 0);
            constant Msg_c      : string) is
        begin

            check_value(ChecksumValid, '1', error, Msg_c & " valid");
            check_value(Checksum, Expected_c, error, Msg_c);

        end procedure;

    begin

        test_runner_setup(runner, runner_cfg);
        await_uvvm_initialization(VOID);

        while test_suite loop
            doReset;

            if run("test_annex_f") then
                check_value(std_logic_vector(tbCrc32c(FileB_c)), x"68ef03f6", error, "model annex F");
                pulseStart(ChecksumModular_c);
                sendSegment(FileN_c(0 to 7), false);
                expectSum(x"0406080a", "first eight");
                expectSum(modularChecksum(File_c(0 to 7)), "first eight, package");
                sendSegment(FileN_c(8 to 14), true);
                expectSum(x"181c2015", "annex F");
                expectSum(modularChecksum(File_c), "annex F, package");

            elsif run("test_crc32c") then
                check_value(std_logic_vector(tbCrc32c(AsciiB_c)), x"e3069283", error, "model 123456789");
                pulseStart(ChecksumCrc32c_c);
                sendSegment(FileN_c(0 to 7), false);
                expectSum(x"8a2cbc3b", "crc of eight");
                expectSum(std_logic_vector(tbCrc32c(FileB_c(0 to 7))), "crc of eight, model");
                sendSegment(FileN_c(8 to 14), true);
                expectSum(x"68ef03f6", "crc annex F");
                expectSum(std_logic_vector(tbCrc32c(FileB_c)), "crc annex F, model");
                pulseStart(ChecksumCrc32c_c);
                sendSegment(AsciiN_c(0 to 7), false);
                sendSegment(AsciiN_c(8 to 8), true);
                expectSum(x"e3069283", "crc 123456789");

            elsif run("test_tail") then
                pulseStart(ChecksumModular_c);
                check_value(Checksum, x"00000000", error, "empty modular");
                check_value(ChecksumValid, '0', error, "empty modular valid");
                pulseStart(ChecksumCrc32c_c);
                check_value(Checksum, x"00000000", error, "empty crc");
                check_value(ChecksumValid, '0', error, "empty crc valid");
                pulseStart(ChecksumNull_c);
                check_value(Checksum, x"00000000", error, "empty null");
                pulseStart(ChecksumModular_c);
                sendSegment((0 => 16#ab#), true);
                expectSum(x"ab000000", "one octet");
                pulseStart(ChecksumModular_c);
                sendSegment(WrapN_c, true);
                expectSum(x"00000000", "carry discarded");

            elsif run("test_null") then
                pulseStart(ChecksumNull_c);
                sendSegment(FileN_c(0 to 7), false);
                expectSum(x"00000000", "null first segment");
                sendSegment(FileN_c(8 to 14), true);
                expectSum(x"00000000", "null file");
                pulseStart("0001");
                sendSegment(FileN_c, true);
                expectSum(x"00000000", "type 1 is not computed");

            elsif run("test_restart") then
                pulseStart(ChecksumModular_c);
                sendSegment((0 => 16#ab#), true);
                expectSum(x"ab000000", "before restart");
                pulseStart(ChecksumCrc32c_c);
                sendSegment(AsciiN_c(0 to 7), false);
                sendSegment(AsciiN_c(8 to 8), true);
                expectSum(x"e3069283", "after restart");

            end if;

        end loop;

        test_runner_cleanup(runner);

    end process;

end architecture;
