// SPDX-License-Identifier: GPL-3.0-or-later
// NimbusPrime — True-Dual-Port 512x8 BSRAM Wrapper (1x GW2A DPB, write-through)

`timescale 1ns / 1ps

module dp_bram_512x8 (
    input  wire       clk,

    // Port A (Host / AHB Bridge side)
    input  wire       we_a,
    input  wire [8:0] addr_a,
    input  wire [7:0] din_a,
    output wire [7:0] dout_a,

    // Port B (80186 Controller side)
    input  wire       we_b,
    input  wire [8:0] addr_b,
    input  wire [7:0] din_b,
    output wire [7:0] dout_b
);

`ifdef SIMULATION
    reg [7:0] mem [0:511];
    reg [7:0] q_a = 8'd0;
    reg [7:0] q_b = 8'd0;

    integer i;
    initial begin
        for (i = 0; i < 512; i = i + 1)
            mem[i] = 8'd0;
    end

    always @(posedge clk) begin
        if (we_a) begin
            mem[addr_a] <= din_a;
            q_a         <= din_a;
        end else begin
            q_a <= mem[addr_a];
        end
    end

    always @(posedge clk) begin
        if (we_b) begin
            mem[addr_b] <= din_b;
            q_b         <= din_b;
        end else begin
            q_b <= mem[addr_b];
        end
    end

    assign dout_a = q_a;
    assign dout_b = q_b;
`else
    wire [15:0] doa_w, dob_w;
    DPB #(
        .READ_MODE0   (1'b0),
        .READ_MODE1   (1'b0),
        .WRITE_MODE0  (2'b01),
        .WRITE_MODE1  (2'b01),
        .BIT_WIDTH_0  (8),
        .BIT_WIDTH_1  (8),
        .BLK_SEL_0    (3'b000),
        .BLK_SEL_1    (3'b000),
        .RESET_MODE   ("SYNC")
    ) u_dpb (
        .CLKA    (clk),
        .CEA     (1'b1),
        .OCEA    (1'b1),
        .RESETA  (1'b0),
        .WREA    (we_a),
        .BLKSELA (3'b000),
        .ADA     ({2'b00, addr_a, 3'b000}),
        .DIA     ({8'd0, din_a}),
        .DOA     (doa_w),
        .CLKB    (clk),
        .CEB     (1'b1),
        .OCEB    (1'b1),
        .RESETB  (1'b0),
        .WREB    (we_b),
        .BLKSELB (3'b000),
        .ADB     ({2'b00, addr_b, 3'b000}),
        .DIB     ({8'd0, din_b}),
        .DOB     (dob_w)
    );
    assign dout_a = doa_w[7:0];
    assign dout_b = dob_w[7:0];
`endif

endmodule
