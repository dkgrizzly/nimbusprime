// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus Milestone 2 — Verilator Wrapper uniting nimbus_core + nimbus_vga + dvi_ch7301_tx
// Used to boot real RM Nimbus BIOS ROMs and capture exact 1280x1024 DVI-I/VGA PNG frames.

`timescale 1ns / 1ps

module nimbus_m2_sim_top (
    input  wire        clk_cpu,       // 25 MHz Nimbus clock
    input  wire        pix_clk,       // 108 MHz pixel clock
    input  wire        rst_n,
    input  wire        cpu_hold_rst,
    input  wire        pace_8mhz_en,

    // BIOS ROM loader
    input  wire        host_rom_en,
    input  wire        host_rom_wr,
    input  wire [13:0] host_rom_addr,
    input  wire [31:0] host_rom_wdata,

    // OSD control
    input  wire        osd_en,
    input  wire        osd_wr,
    input  wire [11:0] osd_addr,
    input  wire [15:0] osd_wdata,

    // SIO ChA keyboard injection
    input  wire        cha_rx_push,
    input  wire        cha_rx_fire_irq,
    input  wire [7:0]  cha_rx_data,

    // External RAM
    output wire        ext_req,
    output wire        ext_we,
    output wire [18:0] ext_dword_addr,
    output wire [31:0] ext_wdata,
    output wire [3:0]  ext_wstrb,
    input  wire [31:0] ext_rdata,
    input  wire        ext_done,

    // Remaining peripheral I/O passthrough (PSG/FDC/SASI stubs for M2)
    output wire        stub_io_rd,
    output wire        stub_io_wr,
    output wire [15:0] stub_io_addr,
    output wire [15:0] stub_io_wdata,
    input  wire [15:0] stub_io_rdata,

    // 1280x1024 Video & CH7301C DVI0/DVI1 Outputs
    output wire        vid_hsync,
    output wire        vid_vsync,
    output wire        vid_de,
    output wire [7:0]  vid_r,
    output wire [7:0]  vid_g,
    output wire [7:0]  vid_b,
    output wire        vid_frame_tick,
    output wire        dvi0_hsync,
    output wire        dvi0_vsync,
    output wire        dvi0_de,
    output wire [11:0] dvi0_data,
    output wire        dvi1_hsync,
    output wire        dvi1_vsync,
    output wire        dvi1_de,
    output wire [11:0] dvi1_data,

    // Debug
    output wire [15:0] dbg_cs,
    output wire [15:0] dbg_ip,
    output wire [7:0]  dbg_mcu80,
    output wire [7:0]  dbg_reg92
);

    wire        periph_io_rd_raw, periph_io_rd, periph_io_wr, periph_io_word;
    wire [15:0] periph_io_addr, periph_io_wdata;
    wire        vga_sel = (periph_io_addr <= 16'h0031);
    wire [15:0] vga_rdata;
    wire        vga_wait;

    assign stub_io_rd    = periph_io_rd && !vga_sel;
    assign stub_io_wr    = periph_io_wr && !vga_sel;
    assign stub_io_addr  = periph_io_addr;
    assign stub_io_wdata = periph_io_wdata;

    wire [31:0] unused_rom_rd;
    wire [15:0] unused_nv_rd;
    wire        unused_nv_dirty, unused_cha_full, unused_chb_full, unused_chb_empty, unused_halt;
    wire [7:0]  unused_chb_tx;
    wire [9:0]  unused_umcs;

    nimbus_core u_core (
        .clk                 (clk_cpu),
        .rst_n               (rst_n),
        .cpu_hold_rst        (cpu_hold_rst),
        .pace_8mhz_en        (pace_8mhz_en),
        .ram_1536k_en        (1'b0),
        .fpu_en              (1'b0),
        .ext_sync_nmi        (1'b0),
        .fpu_host_done       (1'b0),
        .host_inv_en         (1'b0),
        .host_inv_idx        (12'd0),
        .host_rom_en         (host_rom_en),
        .host_rom_wr         (host_rom_wr),
        .host_rom_addr       (host_rom_addr),
        .host_rom_wdata      (host_rom_wdata),
        .host_rom_rdata      (unused_rom_rd),
        .host_nv_wr          (1'b0),
        .host_nv_addr        (4'd0),
        .host_nv_wdata       (16'd0),
        .host_nv_rdata       (unused_nv_rd),
        .host_dirty_clr      (1'b0),
        .nvram_dirty         (unused_nv_dirty),
        .cha_rx_push         (cha_rx_push),
        .cha_rx_fire_irq     (cha_rx_fire_irq),
        .cha_rx_data         (cha_rx_data),
        .cha_rx_full         (unused_cha_full),
        .chb_rx_push         (1'b0),
        .chb_rx_data         (8'd0),
        .chb_rx_full         (unused_chb_full),
        .chb_tx_pop          (1'b0),
        .chb_tx_data         (unused_chb_tx),
        .chb_tx_empty        (unused_chb_empty),
        .ext_req             (ext_req),
        .ext_we              (ext_we),
        .ext_dword_addr      (ext_dword_addr),
        .ext_wdata           (ext_wdata),
        .ext_wstrb           (ext_wstrb),
        .ext_rdata           (ext_rdata),
        .ext_done            (ext_done),
        .periph_io_rd_raw    (periph_io_rd_raw),
        .periph_io_rd        (periph_io_rd),
        .periph_io_wr        (periph_io_wr),
        .periph_io_word      (periph_io_word),
        .periph_io_addr      (periph_io_addr),
        .periph_io_wdata     (periph_io_wdata),
        .periph_io_rdata     (vga_sel ? vga_rdata : stub_io_rdata),
        .periph_io_wait      (vga_sel && vga_wait),
        .ext_disk_irq        (1'b0),
        .ext_mouse_irq_pulse (1'b0),
        .ext_mouse_irq_vec   (8'd0),
        .ext_via_int3        (1'b0),
        .ext_drq0            (1'b0),
        .ext_drq1            (1'b0),
        .dbg_cs              (dbg_cs),
        .dbg_ip              (dbg_ip),
        .dbg_halt            (unused_halt),
        .dbg_mcu80           (dbg_mcu80),
        .dbg_reg92           (dbg_reg92),
        .dbg_umcs_base       (unused_umcs)
    );

    nimbus_vga u_vga (
        .clk_cpu        (clk_cpu),
        .rst_n          (rst_n),
        .io_rd_raw      (periph_io_rd_raw && vga_sel),
        .io_rd          (periph_io_rd && vga_sel),
        .io_wr          (periph_io_wr && vga_sel),
        .io_word        (periph_io_word),
        .io_addr        (periph_io_addr[5:0]),
        .io_wdata       (periph_io_wdata),
        .io_rdata       (vga_rdata),
        .io_wait        (vga_wait),
        .osd_clk        (clk_cpu),
        .osd_en         (osd_en),
        .osd_wr         (osd_wr),
        .osd_addr       (osd_addr),
        .osd_wdata      (osd_wdata),
        .pix_clk        (pix_clk),
        .pix_rst_n      (rst_n),
        .vid_hsync      (vid_hsync),
        .vid_vsync      (vid_vsync),
        .vid_de         (vid_de),
        .vid_r          (vid_r),
        .vid_g          (vid_g),
        .vid_b          (vid_b),
        .vid_frame_tick (vid_frame_tick)
    );

    wire d0_clkp, d0_clkn, d0_rstn, d1_clkp, d1_clkn, d1_rstn;
    dvi_ch7301_tx #(.HAS_CLK_N(1)) u_dvi0 (
        .pix_clk(pix_clk), .pix_clk_90(pix_clk), .rst_n(rst_n),
        .hsync_in(vid_hsync), .vsync_in(vid_vsync), .de_in(vid_de),
        .r_in(vid_r), .g_in(vid_g), .b_in(vid_b),
        .dvi_hsync(dvi0_hsync), .dvi_vsync(dvi0_vsync), .dvi_de(dvi0_de),
        .dvi_clk_p(d0_clkp), .dvi_clk_n(d0_clkn), .dvi_data(dvi0_data), .dvi_reset_n(d0_rstn)
    );
    dvi_ch7301_tx #(.HAS_CLK_N(1)) u_dvi1 (
        .pix_clk(pix_clk), .pix_clk_90(pix_clk), .rst_n(rst_n),
        .hsync_in(vid_hsync), .vsync_in(vid_vsync), .de_in(vid_de),
        .r_in(vid_r), .g_in(vid_g), .b_in(vid_b),
        .dvi_hsync(dvi1_hsync), .dvi_vsync(dvi1_vsync), .dvi_de(dvi1_de),
        .dvi_clk_p(d1_clkp), .dvi_clk_n(d1_clkn), .dvi_data(dvi1_data), .dvi_reset_n(d1_rstn)
    );
endmodule
