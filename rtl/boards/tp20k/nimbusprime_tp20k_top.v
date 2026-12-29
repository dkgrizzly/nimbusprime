// SPDX-License-Identifier: GPL-3.0-or-later
// NimbusPrime — Production Sipeed Tang Primer 20K Dock Top Level (GW2A-LV18PG256C8/I7)

`timescale 1ns / 1ps

module nimbusprime_tp20k_top (
    input  wire        clk_27,
    input  wire [4:0]  btn_n,
    output wire [5:0]  led_n,
    output wire        uart_tx,
    input  wire        uart_rx,

    // Onboard 4 MB W25Q32 SPI Flash + Core Board MicroSD Slot
    output wire        spi_cs_n,
    output wire        spi_clk,
    output wire        spi_mosi,
    input  wire        spi_miso,
    output wire        sd_cs_n,
    output wire        sd_clk,
    output wire        sd_mosi,
    input  wire        sd_miso,
    output wire        sd_dat1,
    output wire        sd_dat2,
    input  wire        sd_cd_n,

    // Dock HDMI (TMDS via OSER10 + TLVDS_OBUF)
    output wire        tmds_clk_p,
    output wire        tmds_clk_n,
    output wire [2:0]  tmds_d_p,
    output wire [2:0]  tmds_d_n,

    // Dock PT8211 Audio DAC + LPA4809 Power Amp
    output wire        hp_bck,
    output wire        hp_ws,
    output wire        hp_din,
    output wire        pa_en,

    // Shared PHY Reset (RTL8201F + USB3317)
    output wire        phy_rst_n,

    // Dock RTL8201F 10/100 RMII Ethernet
    input  wire        eth_ref_clk,
    input  wire        eth_crs_dv,
    input  wire [1:0]  eth_rxd,
    output wire        eth_txen,
    output wire [1:0]  eth_txd,
    output wire        eth_mdc,
    inout  wire        eth_mdio,

    // Dock USB3317 ULPI High-Speed PHY
    input  wire        ulpi_clk,
    input  wire        ulpi_dir,
    input  wire        ulpi_nxt,
    output wire        ulpi_stp,
    inout  wire [7:0]  ulpi_data,

    // Core Board 128 MB DDR3 SDRAM
    output wire        ddr_ck_p,
    output wire        ddr_ck_n,
    output wire        ddr_reset_n,
    output wire        ddr_cke,
    output wire        ddr_cs_n,
    output wire        ddr_ras_n,
    output wire        ddr_cas_n,
    output wire        ddr_we_n,
    output wire        ddr_odt,
    output wire [2:0]  ddr_ba,
    output wire [13:0] ddr_addr,
    output wire [1:0]  ddr_dm,
    inout  wire [15:0] ddr_dq,
    inout  wire [1:0]  ddr_dqs_p,
    inout  wire [1:0]  ddr_dqs_n
);

`ifdef VIDEO_MODE_640X512
    localparam integer VIDEO_MODE_CFG = 2;
`elsif VIDEO_MODE_720P
    localparam integer VIDEO_MODE_CFG = 1;
`else
    localparam integer VIDEO_MODE_CFG = 0;
`endif

`ifdef DISABLE_FPU
    localparam integer FPU_EN_CFG = 0;
`else
    localparam integer FPU_EN_CFG = 1;
`endif

    // SD SPI mode high pull-up tie-offs and 128 MB DDR3 unused A13 tie-off
    assign sd_dat1      = 1'b1;
    assign sd_dat2      = 1'b1;
    assign ddr_addr[13] = 1'b0;

    // btn_n[0] = S0 hard reset; btn_n[4:1] = S1..S4 active-low OSD/user triggers
    wire btn_user_n = &btn_n[4:1];

    wire clk_150_u, clk_25, pix_clk, clk_tmds_5x;
    wire pll_locked, rst_n, rst_pix_n, rst_hdmi_n;

    tp20k_clock_reset #(
        .VIDEO_MODE (VIDEO_MODE_CFG)
    ) u_clk_rst (
        .clk_27      (clk_27),
        .btn_rst_n   (btn_n[0]),
        .clk_150     (clk_150_u),
        .clk_25      (clk_25),
        .pix_clk     (pix_clk),
        .clk_tmds_5x (clk_tmds_5x),
        .pll_locked  (pll_locked),
        .rst_soc_n   (rst_n),
        .rst_pix_n   (rst_pix_n),
        .rst_hdmi_n  (rst_hdmi_n),
        .phy_rst_n   (phy_rst_n)
    );

    // QuickDDR3 (GW2A-18C, 128 MB, ASYNC_CLK=0 + lightweight ddr3_toggle_cdc bridge)
    wire         ddr_clk_u, ddr_rst_u, ddr_pll_lock_u;
    wire [3:0]   ddr_psda_u;
    wire         ddr_sw_rst_u;
    wire         ddr_init_done, ddr_calib_err;
    wire         qddr_init_done, qddr_calib_err;
    wire [31:0]  ddr_calib_info_u;
    wire         ddr_req_valid, ddr_req_ready, ddr_req_we;
    wire [22:0]  ddr_req_addr;
    wire [127:0] ddr_req_wdata, ddr_rd_data;
    wire [15:0]  ddr_req_wstrb;
    wire         ddr_rd_valid, ddr_rd_ready;
    wire         qddr_req_valid, qddr_req_ready, qddr_req_we;
    wire [22:0]  qddr_req_addr;
    wire [127:0] qddr_req_wdata, qddr_rd_data;
    wire [15:0]  qddr_req_wstrb;
    wire         qddr_rd_valid;

    ddr3_toggle_cdc #(
        .ADDR_W (23),
        .DATA_W (128),
        .STRB_W (16)
    ) u_ddr3_cdc (
        .usr_clk       (clk_25),
        .usr_rst_n     (rst_n && !ddr_sw_rst_u),
        .usr_init_done (ddr_init_done),
        .usr_calib_err (ddr_calib_err),
        .usr_req_valid (ddr_req_valid),
        .usr_req_ready (ddr_req_ready),
        .usr_req_we    (ddr_req_we),
        .usr_req_addr  (ddr_req_addr),
        .usr_req_wdata (ddr_req_wdata),
        .usr_req_wstrb (ddr_req_wstrb),
        .usr_rd_valid  (ddr_rd_valid),
        .usr_rd_ready  (ddr_rd_ready),
        .usr_rd_data   (ddr_rd_data),
        .ddr_clk       (ddr_clk_u),
        .ddr_rst       (ddr_rst_u),
        .ddr_init_done (qddr_init_done),
        .ddr_calib_err (qddr_calib_err),
        .ddr_req_valid (qddr_req_valid),
        .ddr_req_ready (qddr_req_ready),
        .ddr_req_we    (qddr_req_we),
        .ddr_req_addr  (qddr_req_addr),
        .ddr_req_wdata (qddr_req_wdata),
        .ddr_req_wstrb (qddr_req_wstrb),
        .ddr_rd_valid  (qddr_rd_valid),
        .ddr_rd_data   (qddr_rd_data)
    );

    quickddr3 #(
        .PHY_FAMILY ("GW2A"),
        .DEVICE     ("GW2A-18C"),
        .FREQ_MODE  (1),
        .LOOKAHEAD  (0),
        .ASYNC_CLK  (0),
        .ROW_BITS   (13),
        .COL_BITS   (10),
        .BA_BITS    (3),
        .LANES      (2),
        .TAG_BITS   (4),
        .ADDR_MAP   ("RBC"),
        .DENSITY_GB (1),
        .SIM_FAST   (0)
    ) u_qddr3 (
        .clkin       (clk_27),
        .rst_n       (btn_n[0] && !ddr_sw_rst_u),
        .psda_in     (ddr_psda_u),
        .clk_out     (ddr_clk_u),
        .rst_out     (ddr_rst_u),
        .pll_lock    (ddr_pll_lock_u),
        .usr_clk     (1'b0),
        .usr_rst     (1'b0),
        .init_done   (qddr_init_done),
        .calib_err   (qddr_calib_err),
        .calib_info  (ddr_calib_info_u),
        .req_valid   (qddr_req_valid),
        .req_ready   (qddr_req_ready),
        .req_we      (qddr_req_we),
        .req_addr    (qddr_req_addr),
        .req_wdata   (qddr_req_wdata),
        .req_wstrb   (qddr_req_wstrb),
        .req_tag     (4'd0),
        .rd_valid    (qddr_rd_valid),
        .rd_ready    (1'b1),
        .rd_data     (qddr_rd_data),
        .rd_tag      (),
        .ddr_ck_p    (ddr_ck_p),
        .ddr_ck_n    (ddr_ck_n),
        .ddr_reset_n (ddr_reset_n),
        .ddr_cke     (ddr_cke),
        .ddr_cs_n    (ddr_cs_n),
        .ddr_ras_n   (ddr_ras_n),
        .ddr_cas_n   (ddr_cas_n),
        .ddr_we_n    (ddr_we_n),
        .ddr_odt     (ddr_odt),
        .ddr_ba      (ddr_ba),
        .ddr_addr    (ddr_addr[12:0]),
        .ddr_dm      (ddr_dm),
        .ddr_dq      (ddr_dq),
        .ddr_dqs_p   (ddr_dqs_p),
        .ddr_dqs_n   (ddr_dqs_n)
    );

    wire        vid_hsync, vid_vsync, vid_de;
    wire [7:0]  vid_r, vid_g, vid_b;
    wire [15:0] dbg_cs_u, dbg_ip_u;
    wire        dbg_halt_u, dbg_cpu_hold_rst_u;

    // 1:1 rPLL on ulpi_clk (T15 = RPLL1_T_in) to eliminate generic routing skew
    wire ulpi_clk_int;
`ifdef SIMULATION
    assign ulpi_clk_int = ulpi_clk;
`else
    wire ulpi_pll_lock_u, ulpi_pll_clk_u, ulpi_pll_clkd_u, ulpi_pll_clkd3_u;
    rPLL #(
        .FCLKIN         ("60"),
        .DYN_IDIV_SEL   ("false"),
        .IDIV_SEL       (0),
        .DYN_FBDIV_SEL  ("false"),
        .FBDIV_SEL      (0),
        .DYN_ODIV_SEL   ("false"),
        .ODIV_SEL       (16),
        .PSDA_SEL       ("1110"),
        .DYN_DA_EN      ("false"),
        .DUTYDA_SEL     ("1000"),
        .CLKOUT_FT_DIR  (1'b1),
        .CLKOUTP_FT_DIR (1'b1),
        .CLKOUT_DLY_STEP(0),
        .CLKOUTP_DLY_STEP(0),
        .CLKFB_SEL      ("internal"),
        .CLKOUT_BYPASS  ("false"),
        .CLKOUTP_BYPASS ("false"),
        .CLKOUTD_BYPASS ("false"),
        .DYN_SDIV_SEL   (2),
        .CLKOUTD_SRC    ("CLKOUT"),
        .CLKOUTD3_SRC   ("CLKOUT"),
        .DEVICE         ("GW2A-18C")
    ) u_pll_ulpi (
        .CLKOUT   (ulpi_pll_clk_u),
        .CLKOUTP  (ulpi_clk_int),
        .CLKOUTD  (ulpi_pll_clkd_u),
        .CLKOUTD3 (ulpi_pll_clkd3_u),
        .LOCK     (ulpi_pll_lock_u),
        .CLKIN    (ulpi_clk),
        .CLKFB    (1'b0),
        .FBDSEL   (6'd0),
        .IDSEL    (6'd0),
        .ODSEL    (6'd0),
        .DUTYDA   (4'd0),
        .PSDA     (4'd0),
        .FDLY     (4'd0),
        .RESET    (~phy_rst_n),
        .RESET_P  (1'b0)
    );
`endif

    nimbusprime_soc #(
        .BOOT_HEX       ("build/boot.hex"),
        .BOOT_ADDR_BITS (9),
        .ENABLE_FPU     (FPU_EN_CFG),
        .SIM_FAST_CHIRP (0),
        .SOC_CLK_MHZ    (18),
        .VIDEO_MODE     (VIDEO_MODE_CFG)
    ) u_soc (
        .clk_25           (clk_25),
        .rst_n            (rst_n),
        .pix_clk          (pix_clk),
        .rst_pix_n        (rst_pix_n),
        .pll_locked       (pll_locked),
        .ddr_init_done    (ddr_init_done),
        .ddr_calib_err    (ddr_calib_err),
        .ddr_calib_info   (ddr_calib_info_u),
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
        .eth_mdio         (eth_mdio),
        .eth_mdc          (eth_mdc),
        .eth_ref_clk      (eth_ref_clk),
        .eth_crs_dv       (eth_crs_dv),
        .eth_rxd          (eth_rxd),
        .eth_txen         (eth_txen),
        .eth_txd          (eth_txd),
        .ulpi_clk         (ulpi_clk_int),
        .ulpi_dir         (ulpi_dir),
        .ulpi_nxt         (ulpi_nxt),
        .ulpi_stp         (ulpi_stp),
        .ulpi_data        (ulpi_data),
        .ddr_req_valid    (ddr_req_valid),
        .ddr_req_ready    (ddr_req_ready),
        .ddr_req_we       (ddr_req_we),
        .ddr_req_addr     (ddr_req_addr),
        .ddr_req_wdata    (ddr_req_wdata),
        .ddr_req_wstrb    (ddr_req_wstrb),
        .ddr_rd_valid     (ddr_rd_valid),
        .ddr_rd_ready     (ddr_rd_ready),
        .ddr_rd_data      (ddr_rd_data),
        .ddr_psda         (ddr_psda_u),
        .ddr_sw_rst       (ddr_sw_rst_u),
        .dbg_cs           (dbg_cs_u),
        .dbg_ip           (dbg_ip_u),
        .dbg_halt         (dbg_halt_u),
        .dbg_cpu_hold_rst (dbg_cpu_hold_rst_u)
    );

    dvi_tx_gowin u_dvi_tx (
        .pix_clk     (pix_clk),
        .clk_tmds_5x (clk_tmds_5x),
        .rst_n       (rst_pix_n),
        .rst_oser_n  (rst_hdmi_n),
        .hsync_in    (vid_hsync),
        .vsync_in    (vid_vsync),
        .de_in       (vid_de),
        .r_in        (vid_r),
        .g_in        (vid_g),
        .b_in        (vid_b),
        .tmds_clk_p  (tmds_clk_p),
        .tmds_clk_n  (tmds_clk_n),
        .tmds_d_p    (tmds_d_p),
        .tmds_d_n    (tmds_d_n)
    );

endmodule
