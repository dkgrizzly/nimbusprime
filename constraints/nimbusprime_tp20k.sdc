# SPDX-License-Identifier: GPL-3.0-or-later
# NimbusPrime — Production Tang Primer 20K Dock Timing Constraints (GW2A-LV18PG256C8/I7)

# Primary Crystal & External PHY Clocks
create_clock -name clk_27      -period 37.037 -waveform {0 18.518} [get_ports {clk_27}]
create_clock -name eth_ref_clk -period 20.000 -waveform {0 10.000} [get_ports {eth_ref_clk}]
create_clock -name ulpi_clk    -period 16.667 -waveform {0  8.333} [get_ports {ulpi_clk}]
create_generated_clock -name ulpi_clk_pll -source [get_ports {ulpi_clk}] -multiply_by 1 -divide_by 1 [get_nets {ulpi_clk_int}]

# SoC (18.000 MHz = 27 * 2 / 3) & HDMI Generated Clocks (tp20k_clock_reset, VIDEO_MODE=2: 135.00 / 27.00 MHz)
create_generated_clock -name clk_25      -source [get_ports {clk_27}] -multiply_by 2  -divide_by 3 [get_nets {u_clk_rst/clk_25}]
create_generated_clock -name clk_tmds_5x -source [get_ports {clk_27}] -multiply_by 5  -divide_by 1 [get_nets {u_clk_rst/clk_tmds_5x}]
create_generated_clock -name pix_clk     -source [get_nets {u_clk_rst/clk_tmds_5x}] -divide_by 5   [get_nets {u_clk_rst/pix_clk}]

# QuickDDR3 Generated Clocks (FREQ_MODE=1: 27 * 11 = 297.000 MHz CK, 74.250 MHz clk_x1 & pll_clk_div4)
create_generated_clock -name ddr_clk_x4    -source [get_ports {clk_27}] -multiply_by 11 -divide_by 1 [get_nets {u_qddr3/g_pll_gw2a.u_pll/pll_clk0}]
create_generated_clock -name ddr_clk_x4_90 -source [get_ports {clk_27}] -multiply_by 11 -divide_by 1 [get_nets {u_qddr3/g_pll_gw2a.u_pll/pll_clk90}]
create_generated_clock -name ddr_pll_div4  -source [get_ports {clk_27}] -multiply_by 11 -divide_by 4 [get_nets {u_qddr3/g_pll_gw2a.u_pll/pll_clk_div4}]
create_generated_clock -name ddr_clk_x1    -source [get_nets {u_qddr3/g_pll_gw2a.u_pll/pll_clk0}] -divide_by 4 [get_pins {u_qddr3/g_pll_gw2a.u_pll/u_clkdiv/CLKOUT}]

# Asynchronous Clock Domains (all CDC uses dual-FF synchronizers / Gray async FIFOs / toggle handshakes)
set_clock_groups -asynchronous -group [get_clocks {clk_27}] -group [get_clocks {clk_25}] -group [get_clocks {pix_clk clk_tmds_5x}] -group [get_clocks {eth_ref_clk}] -group [get_clocks {ulpi_clk ulpi_clk_pll}] -group [get_clocks {ddr_clk_x4 ddr_clk_x4_90 ddr_clk_x1 ddr_pll_div4}]

# False Paths on Synchronized Reset & POR Sequences
set_false_path -from [get_regs {u_clk_rst/rst_pix_n*}] -to [get_clocks {clk_tmds_5x}]
set_false_path -from [get_regs {u_qddr3/g_pll_gw2a.u_pll/phy_rst*}] -to [get_clocks {ddr_clk_x4 ddr_clk_x4_90 ddr_clk_x1}]
set_false_path -from [get_regs {u_qddr3/g_pll_gw2a.u_pll/hclk_stop*}] -to [get_regs {u_qddr3/g_pll_gw2a.u_pll/hclk_stop_sync*}]
set_false_path -from [get_regs {u_qddr3/g_pll_gw2a.u_pll/hclk_stop_sync*}]
set_multicycle_path -setup 4 -from [get_regs {u_qddr3/u_ddr3/g_phy_gw2a.u_phy/dq_calib_r*}] -to [get_clocks {ddr_clk_x4_90}]
set_multicycle_path -hold 3  -from [get_regs {u_qddr3/u_ddr3/g_phy_gw2a.u_phy/dq_calib_r*}] -to [get_clocks {ddr_clk_x4_90}]
