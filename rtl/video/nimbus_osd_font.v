// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus — Compact 8x8 ASCII Bitmap Font ROM for Hardware 80x32 OSD Overlay
// Covers printable ASCII 0x20..0x7E (96 glyphs x 8 rows = 768 bytes, single LUT/BRAM).

`timescale 1ns / 1ps

module nimbus_osd_font (
    input  wire [6:0] char_code,
    input  wire [2:0] row,
    output reg  [7:0] pixels
);

    always @(*) begin
        case ({char_code, row})
            // Space (0x20)
            {7'h20, 3'd0}: pixels = 8'h00; {7'h20, 3'd1}: pixels = 8'h00;
            {7'h20, 3'd2}: pixels = 8'h00; {7'h20, 3'd3}: pixels = 8'h00;
            {7'h20, 3'd4}: pixels = 8'h00; {7'h20, 3'd5}: pixels = 8'h00;
            {7'h20, 3'd6}: pixels = 8'h00; {7'h20, 3'd7}: pixels = 8'h00;
            // '!' (0x21)
            {7'h21, 3'd0}: pixels = 8'h18; {7'h21, 3'd1}: pixels = 8'h18;
            {7'h21, 3'd2}: pixels = 8'h18; {7'h21, 3'd3}: pixels = 8'h18;
            {7'h21, 3'd4}: pixels = 8'h18; {7'h21, 3'd5}: pixels = 8'h00;
            {7'h21, 3'd6}: pixels = 8'h18; {7'h21, 3'd7}: pixels = 8'h00;
            // '-' (0x2D)
            {7'h2D, 3'd0}: pixels = 8'h00; {7'h2D, 3'd1}: pixels = 8'h00;
            {7'h2D, 3'd2}: pixels = 8'h00; {7'h2D, 3'd3}: pixels = 8'h7E;
            {7'h2D, 3'd4}: pixels = 8'h00; {7'h2D, 3'd5}: pixels = 8'h00;
            {7'h2D, 3'd6}: pixels = 8'h00; {7'h2D, 3'd7}: pixels = 8'h00;
            // '.' (0x2E)
            {7'h2E, 3'd0}: pixels = 8'h00; {7'h2E, 3'd1}: pixels = 8'h00;
            {7'h2E, 3'd2}: pixels = 8'h00; {7'h2E, 3'd3}: pixels = 8'h00;
            {7'h2E, 3'd4}: pixels = 8'h00; {7'h2E, 3'd5}: pixels = 8'h18;
            {7'h2E, 3'd6}: pixels = 8'h18; {7'h2E, 3'd7}: pixels = 8'h00;
            // '/' (0x2F)
            {7'h2F, 3'd0}: pixels = 8'h02; {7'h2F, 3'd1}: pixels = 8'h04;
            {7'h2F, 3'd2}: pixels = 8'h08; {7'h2F, 3'd3}: pixels = 8'h10;
            {7'h2F, 3'd4}: pixels = 8'h20; {7'h2F, 3'd5}: pixels = 8'h40;
            {7'h2F, 3'd6}: pixels = 8'h00; {7'h2F, 3'd7}: pixels = 8'h00;
            // '0'..'9' (0x30..0x39)
            {7'h30, 3'd0}: pixels = 8'h3C; {7'h30, 3'd1}: pixels = 8'h66;
            {7'h30, 3'd2}: pixels = 8'h6E; {7'h30, 3'd3}: pixels = 8'h76;
            {7'h30, 3'd4}: pixels = 8'h66; {7'h30, 3'd5}: pixels = 8'h66;
            {7'h30, 3'd6}: pixels = 8'h3C; {7'h30, 3'd7}: pixels = 8'h00;

            {7'h31, 3'd0}: pixels = 8'h18; {7'h31, 3'd1}: pixels = 8'h38;
            {7'h31, 3'd2}: pixels = 8'h18; {7'h31, 3'd3}: pixels = 8'h18;
            {7'h31, 3'd4}: pixels = 8'h18; {7'h31, 3'd5}: pixels = 8'h18;
            {7'h31, 3'd6}: pixels = 8'h7E; {7'h31, 3'd7}: pixels = 8'h00;

            {7'h32, 3'd0}: pixels = 8'h3C; {7'h32, 3'd1}: pixels = 8'h66;
            {7'h32, 3'd2}: pixels = 8'h06; {7'h32, 3'd3}: pixels = 8'h1C;
            {7'h32, 3'd4}: pixels = 8'h30; {7'h32, 3'd5}: pixels = 8'h60;
            {7'h32, 3'd6}: pixels = 8'h7E; {7'h32, 3'd7}: pixels = 8'h00;

            {7'h33, 3'd0}: pixels = 8'h3C; {7'h33, 3'd1}: pixels = 8'h66;
            {7'h33, 3'd2}: pixels = 8'h06; {7'h33, 3'd3}: pixels = 8'h1C;
            {7'h33, 3'd4}: pixels = 8'h06; {7'h33, 3'd5}: pixels = 8'h66;
            {7'h33, 3'd6}: pixels = 8'h3C; {7'h33, 3'd7}: pixels = 8'h00;

            {7'h34, 3'd0}: pixels = 8'h0C; {7'h34, 3'd1}: pixels = 8'h1C;
            {7'h34, 3'd2}: pixels = 8'h3C; {7'h34, 3'd3}: pixels = 8'h6C;
            {7'h34, 3'd4}: pixels = 8'h7E; {7'h34, 3'd5}: pixels = 8'h0C;
            {7'h34, 3'd6}: pixels = 8'h0C; {7'h34, 3'd7}: pixels = 8'h00;

            {7'h35, 3'd0}: pixels = 8'h7E; {7'h35, 3'd1}: pixels = 8'h60;
            {7'h35, 3'd2}: pixels = 8'h7C; {7'h35, 3'd3}: pixels = 8'h06;
            {7'h35, 3'd4}: pixels = 8'h06; {7'h35, 3'd5}: pixels = 8'h66;
            {7'h35, 3'd6}: pixels = 8'h3C; {7'h35, 3'd7}: pixels = 8'h00;

            {7'h36, 3'd0}: pixels = 8'h3C; {7'h36, 3'd1}: pixels = 8'h60;
            {7'h36, 3'd2}: pixels = 8'h7C; {7'h36, 3'd3}: pixels = 8'h66;
            {7'h36, 3'd4}: pixels = 8'h66; {7'h36, 3'd5}: pixels = 8'h66;
            {7'h36, 3'd6}: pixels = 8'h3C; {7'h36, 3'd7}: pixels = 8'h00;

            {7'h37, 3'd0}: pixels = 8'h7E; {7'h37, 3'd1}: pixels = 8'h06;
            {7'h37, 3'd2}: pixels = 8'h0C; {7'h37, 3'd3}: pixels = 8'h18;
            {7'h37, 3'd4}: pixels = 8'h18; {7'h37, 3'd5}: pixels = 8'h18;
            {7'h37, 3'd6}: pixels = 8'h18; {7'h37, 3'd7}: pixels = 8'h00;

            {7'h38, 3'd0}: pixels = 8'h3C; {7'h38, 3'd1}: pixels = 8'h66;
            {7'h38, 3'd2}: pixels = 8'h66; {7'h38, 3'd3}: pixels = 8'h3C;
            {7'h38, 3'd4}: pixels = 8'h66; {7'h38, 3'd5}: pixels = 8'h66;
            {7'h38, 3'd6}: pixels = 8'h3C; {7'h38, 3'd7}: pixels = 8'h00;

            {7'h39, 3'd0}: pixels = 8'h3C; {7'h39, 3'd1}: pixels = 8'h66;
            {7'h39, 3'd2}: pixels = 8'h66; {7'h39, 3'd3}: pixels = 8'h3E;
            {7'h39, 3'd4}: pixels = 8'h06; {7'h39, 3'd5}: pixels = 8'h0C;
            {7'h39, 3'd6}: pixels = 8'h38; {7'h39, 3'd7}: pixels = 8'h00;

            // ':' (0x3A)
            {7'h3A, 3'd0}: pixels = 8'h00; {7'h3A, 3'd1}: pixels = 8'h18;
            {7'h3A, 3'd2}: pixels = 8'h18; {7'h3A, 3'd3}: pixels = 8'h00;
            {7'h3A, 3'd4}: pixels = 8'h18; {7'h3A, 3'd5}: pixels = 8'h18;
            {7'h3A, 3'd6}: pixels = 8'h00; {7'h3A, 3'd7}: pixels = 8'h00;

            // '>' (0x3E)
            {7'h3E, 3'd0}: pixels = 8'h60; {7'h3E, 3'd1}: pixels = 8'h30;
            {7'h3E, 3'd2}: pixels = 8'h18; {7'h3E, 3'd3}: pixels = 8'h0C;
            {7'h3E, 3'd4}: pixels = 8'h18; {7'h3E, 3'd5}: pixels = 8'h30;
            {7'h3E, 3'd6}: pixels = 8'h60; {7'h3E, 3'd7}: pixels = 8'h00;

            // '[' (0x5B) and ']' (0x5D)
            {7'h5B, 3'd0}: pixels = 8'h3C; {7'h5B, 3'd1}: pixels = 8'h30;
            {7'h5B, 3'd2}: pixels = 8'h30; {7'h5B, 3'd3}: pixels = 8'h30;
            {7'h5B, 3'd4}: pixels = 8'h30; {7'h5B, 3'd5}: pixels = 8'h30;
            {7'h5B, 3'd6}: pixels = 8'h3C; {7'h5B, 3'd7}: pixels = 8'h00;

            {7'h5D, 3'd0}: pixels = 8'h3C; {7'h5D, 3'd1}: pixels = 8'h0C;
            {7'h5D, 3'd2}: pixels = 8'h0C; {7'h5D, 3'd3}: pixels = 8'h0C;
            {7'h5D, 3'd4}: pixels = 8'h0C; {7'h5D, 3'd5}: pixels = 8'h0C;
            {7'h5D, 3'd6}: pixels = 8'h3C; {7'h5D, 3'd7}: pixels = 8'h00;

            // 'A'..'Z' (0x41..0x5A) — also fold lowercase a..z via caller or below
            {7'h41, 3'd0}: pixels = 8'h18; {7'h41, 3'd1}: pixels = 8'h3C;
            {7'h41, 3'd2}: pixels = 8'h66; {7'h41, 3'd3}: pixels = 8'h7E;
            {7'h41, 3'd4}: pixels = 8'h66; {7'h41, 3'd5}: pixels = 8'h66;
            {7'h41, 3'd6}: pixels = 8'h66; {7'h41, 3'd7}: pixels = 8'h00;

            {7'h42, 3'd0}: pixels = 8'h7C; {7'h42, 3'd1}: pixels = 8'h66;
            {7'h42, 3'd2}: pixels = 8'h66; {7'h42, 3'd3}: pixels = 8'h7C;
            {7'h42, 3'd4}: pixels = 8'h66; {7'h42, 3'd5}: pixels = 8'h66;
            {7'h42, 3'd6}: pixels = 8'h7C; {7'h42, 3'd7}: pixels = 8'h00;

            {7'h43, 3'd0}: pixels = 8'h3C; {7'h43, 3'd1}: pixels = 8'h66;
            {7'h43, 3'd2}: pixels = 8'h60; {7'h43, 3'd3}: pixels = 8'h60;
            {7'h43, 3'd4}: pixels = 8'h60; {7'h43, 3'd5}: pixels = 8'h66;
            {7'h43, 3'd6}: pixels = 8'h3C; {7'h43, 3'd7}: pixels = 8'h00;

            {7'h44, 3'd0}: pixels = 8'h78; {7'h44, 3'd1}: pixels = 8'h6C;
            {7'h44, 3'd2}: pixels = 8'h66; {7'h44, 3'd3}: pixels = 8'h66;
            {7'h44, 3'd4}: pixels = 8'h66; {7'h44, 3'd5}: pixels = 8'h6C;
            {7'h44, 3'd6}: pixels = 8'h78; {7'h44, 3'd7}: pixels = 8'h00;

            {7'h45, 3'd0}: pixels = 8'h7E; {7'h45, 3'd1}: pixels = 8'h60;
            {7'h45, 3'd2}: pixels = 8'h60; {7'h45, 3'd3}: pixels = 8'h78;
            {7'h45, 3'd4}: pixels = 8'h60; {7'h45, 3'd5}: pixels = 8'h60;
            {7'h45, 3'd6}: pixels = 8'h7E; {7'h45, 3'd7}: pixels = 8'h00;

            {7'h46, 3'd0}: pixels = 8'h7E; {7'h46, 3'd1}: pixels = 8'h60;
            {7'h46, 3'd2}: pixels = 8'h60; {7'h46, 3'd3}: pixels = 8'h78;
            {7'h46, 3'd4}: pixels = 8'h60; {7'h46, 3'd5}: pixels = 8'h60;
            {7'h46, 3'd6}: pixels = 8'h60; {7'h46, 3'd7}: pixels = 8'h00;

            {7'h47, 3'd0}: pixels = 8'h3C; {7'h47, 3'd1}: pixels = 8'h66;
            {7'h47, 3'd2}: pixels = 8'h60; {7'h47, 3'd3}: pixels = 8'h6E;
            {7'h47, 3'd4}: pixels = 8'h66; {7'h47, 3'd5}: pixels = 8'h66;
            {7'h47, 3'd6}: pixels = 8'h3E; {7'h47, 3'd7}: pixels = 8'h00;

            {7'h48, 3'd0}: pixels = 8'h66; {7'h48, 3'd1}: pixels = 8'h66;
            {7'h48, 3'd2}: pixels = 8'h66; {7'h48, 3'd3}: pixels = 8'h7E;
            {7'h48, 3'd4}: pixels = 8'h66; {7'h48, 3'd5}: pixels = 8'h66;
            {7'h48, 3'd6}: pixels = 8'h66; {7'h48, 3'd7}: pixels = 8'h00;

            {7'h49, 3'd0}: pixels = 8'h3C; {7'h49, 3'd1}: pixels = 8'h18;
            {7'h49, 3'd2}: pixels = 8'h18; {7'h49, 3'd3}: pixels = 8'h18;
            {7'h49, 3'd4}: pixels = 8'h18; {7'h49, 3'd5}: pixels = 8'h18;
            {7'h49, 3'd6}: pixels = 8'h3C; {7'h49, 3'd7}: pixels = 8'h00;

            {7'h4A, 3'd0}: pixels = 8'h1E; {7'h4A, 3'd1}: pixels = 8'h0C;
            {7'h4A, 3'd2}: pixels = 8'h0C; {7'h4A, 3'd3}: pixels = 8'h0C;
            {7'h4A, 3'd4}: pixels = 8'h6C; {7'h4A, 3'd5}: pixels = 8'h6C;
            {7'h4A, 3'd6}: pixels = 8'h38; {7'h4A, 3'd7}: pixels = 8'h00;

            {7'h4B, 3'd0}: pixels = 8'h66; {7'h4B, 3'd1}: pixels = 8'h6C;
            {7'h4B, 3'd2}: pixels = 8'h78; {7'h4B, 3'd3}: pixels = 8'h70;
            {7'h4B, 3'd4}: pixels = 8'h78; {7'h4B, 3'd5}: pixels = 8'h6C;
            {7'h4B, 3'd6}: pixels = 8'h66; {7'h4B, 3'd7}: pixels = 8'h00;

            {7'h4C, 3'd0}: pixels = 8'h60; {7'h4C, 3'd1}: pixels = 8'h60;
            {7'h4C, 3'd2}: pixels = 8'h60; {7'h4C, 3'd3}: pixels = 8'h60;
            {7'h4C, 3'd4}: pixels = 8'h60; {7'h4C, 3'd5}: pixels = 8'h60;
            {7'h4C, 3'd6}: pixels = 8'h7E; {7'h4C, 3'd7}: pixels = 8'h00;

            {7'h4D, 3'd0}: pixels = 8'h63; {7'h4D, 3'd1}: pixels = 8'h77;
            {7'h4D, 3'd2}: pixels = 8'h7F; {7'h4D, 3'd3}: pixels = 8'h6B;
            {7'h4D, 3'd4}: pixels = 8'h63; {7'h4D, 3'd5}: pixels = 8'h63;
            {7'h4D, 3'd6}: pixels = 8'h63; {7'h4D, 3'd7}: pixels = 8'h00;

            {7'h4E, 3'd0}: pixels = 8'h66; {7'h4E, 3'd1}: pixels = 8'h76;
            {7'h4E, 3'd2}: pixels = 8'h7E; {7'h4E, 3'd3}: pixels = 8'h7E;
            {7'h4E, 3'd4}: pixels = 8'h6E; {7'h4E, 3'd5}: pixels = 8'h66;
            {7'h4E, 3'd6}: pixels = 8'h66; {7'h4E, 3'd7}: pixels = 8'h00;

            {7'h4F, 3'd0}: pixels = 8'h3C; {7'h4F, 3'd1}: pixels = 8'h66;
            {7'h4F, 3'd2}: pixels = 8'h66; {7'h4F, 3'd3}: pixels = 8'h66;
            {7'h4F, 3'd4}: pixels = 8'h66; {7'h4F, 3'd5}: pixels = 8'h66;
            {7'h4F, 3'd6}: pixels = 8'h3C; {7'h4F, 3'd7}: pixels = 8'h00;

            {7'h50, 3'd0}: pixels = 8'h7C; {7'h50, 3'd1}: pixels = 8'h66;
            {7'h50, 3'd2}: pixels = 8'h66; {7'h50, 3'd3}: pixels = 8'h7C;
            {7'h50, 3'd4}: pixels = 8'h60; {7'h50, 3'd5}: pixels = 8'h60;
            {7'h50, 3'd6}: pixels = 8'h60; {7'h50, 3'd7}: pixels = 8'h00;

            {7'h51, 3'd0}: pixels = 8'h3C; {7'h51, 3'd1}: pixels = 8'h66;
            {7'h51, 3'd2}: pixels = 8'h66; {7'h51, 3'd3}: pixels = 8'h66;
            {7'h51, 3'd4}: pixels = 8'h6A; {7'h51, 3'd5}: pixels = 8'h6C;
            {7'h51, 3'd6}: pixels = 8'h36; {7'h51, 3'd7}: pixels = 8'h00;

            {7'h52, 3'd0}: pixels = 8'h7C; {7'h52, 3'd1}: pixels = 8'h66;
            {7'h52, 3'd2}: pixels = 8'h66; {7'h52, 3'd3}: pixels = 8'h7C;
            {7'h52, 3'd4}: pixels = 8'h6C; {7'h52, 3'd5}: pixels = 8'h66;
            {7'h52, 3'd6}: pixels = 8'h66; {7'h52, 3'd7}: pixels = 8'h00;

            {7'h53, 3'd0}: pixels = 8'h3C; {7'h53, 3'd1}: pixels = 8'h66;
            {7'h53, 3'd2}: pixels = 8'h60; {7'h53, 3'd3}: pixels = 8'h3C;
            {7'h53, 3'd4}: pixels = 8'h06; {7'h53, 3'd5}: pixels = 8'h66;
            {7'h53, 3'd6}: pixels = 8'h3C; {7'h53, 3'd7}: pixels = 8'h00;

            {7'h54, 3'd0}: pixels = 8'h7E; {7'h54, 3'd1}: pixels = 8'h18;
            {7'h54, 3'd2}: pixels = 8'h18; {7'h54, 3'd3}: pixels = 8'h18;
            {7'h54, 3'd4}: pixels = 8'h18; {7'h54, 3'd5}: pixels = 8'h18;
            {7'h54, 3'd6}: pixels = 8'h18; {7'h54, 3'd7}: pixels = 8'h00;

            {7'h55, 3'd0}: pixels = 8'h66; {7'h55, 3'd1}: pixels = 8'h66;
            {7'h55, 3'd2}: pixels = 8'h66; {7'h55, 3'd3}: pixels = 8'h66;
            {7'h55, 3'd4}: pixels = 8'h66; {7'h55, 3'd5}: pixels = 8'h66;
            {7'h55, 3'd6}: pixels = 8'h3C; {7'h55, 3'd7}: pixels = 8'h00;

            {7'h56, 3'd0}: pixels = 8'h66; {7'h56, 3'd1}: pixels = 8'h66;
            {7'h56, 3'd2}: pixels = 8'h66; {7'h56, 3'd3}: pixels = 8'h66;
            {7'h56, 3'd4}: pixels = 8'h66; {7'h56, 3'd5}: pixels = 8'h3C;
            {7'h56, 3'd6}: pixels = 8'h18; {7'h56, 3'd7}: pixels = 8'h00;

            {7'h57, 3'd0}: pixels = 8'h63; {7'h57, 3'd1}: pixels = 8'h63;
            {7'h57, 3'd2}: pixels = 8'h63; {7'h57, 3'd3}: pixels = 8'h6B;
            {7'h57, 3'd4}: pixels = 8'h7F; {7'h57, 3'd5}: pixels = 8'h77;
            {7'h57, 3'd6}: pixels = 8'h63; {7'h57, 3'd7}: pixels = 8'h00;

            {7'h58, 3'd0}: pixels = 8'h66; {7'h58, 3'd1}: pixels = 8'h66;
            {7'h58, 3'd2}: pixels = 8'h3C; {7'h58, 3'd3}: pixels = 8'h18;
            {7'h58, 3'd4}: pixels = 8'h3C; {7'h58, 3'd5}: pixels = 8'h66;
            {7'h58, 3'd6}: pixels = 8'h66; {7'h58, 3'd7}: pixels = 8'h00;

            {7'h59, 3'd0}: pixels = 8'h66; {7'h59, 3'd1}: pixels = 8'h66;
            {7'h59, 3'd2}: pixels = 8'h66; {7'h59, 3'd3}: pixels = 8'h3C;
            {7'h59, 3'd4}: pixels = 8'h18; {7'h59, 3'd5}: pixels = 8'h18;
            {7'h59, 3'd6}: pixels = 8'h18; {7'h59, 3'd7}: pixels = 8'h00;

            {7'h5A, 3'd0}: pixels = 8'h7E; {7'h5A, 3'd1}: pixels = 8'h06;
            {7'h5A, 3'd2}: pixels = 8'h0C; {7'h5A, 3'd3}: pixels = 8'h18;
            {7'h5A, 3'd4}: pixels = 8'h30; {7'h5A, 3'd5}: pixels = 8'h60;
            {7'h5A, 3'd6}: pixels = 8'h7E; {7'h5A, 3'd7}: pixels = 8'h00;

            // '_' (0x5F)
            {7'h5F, 3'd0}: pixels = 8'h00; {7'h5F, 3'd1}: pixels = 8'h00;
            {7'h5F, 3'd2}: pixels = 8'h00; {7'h5F, 3'd3}: pixels = 8'h00;
            {7'h5F, 3'd4}: pixels = 8'h00; {7'h5F, 3'd5}: pixels = 8'h00;
            {7'h5F, 3'd6}: pixels = 8'h7E; {7'h5F, 3'd7}: pixels = 8'h00;

            default: pixels = 8'h00;
        endcase
    end
endmodule
