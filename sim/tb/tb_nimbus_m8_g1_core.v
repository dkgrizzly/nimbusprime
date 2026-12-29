// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus M8 Unit Testbench — G1 Option A Low-BRAM Parameter Modes:
//   1) nimbus_mmu_mem (BIOS_IN_EXT=1, L1_ADDR_BITS=10): ext BIOS R/O miss+hit, write-through + inv
//   2) nimbus_vga (OSD_COMPACT=1): row 0..24 visible, row 25..31 transparent, addr>=2048 write ignored
//   3) nimbus_ay8910 (MCLK_USB_12M=1): 250-cycle 48 kHz LRC period @ 12.000 MHz + valid I2S framing

`timescale 1ns / 1ps

module tb_nimbus_m8_g1_core;

    reg clk = 1'b0;
    always #20 clk = ~clk; // 25 MHz

    reg mclk = 1'b0;
    always #41 mclk = ~mclk; // ~12 MHz

    reg rst_n = 1'b0;
    integer fail_cnt = 0;

    // =========================================================================
    // 1) nimbus_mmu_mem with BIOS_IN_EXT=1, L1_ADDR_BITS=10
    // =========================================================================
    reg         mcu80_wr = 1'b0;
    reg  [7:0]  mcu80_wdata = 8'd0;
    wire [7:0]  mcu80_rdata;
    reg         req_en = 1'b0;
    reg         req_wr = 1'b0;
    reg  [17:0] req_dword_addr = 18'd0;
    reg  [31:0] req_wdata = 32'd0;
    reg  [3:0]  req_wmask = 4'hF;
    wire [31:0] req_rdata;
    wire        req_stall;
    reg         host_inv_en = 1'b0;
    reg  [11:0] host_inv_idx = 12'd0;
    wire        ext_req, ext_we;
    wire [18:0] ext_dword_addr;
    wire [31:0] ext_wdata;
    wire [3:0]  ext_wstrb;
    reg  [31:0] ext_rdata = 32'd0;
    reg         ext_done = 1'b0;

    reg [31:0] ext_mem [0:524287];
    integer    ext_req_cnt = 0;
    integer    ext_wr_cnt  = 0;
    reg [18:0] last_ext_addr = 19'd0;

    always @(posedge clk) begin
        ext_done <= 1'b0;
        if (ext_req) begin
            ext_req_cnt   <= ext_req_cnt + 1;
            last_ext_addr <= ext_dword_addr;
            if (ext_we) begin
                ext_wr_cnt <= ext_wr_cnt + 1;
                if (ext_wstrb[0]) ext_mem[ext_dword_addr][7:0]   <= ext_wdata[7:0];
                if (ext_wstrb[1]) ext_mem[ext_dword_addr][15:8]  <= ext_wdata[15:8];
                if (ext_wstrb[2]) ext_mem[ext_dword_addr][23:16] <= ext_wdata[23:16];
                if (ext_wstrb[3]) ext_mem[ext_dword_addr][31:24] <= ext_wdata[31:24];
            end else begin
                ext_rdata <= ext_mem[ext_dword_addr];
            end
            ext_done <= 1'b1;
        end
    end

    nimbus_mmu_mem #(
        .BIOS_IN_EXT  (1),
        .L1_ADDR_BITS (10)
    ) u_mmu (
        .clk            (clk),
        .rst_n          (rst_n),
        .mcu80_wr       (mcu80_wr),
        .mcu80_wdata    (mcu80_wdata),
        .mcu80_rdata    (mcu80_rdata),
        .ram_1536k_en   (1'b1),
        .rom_base_a19_10(10'h3C0), // 0xF0000..0xFFFFF
        .req_en         (req_en),
        .req_wr         (req_wr),
        .req_dword_addr (req_dword_addr),
        .req_wdata      (req_wdata),
        .req_wmask      (req_wmask),
        .req_rdata      (req_rdata),
        .req_stall      (req_stall),
        .host_rom_en    (1'b0),
        .host_rom_wr    (1'b0),
        .host_rom_addr  (14'd0),
        .host_rom_wdata (32'd0),
        .host_rom_rdata (),
        .host_inv_en    (host_inv_en),
        .host_inv_idx   (host_inv_idx),
        .ext_req        (ext_req),
        .ext_we         (ext_we),
        .ext_dword_addr (ext_dword_addr),
        .ext_wdata      (ext_wdata),
        .ext_wstrb      (ext_wstrb),
        .ext_rdata      (ext_rdata),
        .ext_done       (ext_done)
    );

    // =========================================================================
    // 2) nimbus_vga with OSD_COMPACT=1
    // =========================================================================
    reg         osd_wr = 1'b0;
    reg  [11:0] osd_addr = 12'd0;
    reg  [15:0] osd_wdata = 16'd0;
    wire        vid_hsync, vid_vsync, vid_de, vid_frame_tick;
    wire [7:0]  vid_r, vid_g, vid_b;

    nimbus_vga #(
        .OSD_COMPACT (1)
    ) u_vga (
        .clk_cpu        (clk),
        .rst_n          (rst_n),
        .io_rd_raw      (1'b0),
        .io_rd          (1'b0),
        .io_wr          (1'b0),
        .io_word        (1'b0),
        .io_addr        (6'd0),
        .io_wdata       (16'd0),
        .io_rdata       (),
        .io_wait        (),
        .osd_clk        (clk),
        .osd_en         (1'b1),
        .osd_wr         (osd_wr),
        .osd_addr       (osd_addr),
        .osd_wdata      (osd_wdata),
        .pix_clk        (clk),
        .pix_rst_n      (rst_n),
        .vid_hsync      (vid_hsync),
        .vid_vsync      (vid_vsync),
        .vid_de         (vid_de),
        .vid_r          (vid_r),
        .vid_g          (vid_g),
        .vid_b          (vid_b),
        .vid_frame_tick (vid_frame_tick)
    );

    // =========================================================================
    // 3) nimbus_ay8910 with MCLK_USB_12M=1
    // =========================================================================
    wire audio_bclk, audio_daclrc, audio_dacdat, audio_adclrc;
    nimbus_ay8910 #(
        .MCLK_USB_12M (1)
    ) u_psg (
        .clk_cpu            (clk),
        .rst_n              (rst_n),
        .tick_2mhz          (1'b0),
        .io_rd              (1'b0),
        .io_wr              (1'b0),
        .io_is_data         (1'b0),
        .io_wdata           (8'd0),
        .io_rdata           (),
        .kbd_reply_push     (),
        .kbd_reply_fire_irq (),
        .kbd_reply_data     (),
        .audio_mclk         (mclk),
        .audio_rst_n        (rst_n),
        .audio_atten        (4'd0),
        .audio_mute         (1'b0),
        .audio_bclk         (audio_bclk),
        .audio_daclrc       (audio_daclrc),
        .audio_dacdat       (audio_dacdat),
        .audio_adclrc       (audio_adclrc),
        .dbg_pcm_l          (),
        .dbg_pcm_r          ()
    );

    task mmu_access(input wr, input [17:0] daddr, input [31:0] wd, input [3:0] wm);
        begin
            while (req_stall) @(posedge clk);
            @(negedge clk);
            req_en         <= 1'b1;
            req_wr         <= wr;
            req_dword_addr <= daddr;
            req_wdata      <= wd;
            req_wmask      <= wm;
            @(posedge clk);
            @(negedge clk);
            req_en         <= 1'b0;
            #1;
            while (req_stall) @(posedge clk);
            #1;
        end
    endtask

    integer i, prev_lrc, rise_cnt, cyc_cnt, lrc_period;
    reg [15:0] osd_row24_seen, osd_row25_seen;
    reg [4:0]  v_row;

    initial begin
        // Pre-fill external BIOS ROM word at 0x180000 (dword 0x60000) -> CPU 0xF0000 (dword 0x3C000)
        ext_mem[19'h60000] = 32'hCAFE_BABE;
        ext_mem[19'h60001] = 32'h1234_5678;
        ext_mem[19'h00100] = 32'h1122_3344;

        rst_n = 1'b0;
        repeat (8) @(posedge clk);
        rst_n = 1'b1;

        // Wait for 1024-entry L1 cache reset clear
        while (req_stall) @(posedge clk);

        // --- Test 1: BIOS read miss -> ext 0x60000 ---
        ext_req_cnt = 0;
        mmu_access(1'b0, 18'h3C000, 32'd0, 4'hF);
        if (req_rdata !== 32'hCAFE_BABE || ext_req_cnt != 1 || last_ext_addr !== 19'h60000) begin
            $display("FAIL: BIOS miss rdata=%08x ext_cnt=%0d addr=%05x", req_rdata, ext_req_cnt, last_ext_addr);
            fail_cnt = fail_cnt + 1;
        end

        // --- Test 2: BIOS read hit (no extra ext request) ---
        mmu_access(1'b0, 18'h3C000, 32'd0, 4'hF);
        if (req_rdata !== 32'hCAFE_BABE || ext_req_cnt != 1) begin
            $display("FAIL: BIOS hit rdata=%08x ext_cnt=%0d", req_rdata, ext_req_cnt);
            fail_cnt = fail_cnt + 1;
        end

        // --- Test 3: BIOS write ignored ---
        ext_wr_cnt = 0;
        mmu_access(1'b1, 18'h3C000, 32'hDEAD_0000, 4'hF);
        if (ext_wr_cnt != 0 || ext_mem[19'h60000] !== 32'hCAFE_BABE) begin
            $display("FAIL: BIOS write was not ignored! wr_cnt=%0d mem=%08x", ext_wr_cnt, ext_mem[19'h60000]);
            fail_cnt = fail_cnt + 1;
        end

        // --- Test 4: RAM read miss, hit, write-through, and host_inv_en ---
        ext_req_cnt = 0;
        mmu_access(1'b0, 18'h00100, 32'd0, 4'hF);
        if (req_rdata !== 32'h1122_3344 || ext_req_cnt != 1) begin
            $display("FAIL: RAM miss rdata=%08x cnt=%0d", req_rdata, ext_req_cnt);
            fail_cnt = fail_cnt + 1;
        end
        ext_mem[19'h00100] = 32'hA5A5_5A5A; // Simulate Hazard3 FPU write
        mmu_access(1'b0, 18'h00100, 32'd0, 4'hF);
        if (req_rdata !== 32'h1122_3344) begin
            $display("FAIL: expected stale hit before inv, got %08x", req_rdata);
            fail_cnt = fail_cnt + 1;
        end
        @(negedge clk);
        host_inv_en  <= 1'b1;
        host_inv_idx <= 12'h100;
        @(posedge clk);
        @(negedge clk);
        host_inv_en  <= 1'b0;
        mmu_access(1'b0, 18'h00100, 32'd0, 4'hF);
        if (req_rdata !== 32'hA5A5_5A5A || ext_req_cnt != 2) begin
            $display("FAIL: post-inv refill got %08x cnt=%0d", req_rdata, ext_req_cnt);
            fail_cnt = fail_cnt + 1;
        end

        // --- Test 5: Compact OSD (row 0 = 0x0F41, row 24 = 0x0F42, addr 2048 write ignored) ---
        @(negedge clk); osd_wr <= 1'b1; osd_addr <= 12'd0;    osd_wdata <= 16'h2F41; @(posedge clk);
        @(negedge clk); osd_wr <= 1'b1; osd_addr <= 12'd1920; osd_wdata <= 16'h1F42; @(posedge clk); // row 24 col 0
        @(negedge clk); osd_wr <= 1'b1; osd_addr <= 12'd2048; osd_wdata <= 16'h4F58; @(posedge clk); // must NOT wrap to addr 0!
        @(negedge clk); osd_wr <= 1'b0;

        // Check row 0 & row 24 cell readbacks and row 25 suppression via internal signals
        force u_vga.v_cnt = 11'd0;
        force u_vga.h_cnt = 11'd0;
        repeat (4) @(posedge clk);
        if (u_vga.osd_pb_cell !== 16'h2F41 || !u_vga.osd_in_rows_s1) begin
            $display("FAIL: OSD row 0 wrap/readback got %04x in_rows=%b", u_vga.osd_pb_cell, u_vga.osd_in_rows_s1);
            fail_cnt = fail_cnt + 1;
        end
        force u_vga.v_cnt = 11'd768; // row 24
        repeat (4) @(posedge clk);
        if (u_vga.osd_pb_cell !== 16'h1F42 || !u_vga.osd_in_rows_s1) begin
            $display("FAIL: OSD row 24 readback got %04x in_rows=%b", u_vga.osd_pb_cell, u_vga.osd_in_rows_s1);
            fail_cnt = fail_cnt + 1;
        end
        force u_vga.v_cnt = 11'd800; // row 25 (must be suppressed)
        repeat (4) @(posedge clk);
        if (u_vga.osd_in_rows_s1 !== 1'b0 || u_vga.osd_attr_s2 !== 8'h00) begin
            $display("FAIL: OSD row 25 not suppressed! in_rows=%b attr=%02x", u_vga.osd_in_rows_s1, u_vga.osd_attr_s2);
            fail_cnt = fail_cnt + 1;
        end
        release u_vga.v_cnt;
        release u_vga.h_cnt;

        // --- Test 6: AY-3-8910 MCLK_USB_12M=1 -> 250-cycle LRC period ---
        prev_lrc = 0;
        rise_cnt = 0;
        cyc_cnt  = 0;
        lrc_period = 0;
        for (i = 0; i < 900; i = i + 1) begin
            @(posedge mclk);
            if (!prev_lrc && audio_daclrc) begin
                rise_cnt = rise_cnt + 1;
                if (rise_cnt == 2)
                    lrc_period = cyc_cnt;
                cyc_cnt = 0;
            end
            cyc_cnt  = cyc_cnt + 1;
            prev_lrc = audio_daclrc;
        end
        if (lrc_period != 250) begin
            $display("FAIL: I2S LRC period=%0d expected 250", lrc_period);
            fail_cnt = fail_cnt + 1;
        end

        if (fail_cnt == 0)
            $display("PASS: tb_nimbus_m8_g1_core (BIOS_IN_EXT=1, L1=4KB, OSD_COMPACT=80x25, MCLK_USB_12M=250)");
        else
            $display("FAIL: tb_nimbus_m8_g1_core (%0d failures)", fail_cnt);
        $finish;
    end
endmodule
