---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- Testbench of odl_pkg. Expected PDUs are the octets of the worked example in the architecture,
-- and the checksum words of CFDP annex F. The model in tb/odl_tb_pdu_pkg.vhd is a second
-- implementation and is checked against the same octets.
--
-- Documentation: hdl/odl_pkg/docs/verification_plan.md

---------------------------------------------------------------------------------------------------
-- Libraries
---------------------------------------------------------------------------------------------------
library ieee;
    use ieee.std_logic_1164.all;
    use ieee.numeric_std.all;

library vunit_lib;
    context vunit_lib.vunit_context;

library work;
    use work.odl_pkg.all;
    use work.odl_tb_pdu_pkg.all;

---------------------------------------------------------------------------------------------------
-- Entity
---------------------------------------------------------------------------------------------------
entity odl_pkg_tb is
    generic (
        runner_cfg : string
    );
end entity;

---------------------------------------------------------------------------------------------------
-- Architecture
---------------------------------------------------------------------------------------------------
architecture sim of odl_pkg_tb is

    constant Src_c  : unsigned(7 downto 0) := x"01";
    constant Dst_c  : unsigned(7 downto 0) := x"02";
    constant Seq_c  : unsigned(7 downto 0) := x"07";
    constant NameA_c : OctetVec_t(0 to 0) := (0 => x"61");
    constant NameB_c : OctetVec_t(0 to 0) := (0 => x"62");

    -- Architecture section 2, copied as the oracle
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

    constant File_c : OctetVec_t(0 to 14) := (
        x"00", x"01", x"02", x"03", x"04", x"05", x"06", x"07",
        x"08", x"09", x"0a", x"0b", x"0c", x"0d", x"0e");

    procedure checkOctets (
        got : OctetVec_t;
        exp : integer_vector;
        msg : string) is
    begin

        check_equal(got'length, exp'length, msg & " length");

        for i in 0 to got'length - 1 loop
            check_equal(to_integer(unsigned(got(got'left + i))), exp(exp'left + i),
                        msg & " octet " & integer'image(i));
        end loop;

    end procedure;

    procedure checkModel (
        got : TbBytes_t;
        exp : integer_vector;
        msg : string) is
    begin

        check_equal(got'length, exp'length, msg & " model length");

        for i in 0 to got'length - 1 loop
            check_equal(got(got'left + i), exp(exp'left + i), msg & " model octet " & integer'image(i));
        end loop;

    end procedure;

begin

    test_runner_watchdog(runner, 1 ms);

    p_main : process is
        variable Meta_v  : OctetVec_t(0 to 9);
        variable Data0_v : OctetVec_t(0 to 11);
        variable Data1_v : OctetVec_t(0 to 10);
        variable Eof_v    : OctetVec_t(0 to 9);
        variable Quiet_v  : OctetVec_t(0 to 9);
        variable Large_v  : OctetVec_t(0 to 16);
        variable Sum_v    : Checksum_t;
        variable Hdr_v    : OctetVec_t(0 to 27);
    begin

        test_runner_setup(runner, runner_cfg);

        while test_suite loop

            if run("test_worked_example") then
                Meta_v  := buildMetadata(ChecksumModular_c, '0', to_unsigned(15, 32), NameA_c, NameB_c);
                Data0_v := buildFileData('0', to_unsigned(0, 32), File_c(0 to 7));
                Data1_v := buildFileData('0', to_unsigned(8, 32), File_c(8 to 14));
                Eof_v   := buildEof(ConditionNoError_c, modularChecksum(File_c), '0', to_unsigned(15, 32), 1, Src_c);

                checkOctets(buildPdu(PduFileDirective_c, '0', '0', 1, 1, Src_c, Seq_c, Dst_c, Meta_v),
                            OracleMeta_c, "metadata");
                checkOctets(buildPdu(PduFileData_c, '0', '0', 1, 1, Src_c, Seq_c, Dst_c, Data0_v),
                            OracleData0_c, "file data 0");
                checkOctets(buildPdu(PduFileData_c, '0', '0', 1, 1, Src_c, Seq_c, Dst_c, Data1_v),
                            OracleData1_c, "file data 1");
                checkOctets(buildPdu(PduFileDirective_c, '0', '0', 1, 1, Src_c, Seq_c, Dst_c, Eof_v),
                            OracleEof_c, "eof");

                checkModel(tbWorkedMetadata, OracleMeta_c, "metadata");
                checkModel(tbWorkedFileData0, OracleData0_c, "file data 0");
                checkModel(tbWorkedFileData1, OracleData1_c, "file data 1");
                checkModel(tbWorkedEof, OracleEof_c, "eof");

            elsif run("test_checksum") then
                -- The four words of CFDP annex F, added in the testbench
                check_equal(16#00010203# + 16#04050607# + 16#08090a0b# + 16#0c0d0e00#, 16#181c2015#,
                            "annex F sum");
                check(modularChecksum(File_c) = x"181c2015", "package checksum");
                check_equal(tbAnnexFChecksum, 16#181c2015#, "model checksum");

                Sum_v := NullChecksum_c;
                Sum_v := checksumAdd(Sum_v, x"00010203");
                Sum_v := checksumAdd(Sum_v, x"04050607");
                Sum_v := checksumAdd(Sum_v, modularChecksum(File_c(8 to 14)));
                check(Sum_v = x"181c2015", "split segments");

                check(checksumAdd(x"ffffffff", x"00000001") = x"00000000", "carry discarded");
                check(modularChecksum((0 => x"ab")) = x"ab000000", "single octet pad");
                check(checksumAdd(x"ab000000", x"00000000") = x"ab000000", "pad word");

            elsif run("test_header") then
                check(headerByte0('0', '0', '1', '0', '0') = x"24", "directive byte");
                check(headerByte0('1', '0', '1', '0', '0') = x"34", "file data byte");
                check(headerByte0('0', '0', '1', '1', '1') = x"27", "crc and large file");
                check(headerByte0('0', '1', '0', '0', '0') = x"28", "direction and acknowledged mode");
                check_equal(to_integer(unsigned(lengthCode(1))), 0, "length code 1");
                check_equal(to_integer(unsigned(lengthCode(8))), 7, "length code 8");
                check(headerByte3(1, 4) = x"03", "entity 1, sequence 4");
                check(metadataFlags(ChecksumModular_c) = x"00", "modular flags");
                check(metadataFlags(ChecksumCrc32c_c) = x"02", "CRC-32C flags");
                check(metadataFlags(ChecksumNull_c) = x"0f", "null checksum flags");

                Hdr_v(0 to 11) := buildHeader(PduFileData_c, '1', '1', 65535, 2, 4,
                                              resize(x"01", 64), resize(x"7b", 32), resize(x"02", 16));
                check_equal(hdrDataFieldLength(Hdr_v(0 to 11)), 65535, "data field length");
                check_equal(hdrEntityIdOctets(Hdr_v(0 to 11)), 2, "entity width");
                check_equal(hdrSeqOctets(Hdr_v(0 to 11)), 4, "sequence width");
                check(hdrVersion(Hdr_v(0 to 11)) = Version_c, "version");
                check(hdrPduType(Hdr_v(0 to 11)) = PduFileData_c, "pdu type");
                check(hdrDirection(Hdr_v(0 to 11)) = DirectionToReceiver_c, "direction");
                check(hdrMode(Hdr_v(0 to 11)) = ModeUnacknowledged_c, "mode");
                check(hdrCrc(Hdr_v(0 to 11)) = '1', "crc flag");
                check(hdrLargeFile(Hdr_v(0 to 11)) = '1', "large file flag");
                check_equal(headerOctets(2, 4), 12, "header length");
                -- Source ID is two octets, sequence number four, destination two
                check(Hdr_v(4) = x"00" and Hdr_v(5) = x"01", "source id");
                check(Hdr_v(6) = x"00" and Hdr_v(7) = x"00" and Hdr_v(8) = x"00" and Hdr_v(9) = x"7b",
                      "sequence number");
                check(Hdr_v(10) = x"00" and Hdr_v(11) = x"02", "destination id");

            elsif run("test_segment") then
                check_equal(maxSegmentOctets('1', '1', 4), 65524, "large file with crc, 4-octet bus");
                check_equal(maxSegmentOctets('1', '1', 8), 65520, "large file with crc, 8-octet bus");
                check_equal(maxSegmentOctets('0', '0', 4), 65528, "small file, no crc");
                check(segmentAllowed(65524, 4, '1', '1'), "65524 accepted");
                check(not segmentAllowed(65525, 4, '1', '1'), "65525 rejected");
                check(not segmentAllowed(65528, 4, '1', '1'), "65528 does not fit with a large offset and crc");
                check(not segmentAllowed(4, 8, '0', '0'), "4 is not a multiple of an 8-octet bus");
                check(segmentAllowed(8, 8, '0', '0'), "8 accepted on an 8-octet bus");
                check(not segmentAllowed(0, 4, '0', '0'), "empty segment rejected");
                check(not dataWidthOk(3), "width 3 rejected");
                check(dataWidthOk(1) and dataWidthOk(2) and dataWidthOk(4) and dataWidthOk(8), "legal widths");
                check(DirectiveEof_c = x"04" and DirectiveMetadata_c = x"07" and DirectiveNak_c = x"08",
                      "directive codes");
                check(ConditionNoError_c = "0000" and ConditionCancel_c = "1111", "condition codes");

            elsif run("test_cancel") then
                checkOctets(buildPdu(PduFileDirective_c, '0', '0', 1, 1, Src_c, Seq_c, Dst_c,
                                     buildEof(ConditionCancel_c, NullChecksum_c, '0', to_unsigned(0, 32), 1, Src_c)),
                            OracleCancel_c, "eof cancel");
                -- No error omits the fault-location TLV: directive, condition, checksum, 32-bit size
                Quiet_v := buildEof(ConditionNoError_c, NullChecksum_c, '0', to_unsigned(0, 32), 1, Src_c);
                check(Quiet_v(1) = x"00", "no-error condition");
                -- Large-file cancel: 64-bit size, then the entity-id TLV
                Large_v := buildEof(ConditionCancel_c, NullChecksum_c, '1', to_unsigned(0, 64), 1, Src_c);
                check(Large_v(1) = x"f0", "large cancel condition");
                check(Large_v(14) = x"06" and Large_v(15) = x"01" and Large_v(16) = x"01", "fault tlv");

            end if;

        end loop;

        test_runner_cleanup(runner);

    end process;

end architecture;
