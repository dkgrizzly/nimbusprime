# SPDX-License-Identifier: GPL-3.0-or-later
# NimbusPrime — Tang Primer 20K Dock Smoke Test Timing Constraints

create_clock -name clk_27 -period 37.037 -waveform {0 18.518} [get_ports {clk_27}]

# VIDEO_MODE=2: 135.00 / 27.00 MHz
create_generated_clock -name clk_25 -source [get_ports {clk_27}] -multiply_by 2 -divide_by 3 [get_nets {u_clk_rst/clk_25}]
create_generated_clock -name clk_tmds_5x -source [get_ports {clk_27}] -multiply_by 5 -divide_by 1 [get_nets {u_clk_rst/clk_tmds_5x}]
create_generated_clock -name pix_clk -source [get_nets {u_clk_rst/clk_tmds_5x}] -divide_by 5 [get_nets {u_clk_rst/pix_clk}]

set_clock_groups -asynchronous -group [get_clocks {clk_27}] -group [get_clocks {clk_25}] -group [get_clocks {pix_clk clk_tmds_5x}]
set_false_path -from [get_regs {u_clk_rst/rst_pix_n*}] -to [get_clocks {clk_tmds_5x}]
