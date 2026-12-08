-- Copyright (c) 2026 Logic Magicians Software
--
-- lmsb is free software: you can redistribute it and/or modify it under
-- the terms of the GNU General Public License as published by the Free
-- Software Foundation, either version 3 of the License, or (at your option)
-- any later version.
--
-- lmsb is distributed in the hope that it will be useful, but WITHOUT ANY
-- WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
-- FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
-- details.
--
-- You should have received a copy of the GNU General Public License along
-- with lmsb.  If not, see <https://www.gnu.org/licenses/>.

-- A counter, its package and a test bench.
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

package util_pkg is
  type state_t is (idle, busy, done);
  type word_t is record
    data : std_logic_vector(7 downto 0);
    last : std_logic;
  end record;

  component counter
    generic (
      WIDTH : positive := 8
    );
    port (
      clk : in std_logic;
      q   : out unsigned(WIDTH - 1 downto 0)
    );
  end component;

  function max(a, b : integer) return integer;
  procedure tick(signal clk : out std_logic);
end package util_pkg;

package body util_pkg is
  function max(a, b : integer) return integer is
  begin
    if a > b then
      return a;
    end if;
    return b;
  end function;

  procedure tick(signal clk : out std_logic) is
  begin
    clk <= '1';
  end procedure;
end package body;

library ieee;
use ieee.std_logic_1164.all;

entity top is
  generic (
    WIDTH : positive := 8;
    FAST  : boolean := false
  );
  port (
    clk : in  std_logic;
    rst : in  std_logic;
    sel : in  std_logic_vector(1 downto 0);
    y   : out std_logic_vector(WIDTH - 1 downto 0)
  );
begin
  assert WIDTH > 0
    report "bad width"
    severity failure;
end entity top;

architecture rtl of top is
  signal count : unsigned(WIDTH - 1 downto 0);
  signal state : state_t;
  signal a, b  : std_logic;

  function next_state(s : state_t;
                      go : std_logic) return state_t is
    variable r : state_t;
  begin
    case s is
      when idle =>
        r := busy;
      when others =>
        r := idle;
    end case;
    return r;
  end function next_state;

  procedure clear(
    signal q : out std_logic
  ) is
  begin
    q <= '0';
  end procedure;

  component adder is
    port (a, b : in std_logic);
  end component adder;

  attribute keep : string;
  attribute keep of count : signal is "true";
begin
  y <= std_logic_vector(count) when sel = "00" else
    (others => '0') when sel = "01" else
    (others => '1');

  a <= b and
    rst;

  with sel select
    b <= '1' when "00",
    '0' when others;

  p_count : process (clk, rst)
    variable v : integer;
  begin
    if rst = '1' then
      count <= (others => '0');
    elsif rising_edge(clk) and
      state = busy and
      a = '1' then
      count <= count + 1;
    elsif a = '1'
      or b = '1'
    then
      count <= count - 1;
    else
      null;
    end if;
  end process p_count;

  process
  begin
    while count < 10
      and rst = '0' loop
      wait for 10 ns;
    end loop;
    for i in 0 to 3 loop
      exit when a = '1';
    end loop;
    wait;
  end process;

  u_add : entity work.adder(rtl)
    generic map (
      WIDTH => WIDTH
    )
    port map (
      a => a,
      b => b
    );

  u_cnt : counter
    port map (clk => clk, q => open);

  u_cfg : configuration work.add_cfg
    port map (a => a, b => b);

  g_fast : if FAST generate
    a <= clk;
  elsif WIDTH > 4 generate
    a <= rst;
  else generate
    a <= '0';
  end generate g_fast;

  g_sel : case WIDTH generate
    when 1 =>
      b <= a;
    when others =>
      b <= rst;
  end generate;

  g_bits : for i in 0 to WIDTH - 1 generate
    signal t : std_logic;
    function inv(x : std_logic) return std_logic is
    begin
      return not x;
    end function;
  begin
    t <= inv(clk);

    p : process (t)
    begin
      y(i) <= t;
    end process;
  end generate;

  g_one : if WIDTH = 1 generate
  begin
    b <= a;
  end generate;

  checks : block is
    signal seen : boolean;
  begin
    seen <= true;
  end block checks;

  report_it : process (state) is
    function name return string is
    begin
      return "x";
    end function;
  begin
    assert state /= done report "done" &
      " now" severity note;
  end process;
end architecture rtl;

configuration cfg of top is
  for rtl
    for u_add : adder
      use entity work.adder(fast);
    end for;
    for g_bits
      for all : counter
        use entity work.counter(rtl)
          generic map (WIDTH => 4);
      end for;
    end for;
  end for;
end configuration cfg;

context project_ctx is
  library ieee;
  use ieee.std_logic_1164.all;
end context;

architecture sim of tb is
  for all : adder use entity work.adder(rtl);
  type counter_t is protected
    procedure bump;
  end protected counter_t;
  type counter_t is protected body
    variable n : integer := 0;
    procedure bump is
    begin
      n := n + 1;
    end procedure;
  end protected body;
begin
  dut : entity work.top;
end architecture;
