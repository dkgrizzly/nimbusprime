// SPDX-License-Identifier: GPL-3.0-or-later
// 256 x 32-bit Dual-Clock BRAM Storage (1 KB) for ULPI HS Packet Buffers
// PORTA_RD=0 infers a single 18 Kb SDPB (simple dual-port BSRAM) on GW2A.

`timescale 1ns / 1ps

module dp_bram_256x32_cdc #(
    parameter integer PORTA_RD = 1
) (
    input  wire        clk_a,
    input  wire        en_a,
    input  wire        we_a,
    input  wire [7:0]  addr_a,
    input  wire [31:0] wdata_a,
    output wire [31:0] rdata_a,

    input  wire        clk_b,
    input  wire        en_b,
    input  wire [7:0]  addr_b,
    output wire [31:0] rdata_b
);

    (* ram_style = "block" *) reg [31:0] mem [0:255];
    reg [31:0] q_b = 32'd0;

    integer k;
    initial begin
        for (k = 0; k < 256; k = k + 1)
            mem[k] = 32'd0;
    end

    generate
        if (PORTA_RD != 0) begin : gen_rw_a
            reg [31:0] q_a = 32'd0;
            always @(posedge clk_a) begin
                if (en_a) begin
                    if (we_a)
                        mem[addr_a] <= wdata_a;
                    q_a <= we_a ? wdata_a : mem[addr_a];
                end
            end
            assign rdata_a = q_a;
        end else begin : gen_wo_a
            always @(posedge clk_a) begin
                if (en_a && we_a)
                    mem[addr_a] <= wdata_a;
            end
            assign rdata_a = 32'd0;
        end
    endgenerate

    always @(posedge clk_b) begin
        if (en_b)
            q_b <= mem[addr_b];
    end

    assign rdata_b = q_b;

endmodule
