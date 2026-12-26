// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus — Panologic G2 Rev B (XC6SLX150-2) & Rev C (XC6SLX100-3) Board Top-Level
// 50 MHz Hazard3 Control Plane + 25 MHz RM Nimbus PC-186 + 128 MB Dual-Bank DDR2
// + 1280x1024@60 (108 MHz) Dual CH7301C DVI-I/VGA + WM8750BL I2S Audio
// + USB3300/USB2514 USB 2.0 Host + Marvell 88E1119R GMII/MII (eth_rst_n held HIGH).

`timescale 1ns / 1ps

module panonimbus_g2_top #(
    parameter integer IS_G2C         = 0,   // 0 = G2 Rev B (XC6SLX150), 1 = G2 Rev C (XC6SLX100)
    parameter integer DDR2_CLK_MHZ   = 100, // 100 or 50
    parameter integer SIM_FAST_INIT  = 0,
    parameter integer BOOT_ADDR_BITS = 15,  // 15 = 128 KB TCM, 14 = 64 KB TCM
    parameter         CTRL_HEX       = "build/ctrl_fw.hex"
) (
    input  wire        osc_clk,      // 125 MHz CLK125 from 88E1119R (Y13)
    input  wire        button,       // Active-low (H12)
    output wire        led_red,      // Active-high (E12)
    output wire        led_green,    // Active-high (F13)
    output wire        led_blue,     // Active-high (H13)

    // DDC2 Debug / KVM UART on DVI1 DDC2 pins (AB19 TX / AA21 RX)
    output wire        uart_txd,
    input  wire        uart_rxd,

    // SPI Flash (16 MB M25P128 G2B / 8 MB M25P64 G2C)
    output wire        spi_cs_n,
    output wire        spi_clk,
    output wire        spi_mosi,
    input  wire        spi_miso,

    // Marvell 88E1119R Gigabit GMII/MII + MDIO (eth_rst_n held HIGH!)
    output wire        eth_rst_n,
    input  wire        eth_int_n,
    output wire        eth_mdc,
    inout  wire        eth_mdio,
    output wire        eth_gtx_clk,
    input  wire        eth_txc,
    output wire        eth_txen,
    output wire        eth_txer,
    output wire [7:0]  eth_txd,
    input  wire        eth_rxc,
    input  wire        eth_rxdv,
    input  wire        eth_rxer,
    input  wire [7:0]  eth_rxd,
    input  wire        eth_col,
    input  wire        eth_crs,

    // Dual-Bank DDR2A (Bank 3)
    output wire        ddr2a_ck_p,
    output wire        ddr2a_ck_n,
    output wire        ddr2a_cke,
    output wire        ddr2a_odt,
    output wire        ddr2a_ras_n,
    output wire        ddr2a_cas_n,
    output wire        ddr2a_we_n,
    output wire [2:0]  ddr2a_ba,
    output wire [12:0] ddr2a_a,
    output wire [1:0]  ddr2a_dm,
    inout  wire [15:0] ddr2a_dq,
    inout  wire [1:0]  ddr2a_dqs_p,
    inout  wire [1:0]  ddr2a_dqs_n,

    // Dual-Bank DDR2B (Bank 1)
    output wire        ddr2b_ck_p,
    output wire        ddr2b_ck_n,
    output wire        ddr2b_cke,
    output wire        ddr2b_odt,
    output wire        ddr2b_ras_n,
    output wire        ddr2b_cas_n,
    output wire        ddr2b_we_n,
    output wire [2:0]  ddr2b_ba,
    output wire [12:0] ddr2b_a,
    output wire [1:0]  ddr2b_dm,
    inout  wire [15:0] ddr2b_dq,
    inout  wire [1:0]  ddr2b_dqs_p,
    inout  wire [1:0]  ddr2b_dqs_n,

    // Chrontel CH7301C Common I2C & Primary DVI0 (DVI-I + VGA) + Mirrored DVI1
    inout  wire        enc_scl,
    inout  wire        enc_sda,
    output wire [11:0] dvi0_data,
    output wire        dvi0_clk_p,
    output wire        dvi0_clk_n,
    output wire        dvi0_hsync,
    output wire        dvi0_vsync,
    output wire        dvi0_de,
    output wire        dvi0_reset_n,
    output wire [11:0] dvi1_data,
    output wire        dvi1_clk_p,
    output wire        dvi1_hsync,
    output wire        dvi1_vsync,
    output wire        dvi1_de,
    output wire        dvi1_reset_n,

    // Wolfson WM8750BL I2C & Philips I2S Audio
    inout  wire        audio_scl,
    inout  wire        audio_sda,
    output wire        audio_bclk,
    output wire        audio_adclrc,
    input  wire        audio_adcdat,
    output wire        audio_daclrc,
    output wire        audio_dacdat,
    output wire        audio_mclk,

    // SMSC USB3300 ULPI PHY & SMSC USB2514 4-Port Hub
    input  wire        ulpi_clk,
    input  wire        ulpi_dir,
    input  wire        ulpi_nxt,
    output wire        ulpi_stp,
    inout  wire [7:0]  ulpi_data,
    output wire        usb_reset,
    output wire        uhub_reset_n,
    output wire        uhub_clkin
);

    // CRITICAL G2 ERRATA:
    //   1) Hold 88E1119R hardware reset HIGH so Y13 CLK125 never drops.
    //   2) Hold USB3300 Pin 9 active-HIGH reset LOW so 60 MHz ulpi_clk runs.
    assign eth_rst_n = 1'b1;
    assign usb_reset = 1'b0;

    wire clk_125, clk_100, clk_100_90, clk_50, clk_25, clk_25_90, clk_24;
    wire pll_locked, usb_pll_locked, rst_n;

    g2_clock_reset u_g2_clk (
        .osc_125_in     (osc_clk),
        .ext_rst_n      (1'b1),
        .clk_125        (clk_125),
        .clk_100        (clk_100),
        .clk_100_90     (clk_100_90),
        .clk_50         (clk_50),
        .clk_25         (clk_25),
        .clk_25_90      (clk_25_90),
        .clk_24         (clk_24),
        .pll_locked     (pll_locked),
        .usb_pll_locked (usb_pll_locked),
        .rst_n          (rst_n)
    );

    // Exact 108.000 MHz Pixel Clock for 1280x1024@60 (DCM_CLKGEN M=54, D=25)
    wire vid_sel_dyn, vid_prog_busy_u, vid_clk_locked_u;
    wire pix_clk, pix_clk_90;

    g2_video_clkgen u_g2_vid_clk (
        .clk_50     (clk_50),
        .rst_n      (rst_n),
        .clk_25     (clk_25),
        .clk_25_90  (clk_25_90),
        .sel_dyn    (vid_sel_dyn),
        .prog_req   (1'b0),
        .prog_m     (8'd54),
        .prog_d     (8'd25),
        .prog_busy  (vid_prog_busy_u),
        .locked     (vid_clk_locked_u),
        .pix_clk    (pix_clk),
        .pix_clk_90 (pix_clk_90)
    );

    // 12.288 MHz Audio MCLK for WM8750BL (48 kHz I2S)
    wire audio_mclk_bufg, aud_clk_locked_u;
    g2_audio_clkgen u_g2_aud_clk (
        .clk_25          (clk_25),
        .rst_n           (rst_n),
        .mclk_sel_44k1   (1'b0),
        .audio_mclk_bufg (audio_mclk_bufg),
        .locked          (aud_clk_locked_u)
    );

    wire [2:0] dram_rd_tap;

`ifdef SIMULATION
    assign uhub_clkin   = clk_24;
    assign audio_mclk   = audio_mclk_bufg;
    wire   ulpi_clk_60g = ulpi_clk;
    wire   clk_100_rd   = dram_rd_tap[2] ? clk_100_90 : clk_100;
`else
    ODDR2 #(.DDR_ALIGNMENT("NONE"), .INIT(1'b0), .SRTYPE("SYNC")) u_oddr_uhub (
        .Q(uhub_clkin), .C0(clk_24), .C1(~clk_24), .CE(1'b1), .D0(1'b1), .D1(1'b0), .R(1'b0), .S(1'b0)
    );
    ODDR2 #(.DDR_ALIGNMENT("NONE"), .INIT(1'b0), .SRTYPE("SYNC")) u_oddr_mclk (
        .Q(audio_mclk), .C0(audio_mclk_bufg), .C1(~audio_mclk_bufg), .CE(1'b1), .D0(1'b1), .D1(1'b0), .R(1'b0), .S(1'b0)
    );

    // Hold ULPI DCM in reset until USB2514/USB3300 60 MHz clock stabilizes (~2 ms)
    reg [16:0] ulpi_pll_hold = 17'd0;
    always @(posedge clk_50) begin
        if (!usb_pll_locked)
            ulpi_pll_hold <= 17'd0;
        else if (ulpi_pll_hold != 17'd100000)
            ulpi_pll_hold <= ulpi_pll_hold + 17'd1;
    end
    wire ulpi_pll_rst = (ulpi_pll_hold != 17'd100000);

    wire ulpi_clk_ibuf, ulpi_clk0_raw, ulpi_clk_60g, ulpi_dcm_locked_u;
    IBUFG u_ibufg_ulpi (.I(ulpi_clk), .O(ulpi_clk_ibuf));
    DCM_SP #(
        .CLKIN_DIVIDE_BY_2     ("FALSE"),
        .CLKIN_PERIOD          (16.666),
        .CLK_FEEDBACK          ("1X"),
        .CLKOUT_PHASE_SHIFT    ("FIXED"),
        .DESKEW_ADJUST         ("SYSTEM_SYNCHRONOUS"),
        .DLL_FREQUENCY_MODE    ("LOW"),
        .DUTY_CYCLE_CORRECTION ("TRUE"),
        .PHASE_SHIFT           (8),
        .STARTUP_WAIT          ("FALSE")
    ) u_dcm_ulpi (
        .CLKIN    (ulpi_clk_ibuf),
        .CLKFB    (ulpi_clk_60g),
        .RST      (ulpi_pll_rst),
        .PSCLK    (1'b0), .PSEN(1'b0), .PSINCDEC(1'b0), .DSSEN(1'b0),
        .CLK0     (ulpi_clk0_raw),
        .CLK90    (), .CLK180 (), .CLK270 (),
        .CLK2X    (), .CLK2X180 (), .CLKDV (),
        .CLKFX    (), .CLKFX180 (),
        .LOCKED   (ulpi_dcm_locked_u),
        .STATUS   (), .PSDONE ()
    );
    BUFG u_bufg_ulpi (.I(ulpi_clk0_raw), .O(ulpi_clk_60g));

    // Spartan-6 IOB PINFEED: shared DQ IDDR2/ODDR2 use matching 90-deg capture clock
    wire clk_100_rd = clk_100_90;
`endif

    // Dual-Bank 128 MB DDR2 Controller
    wire        mem_init_done, mem_req, mem_we, mem_burst, mem_rvalid, mem_ready;
    wire [26:2] mem_addr;
    wire [31:0] mem_wdata, mem_wdata1, mem_wdata2, mem_wdata3, mem_rdata, mem_rdata_hi_u;
    wire [3:0]  mem_wstrb, mem_wstrb1, mem_wstrb2, mem_wstrb3;
    wire        mem_rvalid_wide_u;

    ddr2_ctrl #(
        .SIM_FAST_INIT (SIM_FAST_INIT),
        .MEM_ADDR_W    (27),
        .DDR2_CLK_MHZ  (DDR2_CLK_MHZ)
    ) u_ddr2 (
        .clk_50          (clk_50),
        .clk_100         (clk_100),
        .clk_100_90      (clk_100_90),
        .clk_100_rd      (clk_100_rd),
        .rst_n           (rst_n),
        .rd_tap          (dram_rd_tap),
        .mem_init_done   (mem_init_done),
        .mem_req         (mem_req),
        .mem_we          (mem_we),
        .mem_burst       (mem_burst),
        .mem_stream      (2'd0),
        .mem_addr        (mem_addr),
        .mem_wdata       (mem_wdata),
        .mem_wdata1      (mem_wdata1),
        .mem_wdata2      (mem_wdata2),
        .mem_wdata3      (mem_wdata3),
        .mem_wstrb       (mem_wstrb),
        .mem_wstrb1      (mem_wstrb1),
        .mem_wstrb2      (mem_wstrb2),
        .mem_wstrb3      (mem_wstrb3),
        .mem_rdata       (mem_rdata),
        .mem_rdata_hi    (mem_rdata_hi_u),
        .mem_rvalid      (mem_rvalid),
        .mem_rvalid_wide (mem_rvalid_wide_u),
        .mem_ready       (mem_ready),
        .ddr2a_ck_p      (ddr2a_ck_p),  .ddr2a_ck_n  (ddr2a_ck_n),
        .ddr2a_cke       (ddr2a_cke),   .ddr2a_odt   (ddr2a_odt),
        .ddr2a_ras_n     (ddr2a_ras_n), .ddr2a_cas_n (ddr2a_cas_n),
        .ddr2a_we_n      (ddr2a_we_n),  .ddr2a_ba    (ddr2a_ba),
        .ddr2a_a         (ddr2a_a),     .ddr2a_dm    (ddr2a_dm),
        .ddr2a_dq        (ddr2a_dq),    .ddr2a_dqs_p (ddr2a_dqs_p), .ddr2a_dqs_n (ddr2a_dqs_n),
        .ddr2b_ck_p      (ddr2b_ck_p),  .ddr2b_ck_n  (ddr2b_ck_n),
        .ddr2b_cke       (ddr2b_cke),   .ddr2b_odt   (ddr2b_odt),
        .ddr2b_ras_n     (ddr2b_ras_n), .ddr2b_cas_n (ddr2b_cas_n),
        .ddr2b_we_n      (ddr2b_we_n),  .ddr2b_ba    (ddr2b_ba),
        .ddr2b_a         (ddr2b_a),     .ddr2b_dm    (ddr2b_dm),
        .ddr2b_dq        (ddr2b_dq),    .ddr2b_dqs_p (ddr2b_dqs_p), .ddr2b_dqs_n (ddr2b_dqs_n)
    );

    wire        vid_hsync, vid_vsync, vid_de;
    wire [7:0]  vid_r, vid_g, vid_b;
    wire        ulpi_phy_rst_n_u;
    wire [15:0] dbg_cs_u, dbg_ip_u;
    wire        dbg_halt_u;

    localparam [31:0] G2_SYS_ID = (IS_G2C != 0) ? 32'h504E_0202 : 32'h504E_0201;

    panonimbus_soc #(
        .SYS_ID_VAL     (G2_SYS_ID),
        .CLK_MHZ        (50),
        .SUPPORT_GMII   (1),
        .BOOT_ADDR_BITS (BOOT_ADDR_BITS),
        .MEM_ADDR_W     (27),
        .SIM_FAST_CHIRP (0),
        .CTRL_HEX       (CTRL_HEX)
    ) u_soc (
        .clk_50          (clk_50),
        .clk_25          (clk_25),
        .rst_n           (rst_n),
        .button          (button),
        .led_red         (led_red),
        .led_green       (led_green),
        .led_blue        (led_blue),
        .uhub_rst_n      (uhub_reset_n),
        .uart_txd        (uart_txd),
        .uart_rxd        (uart_rxd),
        .spi_cs_n        (spi_cs_n),
        .spi_clk         (spi_clk),
        .spi_mosi        (spi_mosi),
        .spi_miso        (spi_miso),
        .audio_scl       (audio_scl),
        .audio_sda       (audio_sda),
        .enc_scl         (enc_scl),
        .enc_sda         (enc_sda),
        .audio_mclk      (audio_mclk_bufg),
        .audio_rst_n     (rst_n),
        .audio_bclk      (audio_bclk),
        .audio_daclrc    (audio_daclrc),
        .audio_dacdat    (audio_dacdat),
        .audio_adclrc    (audio_adclrc),
        .ulpi_clk        (ulpi_clk_60g),
        .ulpi_dir        (ulpi_dir),
        .ulpi_nxt        (ulpi_nxt),
        .ulpi_stp        (ulpi_stp),
        .ulpi_data       (ulpi_data),
        .ulpi_phy_rst_n  (ulpi_phy_rst_n_u),
        .eth_mdio        (eth_mdio),
        .eth_mdc         (eth_mdc),
        .eth_rxd         (eth_rxd[3:0]),
        .eth_rxd_hi      (eth_rxd[7:4]),
        .eth_rxdv        (eth_rxdv),
        .eth_rxc         (eth_rxc),
        .eth_rxer        (eth_rxer),
        .eth_txer        (eth_txer),
        .eth_txc         (eth_txc),
        .eth_txen        (eth_txen),
        .eth_txd         (eth_txd[3:0]),
        .eth_txd_hi      (eth_txd[7:4]),
        .eth_gtx_clk_in  (clk_125),
        .eth_gtx_clk_out (eth_gtx_clk),
        .eth_col         (eth_col),
        .eth_crs         (eth_crs),
        .eth_int_n       (eth_int_n),
        .eth_link        (1'b1),
        .mem_init_done   (mem_init_done),
        .mem_req         (mem_req),
        .mem_we          (mem_we),
        .mem_burst       (mem_burst),
        .mem_addr        (mem_addr),
        .mem_wdata       (mem_wdata),
        .mem_wdata1      (mem_wdata1),
        .mem_wdata2      (mem_wdata2),
        .mem_wdata3      (mem_wdata3),
        .mem_wstrb       (mem_wstrb),
        .mem_wstrb1      (mem_wstrb1),
        .mem_wstrb2      (mem_wstrb2),
        .mem_wstrb3      (mem_wstrb3),
        .mem_rdata       (mem_rdata),
        .mem_rvalid      (mem_rvalid),
        .mem_ready       (mem_ready),
        .dram_rd_tap     (dram_rd_tap),
        .pix_clk         (pix_clk),
        .pix_rst_n       (rst_n),
        .vid_hsync       (vid_hsync),
        .vid_vsync       (vid_vsync),
        .vid_de          (vid_de),
        .vid_r           (vid_r),
        .vid_g           (vid_g),
        .vid_b           (vid_b),
        .vid_sel_dyn     (vid_sel_dyn),
        .dbg_nimbus_cs   (dbg_cs_u),
        .dbg_nimbus_ip   (dbg_ip_u),
        .dbg_nimbus_halt (dbg_halt_u)
    );

    // Primary CH7301C DVI0 (DVI-I + Analog VGA) + Mirrored CH7301C DVI1
    dvi_ch7301_tx #(.HAS_CLK_N(1)) u_dvi0 (
        .pix_clk     (pix_clk),
        .pix_clk_90  (pix_clk_90),
        .rst_n       (rst_n),
        .hsync_in    (vid_hsync),
        .vsync_in    (vid_vsync),
        .de_in       (vid_de),
        .r_in        (vid_r),
        .g_in        (vid_g),
        .b_in        (vid_b),
        .dvi_hsync   (dvi0_hsync),
        .dvi_vsync   (dvi0_vsync),
        .dvi_de      (dvi0_de),
        .dvi_clk_p   (dvi0_clk_p),
        .dvi_clk_n   (dvi0_clk_n),
        .dvi_data    (dvi0_data),
        .dvi_reset_n (dvi0_reset_n)
    );

    wire dvi1_clk_n_u;
    dvi_ch7301_tx #(.HAS_CLK_N(0)) u_dvi1 (
        .pix_clk     (pix_clk),
        .pix_clk_90  (pix_clk_90),
        .rst_n       (rst_n),
        .hsync_in    (vid_hsync),
        .vsync_in    (vid_vsync),
        .de_in       (vid_de),
        .r_in        (vid_r),
        .g_in        (vid_g),
        .b_in        (vid_b),
        .dvi_hsync   (dvi1_hsync),
        .dvi_vsync   (dvi1_vsync),
        .dvi_de      (dvi1_de),
        .dvi_clk_p   (dvi1_clk_p),
        .dvi_clk_n   (dvi1_clk_n_u),
        .dvi_data    (dvi1_data),
        .dvi_reset_n (dvi1_reset_n)
    );

endmodule
