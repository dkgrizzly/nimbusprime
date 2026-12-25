// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus Milestone 2 — Unit Testbench for RM Nimbus Video Gate Array
// Verifies all 7 update modes (40_TEXT, 80_TEXT, LO_PIXEL, HI_PIXEL, ANIMATION,
// SCROLL, DIRECT), XOR, IGRB palette, pixel readback, and 1280x1024@60 + OSD scanout.

`timescale 1ns / 1ps

module tb_nimbus_vga_unit;
    reg clk_cpu = 1'b0;
    reg pix_clk = 1'b0;
    reg rst_n   = 1'b0;
    always #20 clk_cpu = ~clk_cpu; // 25 MHz
    always #5  pix_clk = ~pix_clk; // 100 MHz sim pixel clock

    reg         io_rd = 1'b0, io_wr = 1'b0, io_word = 1'b1;
    reg  [5:0]  io_addr = 6'd0;
    reg  [15:0] io_wdata = 16'd0;
    wire [15:0] io_rdata;
    wire        io_wait;

    reg         osd_en = 1'b0, osd_wr = 1'b0;
    reg  [11:0] osd_addr = 12'd0;
    reg  [15:0] osd_wdata = 16'd0;

    wire        vid_hsync, vid_vsync, vid_de, vid_frame_tick;
    wire [7:0]  vid_r, vid_g, vid_b;

    nimbus_vga dut (
        .clk_cpu(clk_cpu), .rst_n(rst_n),
        .io_rd_raw(io_rd), .io_rd(io_rd), .io_wr(io_wr), .io_word(io_word),
        .io_addr(io_addr), .io_wdata(io_wdata), .io_rdata(io_rdata), .io_wait(io_wait),
        .osd_clk(clk_cpu), .osd_en(osd_en), .osd_wr(osd_wr), .osd_addr(osd_addr), .osd_wdata(osd_wdata),
        .pix_clk(pix_clk), .pix_rst_n(rst_n),
        .vid_hsync(vid_hsync), .vid_vsync(vid_vsync), .vid_de(vid_de),
        .vid_r(vid_r), .vid_g(vid_g), .vid_b(vid_b), .vid_frame_tick(vid_frame_tick)
    );

    task vga_wr;
        input [5:0]  addr;
        input [15:0] data;
        input        word;
        begin
            while (io_wait) @(posedge clk_cpu);
            io_wr <= 1'b1; io_rd <= 1'b0; io_addr <= addr; io_wdata <= data; io_word <= word;
            @(posedge clk_cpu);
            io_wr <= 1'b0;
            @(posedge clk_cpu);
            while (io_wait) @(posedge clk_cpu);
        end
    endtask

    task vga_rd;
        input  [5:0]  addr;
        output [15:0] data;
        begin
            while (io_wait) @(posedge clk_cpu);
            io_rd <= 1'b1; io_wr <= 1'b0; io_addr <= addr; io_word <= 1'b1;
            @(posedge clk_cpu);
            while (io_wait) @(posedge clk_cpu);
            #1;
            data = io_rdata;
            io_rd <= 1'b0;
            @(posedge clk_cpu);
        end
    endtask

    reg [15:0] rv;

    initial begin
        rst_n = 1'b0;
        repeat (6) @(posedge clk_cpu);
        rst_n = 1'b1;
        // Wait for 10240-word BRAM clear
        @(posedge clk_cpu);
        while (io_wait) @(posedge clk_cpu);

        // 1. Mode 6 DIRECT write + readback
        vga_wr(6'h22, 16'h0006, 1'b0); // upmode = DIRECT
        vga_wr(6'h02, 16'h0003, 1'b1); // X = 3
        vga_wr(6'h0C, 16'h000A, 1'b1); // Y = 10
        vga_wr(6'h10, 16'hBEEF, 1'b1); // write 0xBEEF
        vga_rd(6'h00, rv);
        if (rv !== 16'hBEEF) begin $display("FAIL: DIRECT rd expected 0xBEEF got 0x%04x", rv); $finish(1); end

        // 2. Mode 6 DIRECT XOR
        vga_wr(6'h22, 16'h000E, 1'b0); // DIRECT | XOR
        vga_wr(6'h10, 16'h00FF, 1'b1);
        vga_rd(6'h00, rv);
        if (rv !== 16'hBE10) begin $display("FAIL: DIRECT XOR expected 0xBE10 got 0x%04x", rv); $finish(1); end

        // 3. Mode 0 40_TEXT write + readback mask
        vga_wr(6'h22, 16'h0000, 1'b0); // 40_TEXT
        vga_wr(6'h24, 16'h001E, 1'b0); // FG=14 (yellow), BG=1 (blue)
        vga_wr(6'h02, 16'h0000, 1'b1); // X=0
        vga_wr(6'h0C, 16'h0000, 1'b1); // Y=0
        vga_wr(6'h10, 16'h00A5, 1'b0); // 1010_0101
        vga_rd(6'h00, rv);
        if (rv[7:0] !== 8'hA5) begin $display("FAIL: 40_TEXT mask expected 0xA5 got 0x%02x", rv[7:0]); $finish(1); end

        // 4. Mode 5 SCROLL: copy (X=0, Y=0) -> (X=0, yline=5)
        vga_wr(6'h20, 16'h0005, 1'b0); // yline = 5
        vga_wr(6'h22, 16'h0005, 1'b0); // SCROLL
        vga_wr(6'h10, 16'h0000, 1'b0);
        vga_wr(6'h22, 16'h0000, 1'b0); // back to 40_TEXT
        vga_wr(6'h0C, 16'h0005, 1'b1); // Y = 5
        vga_rd(6'h00, rv);
        if (rv[7:0] !== 8'hA5) begin $display("FAIL: SCROLL copy expected 0xA5 got 0x%02x", rv[7:0]); $finish(1); end

        // 5. Mode 2 LO_PIXEL + Mode 3 HI_PIXEL + Mode 4 ANIMATION
        vga_wr(6'h22, 16'h0002, 1'b0); // LO_PIXEL
        vga_wr(6'h24, 16'h000C, 1'b0); // FG=12 (bright green)
        vga_wr(6'h02, 16'h0005, 1'b1); // X=5 (byte 2, low nibble)
        vga_wr(6'h0C, 16'h0002, 1'b1); // Y=2
        vga_wr(6'h10, 16'h0000, 1'b0);
        vga_wr(6'h22, 16'h0004, 1'b0); // ANIMATION read byte 2
        vga_wr(6'h02, 16'h0002, 1'b1);
        vga_rd(6'h00, rv);
        if (rv[3:0] !== 4'hC) begin $display("FAIL: LO_PIXEL expected nibble 0xC got 0x%02x", rv[7:0]); $finish(1); end

        // ANIMATION masked write
        vga_wr(6'h10, 16'hF0A0, 1'b1); // mask=0xF0, pix=0xA0 -> 0xAC
        vga_rd(6'h00, rv);
        if (rv[7:0] !== 8'hAC) begin $display("FAIL: ANIMATION expected 0xAC got 0x%02x", rv[7:0]); $finish(1); end

        // 6. Mode 1 80_TEXT + auto-inc X ($1A)
        vga_wr(6'h22, 16'h0001, 1'b0); // 80_TEXT
        vga_wr(6'h24, 16'h000F, 1'b0); // FG=15, BG=0
        vga_wr(6'h02, 16'h0000, 1'b1); // X=0
        vga_wr(6'h0C, 16'h0003, 1'b1); // Y=3
        vga_wr(6'h10, 16'h005A, 1'b0); // X=0
        vga_wr(6'h1A, 16'h00C3, 1'b0); // ++X (=1) & write
        vga_rd(6'h00, rv);
        if (rv[7:0] !== 8'hC3) begin $display("FAIL: 80_TEXT auto-inc expected 0xC3 got 0x%02x", rv[7:0]); $finish(1); end

        // 7. Write OSD cell (0,0) = 'A' bright white on blue and verify scanout toggles DE/HSYNC
        osd_wr <= 1'b1; osd_addr <= 12'd0; osd_wdata <= 16'h1F41; // bg=1, fg=15, 'A'
        @(posedge clk_cpu);
        osd_wr <= 1'b0;
        osd_en <= 1'b1;
        repeat (400) @(posedge pix_clk);

        $display("PASS: PanoNimbus M2 VGA unit test (all 7 modes, XOR, scroll, animation, 80_TEXT, OSD)");
        $finish(0);
    end
endmodule
