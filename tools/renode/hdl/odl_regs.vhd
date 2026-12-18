---------------------------------------------------------------------------------------------------
-- Copyright (c) 2026 by Francois Retief
-- Authors: Francois Retief
---------------------------------------------------------------------------------------------------

---------------------------------------------------------------------------------------------------
-- Description
---------------------------------------------------------------------------------------------------
-- AXI4-Lite register block for the Renode co-simulation. It answers the two
-- words the bare-metal example uses, at the same offsets as odl_mib: ID at 0x000
-- reads 0x0D110001, and SCRATCH at 0x048 stores a write. The low 12 bits of the
-- address select the word, so the block answers both an offset and the full
-- sysbus address 0x40000000.
--
-- Documentation: docs/renode.md

---------------------------------------------------------------------------------------------------
-- Libraries
---------------------------------------------------------------------------------------------------
library ieee;
    use ieee.std_logic_1164.all;
    use ieee.numeric_std.all;

---------------------------------------------------------------------------------------------------
-- Entity
---------------------------------------------------------------------------------------------------
entity odl_regs is
    port (
        Clk_Clk         : in    std_logic;
        Clk_Reset       : in    std_logic;
        S_Axi_AwAddr    : in    std_logic_vector(31 downto 0);
        S_Axi_AwValid   : in    std_logic;
        S_Axi_AwReady   : out   std_logic;
        S_Axi_WData     : in    std_logic_vector(31 downto 0);
        S_Axi_WStrb     : in    std_logic_vector(3 downto 0);
        S_Axi_WValid    : in    std_logic;
        S_Axi_WReady    : out   std_logic;
        S_Axi_BResp     : out   std_logic_vector(1 downto 0);
        S_Axi_BValid    : out   std_logic;
        S_Axi_BReady    : in    std_logic;
        S_Axi_ArAddr    : in    std_logic_vector(31 downto 0);
        S_Axi_ArValid   : in    std_logic;
        S_Axi_ArReady   : out   std_logic;
        S_Axi_RData     : out   std_logic_vector(31 downto 0);
        S_Axi_RResp     : out   std_logic_vector(1 downto 0);
        S_Axi_RValid    : out   std_logic;
        S_Axi_RReady    : in    std_logic
    );
end entity odl_regs;

---------------------------------------------------------------------------------------------------
-- Architecture
---------------------------------------------------------------------------------------------------
architecture rtl of odl_regs is

    -- hdl/odl_mib/regs/odl_regs.yml, RegMapId and SCRATCH.
    constant Version_c    : std_logic_vector(31 downto 0) := x"0D110001";
    constant ScratchAddr_c : unsigned(9 downto 0) := to_unsigned(16#48# / 4, 10);

    type TwoProcess_r is record
        Scratch : std_logic_vector(31 downto 0);
        AwReady : std_logic;
        WReady  : std_logic;
        BValid  : std_logic;
        ArReady : std_logic;
        RValid  : std_logic;
        RData   : std_logic_vector(31 downto 0);
    end record;

    constant Reset_c : TwoProcess_r := (
        Scratch => (others => '0'),
        AwReady => '0',
        WReady  => '0',
        BValid  => '0',
        ArReady => '0',
        RValid  => '0',
        RData   => (others => '0')
    );

    signal r      : TwoProcess_r;
    signal r_next : TwoProcess_r;

begin

    S_Axi_AwReady <= r.AwReady;
    S_Axi_WReady  <= r.WReady;
    S_Axi_BValid  <= r.BValid;
    S_Axi_BResp   <= "00";
    S_Axi_ArReady <= r.ArReady;
    S_Axi_RValid  <= r.RValid;
    S_Axi_RData   <= r.RData;
    S_Axi_RResp   <= "00";

    p_comb : process (r, S_Axi_AwAddr, S_Axi_AwValid, S_Axi_WData, S_Axi_WStrb,
                      S_Axi_WValid, S_Axi_BReady, S_Axi_ArAddr, S_Axi_ArValid,
                      S_Axi_RReady)
        variable v    : TwoProcess_r;
        variable word : unsigned(9 downto 0);
        variable i    : integer;
    begin
        v := r;
        v.AwReady := '0';
        v.WReady := '0';
        v.ArReady := '0';

        if r.BValid = '1' and S_Axi_BReady = '1' then
            v.BValid := '0';
        end if;
        if r.RValid = '1' and S_Axi_RReady = '1' then
            v.RValid := '0';
        end if;

        -- ID at byte 0x000, SCRATCH at byte 0x048. Same offsets as odl_regs_pkg.
        if S_Axi_ArValid = '1' and r.RValid = '0' then
            v.ArReady := '1';
            v.RValid := '1';
            word := unsigned(S_Axi_ArAddr(11 downto 2));
            if word = 0 then
                v.RData := Version_c;
            elsif word = ScratchAddr_c then
                v.RData := r.Scratch;
            else
                v.RData := (others => '0');
            end if;
        end if;

        if S_Axi_AwValid = '1' and S_Axi_WValid = '1' and r.BValid = '0' then
            v.AwReady := '1';
            v.WReady := '1';
            v.BValid := '1';
            word := unsigned(S_Axi_AwAddr(11 downto 2));
            if word = ScratchAddr_c then
                for i in 0 to 3 loop
                    if S_Axi_WStrb(i) = '1' then
                        v.Scratch(8 * i + 7 downto 8 * i) :=
                            S_Axi_WData(8 * i + 7 downto 8 * i);
                    end if;
                end loop;
            end if;
        end if;

        r_next <= v;
    end process;

    p_seq : process (Clk_Clk)
    begin
        if rising_edge(Clk_Clk) then
            if Clk_Reset = '1' then
                r <= Reset_c;
            else
                r <= r_next;
            end if;
        end if;
    end process;

end architecture rtl;
