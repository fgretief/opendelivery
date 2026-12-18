---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- Independent Class 1 PDU model for the testbenches. It does not use odl_pkg. The octet values of
-- the worked example in docs/architecture.md are the oracle; this model is a second implementation.
--
-- Documentation: hdl/odl_pkg/docs/verification_plan.md

---------------------------------------------------------------------------------------------------
-- Libraries
---------------------------------------------------------------------------------------------------
library ieee;
    use ieee.std_logic_1164.all;
    use ieee.numeric_std.all;

---------------------------------------------------------------------------------------------------
-- Package Header
---------------------------------------------------------------------------------------------------
package odl_tb_pdu_pkg is

    type TbBytes_t is array (natural range <>) of integer range 0 to 255;

    -- Worked example: 15-octet file, segment size 8, one-octet entity IDs, sequence number 7
    function tbWorkedMetadata return TbBytes_t;
    function tbWorkedFileData0 return TbBytes_t;
    function tbWorkedFileData1 return TbBytes_t;
    function tbWorkedEof return TbBytes_t;

    -- Modular checksum of the 15 octets in CFDP annex F
    function tbAnnexFChecksum return integer;

    -- CRC-32C (Castagnoli, reflected, initial ones, result inverted) of data, without calling odl_pkg.
    function tbCrc32c (data : TbBytes_t) return unsigned;

end package;

---------------------------------------------------------------------------------------------------
-- Package Body
---------------------------------------------------------------------------------------------------
package body odl_tb_pdu_pkg is

    type Buf_t is record
        Data : TbBytes_t(0 to 63);
        Len  : natural;
    end record;

    procedure addByte (
        buf   : inout Buf_t;
        value : in    integer) is
    begin

        buf.Data(buf.Len) := value;
        buf.Len           := buf.Len + 1;

    end procedure;

    -- Most significant octet first
    procedure addBe (
        buf    : inout Buf_t;
        value  : in    integer;
        octets : in    natural) is
        variable Rest_v : integer;
        variable Dig_v  : TbBytes_t(0 to 7);
    begin

        Rest_v := value;

        for i in 0 to octets - 1 loop
            Dig_v(octets - 1 - i) := Rest_v mod 256;
            Rest_v                := Rest_v / 256;
        end loop;

        for i in 0 to octets - 1 loop
            addByte(buf, Dig_v(i));
        end loop;

    end procedure;

    procedure addHeader (
        buf      : inout Buf_t;
        fileData : in    boolean;
        fieldLen : in    natural) is
        variable Byte0_v : integer;
    begin
        -- Version 001, direction toward the receiver, unacknowledged, no CRC, small file
        Byte0_v := 32 + 4;

        if fileData then
            Byte0_v := Byte0_v + 16;
        end if;

        addByte(buf, Byte0_v);
        addBe(buf, fieldLen, 2);
        addByte(buf, 0); -- one-octet entity IDs, one-octet sequence number
        addByte(buf, 1); -- source entity
        addByte(buf, 7); -- sequence number
        addByte(buf, 2); -- destination entity

    end procedure;

    function take (buf : Buf_t) return TbBytes_t is
        variable Out_v : TbBytes_t(0 to buf.Len - 1);
    begin

        for i in Out_v'range loop
            Out_v(i) := buf.Data(i);
        end loop;

        return Out_v;

    end function;

    function tbAnnexFChecksum return integer is
        constant File_c : TbBytes_t(0 to 14) := (
            16#00#, 16#01#, 16#02#, 16#03#, 16#04#, 16#05#, 16#06#, 16#07#,
            16#08#, 16#09#, 16#0a#, 16#0b#, 16#0c#, 16#0d#, 16#0e#);
        variable Acc_v : unsigned(31 downto 0);
        variable Word_v : unsigned(31 downto 0);
    begin

        Acc_v := (others => '0');

        for w in 0 to 2 loop
            Word_v := to_unsigned(File_c(4 * w), 8) & to_unsigned(File_c(4 * w + 1), 8)
                    & to_unsigned(File_c(4 * w + 2), 8) & to_unsigned(File_c(4 * w + 3), 8);
            Acc_v  := Acc_v + Word_v;
        end loop;
        -- Last word is three octets, padded with a zero octet (CFDP 4.2.5 note 2)
        Word_v := to_unsigned(File_c(12), 8) & to_unsigned(File_c(13), 8)
                & to_unsigned(File_c(14), 8) & x"00";
        Acc_v  := Acc_v + Word_v;
        return to_integer(Acc_v);

    end function;

    function tbWorkedMetadata return TbBytes_t is
        variable Buf_v : Buf_t := (Data => (others => 0), Len => 0);
    begin

        addHeader(Buf_v, false, 10);
        addByte(Buf_v, 16#07#);
        addByte(Buf_v, 16#00#); -- closure not requested, modular checksum
        addBe(Buf_v, 15, 4);
        addByte(Buf_v, 1);
        addByte(Buf_v, character'pos('a'));
        addByte(Buf_v, 1);
        addByte(Buf_v, character'pos('b'));
        return take(Buf_v);

    end function;

    function tbWorkedFileData0 return TbBytes_t is
        variable Buf_v : Buf_t := (Data => (others => 0), Len => 0);
    begin

        addHeader(Buf_v, true, 12);
        addBe(Buf_v, 0, 4);

        for i in 0 to 7 loop
            addByte(Buf_v, i);
        end loop;

        return take(Buf_v);

    end function;

    function tbWorkedFileData1 return TbBytes_t is
        variable Buf_v : Buf_t := (Data => (others => 0), Len => 0);
    begin

        addHeader(Buf_v, true, 11);
        addBe(Buf_v, 8, 4);

        for i in 8 to 14 loop
            addByte(Buf_v, i);
        end loop;

        return take(Buf_v);

    end function;

    function tbWorkedEof return TbBytes_t is
        variable Buf_v : Buf_t := (Data => (others => 0), Len => 0);
    begin

        addHeader(Buf_v, false, 10);
        addByte(Buf_v, 16#04#);
        addByte(Buf_v, 16#00#); -- No error, spare zero
        addBe(Buf_v, tbAnnexFChecksum, 4);
        addBe(Buf_v, 15, 4);
        return take(Buf_v);

    end function;

    function tbCrc32c (data : TbBytes_t) return unsigned is
        constant Poly_c : unsigned(31 downto 0) := x"82F63B78";
        variable Crc_v  : unsigned(31 downto 0) := (others => '1');
    begin

        for i in data'range loop
            Crc_v := Crc_v xor to_unsigned(data(i), 32);

            for bit in 0 to 7 loop
                if Crc_v(0) = '1' then
                    Crc_v := ('0' & Crc_v(31 downto 1)) xor Poly_c;
                else
                    Crc_v := '0' & Crc_v(31 downto 1);
                end if;
            end loop;
        end loop;

        return not Crc_v;

    end function;

end package body;
