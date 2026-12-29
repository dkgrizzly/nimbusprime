// SPDX-License-Identifier: GPL-3.0-or-later
// NimbusPrime — Verilator Full-SoC Simulation Top (Stage-1 boot + DDR3-XIP + USB Unifying + MicroSD + RMII + Nimbus PC-186)

`timescale 1ns / 1ps

module nimbusprime_sim_top (
    input  wire         clk_25,
    input  wire         rst_n,
    input  wire         pix_clk,
    input  wire         eth_ref_clk,
    input  wire         ulpi_clk,

    input  wire         btn_user_n,
    output wire [5:0]   led_n,
    output wire         uart_tx,
    input  wire         uart_rx,

    // Onboard W25Q32 SPI Flash
    output wire         spi_cs_n,
    output wire         spi_clk,
    output wire         spi_mosi,
    input  wire         spi_miso,

    // Core MicroSD SPI
    output wire         sd_cs_n,
    output wire         sd_clk,
    output wire         sd_mosi,
    input  wire         sd_miso,
    input  wire         sd_cd_n,

    // RTL8201F RMII Ethernet
    output wire         eth_mdc,
    input  wire         eth_crs_dv,
    input  wire [1:0]   eth_rxd,
    output wire         eth_txen,
    output wire [1:0]   eth_txd,
    input  wire         sim_mdio_i,
    output wire         sim_mdio_o,
    output wire         sim_mdio_oe,

    // USB3317 ULPI PHY
    input  wire         ulpi_dir,
    input  wire         ulpi_nxt,
    output wire         ulpi_stp,
    input  wire [7:0]   sim_ulpi_data_i,
    output wire [7:0]   sim_ulpi_data_o,
    output wire         sim_ulpi_data_oe,

    // QuickDDR3 Native 128-bit Burst Port (128 MB)
    input  wire         ddr_init_done,
    output wire         ddr_req_valid,
    input  wire         ddr_req_ready,
    output wire         ddr_req_we,
    output wire [22:0]  ddr_req_addr,
    output wire [127:0] ddr_req_wdata,
    output wire [15:0]  ddr_req_wstrb,
    input  wire         ddr_rd_valid,
    output wire         ddr_rd_ready,
    input  wire [127:0] ddr_rd_data,

    // PT8211 Audio & Video Telemetry
    output wire         hp_bck,
    output wire         hp_ws,
    output wire         hp_din,
    output wire         pa_en,
    output wire         vid_hsync,
    output wire         vid_vsync,
    output wire         vid_de,
    output wire [7:0]   vid_r,
    output wire [7:0]   vid_g,
    output wire [7:0]   vid_b,

    // Nimbus CPU Debug Telemetry
    output wire [15:0]  dbg_cs,
    output wire [15:0]  dbg_ip,
    output wire         dbg_halt,
    output wire         dbg_cpu_hold_rst
);

    wire        eth_mdio_u;
    wire [7:0]  ulpi_data_u;
    wire [3:0]  ddr_psda_unused_u;
    wire        ddr_sw_rst_unused_u;

    nimbusprime_soc #(
        .BOOT_HEX       ("build/boot.hex"),
        .BOOT_ADDR_BITS (9),
        .ENABLE_FPU     (1),
        .SIM_FAST_CHIRP (1)
    ) u_soc (
        .clk_25           (clk_25),
        .rst_n            (rst_n),
        .pix_clk          (pix_clk),
        .rst_pix_n        (rst_n),
        .pll_locked       (1'b1),
        .ddr_init_done    (ddr_init_done),
        .ddr_calib_err    (1'b0),
        .ddr_calib_info   (32'h3333_4242),
        .btn_user_n       (btn_user_n),
        .led_n            (led_n),
        .uart_tx          (uart_tx),
        .uart_rx          (uart_rx),
        .spi_cs_n         (spi_cs_n),
        .spi_clk          (spi_clk),
        .spi_mosi         (spi_mosi),
        .spi_miso         (spi_miso),
        .sd_cs_n          (sd_cs_n),
        .sd_clk           (sd_clk),
        .sd_mosi          (sd_mosi),
        .sd_miso          (sd_miso),
        .sd_cd_n          (sd_cd_n),
        .vid_hsync        (vid_hsync),
        .vid_vsync        (vid_vsync),
        .vid_de           (vid_de),
        .vid_r            (vid_r),
        .vid_g            (vid_g),
        .vid_b            (vid_b),
        .hp_bck           (hp_bck),
        .hp_ws            (hp_ws),
        .hp_din           (hp_din),
        .pa_en            (pa_en),
        .eth_mdio         (eth_mdio_u),
        .eth_mdc          (eth_mdc),
        .eth_ref_clk      (eth_ref_clk),
        .eth_crs_dv       (eth_crs_dv),
        .eth_rxd          (eth_rxd),
        .eth_txen         (eth_txen),
        .eth_txd          (eth_txd),
        .ulpi_clk         (ulpi_clk),
        .ulpi_dir         (ulpi_dir),
        .ulpi_nxt         (ulpi_nxt),
        .ulpi_stp         (ulpi_stp),
        .ulpi_data        (ulpi_data_u),
        .ddr_req_valid    (ddr_req_valid),
        .ddr_req_ready    (ddr_req_ready),
        .ddr_req_we       (ddr_req_we),
        .ddr_req_addr     (ddr_req_addr),
        .ddr_req_wdata    (ddr_req_wdata),
        .ddr_req_wstrb    (ddr_req_wstrb),
        .ddr_rd_valid     (ddr_rd_valid),
        .ddr_rd_ready     (ddr_rd_ready),
        .ddr_rd_data      (ddr_rd_data),
        .ddr_psda         (ddr_psda_unused_u),
        .ddr_sw_rst       (ddr_sw_rst_unused_u),
        .dbg_cs           (dbg_cs),
        .dbg_ip           (dbg_ip),
        .dbg_halt         (dbg_halt),
        .dbg_cpu_hold_rst (dbg_cpu_hold_rst),
        .sim_mdio_i       (sim_mdio_i),
        .sim_mdio_o       (sim_mdio_o),
        .sim_mdio_oe      (sim_mdio_oe),
        .sim_ulpi_data_i  (sim_ulpi_data_i),
        .sim_ulpi_data_o  (sim_ulpi_data_o),
        .sim_ulpi_data_oe (sim_ulpi_data_oe)
    );

endmodule
