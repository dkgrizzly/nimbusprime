// SPDX-License-Identifier: GPL-3.0-or-later
// NimbusPrime — Tang Primer 20K Clock & Reset Generator (GW2A-18C)
// Generates synchronous clk_150 (180 MHz) + clk_25 (18.000 MHz exact) and video pix_clk / clk_tmds_5x:
//   VIDEO_MODE=0 : 1280x1024@60 (pix_clk = 108.000 MHz, clk_tmds_5x = 540.000 MHz)
//   VIDEO_MODE=1 : 1280x720@60  (pix_clk =  74.250 MHz, clk_tmds_5x = 371.250 MHz)
//   VIDEO_MODE=2 : 640x512@60   (pix_clk =  27.000 MHz, clk_tmds_5x = 135.000 MHz)

`timescale 1ns / 1ps

module tp20k_clock_reset #(
    parameter integer VIDEO_MODE = 0
) (
    input  wire clk_27,
    input  wire btn_rst_n,

    output wire clk_150,
    output wire clk_25,
    output wire pix_clk,
    output wire clk_tmds_5x,

    output wire pll_locked,
    output reg  rst_soc_n,
    output reg  rst_pix_n,
    output wire rst_hdmi_n,
    output reg  phy_rst_n
);

    wire soc_lock, vid_lock;
    assign pll_locked = soc_lock && vid_lock;
    assign rst_hdmi_n = btn_rst_n && vid_lock;

`ifdef SIMULATION
`ifdef VERILATOR
    assign clk_150     = clk_27;
    assign clk_25      = clk_27;
    assign clk_tmds_5x = clk_27;
    assign pix_clk     = clk_27;
    assign soc_lock    = 1'b1;
    assign vid_lock    = 1'b1;
`else
    // Behavioral clock synthesis for Icarus Verilog simulation
    reg r_clk150 = 1'b0;
    reg r_clk25  = 1'b0;
    reg r_clk5x  = 1'b0;
    reg [2:0] div5_cnt = 3'd0;
    reg [2:0] div6_cnt = 3'd0;

    // 150 MHz (~3.33 ns half-period) and 25 MHz (div 6)
    always #3 r_clk150 = ~r_clk150;
    always @(posedge r_clk150) begin
        if (div6_cnt == 3'd2) begin
            div6_cnt <= 3'd0;
            r_clk25  <= ~r_clk25;
        end else begin
            div6_cnt <= div6_cnt + 3'd1;
        end
    end

    // 5x TMDS clock and /5 pixel clock
    always #1 r_clk5x = ~r_clk5x;
    reg r_pix = 1'b0;
    always @(posedge r_clk5x) begin
        if (div5_cnt == 3'd4)
            div5_cnt <= 3'd0;
        else
            div5_cnt <= div5_cnt + 3'd1;
        if (div5_cnt == 3'd0)
            r_pix <= 1'b1;
        else if (div5_cnt == 3'd2)
            r_pix <= 1'b0;
    end

    assign clk_150     = r_clk150;
    assign clk_25      = r_clk25;
    assign clk_tmds_5x = r_clk5x;
    assign pix_clk     = r_pix;
    assign soc_lock    = 1'b1;
    assign vid_lock    = 1'b1;
`endif
`else
    // SoC PLL: 27 MHz / 3 * 20 = 180 MHz (VCO = 720 MHz) -> CLKOUT = 180 MHz, CLKOUTD = 18.000 MHz exact
    wire soc_clkoutp_u, soc_clkoutd3_u;
    rPLL #(
        .FCLKIN         ("27"),
        .DYN_IDIV_SEL   ("false"),
        .IDIV_SEL       (2),
        .DYN_FBDIV_SEL  ("false"),
        .FBDIV_SEL      (19),
        .DYN_ODIV_SEL   ("false"),
        .ODIV_SEL       (4),
        .PSDA_SEL       ("0000"),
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
        .DYN_SDIV_SEL   (10),
        .CLKOUTD_SRC    ("CLKOUT"),
        .CLKOUTD3_SRC   ("CLKOUT"),
        .DEVICE         ("GW2A-18C")
    ) u_pll_soc (
        .CLKOUT   (clk_150),
        .CLKOUTP  (soc_clkoutp_u),
        .CLKOUTD  (clk_25),
        .CLKOUTD3 (soc_clkoutd3_u),
        .LOCK     (soc_lock),
        .CLKIN    (clk_27),
        .CLKFB    (1'b0),
        .FBDSEL   (6'd0),
        .IDSEL    (6'd0),
        .ODSEL    (6'd0),
        .DUTYDA   (4'd0),
        .PSDA     (4'd0),
        .FDLY     (4'd0),
        .RESET    (1'b0),
        .RESET_P  (1'b0)
    );

    // Video PLL:
    //   VIDEO_MODE=0: 27 / 1 * 20 = 540.000 MHz (108.000 MHz pix_clk, ODIV=2, VCO=1080 MHz)
    //   VIDEO_MODE=1: 27 / 4 * 55 = 371.250 MHz ( 74.250 MHz pix_clk, ODIV=2, VCO= 742.5 MHz)
    //   VIDEO_MODE=2: 27 / 1 *  5 = 135.000 MHz ( 27.000 MHz pix_clk, ODIV=4, VCO= 540 MHz)
    localparam integer VID_IDIV  = (VIDEO_MODE == 0) ? 0  : (VIDEO_MODE == 1) ? 3  : 0;
    localparam integer VID_FBDIV = (VIDEO_MODE == 0) ? 19 : (VIDEO_MODE == 1) ? 54 : 4;
    localparam integer VID_ODIV  = (VIDEO_MODE == 2) ? 4  : 2;

    wire vid_clkoutp_u, vid_clkoutd_u, vid_clkoutd3_u;
    rPLL #(
        .FCLKIN         ("27"),
        .DYN_IDIV_SEL   ("false"),
        .IDIV_SEL       (VID_IDIV),
        .DYN_FBDIV_SEL  ("false"),
        .FBDIV_SEL      (VID_FBDIV),
        .DYN_ODIV_SEL   ("false"),
        .ODIV_SEL       (VID_ODIV),
        .PSDA_SEL       ("0000"),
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
    ) u_pll_vid (
        .CLKOUT   (clk_tmds_5x),
        .CLKOUTP  (vid_clkoutp_u),
        .CLKOUTD  (vid_clkoutd_u),
        .CLKOUTD3 (vid_clkoutd3_u),
        .LOCK     (vid_lock),
        .CLKIN    (clk_27),
        .CLKFB    (1'b0),
        .FBDSEL   (6'd0),
        .IDSEL    (6'd0),
        .ODSEL    (6'd0),
        .DUTYDA   (4'd0),
        .PSDA     (4'd0),
        .FDLY     (4'd0),
        .RESET    (1'b0),
        .RESET_P  (1'b0)
    );

    CLKDIV #(
        .DIV_MODE ("5"),
        .GSREN    ("false")
    ) u_vid_clkdiv (
        .CLKOUT (pix_clk),
        .CALIB  (1'b1),
        .HCLKIN (clk_tmds_5x),
        .RESETN (rst_hdmi_n)
    );
`endif

    // Synchronized reset generation in clk_25 & pix_clk domains
    reg [1:0]  btn_sync = 2'b11;
    reg [11:0] por_cnt  = 12'd0;
    wire       por_done = por_cnt[11];

    always @(posedge clk_25) begin
        btn_sync <= {btn_sync[0], btn_rst_n};
        if (!pll_locked || !btn_sync[1]) begin
            por_cnt   <= 12'd0;
            rst_soc_n <= 1'b0;
            phy_rst_n <= 1'b0;
        end else begin
            if (!por_done)
                por_cnt <= por_cnt + 12'd1;
            rst_soc_n <= por_done;
            phy_rst_n <= por_done;
        end
    end

    reg [1:0] pix_rst_sync = 2'b00;
    always @(posedge pix_clk or negedge rst_soc_n) begin
        if (!rst_soc_n) begin
            pix_rst_sync <= 2'b00;
            rst_pix_n    <= 1'b0;
        end else begin
            pix_rst_sync <= {pix_rst_sync[0], 1'b1};
            rst_pix_n    <= pix_rst_sync[1];
        end
    end

endmodule
