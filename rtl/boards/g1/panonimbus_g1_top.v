// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus Top-Level FPGA Wrapper for Panologic G1 (XC3S1600E-5FGG320C)

`timescale 1ns / 1ps

module panonimbus_g1_top #(
    parameter         BOOT_HEX      = "build/boot_g1.hex",
    parameter integer SIM_FAST_INIT = 0
) (
    input  wire        osc_clk,

    // User Pushbutton & RGB LEDs (active-low on G1)
    input  wire        button,
    output wire        led_red,
    output wire        led_green,
    output wire        led_blue,

    // Debug / KVM UART (115200 8N1)
    output wire        uart_txd,
    input  wire        uart_rxd,

    // SPI Flash (M25P80 1 MB / upgraded 4 MB)
    output wire        spi_cs_n,
    output wire        spi_clk,
    output wire        spi_mosi,
    input  wire        spi_miso,

    // IDT ICS307M-02LF Pixel Clock & Wolfson WM8750BL Audio
    output wire        idt_sclk,
    output wire        idt_data,
    output wire        idt_strobe,
    output wire        idt_iclk,
    input  wire        idt_clk1,
    output wire        audio_mclk,
    output wire        audio_bclk,
    output wire        audio_dacdat,
    output wire        audio_daclrc,
    output wire        audio_adclrc,
    inout  wire        audio_sda,
    inout  wire        audio_scl,

    // TI THS8135 VGA DAC (1280x1024@60)
    output wire        vga_clk,
    output wire        vga_blank_n,
    output wire        vga_hsync,
    output wire        vga_vsync,
    output wire [7:0]  vga_r,
    output wire [7:0]  vga_g,
    output wire [7:0]  vga_b,

    // Peripheral Resets
    output wire        usb_reset_n,
    output wire        uhub_reset_n,
    output wire        eth_rst_n,

    // Ethernet PHY (Micrel KSZ8721BL 10/100 MII + MDIO)
    inout  wire        eth_mdio,
    output wire        eth_mdc,
    input  wire [3:0]  eth_rxd,
    input  wire        eth_rxdv,
    input  wire        eth_rxc,
    input  wire        eth_rxer,
    output wire        eth_txer,
    input  wire        eth_txc,
    output wire        eth_txen,
    output wire [3:0]  eth_txd,
    input  wire        eth_col,
    input  wire        eth_crs,
    input  wire        eth_int_n,
    input  wire        eth_link,
    output wire        eth_refclk,

    // USB Host (NXP ISP1760BE + USB2513 Hub)
    output wire        usb_cs_n,
    output wire        usb_rd_n,
    output wire        usb_wr_n,
    input  wire        usb_irq,
    output wire        usb_clkin,
    output wire [17:1] usb_a,
    inout  wire [15:0] usb_d,
    output wire        uhub_clkin,
    input  wire        uhub_hs_ind,
    inout  wire        uhub_scl,
    inout  wire        uhub_sda,

    // Mobile LPDDR SDRAM (Micron MT46H8M32LFB5-6, 32 MB)
    output wire        lpddr_ck_p,
    output wire        lpddr_ck_n,
    output wire        lpddr_cke,
    output wire        lpddr_ras_n,
    output wire        lpddr_cas_n,
    output wire        lpddr_we_n,
    output wire [1:0]  lpddr_ba,
    output wire [11:0] lpddr_a,
    output wire [3:0]  lpddr_dm,
    inout  wire [31:0] lpddr_dq,
    inout  wire [3:0]  lpddr_dqs
);

    wire clk_100, clk_50, clk_25, clk_24;
    wire dcm_locked, usb_dcm_locked, rst_n;
    wire clk_100_in;

`ifdef SIMULATION
    assign clk_100_in = osc_clk;
`else
    IBUFG u_ibufg_osc (.I(osc_clk), .O(clk_100_in));
`endif

    g1_clock_reset #(
        .CLKDV_DIV (3.0)
    ) u_clk_rst (
        .clk_100_in     (clk_100_in),
        .ext_rst_n      (1'b1),
        .clk_100        (clk_100),
        .clk_50         (clk_50),
        .clk_25         (clk_25),
        .clk_24         (clk_24),
        .dcm_locked     (dcm_locked),
        .usb_dcm_locked (usb_dcm_locked),
        .rst_n          (rst_n)
    );

    assign idt_iclk = clk_24;

    reg clk_12_q = 1'b0;
    always @(posedge clk_24 or negedge rst_n) begin
        if (!rst_n) clk_12_q <= 1'b0;
        else        clk_12_q <= ~clk_12_q;
    end

    reg pix_clk_25_raw = 1'b0;
    always @(posedge clk_50 or negedge rst_n) begin
        if (!rst_n) pix_clk_25_raw <= 1'b0;
        else        pix_clk_25_raw <= ~pix_clk_25_raw;
    end

    wire pix_clk;
    wire pix_clk_sel_ext;
`ifdef SIMULATION
    assign pix_clk    = pix_clk_sel_ext ? idt_clk1 : pix_clk_25_raw;
    assign vga_clk    = ~pix_clk;
    assign uhub_clkin = clk_24;
    assign usb_clkin  = clk_12_q;
    assign audio_mclk = clk_12_q;
    assign eth_refclk = pix_clk_25_raw;
`else
    wire idt_clk1_ibuf;
    IBUFG u_ibufg_idt_clk1 (.I(idt_clk1), .O(idt_clk1_ibuf));
    BUFGMUX u_bufg_pix_clk (
        .I0 (pix_clk_25_raw),
        .I1 (idt_clk1_ibuf),
        .S  (pix_clk_sel_ext),
        .O  (pix_clk)
    );

    ODDR2 #(.DDR_ALIGNMENT("NONE"), .INIT(1'b0), .SRTYPE("SYNC")) u_oddr_eth_refclk (
        .Q(eth_refclk), .C0(clk_50), .C1(~clk_50), .CE(1'b1),
        .D0(pix_clk_25_raw), .D1(pix_clk_25_raw), .R(1'b0), .S(1'b0)
    );
    ODDR2 #(.DDR_ALIGNMENT("NONE"), .INIT(1'b0), .SRTYPE("SYNC")) u_oddr_uhub_clkin (
        .Q(uhub_clkin), .C0(clk_24), .C1(~clk_24), .CE(1'b1),
        .D0(1'b1), .D1(1'b0), .R(1'b0), .S(1'b0)
    );
    ODDR2 #(.DDR_ALIGNMENT("NONE"), .INIT(1'b0), .SRTYPE("SYNC")) u_oddr_usb_clkin (
        .Q(usb_clkin), .C0(clk_24), .C1(~clk_24), .CE(1'b1),
        .D0(clk_12_q), .D1(clk_12_q), .R(1'b0), .S(1'b0)
    );
    ODDR2 #(.DDR_ALIGNMENT("NONE"), .INIT(1'b0), .SRTYPE("SYNC")) u_oddr_audio_mclk (
        .Q(audio_mclk), .C0(clk_24), .C1(~clk_24), .CE(1'b1),
        .D0(clk_12_q), .D1(clk_12_q), .R(1'b0), .S(1'b0)
    );
    ODDR2 #(.DDR_ALIGNMENT("NONE"), .INIT(1'b0), .SRTYPE("SYNC")) u_oddr_vga_clk (
        .Q(vga_clk), .C0(pix_clk), .C1(~pix_clk), .CE(1'b1),
        .D0(1'b0), .D1(1'b1), .R(1'b0), .S(1'b0)
    );
`endif

    // Synchronize rst_n into pix_clk and audio_mclk domains
    (* ASYNC_REG = "TRUE" *) reg [1:0] pix_rst_sync = 2'b00;
    always @(posedge pix_clk or negedge rst_n) begin
        if (!rst_n) pix_rst_sync <= 2'b00;
        else        pix_rst_sync <= {pix_rst_sync[0], 1'b1};
    end
    wire pix_rst_n = pix_rst_sync[1];

    (* ASYNC_REG = "TRUE" *) reg [1:0] aud_rst_sync = 2'b00;
    always @(posedge clk_24 or negedge rst_n) begin
        if (!rst_n) aud_rst_sync <= 2'b00;
        else        aud_rst_sync <= {aud_rst_sync[0], 1'b1};
    end
    wire audio_rst_n = aud_rst_sync[1];

    // 32 MB Mobile LPDDR Controller (unused video port tied off so XST trims it)
    wire        mem_init_done, mem_req, mem_we, mem_burst, mem_rvalid, mem_ready;
    wire [24:2] mem_addr;
    wire [31:0] mem_wdata, mem_rdata;
    wire [3:0]  mem_wstrb;
    wire [2:0]  dram_rd_tap;
    wire        vid_ready_u, vid_rvalid_u;
    wire [31:0] vid_rdata_u;

    lpddr_ctrl #(
        .SIM_FAST_INIT (SIM_FAST_INIT)
    ) u_lpddr (
        .clk_25        (clk_25),
        .rst_n         (rst_n),
        .clk_100       (clk_100),
        .clk_50        (clk_50),
        .rd_tap        (dram_rd_tap),
        .mem_init_done (mem_init_done),
        .mem_req       (mem_req),
        .mem_we        (mem_we),
        .mem_burst     (mem_burst),
        .mem_addr      (mem_addr),
        .mem_wdata     (mem_wdata),
        .mem_wdata1    (32'd0),
        .mem_wdata2    (32'd0),
        .mem_wdata3    (32'd0),
        .mem_wstrb     (mem_wstrb),
        .mem_wstrb1    (4'd0),
        .mem_wstrb2    (4'd0),
        .mem_wstrb3    (4'd0),
        .mem_rdata     (mem_rdata),
        .mem_rvalid    (mem_rvalid),
        .mem_ready     (mem_ready),
        .vid_req       (1'b0),
        .vid_addr      (23'd0),
        .vid_words     (7'd0),
        .vid_ready     (vid_ready_u),
        .vid_rvalid    (vid_rvalid_u),
        .vid_rdata     (vid_rdata_u),
        .lpddr_ck_p    (lpddr_ck_p),
        .lpddr_ck_n    (lpddr_ck_n),
        .lpddr_cke     (lpddr_cke),
        .lpddr_ras_n   (lpddr_ras_n),
        .lpddr_cas_n   (lpddr_cas_n),
        .lpddr_we_n    (lpddr_we_n),
        .lpddr_ba      (lpddr_ba),
        .lpddr_a       (lpddr_a),
        .lpddr_dm      (lpddr_dm),
        .lpddr_dq      (lpddr_dq),
        .lpddr_dqs     (lpddr_dqs)
    );

    wire [15:0] dbg_cs_u, dbg_ip_u;
    wire        dbg_halt_u;

    panonimbus_g1_soc #(
        .SYS_ID_VAL     (32'h504E_0101),
        .CLK_MHZ        (17),
        .BOOT_ADDR_BITS (11),
        .MEM_ADDR_W     (25),
        .BOOT_HEX       (BOOT_HEX)
    ) u_soc (
        .clk_25          (clk_25),
        .rst_n           (rst_n),
        .usb_dcm_locked  (usb_dcm_locked),
        .button          (button),
        .led_red         (led_red),
        .led_green       (led_green),
        .led_blue        (led_blue),
        .usb_rst_n       (usb_reset_n),
        .uhub_rst_n      (uhub_reset_n),
        .eth_rst_n       (eth_rst_n),
        .uart_txd        (uart_txd),
        .uart_rxd        (uart_rxd),
        .spi_cs_n        (spi_cs_n),
        .spi_clk         (spi_clk),
        .spi_mosi        (spi_mosi),
        .spi_miso        (spi_miso),
        .idt_sclk        (idt_sclk),
        .idt_data        (idt_data),
        .idt_strobe      (idt_strobe),
        .audio_scl       (audio_scl),
        .audio_sda       (audio_sda),
        .audio_mclk      (clk_12_q),
        .audio_rst_n     (audio_rst_n),
        .audio_bclk      (audio_bclk),
        .audio_daclrc    (audio_daclrc),
        .audio_dacdat    (audio_dacdat),
        .audio_adclrc    (audio_adclrc),
        .usb_cs_n        (usb_cs_n),
        .usb_rd_n        (usb_rd_n),
        .usb_wr_n        (usb_wr_n),
        .usb_irq         (usb_irq),
        .usb_a           (usb_a),
        .usb_d           (usb_d),
        .uhub_hs_ind     (uhub_hs_ind),
        .uhub_scl        (uhub_scl),
        .uhub_sda        (uhub_sda),
        .eth_mdio        (eth_mdio),
        .eth_mdc         (eth_mdc),
        .eth_rxd         (eth_rxd),
        .eth_rxdv        (eth_rxdv),
        .eth_rxc         (eth_rxc),
        .eth_rxer        (eth_rxer),
        .eth_txer        (eth_txer),
        .eth_txc         (eth_txc),
        .eth_txen        (eth_txen),
        .eth_txd         (eth_txd),
        .eth_col         (eth_col),
        .eth_crs         (eth_crs),
        .eth_int_n       (eth_int_n),
        .eth_link        (eth_link),
        .mem_init_done   (mem_init_done),
        .mem_req         (mem_req),
        .mem_we          (mem_we),
        .mem_burst       (mem_burst),
        .mem_addr        (mem_addr),
        .mem_wdata       (mem_wdata),
        .mem_wstrb       (mem_wstrb),
        .mem_rdata       (mem_rdata),
        .mem_rvalid      (mem_rvalid),
        .mem_ready       (mem_ready),
        .dram_rd_tap     (dram_rd_tap),
        .pix_clk         (pix_clk),
        .pix_rst_n       (pix_rst_n),
        .vid_hsync       (vga_hsync),
        .vid_vsync       (vga_vsync),
        .vid_de          (vga_blank_n),
        .vid_r           (vga_r),
        .vid_g           (vga_g),
        .vid_b           (vga_b),
        .pix_clk_sel_ext (pix_clk_sel_ext),
        .dbg_nimbus_cs   (dbg_cs_u),
        .dbg_nimbus_ip   (dbg_ip_u),
        .dbg_nimbus_halt (dbg_halt_u)
    );

endmodule
