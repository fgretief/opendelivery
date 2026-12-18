---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- Testbench of odl_mib. The bench is the AXI master and the session. It does not instantiate
-- the sender. The write data is held through the cycle in which the slave accepts it.
--
-- Documentation: hdl/odl_mib/docs/verification_plan.md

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
    use work.odl_regs_pkg.all;

---------------------------------------------------------------------------------------------------
-- Entity
---------------------------------------------------------------------------------------------------
entity odl_mib_tb is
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
architecture sim of odl_mib_tb is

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
    signal Start             : std_logic;
    signal Cancel            : std_logic;
    signal Busy              : std_logic := '0';
    signal Done              : std_logic := '0';
    signal BadStart          : std_logic := '0';
    signal PduLast           : std_logic := '0';
    signal Condition         : std_logic_vector(3 downto 0) := "0000";
    signal Progress          : std_logic_vector(63 downto 0) := (others => '0');
    signal SeqNext           : std_logic_vector(8 * SeqOctets_g - 1 downto 0) := (others => '0');
    signal Checksum          : std_logic_vector(31 downto 0) := (others => '0');
    signal SourceId          : std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
    signal DestId            : std_logic_vector(8 * EntityIdOctets_g - 1 downto 0);
    signal Seq               : std_logic_vector(8 * SeqOctets_g - 1 downto 0);
    signal FileSize          : std_logic_vector(63 downto 0);
    signal Unbounded         : std_logic;
    signal ChecksumType      : std_logic_vector(3 downto 0);
    signal SegmentOctets     : std_logic_vector(15 downto 0);
    signal SrcLen            : std_logic_vector(7 downto 0);
    signal DstLen            : std_logic_vector(7 downto 0);
    signal SrcName           : std_logic_vector(8 * NameOctets_g - 1 downto 0);
    signal DstName           : std_logic_vector(8 * NameOctets_g - 1 downto 0);

begin

    i_th : entity work.odl_mib_th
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
            PduLast           => PduLast,
            Condition         => Condition,
            Progress          => Progress,
            SeqNext           => SeqNext,
            Checksum          => Checksum,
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

    p_main : process is
        variable Got_v   : std_logic_vector(31 downto 0);
        variable Guard_v : natural;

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

        -- Address ready is one cycle, then data ready is the next. The data must still be
        -- valid through that second cycle, which is the cycle the slave stores it.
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

        procedure doReset is
        begin

            Busy    <= '0';
            Done    <= '0';
            PduLast <= '0';
            Rst     <= '1';
            wait until rising_edge(Clk);
            wait until rising_edge(Clk);
            Rst     <= '0';
            wait until rising_edge(Clk);
            wait for 1 ns;

        end procedure;

        -- The command pulse is one clock wide and is raised on the clock that accepts
        -- the register write, which is the response cycle or the cycle after it.
        procedure expectPulse(signal cmd : in std_logic; signal other : in std_logic; msg : string) is
            variable Seen_v : boolean := false;
        begin

            for step in 1 to 3 loop
                if cmd = '1' then
                    Seen_v := true;
                    exit;
                end if;

                wait until rising_edge(Clk);
                wait for 1 ns;
            end loop;

            check_value(Seen_v, error, msg);
            check_value(other, '0', error, msg & " alone");

            if cmd = '1' then
                wait until rising_edge(Clk);
                wait for 1 ns;
            end if;

            check_value(cmd, '0', error, msg & " falls");

        end procedure;

        procedure pulseStart is
        begin

            axiWrite(RegCtrl_c, x"00000001");
            expectPulse(Start, Cancel, "start");

        end procedure;

        procedure programSample is
        begin

            axiWrite(RegSourceLo_c, x"00000001");
            axiWrite(RegDestLo_c, x"00000002");
            axiWrite(RegSeqLo_c, x"00000007");
            axiWrite(RegSizeLo_c, x"0000000F");
            axiWrite(RegCfg_c, x"01010002");
            axiWrite(RegSegment_c, x"00000008");
            axiWrite(RegSrcNameBase_c, x"00000061");
            axiWrite(RegDstNameBase_c, x"00000062");

        end procedure;

        procedure checkSampled is
        begin

            check_value(SourceId, x"01", error, "source");
            check_value(DestId, x"02", error, "dest");
            check_value(Seq, x"07", error, "seq");
            check_value(FileSize, x"000000000000000F", error, "size");
            check_value(Unbounded, '0', error, "bounded");
            check_value(ChecksumType, "0010", error, "type");
            check_value(SegmentOctets, x"0008", error, "segment");
            check_value(SrcLen, x"01", error, "source length");
            check_value(DstLen, x"01", error, "dest length");
            check_value(SrcName(7 downto 0), x"61", error, "source name");
            check_value(DstName(7 downto 0), x"62", error, "dest name");

        end procedure;

    begin

        test_runner_setup(runner, runner_cfg);
        await_uvvm_initialization(VOID);
        disable_log_msg(ID_POS_ACK);

        while test_suite loop
            doReset;

            if run("test_sample") then
                axiRead(RegId_c, Got_v);
                check_value(Got_v, RegMapId_c, error, "id");
                axiRead(RegGenerics_c, Got_v);
                check_value(Got_v(GenericsDataHi_c downto GenericsDataLo_c), std_logic_vector(to_unsigned(DataOctets_g, 8)), error, "data width");
                check_value(Got_v(GenericsEntityHi_c downto GenericsEntityLo_c), std_logic_vector(to_unsigned(EntityIdOctets_g, 4)), error, "entity width");
                check_value(Got_v(GenericsSeqHi_c downto GenericsSeqLo_c), std_logic_vector(to_unsigned(SeqOctets_g, 4)), error, "seq width");
                check_value(Got_v(GenericsNameHi_c downto GenericsNameLo_c), std_logic_vector(to_unsigned(NameOctets_g, 8)), error, "name width");
                check_value(Got_v(GenericsCrc_c), '0', error, "crc generic");
                programSample;
                pulseStart;
                checkSampled;
                axiWrite(RegCtrl_c, x"00000002");
                expectPulse(Cancel, Start, "cancel");

            elsif run("test_during") then
                programSample;
                pulseStart;
                checkSampled;
                Busy      <= '1';
                Condition <= "0001";
                Progress  <= x"000000000000000F";
                wait until rising_edge(Clk);
                wait for 1 ns;
                axiWrite(RegSizeLo_c, x"00000063");
                axiWrite(RegDestLo_c, x"00000005");
                axiWrite(RegCfg_c, x"01010100");
                axiWrite(RegDstNameBase_c, x"00000063");
                axiWrite(RegSeqLo_c, x"00000003");
                axiWrite(RegSourceLo_c, x"00000009");
                checkSampled;
                axiRead(RegSeqLo_c, Got_v);
                check_value(Got_v, x"00000007", error, "seq write while busy");
                axiRead(RegSourceLo_c, Got_v);
                check_value(Got_v, x"00000001", error, "source write while busy");
                axiRead(RegStatus_c, Got_v);
                check_value(Got_v(StatusBusy_c), '1', error, "busy");
                check_value(Got_v(StatusConditionHi_c downto StatusConditionLo_c), "0001", error, "live condition");
                axiRead(RegProgressLo_c, Got_v);
                check_value(Got_v, x"0000000F", error, "progress");
                PduLast <= '1';
                wait until rising_edge(Clk);
                PduLast <= '0';
                wait until rising_edge(Clk);
                PduLast <= '1';
                wait until rising_edge(Clk);
                PduLast <= '0';
                wait until rising_edge(Clk);
                wait for 1 ns;
                axiRead(RegCounts_c, Got_v);
                check_value(Got_v, x"00000002", error, "pdu count");
                Busy      <= '0';
                Done      <= '1';
                SeqNext   <= x"08";
                Checksum  <= x"181C2015";
                Condition <= "1111";
                wait until rising_edge(Clk);
                Done      <= '0';
                wait for 1 ns;
                check_value(Seq, x"07", error, "latched seq");
                check_value(FileSize, x"000000000000000F", error, "latched size");
                axiRead(RegSeqLo_c, Got_v);
                check_value(Got_v, x"00000008", error, "next seq");
                axiRead(RegLastSum_c, Got_v);
                check_value(Got_v, x"181C2015", error, "last checksum");
                axiRead(RegStatus_c, Got_v);
                check_value(Got_v(StatusLastHi_c downto StatusLastLo_c), "1111", error, "last condition");
                check_value(Got_v(StatusBusy_c), '0', error, "idle");
                axiWrite(RegSourceLo_c, x"00000004");
                axiRead(RegSourceLo_c, Got_v);
                check_value(Got_v, x"00000004", error, "source while idle");
                check_value(SourceId, x"01", error, "latched source");
                pulseStart;
                check_value(SourceId, x"04", error, "new source");
                check_value(DestId, x"05", error, "new dest");
                check_value(Seq, x"08", error, "new seq");
                check_value(FileSize, x"0000000000000063", error, "new size");
                check_value(Unbounded, '1', error, "unbounded");
                check_value(ChecksumType, "0000", error, "new type");
                check_value(DstName(7 downto 0), x"63", error, "new dest name");

            elsif run("test_segment") then
                axiRead(RegSegment_c, Got_v);
                check_value(Got_v, x"00000008", error, "power-on segment");
                axiWrite(RegSegment_c, x"00000003");
                axiRead(RegSegment_c, Got_v);
                check_value(Got_v, x"00000008", error, "segment 3 refused");
                axiWrite(RegSegment_c, x"0000FFF8");
                axiRead(RegSegment_c, Got_v);
                check_value(Got_v, x"00000008", error, "segment 65528 refused");
                axiRead(RegCounts_c, Got_v);
                check_value(Got_v, x"00020000", error, "two rejects");
                axiWrite(RegSegment_c, x"00000004");
                axiRead(RegSegment_c, Got_v);
                check_value(Got_v, x"00000004", error, "segment 4 stored");
                programSample;
                axiWrite(RegSegment_c, x"00000004");
                pulseStart;
                doReset;
                axiRead(RegSegment_c, Got_v);
                check_value(Got_v, x"00000004", error, "segment kept");
                axiRead(RegSeqLo_c, Got_v);
                check_value(Got_v, x"00000007", error, "seq kept");
                axiRead(RegSourceLo_c, Got_v);
                check_value(Got_v, x"00000001", error, "source kept");
                axiRead(RegDestLo_c, Got_v);
                check_value(Got_v, x"00000002", error, "dest kept");
                axiRead(RegSrcNameBase_c, Got_v);
                check_value(Got_v, x"00000061", error, "name kept");
                axiRead(RegSizeLo_c, Got_v);
                check_value(Got_v, x"00000000", error, "size cleared");
                axiRead(RegCfg_c, Got_v);
                check_value(Got_v, x"00000000", error, "config cleared");
                axiRead(RegCounts_c, Got_v);
                check_value(Got_v, x"00000000", error, "counts cleared");
                check_value(SegmentOctets, x"0004", error, "latched segment kept");
                check_value(FileSize, x"0000000000000000", error, "latched size cleared");
            end if;

        end loop;

        test_runner_cleanup(runner);

    end process;

end architecture;
