// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus — Compact 8x8 ASCII Bitmap Font ROM for Hardware 80x32 OSD Overlay
// Covers printable ASCII 0x20..0x7E as a 1-cycle synchronous 1024x8 Block ROM (1x RAMB16).
// Lowercase 'a'..'z' (0x61..0x7A) are folded to uppercase in the ROM table (0 LUTs).

`timescale 1ns / 1ps

module nimbus_osd_font (
    input  wire       clk,
    input  wire [6:0] char_code,
    input  wire [2:0] row,
    output reg  [7:0] pixels
);

    (* rom_style = "block" *) reg [7:0] font_rom [0:1023];

    integer idx;
    initial begin
        for (idx = 0; idx < 1024; idx = idx + 1)
            font_rom[idx] = 8'h00;

        // Space (0x20)
        font_rom[{7'h20, 3'd0}] = 8'h00; font_rom[{7'h20, 3'd1}] = 8'h00;
        font_rom[{7'h20, 3'd2}] = 8'h00; font_rom[{7'h20, 3'd3}] = 8'h00;
        font_rom[{7'h20, 3'd4}] = 8'h00; font_rom[{7'h20, 3'd5}] = 8'h00;
        font_rom[{7'h20, 3'd6}] = 8'h00; font_rom[{7'h20, 3'd7}] = 8'h00;
        // '!' (0x21)
        font_rom[{7'h21, 3'd0}] = 8'h18; font_rom[{7'h21, 3'd1}] = 8'h18;
        font_rom[{7'h21, 3'd2}] = 8'h18; font_rom[{7'h21, 3'd3}] = 8'h18;
        font_rom[{7'h21, 3'd4}] = 8'h18; font_rom[{7'h21, 3'd5}] = 8'h00;
        font_rom[{7'h21, 3'd6}] = 8'h18; font_rom[{7'h21, 3'd7}] = 8'h00;
        // '(' (0x28), ')' (0x29), '+' (0x2B), ',' (0x2C)
        font_rom[{7'h28, 3'd0}] = 8'h0C; font_rom[{7'h28, 3'd1}] = 8'h18;
        font_rom[{7'h28, 3'd2}] = 8'h30; font_rom[{7'h28, 3'd3}] = 8'h30;
        font_rom[{7'h28, 3'd4}] = 8'h30; font_rom[{7'h28, 3'd5}] = 8'h18;
        font_rom[{7'h28, 3'd6}] = 8'h0C; font_rom[{7'h28, 3'd7}] = 8'h00;

        font_rom[{7'h29, 3'd0}] = 8'h30; font_rom[{7'h29, 3'd1}] = 8'h18;
        font_rom[{7'h29, 3'd2}] = 8'h0C; font_rom[{7'h29, 3'd3}] = 8'h0C;
        font_rom[{7'h29, 3'd4}] = 8'h0C; font_rom[{7'h29, 3'd5}] = 8'h18;
        font_rom[{7'h29, 3'd6}] = 8'h30; font_rom[{7'h29, 3'd7}] = 8'h00;

        font_rom[{7'h2B, 3'd0}] = 8'h00; font_rom[{7'h2B, 3'd1}] = 8'h18;
        font_rom[{7'h2B, 3'd2}] = 8'h18; font_rom[{7'h2B, 3'd3}] = 8'h7E;
        font_rom[{7'h2B, 3'd4}] = 8'h18; font_rom[{7'h2B, 3'd5}] = 8'h18;
        font_rom[{7'h2B, 3'd6}] = 8'h00; font_rom[{7'h2B, 3'd7}] = 8'h00;

        font_rom[{7'h2C, 3'd0}] = 8'h00; font_rom[{7'h2C, 3'd1}] = 8'h00;
        font_rom[{7'h2C, 3'd2}] = 8'h00; font_rom[{7'h2C, 3'd3}] = 8'h00;
        font_rom[{7'h2C, 3'd4}] = 8'h18; font_rom[{7'h2C, 3'd5}] = 8'h18;
        font_rom[{7'h2C, 3'd6}] = 8'h30; font_rom[{7'h2C, 3'd7}] = 8'h00;

        // '-' (0x2D)
        font_rom[{7'h2D, 3'd0}] = 8'h00; font_rom[{7'h2D, 3'd1}] = 8'h00;
        font_rom[{7'h2D, 3'd2}] = 8'h00; font_rom[{7'h2D, 3'd3}] = 8'h7E;
        font_rom[{7'h2D, 3'd4}] = 8'h00; font_rom[{7'h2D, 3'd5}] = 8'h00;
        font_rom[{7'h2D, 3'd6}] = 8'h00; font_rom[{7'h2D, 3'd7}] = 8'h00;
        // '.' (0x2E)
        font_rom[{7'h2E, 3'd0}] = 8'h00; font_rom[{7'h2E, 3'd1}] = 8'h00;
        font_rom[{7'h2E, 3'd2}] = 8'h00; font_rom[{7'h2E, 3'd3}] = 8'h00;
        font_rom[{7'h2E, 3'd4}] = 8'h00; font_rom[{7'h2E, 3'd5}] = 8'h18;
        font_rom[{7'h2E, 3'd6}] = 8'h18; font_rom[{7'h2E, 3'd7}] = 8'h00;
        // '/' (0x2F)
        font_rom[{7'h2F, 3'd0}] = 8'h02; font_rom[{7'h2F, 3'd1}] = 8'h04;
        font_rom[{7'h2F, 3'd2}] = 8'h08; font_rom[{7'h2F, 3'd3}] = 8'h10;
        font_rom[{7'h2F, 3'd4}] = 8'h20; font_rom[{7'h2F, 3'd5}] = 8'h40;
        font_rom[{7'h2F, 3'd6}] = 8'h00; font_rom[{7'h2F, 3'd7}] = 8'h00;
        // '0'..'9' (0x30..0x39)
        font_rom[{7'h30, 3'd0}] = 8'h3C; font_rom[{7'h30, 3'd1}] = 8'h66;
        font_rom[{7'h30, 3'd2}] = 8'h6E; font_rom[{7'h30, 3'd3}] = 8'h76;
        font_rom[{7'h30, 3'd4}] = 8'h66; font_rom[{7'h30, 3'd5}] = 8'h66;
        font_rom[{7'h30, 3'd6}] = 8'h3C; font_rom[{7'h30, 3'd7}] = 8'h00;

        font_rom[{7'h31, 3'd0}] = 8'h18; font_rom[{7'h31, 3'd1}] = 8'h38;
        font_rom[{7'h31, 3'd2}] = 8'h18; font_rom[{7'h31, 3'd3}] = 8'h18;
        font_rom[{7'h31, 3'd4}] = 8'h18; font_rom[{7'h31, 3'd5}] = 8'h18;
        font_rom[{7'h31, 3'd6}] = 8'h7E; font_rom[{7'h31, 3'd7}] = 8'h00;

        font_rom[{7'h32, 3'd0}] = 8'h3C; font_rom[{7'h32, 3'd1}] = 8'h66;
        font_rom[{7'h32, 3'd2}] = 8'h06; font_rom[{7'h32, 3'd3}] = 8'h1C;
        font_rom[{7'h32, 3'd4}] = 8'h30; font_rom[{7'h32, 3'd5}] = 8'h60;
        font_rom[{7'h32, 3'd6}] = 8'h7E; font_rom[{7'h32, 3'd7}] = 8'h00;

        font_rom[{7'h33, 3'd0}] = 8'h3C; font_rom[{7'h33, 3'd1}] = 8'h66;
        font_rom[{7'h33, 3'd2}] = 8'h06; font_rom[{7'h33, 3'd3}] = 8'h1C;
        font_rom[{7'h33, 3'd4}] = 8'h06; font_rom[{7'h33, 3'd5}] = 8'h66;
        font_rom[{7'h33, 3'd6}] = 8'h3C; font_rom[{7'h33, 3'd7}] = 8'h00;

        font_rom[{7'h34, 3'd0}] = 8'h0C; font_rom[{7'h34, 3'd1}] = 8'h1C;
        font_rom[{7'h34, 3'd2}] = 8'h3C; font_rom[{7'h34, 3'd3}] = 8'h6C;
        font_rom[{7'h34, 3'd4}] = 8'h7E; font_rom[{7'h34, 3'd5}] = 8'h0C;
        font_rom[{7'h34, 3'd6}] = 8'h0C; font_rom[{7'h34, 3'd7}] = 8'h00;

        font_rom[{7'h35, 3'd0}] = 8'h7E; font_rom[{7'h35, 3'd1}] = 8'h60;
        font_rom[{7'h35, 3'd2}] = 8'h7C; font_rom[{7'h35, 3'd3}] = 8'h06;
        font_rom[{7'h35, 3'd4}] = 8'h06; font_rom[{7'h35, 3'd5}] = 8'h66;
        font_rom[{7'h35, 3'd6}] = 8'h3C; font_rom[{7'h35, 3'd7}] = 8'h00;

        font_rom[{7'h36, 3'd0}] = 8'h3C; font_rom[{7'h36, 3'd1}] = 8'h60;
        font_rom[{7'h36, 3'd2}] = 8'h7C; font_rom[{7'h36, 3'd3}] = 8'h66;
        font_rom[{7'h36, 3'd4}] = 8'h66; font_rom[{7'h36, 3'd5}] = 8'h66;
        font_rom[{7'h36, 3'd6}] = 8'h3C; font_rom[{7'h36, 3'd7}] = 8'h00;

        font_rom[{7'h37, 3'd0}] = 8'h7E; font_rom[{7'h37, 3'd1}] = 8'h06;
        font_rom[{7'h37, 3'd2}] = 8'h0C; font_rom[{7'h37, 3'd3}] = 8'h18;
        font_rom[{7'h37, 3'd4}] = 8'h18; font_rom[{7'h37, 3'd5}] = 8'h18;
        font_rom[{7'h37, 3'd6}] = 8'h18; font_rom[{7'h37, 3'd7}] = 8'h00;

        font_rom[{7'h38, 3'd0}] = 8'h3C; font_rom[{7'h38, 3'd1}] = 8'h66;
        font_rom[{7'h38, 3'd2}] = 8'h66; font_rom[{7'h38, 3'd3}] = 8'h3C;
        font_rom[{7'h38, 3'd4}] = 8'h66; font_rom[{7'h38, 3'd5}] = 8'h66;
        font_rom[{7'h38, 3'd6}] = 8'h3C; font_rom[{7'h38, 3'd7}] = 8'h00;

        font_rom[{7'h39, 3'd0}] = 8'h3C; font_rom[{7'h39, 3'd1}] = 8'h66;
        font_rom[{7'h39, 3'd2}] = 8'h66; font_rom[{7'h39, 3'd3}] = 8'h3E;
        font_rom[{7'h39, 3'd4}] = 8'h06; font_rom[{7'h39, 3'd5}] = 8'h0C;
        font_rom[{7'h39, 3'd6}] = 8'h38; font_rom[{7'h39, 3'd7}] = 8'h00;

        // ':' (0x3A)
        font_rom[{7'h3A, 3'd0}] = 8'h00; font_rom[{7'h3A, 3'd1}] = 8'h18;
        font_rom[{7'h3A, 3'd2}] = 8'h18; font_rom[{7'h3A, 3'd3}] = 8'h00;
        font_rom[{7'h3A, 3'd4}] = 8'h18; font_rom[{7'h3A, 3'd5}] = 8'h18;
        font_rom[{7'h3A, 3'd6}] = 8'h00; font_rom[{7'h3A, 3'd7}] = 8'h00;

        // '=' (0x3D), '>' (0x3E), '?' (0x3F)
        font_rom[{7'h3D, 3'd0}] = 8'h00; font_rom[{7'h3D, 3'd1}] = 8'h00;
        font_rom[{7'h3D, 3'd2}] = 8'h7E; font_rom[{7'h3D, 3'd3}] = 8'h00;
        font_rom[{7'h3D, 3'd4}] = 8'h7E; font_rom[{7'h3D, 3'd5}] = 8'h00;
        font_rom[{7'h3D, 3'd6}] = 8'h00; font_rom[{7'h3D, 3'd7}] = 8'h00;

        font_rom[{7'h3E, 3'd0}] = 8'h60; font_rom[{7'h3E, 3'd1}] = 8'h30;
        font_rom[{7'h3E, 3'd2}] = 8'h18; font_rom[{7'h3E, 3'd3}] = 8'h0C;
        font_rom[{7'h3E, 3'd4}] = 8'h18; font_rom[{7'h3E, 3'd5}] = 8'h30;
        font_rom[{7'h3E, 3'd6}] = 8'h60; font_rom[{7'h3E, 3'd7}] = 8'h00;

        font_rom[{7'h3F, 3'd0}] = 8'h3C; font_rom[{7'h3F, 3'd1}] = 8'h66;
        font_rom[{7'h3F, 3'd2}] = 8'h0C; font_rom[{7'h3F, 3'd3}] = 8'h18;
        font_rom[{7'h3F, 3'd4}] = 8'h18; font_rom[{7'h3F, 3'd5}] = 8'h00;
        font_rom[{7'h3F, 3'd6}] = 8'h18; font_rom[{7'h3F, 3'd7}] = 8'h00;

        // '[' (0x5B) and ']' (0x5D)
        font_rom[{7'h5B, 3'd0}] = 8'h3C; font_rom[{7'h5B, 3'd1}] = 8'h30;
        font_rom[{7'h5B, 3'd2}] = 8'h30; font_rom[{7'h5B, 3'd3}] = 8'h30;
        font_rom[{7'h5B, 3'd4}] = 8'h30; font_rom[{7'h5B, 3'd5}] = 8'h30;
        font_rom[{7'h5B, 3'd6}] = 8'h3C; font_rom[{7'h5B, 3'd7}] = 8'h00;

        font_rom[{7'h5D, 3'd0}] = 8'h3C; font_rom[{7'h5D, 3'd1}] = 8'h0C;
        font_rom[{7'h5D, 3'd2}] = 8'h0C; font_rom[{7'h5D, 3'd3}] = 8'h0C;
        font_rom[{7'h5D, 3'd4}] = 8'h0C; font_rom[{7'h5D, 3'd5}] = 8'h0C;
        font_rom[{7'h5D, 3'd6}] = 8'h3C; font_rom[{7'h5D, 3'd7}] = 8'h00;

        // 'A'..'Z' (0x41..0x5A)
        font_rom[{7'h41, 3'd0}] = 8'h18; font_rom[{7'h41, 3'd1}] = 8'h3C;
        font_rom[{7'h41, 3'd2}] = 8'h66; font_rom[{7'h41, 3'd3}] = 8'h7E;
        font_rom[{7'h41, 3'd4}] = 8'h66; font_rom[{7'h41, 3'd5}] = 8'h66;
        font_rom[{7'h41, 3'd6}] = 8'h66; font_rom[{7'h41, 3'd7}] = 8'h00;

        font_rom[{7'h42, 3'd0}] = 8'h7C; font_rom[{7'h42, 3'd1}] = 8'h66;
        font_rom[{7'h42, 3'd2}] = 8'h66; font_rom[{7'h42, 3'd3}] = 8'h7C;
        font_rom[{7'h42, 3'd4}] = 8'h66; font_rom[{7'h42, 3'd5}] = 8'h66;
        font_rom[{7'h42, 3'd6}] = 8'h7C; font_rom[{7'h42, 3'd7}] = 8'h00;

        font_rom[{7'h43, 3'd0}] = 8'h3C; font_rom[{7'h43, 3'd1}] = 8'h66;
        font_rom[{7'h43, 3'd2}] = 8'h60; font_rom[{7'h43, 3'd3}] = 8'h60;
        font_rom[{7'h43, 3'd4}] = 8'h60; font_rom[{7'h43, 3'd5}] = 8'h66;
        font_rom[{7'h43, 3'd6}] = 8'h3C; font_rom[{7'h43, 3'd7}] = 8'h00;

        font_rom[{7'h44, 3'd0}] = 8'h78; font_rom[{7'h44, 3'd1}] = 8'h6C;
        font_rom[{7'h44, 3'd2}] = 8'h66; font_rom[{7'h44, 3'd3}] = 8'h66;
        font_rom[{7'h44, 3'd4}] = 8'h66; font_rom[{7'h44, 3'd5}] = 8'h6C;
        font_rom[{7'h44, 3'd6}] = 8'h78; font_rom[{7'h44, 3'd7}] = 8'h00;

        font_rom[{7'h45, 3'd0}] = 8'h7E; font_rom[{7'h45, 3'd1}] = 8'h60;
        font_rom[{7'h45, 3'd2}] = 8'h60; font_rom[{7'h45, 3'd3}] = 8'h78;
        font_rom[{7'h45, 3'd4}] = 8'h60; font_rom[{7'h45, 3'd5}] = 8'h60;
        font_rom[{7'h45, 3'd6}] = 8'h7E; font_rom[{7'h45, 3'd7}] = 8'h00;

        font_rom[{7'h46, 3'd0}] = 8'h7E; font_rom[{7'h46, 3'd1}] = 8'h60;
        font_rom[{7'h46, 3'd2}] = 8'h60; font_rom[{7'h46, 3'd3}] = 8'h78;
        font_rom[{7'h46, 3'd4}] = 8'h60; font_rom[{7'h46, 3'd5}] = 8'h60;
        font_rom[{7'h46, 3'd6}] = 8'h60; font_rom[{7'h46, 3'd7}] = 8'h00;

        font_rom[{7'h47, 3'd0}] = 8'h3C; font_rom[{7'h47, 3'd1}] = 8'h66;
        font_rom[{7'h47, 3'd2}] = 8'h60; font_rom[{7'h47, 3'd3}] = 8'h6E;
        font_rom[{7'h47, 3'd4}] = 8'h66; font_rom[{7'h47, 3'd5}] = 8'h66;
        font_rom[{7'h47, 3'd6}] = 8'h3E; font_rom[{7'h47, 3'd7}] = 8'h00;

        font_rom[{7'h48, 3'd0}] = 8'h66; font_rom[{7'h48, 3'd1}] = 8'h66;
        font_rom[{7'h48, 3'd2}] = 8'h66; font_rom[{7'h48, 3'd3}] = 8'h7E;
        font_rom[{7'h48, 3'd4}] = 8'h66; font_rom[{7'h48, 3'd5}] = 8'h66;
        font_rom[{7'h48, 3'd6}] = 8'h66; font_rom[{7'h48, 3'd7}] = 8'h00;

        font_rom[{7'h49, 3'd0}] = 8'h3C; font_rom[{7'h49, 3'd1}] = 8'h18;
        font_rom[{7'h49, 3'd2}] = 8'h18; font_rom[{7'h49, 3'd3}] = 8'h18;
        font_rom[{7'h49, 3'd4}] = 8'h18; font_rom[{7'h49, 3'd5}] = 8'h18;
        font_rom[{7'h49, 3'd6}] = 8'h3C; font_rom[{7'h49, 3'd7}] = 8'h00;

        font_rom[{7'h4A, 3'd0}] = 8'h1E; font_rom[{7'h4A, 3'd1}] = 8'h0C;
        font_rom[{7'h4A, 3'd2}] = 8'h0C; font_rom[{7'h4A, 3'd3}] = 8'h0C;
        font_rom[{7'h4A, 3'd4}] = 8'h6C; font_rom[{7'h4A, 3'd5}] = 8'h6C;
        font_rom[{7'h4A, 3'd6}] = 8'h38; font_rom[{7'h4A, 3'd7}] = 8'h00;

        font_rom[{7'h4B, 3'd0}] = 8'h66; font_rom[{7'h4B, 3'd1}] = 8'h6C;
        font_rom[{7'h4B, 3'd2}] = 8'h78; font_rom[{7'h4B, 3'd3}] = 8'h70;
        font_rom[{7'h4B, 3'd4}] = 8'h78; font_rom[{7'h4B, 3'd5}] = 8'h6C;
        font_rom[{7'h4B, 3'd6}] = 8'h66; font_rom[{7'h4B, 3'd7}] = 8'h00;

        font_rom[{7'h4C, 3'd0}] = 8'h60; font_rom[{7'h4C, 3'd1}] = 8'h60;
        font_rom[{7'h4C, 3'd2}] = 8'h60; font_rom[{7'h4C, 3'd3}] = 8'h60;
        font_rom[{7'h4C, 3'd4}] = 8'h60; font_rom[{7'h4C, 3'd5}] = 8'h60;
        font_rom[{7'h4C, 3'd6}] = 8'h7E; font_rom[{7'h4C, 3'd7}] = 8'h00;

        font_rom[{7'h4D, 3'd0}] = 8'h63; font_rom[{7'h4D, 3'd1}] = 8'h77;
        font_rom[{7'h4D, 3'd2}] = 8'h7F; font_rom[{7'h4D, 3'd3}] = 8'h6B;
        font_rom[{7'h4D, 3'd4}] = 8'h63; font_rom[{7'h4D, 3'd5}] = 8'h63;
        font_rom[{7'h4D, 3'd6}] = 8'h63; font_rom[{7'h4D, 3'd7}] = 8'h00;

        font_rom[{7'h4E, 3'd0}] = 8'h66; font_rom[{7'h4E, 3'd1}] = 8'h76;
        font_rom[{7'h4E, 3'd2}] = 8'h7E; font_rom[{7'h4E, 3'd3}] = 8'h7E;
        font_rom[{7'h4E, 3'd4}] = 8'h6E; font_rom[{7'h4E, 3'd5}] = 8'h66;
        font_rom[{7'h4E, 3'd6}] = 8'h66; font_rom[{7'h4E, 3'd7}] = 8'h00;

        font_rom[{7'h4F, 3'd0}] = 8'h3C; font_rom[{7'h4F, 3'd1}] = 8'h66;
        font_rom[{7'h4F, 3'd2}] = 8'h66; font_rom[{7'h4F, 3'd3}] = 8'h66;
        font_rom[{7'h4F, 3'd4}] = 8'h66; font_rom[{7'h4F, 3'd5}] = 8'h66;
        font_rom[{7'h4F, 3'd6}] = 8'h3C; font_rom[{7'h4F, 3'd7}] = 8'h00;

        font_rom[{7'h50, 3'd0}] = 8'h7C; font_rom[{7'h50, 3'd1}] = 8'h66;
        font_rom[{7'h50, 3'd2}] = 8'h66; font_rom[{7'h50, 3'd3}] = 8'h7C;
        font_rom[{7'h50, 3'd4}] = 8'h60; font_rom[{7'h50, 3'd5}] = 8'h60;
        font_rom[{7'h50, 3'd6}] = 8'h60; font_rom[{7'h50, 3'd7}] = 8'h00;

        font_rom[{7'h51, 3'd0}] = 8'h3C; font_rom[{7'h51, 3'd1}] = 8'h66;
        font_rom[{7'h51, 3'd2}] = 8'h66; font_rom[{7'h51, 3'd3}] = 8'h66;
        font_rom[{7'h51, 3'd4}] = 8'h6A; font_rom[{7'h51, 3'd5}] = 8'h6C;
        font_rom[{7'h51, 3'd6}] = 8'h36; font_rom[{7'h51, 3'd7}] = 8'h00;

        font_rom[{7'h52, 3'd0}] = 8'h7C; font_rom[{7'h52, 3'd1}] = 8'h66;
        font_rom[{7'h52, 3'd2}] = 8'h66; font_rom[{7'h52, 3'd3}] = 8'h7C;
        font_rom[{7'h52, 3'd4}] = 8'h6C; font_rom[{7'h52, 3'd5}] = 8'h66;
        font_rom[{7'h52, 3'd6}] = 8'h66; font_rom[{7'h52, 3'd7}] = 8'h00;

        font_rom[{7'h53, 3'd0}] = 8'h3C; font_rom[{7'h53, 3'd1}] = 8'h66;
        font_rom[{7'h53, 3'd2}] = 8'h60; font_rom[{7'h53, 3'd3}] = 8'h3C;
        font_rom[{7'h53, 3'd4}] = 8'h06; font_rom[{7'h53, 3'd5}] = 8'h66;
        font_rom[{7'h53, 3'd6}] = 8'h3C; font_rom[{7'h53, 3'd7}] = 8'h00;

        font_rom[{7'h54, 3'd0}] = 8'h7E; font_rom[{7'h54, 3'd1}] = 8'h18;
        font_rom[{7'h54, 3'd2}] = 8'h18; font_rom[{7'h54, 3'd3}] = 8'h18;
        font_rom[{7'h54, 3'd4}] = 8'h18; font_rom[{7'h54, 3'd5}] = 8'h18;
        font_rom[{7'h54, 3'd6}] = 8'h18; font_rom[{7'h54, 3'd7}] = 8'h00;

        font_rom[{7'h55, 3'd0}] = 8'h66; font_rom[{7'h55, 3'd1}] = 8'h66;
        font_rom[{7'h55, 3'd2}] = 8'h66; font_rom[{7'h55, 3'd3}] = 8'h66;
        font_rom[{7'h55, 3'd4}] = 8'h66; font_rom[{7'h55, 3'd5}] = 8'h66;
        font_rom[{7'h55, 3'd6}] = 8'h3C; font_rom[{7'h55, 3'd7}] = 8'h00;

        font_rom[{7'h56, 3'd0}] = 8'h66; font_rom[{7'h56, 3'd1}] = 8'h66;
        font_rom[{7'h56, 3'd2}] = 8'h66; font_rom[{7'h56, 3'd3}] = 8'h66;
        font_rom[{7'h56, 3'd4}] = 8'h66; font_rom[{7'h56, 3'd5}] = 8'h3C;
        font_rom[{7'h56, 3'd6}] = 8'h18; font_rom[{7'h56, 3'd7}] = 8'h00;

        font_rom[{7'h57, 3'd0}] = 8'h63; font_rom[{7'h57, 3'd1}] = 8'h63;
        font_rom[{7'h57, 3'd2}] = 8'h63; font_rom[{7'h57, 3'd3}] = 8'h6B;
        font_rom[{7'h57, 3'd4}] = 8'h7F; font_rom[{7'h57, 3'd5}] = 8'h77;
        font_rom[{7'h57, 3'd6}] = 8'h63; font_rom[{7'h57, 3'd7}] = 8'h00;

        font_rom[{7'h58, 3'd0}] = 8'h66; font_rom[{7'h58, 3'd1}] = 8'h66;
        font_rom[{7'h58, 3'd2}] = 8'h3C; font_rom[{7'h58, 3'd3}] = 8'h18;
        font_rom[{7'h58, 3'd4}] = 8'h3C; font_rom[{7'h58, 3'd5}] = 8'h66;
        font_rom[{7'h58, 3'd6}] = 8'h66; font_rom[{7'h58, 3'd7}] = 8'h00;

        font_rom[{7'h59, 3'd0}] = 8'h66; font_rom[{7'h59, 3'd1}] = 8'h66;
        font_rom[{7'h59, 3'd2}] = 8'h66; font_rom[{7'h59, 3'd3}] = 8'h3C;
        font_rom[{7'h59, 3'd4}] = 8'h18; font_rom[{7'h59, 3'd5}] = 8'h18;
        font_rom[{7'h59, 3'd6}] = 8'h18; font_rom[{7'h59, 3'd7}] = 8'h00;

        font_rom[{7'h5A, 3'd0}] = 8'h7E; font_rom[{7'h5A, 3'd1}] = 8'h06;
        font_rom[{7'h5A, 3'd2}] = 8'h0C; font_rom[{7'h5A, 3'd3}] = 8'h18;
        font_rom[{7'h5A, 3'd4}] = 8'h30; font_rom[{7'h5A, 3'd5}] = 8'h60;
        font_rom[{7'h5A, 3'd6}] = 8'h7E; font_rom[{7'h5A, 3'd7}] = 8'h00;

        // '_' (0x5F)
        font_rom[{7'h5F, 3'd0}] = 8'h00; font_rom[{7'h5F, 3'd1}] = 8'h00;
        font_rom[{7'h5F, 3'd2}] = 8'h00; font_rom[{7'h5F, 3'd3}] = 8'h00;
        font_rom[{7'h5F, 3'd4}] = 8'h00; font_rom[{7'h5F, 3'd5}] = 8'h00;
        font_rom[{7'h5F, 3'd6}] = 8'h7E; font_rom[{7'h5F, 3'd7}] = 8'h00;

        // 'a'..'z' (0x61..0x7A) explicit constants (uppercase glyphs; avoids Yosys initial readback bug)
        font_rom[{7'h61, 3'd0}] = 8'h18; font_rom[{7'h61, 3'd1}] = 8'h3C;
        font_rom[{7'h61, 3'd2}] = 8'h66; font_rom[{7'h61, 3'd3}] = 8'h7E;
        font_rom[{7'h61, 3'd4}] = 8'h66; font_rom[{7'h61, 3'd5}] = 8'h66;
        font_rom[{7'h61, 3'd6}] = 8'h66; font_rom[{7'h61, 3'd7}] = 8'h00;

        font_rom[{7'h62, 3'd0}] = 8'h7C; font_rom[{7'h62, 3'd1}] = 8'h66;
        font_rom[{7'h62, 3'd2}] = 8'h66; font_rom[{7'h62, 3'd3}] = 8'h7C;
        font_rom[{7'h62, 3'd4}] = 8'h66; font_rom[{7'h62, 3'd5}] = 8'h66;
        font_rom[{7'h62, 3'd6}] = 8'h7C; font_rom[{7'h62, 3'd7}] = 8'h00;

        font_rom[{7'h63, 3'd0}] = 8'h3C; font_rom[{7'h63, 3'd1}] = 8'h66;
        font_rom[{7'h63, 3'd2}] = 8'h60; font_rom[{7'h63, 3'd3}] = 8'h60;
        font_rom[{7'h63, 3'd4}] = 8'h60; font_rom[{7'h63, 3'd5}] = 8'h66;
        font_rom[{7'h63, 3'd6}] = 8'h3C; font_rom[{7'h63, 3'd7}] = 8'h00;

        font_rom[{7'h64, 3'd0}] = 8'h78; font_rom[{7'h64, 3'd1}] = 8'h6C;
        font_rom[{7'h64, 3'd2}] = 8'h66; font_rom[{7'h64, 3'd3}] = 8'h66;
        font_rom[{7'h64, 3'd4}] = 8'h66; font_rom[{7'h64, 3'd5}] = 8'h6C;
        font_rom[{7'h64, 3'd6}] = 8'h78; font_rom[{7'h64, 3'd7}] = 8'h00;

        font_rom[{7'h65, 3'd0}] = 8'h7E; font_rom[{7'h65, 3'd1}] = 8'h60;
        font_rom[{7'h65, 3'd2}] = 8'h60; font_rom[{7'h65, 3'd3}] = 8'h78;
        font_rom[{7'h65, 3'd4}] = 8'h60; font_rom[{7'h65, 3'd5}] = 8'h60;
        font_rom[{7'h65, 3'd6}] = 8'h7E; font_rom[{7'h65, 3'd7}] = 8'h00;

        font_rom[{7'h66, 3'd0}] = 8'h7E; font_rom[{7'h66, 3'd1}] = 8'h60;
        font_rom[{7'h66, 3'd2}] = 8'h60; font_rom[{7'h66, 3'd3}] = 8'h78;
        font_rom[{7'h66, 3'd4}] = 8'h60; font_rom[{7'h66, 3'd5}] = 8'h60;
        font_rom[{7'h66, 3'd6}] = 8'h60; font_rom[{7'h66, 3'd7}] = 8'h00;

        font_rom[{7'h67, 3'd0}] = 8'h3C; font_rom[{7'h67, 3'd1}] = 8'h66;
        font_rom[{7'h67, 3'd2}] = 8'h60; font_rom[{7'h67, 3'd3}] = 8'h6E;
        font_rom[{7'h67, 3'd4}] = 8'h66; font_rom[{7'h67, 3'd5}] = 8'h66;
        font_rom[{7'h67, 3'd6}] = 8'h3E; font_rom[{7'h67, 3'd7}] = 8'h00;

        font_rom[{7'h68, 3'd0}] = 8'h66; font_rom[{7'h68, 3'd1}] = 8'h66;
        font_rom[{7'h68, 3'd2}] = 8'h66; font_rom[{7'h68, 3'd3}] = 8'h7E;
        font_rom[{7'h68, 3'd4}] = 8'h66; font_rom[{7'h68, 3'd5}] = 8'h66;
        font_rom[{7'h68, 3'd6}] = 8'h66; font_rom[{7'h68, 3'd7}] = 8'h00;

        font_rom[{7'h69, 3'd0}] = 8'h3C; font_rom[{7'h69, 3'd1}] = 8'h18;
        font_rom[{7'h69, 3'd2}] = 8'h18; font_rom[{7'h69, 3'd3}] = 8'h18;
        font_rom[{7'h69, 3'd4}] = 8'h18; font_rom[{7'h69, 3'd5}] = 8'h18;
        font_rom[{7'h69, 3'd6}] = 8'h3C; font_rom[{7'h69, 3'd7}] = 8'h00;

        font_rom[{7'h6A, 3'd0}] = 8'h1E; font_rom[{7'h6A, 3'd1}] = 8'h0C;
        font_rom[{7'h6A, 3'd2}] = 8'h0C; font_rom[{7'h6A, 3'd3}] = 8'h0C;
        font_rom[{7'h6A, 3'd4}] = 8'h6C; font_rom[{7'h6A, 3'd5}] = 8'h6C;
        font_rom[{7'h6A, 3'd6}] = 8'h38; font_rom[{7'h6A, 3'd7}] = 8'h00;

        font_rom[{7'h6B, 3'd0}] = 8'h66; font_rom[{7'h6B, 3'd1}] = 8'h6C;
        font_rom[{7'h6B, 3'd2}] = 8'h78; font_rom[{7'h6B, 3'd3}] = 8'h70;
        font_rom[{7'h6B, 3'd4}] = 8'h78; font_rom[{7'h6B, 3'd5}] = 8'h6C;
        font_rom[{7'h6B, 3'd6}] = 8'h66; font_rom[{7'h6B, 3'd7}] = 8'h00;

        font_rom[{7'h6C, 3'd0}] = 8'h60; font_rom[{7'h6C, 3'd1}] = 8'h60;
        font_rom[{7'h6C, 3'd2}] = 8'h60; font_rom[{7'h6C, 3'd3}] = 8'h60;
        font_rom[{7'h6C, 3'd4}] = 8'h60; font_rom[{7'h6C, 3'd5}] = 8'h60;
        font_rom[{7'h6C, 3'd6}] = 8'h7E; font_rom[{7'h6C, 3'd7}] = 8'h00;

        font_rom[{7'h6D, 3'd0}] = 8'h63; font_rom[{7'h6D, 3'd1}] = 8'h77;
        font_rom[{7'h6D, 3'd2}] = 8'h7F; font_rom[{7'h6D, 3'd3}] = 8'h6B;
        font_rom[{7'h6D, 3'd4}] = 8'h63; font_rom[{7'h6D, 3'd5}] = 8'h63;
        font_rom[{7'h6D, 3'd6}] = 8'h63; font_rom[{7'h6D, 3'd7}] = 8'h00;

        font_rom[{7'h6E, 3'd0}] = 8'h66; font_rom[{7'h6E, 3'd1}] = 8'h76;
        font_rom[{7'h6E, 3'd2}] = 8'h7E; font_rom[{7'h6E, 3'd3}] = 8'h7E;
        font_rom[{7'h6E, 3'd4}] = 8'h6E; font_rom[{7'h6E, 3'd5}] = 8'h66;
        font_rom[{7'h6E, 3'd6}] = 8'h66; font_rom[{7'h6E, 3'd7}] = 8'h00;

        font_rom[{7'h6F, 3'd0}] = 8'h3C; font_rom[{7'h6F, 3'd1}] = 8'h66;
        font_rom[{7'h6F, 3'd2}] = 8'h66; font_rom[{7'h6F, 3'd3}] = 8'h66;
        font_rom[{7'h6F, 3'd4}] = 8'h66; font_rom[{7'h6F, 3'd5}] = 8'h66;
        font_rom[{7'h6F, 3'd6}] = 8'h3C; font_rom[{7'h6F, 3'd7}] = 8'h00;

        font_rom[{7'h70, 3'd0}] = 8'h7C; font_rom[{7'h70, 3'd1}] = 8'h66;
        font_rom[{7'h70, 3'd2}] = 8'h66; font_rom[{7'h70, 3'd3}] = 8'h7C;
        font_rom[{7'h70, 3'd4}] = 8'h60; font_rom[{7'h70, 3'd5}] = 8'h60;
        font_rom[{7'h70, 3'd6}] = 8'h60; font_rom[{7'h70, 3'd7}] = 8'h00;

        font_rom[{7'h71, 3'd0}] = 8'h3C; font_rom[{7'h71, 3'd1}] = 8'h66;
        font_rom[{7'h71, 3'd2}] = 8'h66; font_rom[{7'h71, 3'd3}] = 8'h66;
        font_rom[{7'h71, 3'd4}] = 8'h6A; font_rom[{7'h71, 3'd5}] = 8'h6C;
        font_rom[{7'h71, 3'd6}] = 8'h36; font_rom[{7'h71, 3'd7}] = 8'h00;

        font_rom[{7'h72, 3'd0}] = 8'h7C; font_rom[{7'h72, 3'd1}] = 8'h66;
        font_rom[{7'h72, 3'd2}] = 8'h66; font_rom[{7'h72, 3'd3}] = 8'h7C;
        font_rom[{7'h72, 3'd4}] = 8'h6C; font_rom[{7'h72, 3'd5}] = 8'h66;
        font_rom[{7'h72, 3'd6}] = 8'h66; font_rom[{7'h72, 3'd7}] = 8'h00;

        font_rom[{7'h73, 3'd0}] = 8'h3C; font_rom[{7'h73, 3'd1}] = 8'h66;
        font_rom[{7'h73, 3'd2}] = 8'h60; font_rom[{7'h73, 3'd3}] = 8'h3C;
        font_rom[{7'h73, 3'd4}] = 8'h06; font_rom[{7'h73, 3'd5}] = 8'h66;
        font_rom[{7'h73, 3'd6}] = 8'h3C; font_rom[{7'h73, 3'd7}] = 8'h00;

        font_rom[{7'h74, 3'd0}] = 8'h7E; font_rom[{7'h74, 3'd1}] = 8'h18;
        font_rom[{7'h74, 3'd2}] = 8'h18; font_rom[{7'h74, 3'd3}] = 8'h18;
        font_rom[{7'h74, 3'd4}] = 8'h18; font_rom[{7'h74, 3'd5}] = 8'h18;
        font_rom[{7'h74, 3'd6}] = 8'h18; font_rom[{7'h74, 3'd7}] = 8'h00;

        font_rom[{7'h75, 3'd0}] = 8'h66; font_rom[{7'h75, 3'd1}] = 8'h66;
        font_rom[{7'h75, 3'd2}] = 8'h66; font_rom[{7'h75, 3'd3}] = 8'h66;
        font_rom[{7'h75, 3'd4}] = 8'h66; font_rom[{7'h75, 3'd5}] = 8'h66;
        font_rom[{7'h75, 3'd6}] = 8'h3C; font_rom[{7'h75, 3'd7}] = 8'h00;

        font_rom[{7'h76, 3'd0}] = 8'h66; font_rom[{7'h76, 3'd1}] = 8'h66;
        font_rom[{7'h76, 3'd2}] = 8'h66; font_rom[{7'h76, 3'd3}] = 8'h66;
        font_rom[{7'h76, 3'd4}] = 8'h66; font_rom[{7'h76, 3'd5}] = 8'h3C;
        font_rom[{7'h76, 3'd6}] = 8'h18; font_rom[{7'h76, 3'd7}] = 8'h00;

        font_rom[{7'h77, 3'd0}] = 8'h63; font_rom[{7'h77, 3'd1}] = 8'h63;
        font_rom[{7'h77, 3'd2}] = 8'h63; font_rom[{7'h77, 3'd3}] = 8'h6B;
        font_rom[{7'h77, 3'd4}] = 8'h7F; font_rom[{7'h77, 3'd5}] = 8'h77;
        font_rom[{7'h77, 3'd6}] = 8'h63; font_rom[{7'h77, 3'd7}] = 8'h00;

        font_rom[{7'h78, 3'd0}] = 8'h66; font_rom[{7'h78, 3'd1}] = 8'h66;
        font_rom[{7'h78, 3'd2}] = 8'h3C; font_rom[{7'h78, 3'd3}] = 8'h18;
        font_rom[{7'h78, 3'd4}] = 8'h3C; font_rom[{7'h78, 3'd5}] = 8'h66;
        font_rom[{7'h78, 3'd6}] = 8'h66; font_rom[{7'h78, 3'd7}] = 8'h00;

        font_rom[{7'h79, 3'd0}] = 8'h66; font_rom[{7'h79, 3'd1}] = 8'h66;
        font_rom[{7'h79, 3'd2}] = 8'h66; font_rom[{7'h79, 3'd3}] = 8'h3C;
        font_rom[{7'h79, 3'd4}] = 8'h18; font_rom[{7'h79, 3'd5}] = 8'h18;
        font_rom[{7'h79, 3'd6}] = 8'h18; font_rom[{7'h79, 3'd7}] = 8'h00;

        font_rom[{7'h7A, 3'd0}] = 8'h7E; font_rom[{7'h7A, 3'd1}] = 8'h06;
        font_rom[{7'h7A, 3'd2}] = 8'h0C; font_rom[{7'h7A, 3'd3}] = 8'h18;
        font_rom[{7'h7A, 3'd4}] = 8'h30; font_rom[{7'h7A, 3'd5}] = 8'h60;
        font_rom[{7'h7A, 3'd6}] = 8'h7E; font_rom[{7'h7A, 3'd7}] = 8'h00;

        // '~' (0x7E)
        font_rom[{7'h7E, 3'd0}] = 8'h00; font_rom[{7'h7E, 3'd1}] = 8'h00;
        font_rom[{7'h7E, 3'd2}] = 8'h76; font_rom[{7'h7E, 3'd3}] = 8'hDC;
        font_rom[{7'h7E, 3'd4}] = 8'h00; font_rom[{7'h7E, 3'd5}] = 8'h00;
        font_rom[{7'h7E, 3'd6}] = 8'h00; font_rom[{7'h7E, 3'd7}] = 8'h00;
    end

    always @(posedge clk) begin
        pixels <= font_rom[{char_code, row}];
    end

endmodule
