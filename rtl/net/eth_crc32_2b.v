// SPDX-License-Identifier: GPL-3.0-or-later
// Clean-Room 2-bit Dibit IEEE 802.3 Ethernet CRC-32 for RMII (LSB-first, poly 0xEDB88320)

`timescale 1ns / 1ps

module eth_crc32_2b (
    input  wire [31:0] crc_in,
    input  wire [1:0]  dibit_in,
    output reg  [31:0] crc_out
);

    integer i;
    reg [31:0] c;
    reg        fb;

    always @(*) begin
        c = crc_in;
        for (i = 0; i < 2; i = i + 1) begin
            fb = dibit_in[i] ^ c[0];
            c  = {1'b0, c[31:1]} ^ (fb ? 32'hEDB88320 : 32'd0);
        end
        crc_out = c;
    end

endmodule
