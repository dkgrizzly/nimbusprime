// SPDX-License-Identifier: GPL-3.0-or-later
// 2 KB Dual-Port Mixed-Width Packet Buffer (Port A: 2048x8, Port B: 512x32 LE)
// Uses a single Gowin SDPB (18 Kb BSRAM) in 8<->32 mixed-width mode for synthesis.

`timescale 1ns / 1ps

module dp_bram_8x32 #(
    parameter integer PORTA_WR = 1 // 1 = Port A 8-bit write -> Port B 32-bit read; 0 = Port B 32-bit write -> Port A 8-bit read
) (
    // Port A: Byte-wide MII/RMII side (rx_clk or tx_clk)
    input  wire        clk_a,
    input  wire        en_a,
    input  wire        we_a,
    input  wire [10:0] addr_a,
    input  wire [7:0]  din_a,
    output wire [7:0]  dout_a,

    // Port B: 32-bit Little-Endian CPU side (clk_25)
    input  wire        clk_b,
    input  wire        en_b,
    input  wire        we_b,
    input  wire [8:0]  addr_b,
    input  wire [31:0] din_b,
    output wire [31:0] dout_b
);

`ifdef SIMULATION
    reg [7:0]  mem [0:2047];
    reg [7:0]  q_a = 8'd0;
    reg [31:0] q_b = 32'd0;

    integer k;
    initial begin
        for (k = 0; k < 2048; k = k + 1)
            mem[k] = 8'd0;
    end

    always @(posedge clk_a) begin
        if (en_a) begin
            if (we_a) begin
                mem[addr_a] <= din_a;
                q_a         <= din_a;
            end else begin
                q_a         <= mem[addr_a];
            end
        end
    end

    always @(posedge clk_b) begin
        if (en_b) begin
            if (we_b) begin
                mem[{addr_b, 2'b00}] <= din_b[7:0];
                mem[{addr_b, 2'b01}] <= din_b[15:8];
                mem[{addr_b, 2'b10}] <= din_b[23:16];
                mem[{addr_b, 2'b11}] <= din_b[31:24];
                q_b                  <= din_b;
            end else begin
                q_b <= {mem[{addr_b, 2'b11}], mem[{addr_b, 2'b10}],
                        mem[{addr_b, 2'b01}], mem[{addr_b, 2'b00}]};
            end
        end
    end

    assign dout_a = q_a;
    assign dout_b = q_b;
`else
    generate
        if (PORTA_WR != 0) begin : gen_rx_sdpb
            SDPB #(
                .READ_MODE   (1'b0),
                .BIT_WIDTH_0 (8),
                .BIT_WIDTH_1 (32),
                .BLK_SEL_0   (3'b000),
                .BLK_SEL_1   (3'b000),
                .RESET_MODE  ("SYNC")
            ) u_sdpb (
                .CLKA    (clk_a),
                .CEA     (en_a & we_a),
                .ADA     ({addr_a, 3'b000}),
                .DI      ({24'd0, din_a}),
                .CLKB    (clk_b),
                .CEB     (en_b),
                .OCE     (1'b1),
                .ADB     ({addr_b, 5'b00000}),
                .DO      (dout_b),
                .BLKSELA (3'b000),
                .BLKSELB (3'b000),
                .RESETA  (1'b0),
                .RESETB  (1'b0)
            );
            assign dout_a = 8'd0;
        end else begin : gen_tx_sdpb
            wire [31:0] tx_do;
            SDPB #(
                .READ_MODE   (1'b0),
                .BIT_WIDTH_0 (32),
                .BIT_WIDTH_1 (8),
                .BLK_SEL_0   (3'b000),
                .BLK_SEL_1   (3'b000),
                .RESET_MODE  ("SYNC")
            ) u_sdpb (
                .CLKA    (clk_b),
                .CEA     (en_b & we_b),
                .ADA     ({addr_b, 1'b0, 4'b1111}),
                .DI      (din_b),
                .CLKB    (clk_a),
                .CEB     (en_a),
                .OCE     (1'b1),
                .ADB     ({addr_a, 3'b000}),
                .DO      (tx_do),
                .BLKSELA (3'b000),
                .BLKSELB (3'b000),
                .RESETA  (1'b0),
                .RESETB  (1'b0)
            );
            assign dout_a = tx_do[7:0];
            assign dout_b = 32'd0;
        end
    endgenerate
`endif

endmodule
