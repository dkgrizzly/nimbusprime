// SPDX-License-Identifier: GPL-3.0-or-later
// NimbusPrime — Tang Primer 20K Dock M1 Smoke Top
// Verifies 27 MHz -> 25 MHz SoC PLL, Video PLL + OSER10/TLVDS_OBUF HDMI colorbars,
// 115200 baud UART TX banner, LED heartbeat, and shared phy_rst_n release.

`timescale 1ns / 1ps

module smoke_tp20k_top #(
`ifdef VIDEO_MODE_640X512
    parameter integer VIDEO_MODE = 2, // 0 = 1280x1024@60, 1 = 1280x720@60, 2 = 640x512@60
`elsif VIDEO_MODE_720P
    parameter integer VIDEO_MODE = 1, // 0 = 1280x1024@60, 1 = 1280x720@60, 2 = 640x512@60
`else
    parameter integer VIDEO_MODE = 0, // 0 = 1280x1024@60, 1 = 1280x720@60, 2 = 640x512@60
`endif
    parameter integer SIM_FAST   = 0
) (
    input  wire       clk_27,
    input  wire       btn_n,
    output wire [5:0] led_n,

    output wire       uart_tx,
    input  wire       uart_rx,

    output wire       tmds_clk_p,
    output wire       tmds_clk_n,
    output wire [2:0] tmds_d_p,
    output wire [2:0] tmds_d_n,

    output wire       hp_bck,
    output wire       hp_ws,
    output wire       hp_din,
    output wire       pa_en,

    output wire       phy_rst_n
);

    wire clk_150_u, clk_25, pix_clk, clk_tmds_5x;
    wire pll_locked, rst_soc_n, rst_pix_n, rst_hdmi_n;

    tp20k_clock_reset #(
        .VIDEO_MODE (VIDEO_MODE)
    ) u_clk_rst (
        .clk_27      (clk_27),
        .btn_rst_n   (btn_n),
        .clk_150     (clk_150_u),
        .clk_25      (clk_25),
        .pix_clk     (pix_clk),
        .clk_tmds_5x (clk_tmds_5x),
        .pll_locked  (pll_locked),
        .rst_soc_n   (rst_soc_n),
        .rst_pix_n   (rst_pix_n),
        .rst_hdmi_n  (rst_hdmi_n),
        .phy_rst_n   (phy_rst_n)
    );

    assign hp_bck = 1'b0;
    assign hp_ws  = 1'b0;
    assign hp_din = 1'b0;
    assign pa_en  = 1'b0;

    // -------------------------------------------------------------------------
    // HDMI Colorbar Generator (1280x1024@60, 1280x720@60, or 640x512@60)
    // -------------------------------------------------------------------------
    localparam [11:0] H_ACT   = (VIDEO_MODE == 2) ? 12'd640  : 12'd1280;
    localparam [11:0] H_FP    = (VIDEO_MODE == 0) ? 12'd48   : (VIDEO_MODE == 1) ? 12'd110  : 12'd24;
    localparam [11:0] H_SYNC  = (VIDEO_MODE == 0) ? 12'd112  : (VIDEO_MODE == 1) ? 12'd40   : 12'd64;
    localparam [11:0] H_TOT   = (VIDEO_MODE == 0) ? 12'd1688 : (VIDEO_MODE == 1) ? 12'd1650 : 12'd840;
    localparam [11:0] V_ACT   = (VIDEO_MODE == 0) ? 12'd1024 : (VIDEO_MODE == 1) ? 12'd720  : 12'd512;
    localparam [11:0] V_FP    = (VIDEO_MODE == 0) ? 12'd1    : (VIDEO_MODE == 1) ? 12'd5    : 12'd3;
    localparam [11:0] V_SYNC  = (VIDEO_MODE == 0) ? 12'd3    : (VIDEO_MODE == 1) ? 12'd5    : 12'd4;
    localparam [11:0] V_TOT   = (VIDEO_MODE == 0) ? 12'd1066 : (VIDEO_MODE == 1) ? 12'd750  : 12'd536;

    reg [11:0] h_cnt = 12'd0;
    reg [11:0] v_cnt = 12'd0;
    reg        vid_hs, vid_vs, vid_de;
    reg [7:0]  vid_r, vid_g, vid_b;

    always @(posedge pix_clk or negedge rst_pix_n) begin
        if (!rst_pix_n) begin
            h_cnt  <= 12'd0;
            v_cnt  <= 12'd0;
            vid_hs <= 1'b0;
            vid_vs <= 1'b0;
            vid_de <= 1'b0;
            vid_r  <= 8'd0;
            vid_g  <= 8'd0;
            vid_b  <= 8'd0;
        end else begin
            if (h_cnt + 12'd1 >= H_TOT) begin
                h_cnt <= 12'd0;
                if (v_cnt + 12'd1 >= V_TOT)
                    v_cnt <= 12'd0;
                else
                    v_cnt <= v_cnt + 12'd1;
            end else begin
                h_cnt <= h_cnt + 12'd1;
            end

            vid_hs <= (h_cnt >= (H_ACT + H_FP)) && (h_cnt < (H_ACT + H_FP + H_SYNC));
            vid_vs <= (v_cnt >= (V_ACT + V_FP)) && (v_cnt < (V_ACT + V_FP + V_SYNC));
            vid_de <= (h_cnt < H_ACT) && (v_cnt < V_ACT);

            // 8 vertical SMPTE-like bars (160 px each across 1280 px, 80 px each across 640 px)
            case ((VIDEO_MODE == 2) ? h_cnt[9:6] : h_cnt[10:7])
                4'd0: begin vid_r <= 8'hEB; vid_g <= 8'hEB; vid_b <= 8'hEB; end // White
                4'd1: begin vid_r <= 8'hEB; vid_g <= 8'hEB; vid_b <= 8'h10; end // Yellow
                4'd2: begin vid_r <= 8'h10; vid_g <= 8'hEB; vid_b <= 8'hEB; end // Cyan
                4'd3: begin vid_r <= 8'h10; vid_g <= 8'hEB; vid_b <= 8'h10; end // Green
                4'd4: begin vid_r <= 8'hEB; vid_g <= 8'h10; vid_b <= 8'hEB; end // Magenta
                4'd5: begin vid_r <= 8'hEB; vid_g <= 8'h10; vid_b <= 8'h10; end // Red
                4'd6: begin vid_r <= 8'h10; vid_g <= 8'h10; vid_b <= 8'hEB; end // Blue
                default: begin vid_r <= 8'h10; vid_g <= 8'h10; vid_b <= 8'h10; end // Black
            endcase
        end
    end

    dvi_tx_gowin u_dvi_tx (
        .pix_clk     (pix_clk),
        .clk_tmds_5x (clk_tmds_5x),
        .rst_n       (rst_pix_n),
        .rst_oser_n  (rst_hdmi_n),
        .hsync_in    (vid_hs),
        .vsync_in    (vid_vs),
        .de_in       (vid_de),
        .r_in        (vid_r),
        .g_in        (vid_g),
        .b_in        (vid_b),
        .tmds_clk_p  (tmds_clk_p),
        .tmds_clk_n  (tmds_clk_n),
        .tmds_d_p    (tmds_d_p),
        .tmds_d_n    (tmds_d_n)
    );

    // -------------------------------------------------------------------------
    // 115200 Baud UART TX Banner & Heartbeat LEDs (clk_25 = 25.000 MHz)
    // -------------------------------------------------------------------------
    reg [24:0] hb_cnt = 25'd0;
    reg [5:0]  rx_echo = 6'd0;
    always @(posedge clk_25 or negedge rst_soc_n) begin
        if (!rst_soc_n) begin
            hb_cnt  <= 25'd0;
            rx_echo <= 6'd0;
        end else begin
            hb_cnt  <= hb_cnt + 25'd1;
            rx_echo <= {rx_echo[4:0], ~uart_rx};
        end
    end

    wire [2:0] hb_bits = SIM_FAST ? hb_cnt[4:2] : hb_cnt[24:22];
    assign led_n = ~{pll_locked, rst_soc_n, |rx_echo, hb_bits};

    reg [4:0]  msg_idx  = 5'd0;
    reg        tx_busy  = 1'b0;
    reg [3:0]  tx_bit   = 4'd0;
    reg [9:0]  tx_shift = 10'h3FF;
    reg [7:0]  baud_cnt = 8'd0;
    reg [23:0] msg_wait = 24'd0;
    reg        uart_tx_r = 1'b1;
    assign uart_tx = uart_tx_r;

    localparam [7:0]  BAUD_DIV = SIM_FAST ? 8'd3 : 8'd216;
    localparam [23:0] MSG_GAP  = SIM_FAST ? 24'd64 : 24'd12500000;

    function [7:0] msg_char;
        input [4:0] idx;
        begin
            case (idx)
                5'd0:  msg_char = "N";
                5'd1:  msg_char = "i";
                5'd2:  msg_char = "m";
                5'd3:  msg_char = "b";
                5'd4:  msg_char = "u";
                5'd5:  msg_char = "s";
                5'd6:  msg_char = "P";
                5'd7:  msg_char = "r";
                5'd8:  msg_char = "i";
                5'd9:  msg_char = "m";
                5'd10: msg_char = "e";
                5'd11: msg_char = " ";
                5'd12: msg_char = "T";
                5'd13: msg_char = "P";
                5'd14: msg_char = "2";
                5'd15: msg_char = "0";
                5'd16: msg_char = "K";
                5'd17: msg_char = " ";
                5'd18: msg_char = "O";
                5'd19: msg_char = "K";
                5'd20: msg_char = "\r";
                5'd21: msg_char = "\n";
                default: msg_char = 8'h00;
            endcase
        end
    endfunction

    always @(posedge clk_25 or negedge rst_soc_n) begin
        if (!rst_soc_n) begin
            msg_idx   <= 5'd0;
            tx_busy   <= 1'b0;
            tx_bit    <= 4'd0;
            tx_shift  <= 10'h3FF;
            baud_cnt  <= 8'd0;
            msg_wait  <= 24'd0;
            uart_tx_r <= 1'b1;
        end else if (tx_busy) begin
            if (baud_cnt == 8'd0) begin
                baud_cnt <= BAUD_DIV;
                if (tx_bit == 4'd9) begin
                    tx_busy   <= 1'b0;
                    uart_tx_r <= 1'b1;
                end else begin
                    tx_bit    <= tx_bit + 4'd1;
                    tx_shift  <= {1'b1, tx_shift[9:1]};
                    uart_tx_r <= tx_shift[1];
                end
            end else begin
                baud_cnt <= baud_cnt - 8'd1;
            end
        end else if (msg_idx < 5'd22) begin
            tx_shift  <= {1'b1, msg_char(msg_idx), 1'b0};
            tx_bit    <= 4'd0;
            baud_cnt  <= BAUD_DIV;
            tx_busy   <= 1'b1;
            uart_tx_r <= 1'b0;
            msg_idx   <= msg_idx + 5'd1;
        end else if (msg_wait >= MSG_GAP) begin
            msg_wait <= 24'd0;
            msg_idx  <= 5'd0;
        end else begin
            msg_wait <= msg_wait + 24'd1;
        end
    end

endmodule
