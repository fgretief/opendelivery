---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- File checksum of one Class 1 transaction. The segment stream is observed and is not stalled.
-- Type 0 is the modular sum, type 2 is CRC-32C, and type 15 is zero.
--
-- Documentation: hdl/odl_checksum/docs/specification.md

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
entity odl_checksum is
    generic (
        DataOctets_g : positive
    );
    port (
        Clk           : in    std_logic;
        Rst           : in    std_logic;
        Start         : in    std_logic;
        ChecksumType  : in    std_logic_vector(3 downto 0);
        S_Seg_Data    : in    std_logic_vector(8 * DataOctets_g - 1 downto 0);
        S_Seg_Keep    : in    std_logic_vector(DataOctets_g - 1 downto 0);
        S_Seg_Valid   : in    std_logic;
        S_Seg_Ready   : out   std_logic;
        S_Seg_Last     : in    std_logic;
        S_Seg_FileLast : in    std_logic;
        Checksum      : out   std_logic_vector(31 downto 0);
        ChecksumValid : out   std_logic
    );
end entity;

---------------------------------------------------------------------------------------------------
-- Architecture
---------------------------------------------------------------------------------------------------
architecture rtl of odl_checksum is

    -- Reflected Castagnoli polynomial (RFC 4960 appendix B).
    constant Crc32cPoly_c : std_logic_vector(31 downto 0) := x"82F63B78";

    type TwoProcess_r is record
        Acc   : std_logic_vector(31 downto 0);
        Word  : std_logic_vector(31 downto 0);
        Fill  : natural range 0 to 3;
        Kind  : std_logic_vector(3 downto 0);
        Valid : std_logic;
    end record;

    constant Reset_c : TwoProcess_r := (
        Acc   => (others => '0'),
        Word  => (others => '0'),
        Fill  => 0,
        Kind  => ChecksumModular_c,
        Valid => '0'
    );

    signal r      : TwoProcess_r;
    signal r_next : TwoProcess_r;

    function crc32cByte (
        crc  : std_logic_vector(31 downto 0);
        data : std_logic_vector(7 downto 0)) return std_logic_vector is
        variable Crc_v : unsigned(31 downto 0);
    begin

        -- The octet is the low 8 bits. The reflected algorithm shifts that end out first.
        Crc_v := unsigned(crc) xor (x"000000" & unsigned(data));

        for bit in 0 to 7 loop
            if Crc_v(0) = '1' then
                Crc_v := ('0' & Crc_v(31 downto 1)) xor unsigned(Crc32cPoly_c);
            else
                Crc_v := '0' & Crc_v(31 downto 1);
            end if;
        end loop;

        return std_logic_vector(Crc_v);

    end function;

    -- Ones from lane 0, then zeros. An all-zero keep is a beat with no octets.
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

begin

    assert dataWidthOk(DataOctets_g)
        report "odl_checksum: DataOctets_g must be 1, 2, 4 or 8"
        severity failure;

    S_Seg_Ready   <= '1';
    ChecksumValid <= r.Valid;
    Checksum      <= not r.Acc when r.Kind = ChecksumCrc32c_c else r.Acc;

    p_comb : process (r, Start, ChecksumType, S_Seg_Data, S_Seg_Keep, S_Seg_Valid, S_Seg_Last, S_Seg_FileLast) is
        variable v      : TwoProcess_r;
        variable Fill_v : natural range 0 to 4;
        variable Octet_v : std_logic_vector(7 downto 0);
    begin

        v       := r;
        v.Valid := '0';

        if Start = '1' then
            v.Word := (others => '0');
            v.Fill := 0;
            v.Kind := ChecksumType;
            if ChecksumType = ChecksumCrc32c_c then
                v.Acc := (others => '1');
            else
                v.Acc := (others => '0');
            end if;
        end if;

        if S_Seg_Valid = '1' then
            assert keepOk(S_Seg_Keep)
                report "odl_checksum: S_Seg_Keep must be contiguous from lane 0"
                severity failure;

            Fill_v := v.Fill;

            for lane in 0 to DataOctets_g - 1 loop
                if S_Seg_Keep(lane) = '1' then
                    Octet_v := S_Seg_Data(8 * lane + 7 downto 8 * lane);

                    if v.Kind = ChecksumModular_c then
                        for slot in 0 to 3 loop
                            if slot = Fill_v then
                                v.Word(31 - 8 * slot downto 24 - 8 * slot) := Octet_v;
                            end if;
                        end loop;
                        Fill_v := Fill_v + 1;
                        if Fill_v = 4 then
                            v.Acc  := std_logic_vector(unsigned(v.Acc) + unsigned(v.Word));
                            v.Word := (others => '0');
                            Fill_v := 0;
                        end if;
                    elsif v.Kind = ChecksumCrc32c_c then
                        v.Acc := crc32cByte(v.Acc, Octet_v);
                    end if;
                end if;
            end loop;

            v.Fill := Fill_v;

            if S_Seg_Last = '1' then
                -- CFDP 4.2.5 note 2: pad the final word only. A segment that continues the file is a
                -- multiple of 4 octets, so Fill is already 0.
                if v.Kind = ChecksumModular_c and S_Seg_FileLast = '1' and v.Fill /= 0 then
                    v.Acc  := std_logic_vector(unsigned(v.Acc) + unsigned(v.Word));
                    v.Word := (others => '0');
                    v.Fill := 0;
                end if;
                v.Valid := '1';
            end if;
        end if;

        r_next <= v;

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
