---------------------------------------------------------------------------------------------------
-- SPDX-License-Identifier: Apache-2.0 WITH SHL-2.1
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- PDU CRC. When Crc_g is false the beat passes through. When Crc_g is true the two-octet
-- Telecommand CRC is appended. olo_base_crc computes the word. The header length already
-- counts the two octets.
--
-- Documentation: hdl/odl_crc/docs/specification.md

---------------------------------------------------------------------------------------------------
-- Libraries
---------------------------------------------------------------------------------------------------
library ieee;
    use ieee.std_logic_1164.all;
    use ieee.numeric_std.all;

library olo;

library work;
    use work.odl_pkg.all;

---------------------------------------------------------------------------------------------------
-- Entity
---------------------------------------------------------------------------------------------------
entity odl_crc is
    generic (
        DataOctets_g : positive;
        Crc_g        : boolean
    );
    port (
        Clk         : in    std_logic;
        Rst         : in    std_logic;
        S_Pdu_Data  : in    std_logic_vector(8 * DataOctets_g - 1 downto 0);
        S_Pdu_Keep  : in    std_logic_vector(DataOctets_g - 1 downto 0);
        S_Pdu_Valid : in    std_logic;
        S_Pdu_Ready : out   std_logic;
        S_Pdu_Last  : in    std_logic;
        S_Pdu_User  : in    std_logic_vector(PduUserWidth_c - 1 downto 0);
        M_Pdu_Data  : out   std_logic_vector(8 * DataOctets_g - 1 downto 0);
        M_Pdu_Keep  : out   std_logic_vector(DataOctets_g - 1 downto 0);
        M_Pdu_Valid : out   std_logic;
        M_Pdu_Ready : in    std_logic;
        M_Pdu_Last  : out   std_logic;
        M_Pdu_User  : out   std_logic_vector(PduUserWidth_c - 1 downto 0)
    );
end entity;

---------------------------------------------------------------------------------------------------
-- Architecture
---------------------------------------------------------------------------------------------------
architecture rtl of odl_crc is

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

    assert DataOctets_g = 1 or DataOctets_g = 2 or DataOctets_g = 4 or DataOctets_g = 8
        report "odl_crc: DataOctets_g must be 1, 2, 4 or 8"
        severity failure;

    gen_wire : if not Crc_g generate

        M_Pdu_Data  <= S_Pdu_Data;
        M_Pdu_Keep  <= S_Pdu_Keep;
        M_Pdu_Valid <= S_Pdu_Valid;
        S_Pdu_Ready <= M_Pdu_Ready;
        M_Pdu_Last  <= S_Pdu_Last;
        M_Pdu_User  <= S_Pdu_User;

    end generate;

    gen_crc : if Crc_g generate

        type Phase_t is (PhData, PhCrc);

        type TwoProcess_r is record
            Phase    : Phase_t;
            OutValid : std_logic;
            OutData  : std_logic_vector(8 * DataOctets_g - 1 downto 0);
            OutKeep  : std_logic_vector(DataOctets_g - 1 downto 0);
            OutUser  : std_logic_vector(PduUserWidth_c - 1 downto 0);
            OutLast  : std_logic;
            CrcWord  : std_logic_vector(15 downto 0);
            HaveCrc  : std_logic;
            CrcAt    : natural range 0 to 2;
        end record;

        constant Reset_c : TwoProcess_r := (
            Phase    => PhData,
            OutValid => '0',
            OutData  => (others => '0'),
            OutKeep  => (others => '0'),
            OutUser  => (others => '0'),
            OutLast  => '0',
            CrcWord  => (others => '0'),
            HaveCrc  => '0',
            CrcAt    => 0
        );

        signal r           : TwoProcess_r := Reset_c;
        signal r_next      : TwoProcess_r;
        signal CrcInValid  : std_logic;
        signal CrcOutWord  : std_logic_vector(15 downto 0);
        signal CrcOutValid : std_logic;

    begin

        M_Pdu_Data  <= r.OutData;
        M_Pdu_Keep  <= r.OutKeep;
        M_Pdu_Valid <= r.OutValid;
        M_Pdu_Last  <= r.OutLast;
        M_Pdu_User  <= r.OutUser;

        p_comb : process (r, M_Pdu_Ready, S_Pdu_Data, S_Pdu_Keep, S_Pdu_Valid, S_Pdu_Last, S_Pdu_User,
                          CrcOutValid, CrcOutWord) is
            variable v      : TwoProcess_r;
            variable Take_v : boolean;
            variable At_v   : natural range 0 to 2;
        begin

            v := r;

            if r.OutValid = '1' and M_Pdu_Ready = '1' then
                v.OutValid := '0';
            end if;

            if CrcOutValid = '1' then
                v.CrcWord := CrcOutWord;
                v.HaveCrc := '1';
            end if;

            Take_v := r.Phase = PhData and (r.OutValid = '0' or M_Pdu_Ready = '1');

            if r.Phase = PhData then
                if S_Pdu_Valid = '1' and Take_v then
                    v.OutData  := S_Pdu_Data;
                    v.OutKeep  := S_Pdu_Keep;
                    v.OutUser  := S_Pdu_User;
                    v.OutLast  := '0';
                    v.OutValid := '1';

                    if S_Pdu_Last = '1' then
                        v.Phase   := PhCrc;
                        v.CrcAt   := 0;
                        v.HaveCrc := '0';
                    end if;
                end if;
            elsif v.OutValid = '0' and v.HaveCrc = '1' then
                At_v      := r.CrcAt;
                v.OutData := (others => '0');
                v.OutKeep := (others => '0');

                for lane in 0 to DataOctets_g - 1 loop
                    if At_v < 2 then
                        v.OutKeep(lane) := '1';

                        if At_v = 0 then
                            v.OutData(8 * lane + 7 downto 8 * lane) := v.CrcWord(15 downto 8);
                        else
                            v.OutData(8 * lane + 7 downto 8 * lane) := v.CrcWord(7 downto 0);
                        end if;

                        At_v := At_v + 1;
                    end if;
                end loop;

                v.OutUser  := r.OutUser;
                v.OutValid := '1';

                if At_v = 2 then
                    v.OutLast := '1';
                    v.Phase   := PhData;
                    v.HaveCrc := '0';
                    v.CrcAt   := 0;
                else
                    v.OutLast := '0';
                    v.CrcAt   := At_v;
                end if;
            end if;

            r_next <= v;

            if Take_v then
                S_Pdu_Ready <= '1';
                CrcInValid  <= S_Pdu_Valid;
            else
                S_Pdu_Ready <= '0';
                CrcInValid  <= '0';
            end if;

        end process;

        p_seq : process (Clk) is
        begin

            if rising_edge(Clk) then
                if Rst = '0' and S_Pdu_Valid = '1' and S_Pdu_Ready = '1' then
                    assert keepOk(S_Pdu_Keep)
                        report "odl_crc: S_Pdu_Keep must be contiguous from lane 0"
                        severity failure;

                    if S_Pdu_Last = '0' then
                        assert S_Pdu_Keep = (S_Pdu_Keep'range => '1')
                            report "odl_crc: a short beat is only legal as the last beat"
                            severity failure;
                    end if;
                end if;

                r <= r_next;

                if Rst = '1' then
                    r <= Reset_c;
                end if;
            end if;

        end process;

        i_crc : entity olo.olo_base_crc
            generic map (
                DataWidth_g     => 8 * DataOctets_g,
                Polynomial_g    => x"1021",
                InitialValue_g  => x"FFFF",
                BitOrder_g      => "MSB_FIRST",
                ByteOrder_g     => "LSB_FIRST",
                BitflipOutput_g => false,
                XorOutput_g     => x"0000"
            )
            port map (
                Clk       => Clk,
                Rst       => Rst,
                In_Data   => S_Pdu_Data,
                In_Valid  => CrcInValid,
                In_Last   => S_Pdu_Last,
                In_First  => '0',
                In_Be     => S_Pdu_Keep,
                Out_Crc   => CrcOutWord,
                Out_Valid => CrcOutValid,
                Out_Ready => '1'
            );

    end generate;

end architecture;
