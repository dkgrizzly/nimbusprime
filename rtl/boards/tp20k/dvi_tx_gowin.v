// SPDX-License-Identifier: GPL-3.0-or-later
// NimbusPrime — Clean-Room Gowin TMDS 8b/10b DVI/HDMI Transmitter
// Uses Gowin OSER10 (10:1 DDR/5x serialization) + TLVDS_OBUF on GW2A-18C.

`timescale 1ns / 1ps

module tmds_encoder (
    input  wire       clk,
    input  wire       rst_n,
    input  wire [7:0] vd,
    input  wire [1:0] cd,
    input  wire       vde,
    output reg  [9:0] tmds_out
);

    wire [3:0] n1d = vd[0] + vd[1] + vd[2] + vd[3] + vd[4] + vd[5] + vd[6] + vd[7];
    wire       use_xnor = (n1d > 4'd4) || ((n1d == 4'd4) && (vd[0] == 1'b0));

    wire [8:0] q_m;
    assign q_m[0] = vd[0];
    assign q_m[1] = use_xnor ? ~(q_m[0] ^ vd[1]) : (q_m[0] ^ vd[1]);
    assign q_m[2] = use_xnor ? ~(q_m[1] ^ vd[2]) : (q_m[1] ^ vd[2]);
    assign q_m[3] = use_xnor ? ~(q_m[2] ^ vd[3]) : (q_m[2] ^ vd[3]);
    assign q_m[4] = use_xnor ? ~(q_m[3] ^ vd[4]) : (q_m[3] ^ vd[4]);
    assign q_m[5] = use_xnor ? ~(q_m[4] ^ vd[5]) : (q_m[4] ^ vd[5]);
    assign q_m[6] = use_xnor ? ~(q_m[5] ^ vd[6]) : (q_m[5] ^ vd[6]);
    assign q_m[7] = use_xnor ? ~(q_m[6] ^ vd[7]) : (q_m[6] ^ vd[7]);
    assign q_m[8] = use_xnor ? 1'b0 : 1'b1;

    wire [3:0] n1_qm = q_m[0] + q_m[1] + q_m[2] + q_m[3] + q_m[4] + q_m[5] + q_m[6] + q_m[7];
    wire [3:0] n0_qm = 4'd8 - n1_qm;

    reg signed [4:0] cnt;
    wire signed [4:0] bal = $signed({1'b0, n1_qm}) - $signed({1'b0, n0_qm});

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            cnt      <= 5'sd0;
            tmds_out <= 10'b1101010100;
        end else if (!vde) begin
            cnt <= 5'sd0;
            case (cd)
                2'b00: tmds_out <= 10'b1101010100;
                2'b01: tmds_out <= 10'b0010101011;
                2'b10: tmds_out <= 10'b0101010100;
                2'b11: tmds_out <= 10'b1010101011;
            endcase
        end else begin
            if (cnt == 5'sd0 || (n1_qm == 4'd4)) begin
                tmds_out <= {~q_m[8], q_m[8], (q_m[8] ? q_m[7:0] : ~q_m[7:0])};
                if (q_m[8])
                    cnt <= cnt + bal;
                else
                    cnt <= cnt - bal;
            end else if ((cnt > 5'sd0 && n1_qm > 4'd4) || (cnt < 5'sd0 && n1_qm < 4'd4)) begin
                tmds_out <= {1'b1, q_m[8], ~q_m[7:0]};
                cnt <= cnt + (q_m[8] ? 5'sd2 : 5'sd0) - bal;
            end else begin
                tmds_out <= {1'b0, q_m[8], q_m[7:0]};
                cnt <= cnt - (q_m[8] ? 5'sd0 : 5'sd2) + bal;
            end
        end
    end

endmodule

module dvi_tx_gowin (
    input  wire       pix_clk,
    input  wire       clk_tmds_5x,
    input  wire       rst_n,
    input  wire       rst_oser_n,

    input  wire       hsync_in,
    input  wire       vsync_in,
    input  wire       de_in,
    input  wire [7:0] r_in,
    input  wire [7:0] g_in,
    input  wire [7:0] b_in,

    output wire       tmds_clk_p,
    output wire       tmds_clk_n,
    output wire [2:0] tmds_d_p,
    output wire [2:0] tmds_d_n
);

    wire [9:0] tmds_b, tmds_g, tmds_r;

    tmds_encoder u_enc_b (
        .clk      (pix_clk),
        .rst_n    (rst_n),
        .vd       (b_in),
        .cd       ({vsync_in, hsync_in}),
        .vde      (de_in),
        .tmds_out (tmds_b)
    );

    tmds_encoder u_enc_g (
        .clk      (pix_clk),
        .rst_n    (rst_n),
        .vd       (g_in),
        .cd       (2'b00),
        .vde      (de_in),
        .tmds_out (tmds_g)
    );

    tmds_encoder u_enc_r (
        .clk      (pix_clk),
        .rst_n    (rst_n),
        .vd       (r_in),
        .cd       (2'b00),
        .vde      (de_in),
        .tmds_out (tmds_r)
    );

`ifdef SIMULATION
    assign tmds_clk_p  = pix_clk;
    assign tmds_clk_n  = ~pix_clk;
    assign tmds_d_p[0] = ^tmds_b;
    assign tmds_d_n[0] = ~tmds_d_p[0];
    assign tmds_d_p[1] = ^tmds_g;
    assign tmds_d_n[1] = ~tmds_d_p[1];
    assign tmds_d_p[2] = ^tmds_r;
    assign tmds_d_n[2] = ~tmds_d_p[2];
`else
    wire [9:0] tmds_ch [0:2];
    assign tmds_ch[0] = tmds_b;
    assign tmds_ch[1] = tmds_g;
    assign tmds_ch[2] = tmds_r;

    wire tmds_clk_ser;
    OSER10 #(
        .GSREN ("false"),
        .LSREN ("true")
    ) u_oser_clk (
        .Q     (tmds_clk_ser),
        .D0    (1'b1),
        .D1    (1'b1),
        .D2    (1'b1),
        .D3    (1'b1),
        .D4    (1'b1),
        .D5    (1'b0),
        .D6    (1'b0),
        .D7    (1'b0),
        .D8    (1'b0),
        .D9    (1'b0),
        .PCLK  (pix_clk),
        .FCLK  (clk_tmds_5x),
        .RESET (~rst_oser_n)
    );

    TLVDS_OBUF u_obuf_clk (
        .I  (tmds_clk_ser),
        .O  (tmds_clk_p),
        .OB (tmds_clk_n)
    );

    genvar i;
    generate
        for (i = 0; i < 3; i = i + 1) begin : gen_tmds_lane
            wire ser_d;
            OSER10 #(
                .GSREN ("false"),
                .LSREN ("true")
            ) u_oser_d (
                .Q     (ser_d),
                .D0    (tmds_ch[i][0]),
                .D1    (tmds_ch[i][1]),
                .D2    (tmds_ch[i][2]),
                .D3    (tmds_ch[i][3]),
                .D4    (tmds_ch[i][4]),
                .D5    (tmds_ch[i][5]),
                .D6    (tmds_ch[i][6]),
                .D7    (tmds_ch[i][7]),
                .D8    (tmds_ch[i][8]),
                .D9    (tmds_ch[i][9]),
                .PCLK  (pix_clk),
                .FCLK  (clk_tmds_5x),
                .RESET (~rst_oser_n)
            );
            TLVDS_OBUF u_obuf_d (
                .I  (ser_d),
                .O  (tmds_d_p[i]),
                .OB (tmds_d_n[i])
            );
        end
    endgenerate
`endif

endmodule
