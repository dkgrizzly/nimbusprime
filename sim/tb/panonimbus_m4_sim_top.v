// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus Milestone 4 — Full-SoC Verilator Simulation Top
// Instantiates panonimbus_soc + ulpi_hs_hub_model + dual CH7301C DVI0/DVI1 transmitters.

`timescale 1ns / 1ps

module panonimbus_m4_sim_top #(
    parameter integer BOOT_ADDR_BITS = 15,
    parameter         CTRL_HEX       = "build/ctrl_fw.hex",
    parameter         USB_DISK_HEX   = "build/m4_usb_fat.hex"
) (
    input  wire        clk_50,
    input  wire        clk_25,
    input  wire        pix_clk,
    input  wire        audio_mclk,
    input  wire        ulpi_clk,
    input  wire        rst_n,

    // DDC2 KVM / Debug UART
    output wire        uart_txd,
    input  wire        uart_rxd,

    // SPI Flash pins (driven by C++ behavioral 16 MB M25P128 flash model)
    output wire        spi_cs_n,
    output wire        spi_clk,
    output wire        spi_mosi,
    input  wire        spi_miso,

    // Dual I2C monitor hooks
    input  wire        sim_aud_scl_i,
    output wire        sim_aud_scl_oe_n,
    input  wire        sim_aud_sda_i,
    output wire        sim_aud_sda_oe_n,
    input  wire        sim_enc_scl_i,
    output wire        sim_enc_scl_oe_n,
    input  wire        sim_enc_sda_i,
    output wire        sim_enc_sda_oe_n,

    // Ethernet MII/GMII hooks (used in M5)
    input  wire        eth_rxc,
    input  wire        eth_rxdv,
    input  wire [7:0]  eth_rxd,
    input  wire        eth_txc,
    output wire        eth_txen,
    output wire [7:0]  eth_txd,

    // DDR2 Controller Bus (connected to C++ 128 MB DDR2 model)
    input  wire        mem_init_done,
    output wire        mem_req,
    output wire        mem_we,
    output wire        mem_burst,
    output wire [24:0] mem_addr,
    output wire [31:0] mem_wdata,
    output wire [31:0] mem_wdata1,
    output wire [31:0] mem_wdata2,
    output wire [31:0] mem_wdata3,
    output wire [3:0]  mem_wstrb,
    output wire [3:0]  mem_wstrb1,
    output wire [3:0]  mem_wstrb2,
    output wire [3:0]  mem_wstrb3,
    input  wire [31:0] mem_rdata,
    input  wire        mem_rvalid,
    input  wire        mem_ready,

    // Video & Telemetry
    output wire        vid_hsync,
    output wire        vid_vsync,
    output wire        vid_de,
    output wire [7:0]  vid_r,
    output wire [7:0]  vid_g,
    output wire [7:0]  vid_b,
    output wire        eth_rst_n,
    output wire        uhub_rst_n,
    output wire        led_red,
    output wire        led_green,
    output wire        led_blue,
    output wire [15:0] dbg_nimbus_cs,
    output wire [15:0] dbg_nimbus_ip,
    output wire        dbg_nimbus_halt
);

    // G2 Critical Errata: eth_rst_n permanently HIGH
    assign eth_rst_n = 1'b1;

    wire       ulpi_dir, ulpi_nxt, ulpi_stp, ulpi_phy_rst_n;
    wire [7:0] ulpi_data_to_phy, ulpi_data_from_phy;
    wire       ulpi_data_oe;
    wire [7:0] ulpi_data_pad_u;

    ulpi_hs_hub_model #(
        .DISK_INIT_HEX (USB_DISK_HEX)
    ) u_usb_model (
        .ulpi_clk    (ulpi_clk),
        .rst_n       (ulpi_phy_rst_n),
        .ulpi_dir    (ulpi_dir),
        .ulpi_nxt    (ulpi_nxt),
        .ulpi_stp    (ulpi_stp),
        .ulpi_data_i (ulpi_data_to_phy),
        .ulpi_data_o (ulpi_data_from_phy)
    );

    wire        audio_scl_u, audio_sda_u, enc_scl_u, enc_sda_u, eth_mdio_u;
    wire        eth_mdc_u, eth_txer_u, eth_gtx_u;
    wire        audio_bclk_u, audio_daclrc_u, audio_dacdat_u, audio_adclrc_u;
    wire [2:0]  dram_rd_tap_u;
    wire        vid_sel_dyn_u;
    wire        sim_mdio_o_u, sim_mdio_oe_u;

    panonimbus_soc #(
        .SYS_ID_VAL     (32'h504E_0201),
        .CLK_MHZ        (50),
        .SUPPORT_GMII   (1),
        .BOOT_ADDR_BITS (BOOT_ADDR_BITS),
        .MEM_ADDR_W     (27),
        .SIM_FAST_CHIRP (1),
        .CTRL_HEX       (CTRL_HEX)
    ) u_soc (
        .clk_50           (clk_50),
        .clk_25           (clk_25),
        .rst_n            (rst_n),
        .button           (1'b1),
        .led_red          (led_red),
        .led_green        (led_green),
        .led_blue         (led_blue),
        .uhub_rst_n       (uhub_rst_n),
        .uart_txd         (uart_txd),
        .uart_rxd         (uart_rxd),
        .spi_cs_n         (spi_cs_n),
        .spi_clk          (spi_clk),
        .spi_mosi         (spi_mosi),
        .spi_miso         (spi_miso),
        .audio_scl        (audio_scl_u),
        .audio_sda        (audio_sda_u),
        .enc_scl          (enc_scl_u),
        .enc_sda          (enc_sda_u),
        .audio_mclk       (audio_mclk),
        .audio_rst_n      (rst_n),
        .audio_bclk       (audio_bclk_u),
        .audio_daclrc     (audio_daclrc_u),
        .audio_dacdat     (audio_dacdat_u),
        .audio_adclrc     (audio_adclrc_u),
        .ulpi_clk         (ulpi_clk),
        .ulpi_dir         (ulpi_dir),
        .ulpi_nxt         (ulpi_nxt),
        .ulpi_stp         (ulpi_stp),
        .ulpi_data        (ulpi_data_pad_u),
        .ulpi_phy_rst_n   (ulpi_phy_rst_n),
        .eth_mdio         (eth_mdio_u),
        .eth_mdc          (eth_mdc_u),
        .eth_rxd          (eth_rxd[3:0]),
        .eth_rxd_hi       (eth_rxd[7:4]),
        .eth_rxdv         (eth_rxdv),
        .eth_rxc          (eth_rxc),
        .eth_rxer         (1'b0),
        .eth_txer         (eth_txer_u),
        .eth_txc          (eth_txc),
        .eth_txen         (eth_txen),
        .eth_txd          (eth_txd[3:0]),
        .eth_txd_hi       (eth_txd[7:4]),
        .eth_gtx_clk_in   (clk_50),
        .eth_gtx_clk_out  (eth_gtx_u),
        .eth_col          (1'b0),
        .eth_crs          (1'b0),
        .eth_int_n        (1'b1),
        .eth_link         (1'b1),
        .mem_init_done    (mem_init_done),
        .mem_req          (mem_req),
        .mem_we           (mem_we),
        .mem_burst        (mem_burst),
        .mem_addr         (mem_addr),
        .mem_wdata        (mem_wdata),
        .mem_wdata1       (mem_wdata1),
        .mem_wdata2       (mem_wdata2),
        .mem_wdata3       (mem_wdata3),
        .mem_wstrb        (mem_wstrb),
        .mem_wstrb1       (mem_wstrb1),
        .mem_wstrb2       (mem_wstrb2),
        .mem_wstrb3       (mem_wstrb3),
        .mem_rdata        (mem_rdata),
        .mem_rvalid       (mem_rvalid),
        .mem_ready        (mem_ready),
        .dram_rd_tap      (dram_rd_tap_u),
        .pix_clk          (pix_clk),
        .pix_rst_n        (rst_n),
        .vid_hsync        (vid_hsync),
        .vid_vsync        (vid_vsync),
        .vid_de           (vid_de),
        .vid_r            (vid_r),
        .vid_g            (vid_g),
        .vid_b            (vid_b),
        .vid_sel_dyn      (vid_sel_dyn_u),
        .dbg_nimbus_cs    (dbg_nimbus_cs),
        .dbg_nimbus_ip    (dbg_nimbus_ip),
        .dbg_nimbus_halt  (dbg_nimbus_halt),
        .sim_mdio_i       (1'b1),
        .sim_mdio_o       (sim_mdio_o_u),
        .sim_mdio_oe      (sim_mdio_oe_u),
        .sim_aud_scl_i    (sim_aud_scl_i),
        .sim_aud_scl_oe_n (sim_aud_scl_oe_n),
        .sim_aud_sda_i    (sim_aud_sda_i),
        .sim_aud_sda_oe_n (sim_aud_sda_oe_n),
        .sim_enc_scl_i    (sim_enc_scl_i),
        .sim_enc_scl_oe_n (sim_enc_scl_oe_n),
        .sim_enc_sda_i    (sim_enc_sda_i),
        .sim_enc_sda_oe_n (sim_enc_sda_oe_n),
        .sim_ulpi_data_i  (ulpi_data_from_phy),
        .sim_ulpi_data_o  (ulpi_data_to_phy),
        .sim_ulpi_data_oe (ulpi_data_oe)
    );

endmodule
