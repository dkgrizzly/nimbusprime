// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus G1 — Unified Single-Clock (clk_25) SoC (Option A, <=35/36 RAMB16)
//   - Hazard3 RV32IC (EXTENSION_ZIFENCEI=1) + 8 KB boot_sram (4 BRAM) + 4 KB icache_g1 (3 BRAM)
//   - RM Nimbus PC-186 (BIOS_IN_EXT=1, L1=4KB 3 BRAM, VRAM=40KB 20 BRAM, OSD=80x25 2 BRAM, 12M I2S)
//   - Micrel KSZ8721BL 10/100 MII Ethernet (RX_RING_BITS=1 -> 3 BRAM)
//   - NXP ISP1760BE + USB2513 16-bit Async Parallel Host Bridge (0 BRAM)
//   - IDT ICS307M-02LF + WM8750BL I2C Controller (0 BRAM)
//   - Total BRAM: 4 + 3 + 3 + 20 + 2 + 3 = 35 / 36 RAMB16

`timescale 1ns / 1ps

module panonimbus_g1_soc #(
    parameter [31:0]  SYS_ID_VAL     = 32'h504E_0101, // "PN" G1=0101
    parameter integer CLK_MHZ        = 25,
    parameter integer BOOT_ADDR_BITS = 11,            // 8 KB boot_sram (4x RAMB16)
    parameter integer MEM_ADDR_W     = 25,            // 32 MB LPDDR
    parameter         BOOT_HEX       = "build/boot_g1.hex"
) (
    input  wire                  clk_25,
    input  wire                  rst_n,
    input  wire                  usb_dcm_locked,

    // Board GPIO & Debug/KVM UART
    input  wire                  button,
    output wire                  led_red,
    output wire                  led_green,
    output wire                  led_blue,
    output wire                  usb_rst_n,
    output wire                  uhub_rst_n,
    output wire                  eth_rst_n,
    output wire                  uart_txd,
    input  wire                  uart_rxd,

    // SPI Flash
    output wire                  spi_cs_n,
    output wire                  spi_clk,
    output wire                  spi_mosi,
    input  wire                  spi_miso,

    // IDT ICS307M & WM8750BL Audio I2C / I2S
    output wire                  idt_sclk,
    output wire                  idt_data,
    output wire                  idt_strobe,
    inout  wire                  audio_scl,
    inout  wire                  audio_sda,
    input  wire                  audio_mclk,
    input  wire                  audio_rst_n,
    output wire                  audio_bclk,
    output wire                  audio_daclrc,
    output wire                  audio_dacdat,
    output wire                  audio_adclrc,

    // NXP ISP1760BE + USB2513 Host Interface
    output wire                  usb_cs_n,
    output wire                  usb_rd_n,
    output wire                  usb_wr_n,
    input  wire                  usb_irq,
    output wire [17:1]           usb_a,
    inout  wire [15:0]           usb_d,
    input  wire                  uhub_hs_ind,
    inout  wire                  uhub_scl,
    inout  wire                  uhub_sda,

    // Ethernet 10/100 MII & MDIO (Micrel KSZ8721BL)
    inout  wire                  eth_mdio,
    output wire                  eth_mdc,
    input  wire [3:0]            eth_rxd,
    input  wire                  eth_rxdv,
    input  wire                  eth_rxc,
    input  wire                  eth_rxer,
    output wire                  eth_txer,
    input  wire                  eth_txc,
    output wire                  eth_txen,
    output wire [3:0]            eth_txd,
    input  wire                  eth_col,
    input  wire                  eth_crs,
    input  wire                  eth_int_n,
    input  wire                  eth_link,

    // External 32 MB LPDDR Controller Bus (clk_25 domain)
    input  wire                  mem_init_done,
    output wire                  mem_req,
    output wire                  mem_we,
    output wire                  mem_burst,
    output wire [MEM_ADDR_W-1:2] mem_addr,
    output wire [31:0]           mem_wdata,
    output wire [3:0]            mem_wstrb,
    input  wire [31:0]           mem_rdata,
    input  wire                  mem_rvalid,
    input  wire                  mem_ready,
    output wire [2:0]            dram_rd_tap,

    // 1280x1024@60 Video Scanout (pix_clk = 108.000 MHz via IDT ICS307M)
    input  wire                  pix_clk,
    input  wire                  pix_rst_n,
    output wire                  vid_hsync,
    output wire                  vid_vsync,
    output wire                  vid_de,
    output wire [7:0]            vid_r,
    output wire [7:0]            vid_g,
    output wire [7:0]            vid_b,
    output wire                  pix_clk_sel_ext,

    // Telemetry
    output wire [15:0]           dbg_nimbus_cs,
    output wire [15:0]           dbg_nimbus_ip,
    output wire                  dbg_nimbus_halt
`ifdef VERILATOR
    ,
    input  wire                  sim_mdio_i,
    output wire                  sim_mdio_o,
    output wire                  sim_mdio_oe,
    input  wire                  sim_aud_scl_i,
    output wire                  sim_aud_scl_oe_n,
    input  wire                  sim_aud_sda_i,
    output wire                  sim_aud_sda_oe_n,
    input  wire [15:0]           sim_usb_d_i,
    output wire [15:0]           sim_usb_d_o,
    output wire                  sim_usb_d_oe,
    input  wire                  sim_uhub_scl_i,
    output wire                  sim_uhub_scl_oe_n,
    input  wire                  sim_uhub_sda_i,
    output wire                  sim_uhub_sda_oe_n
`endif
);

    // -------------------------------------------------------------------------
    // Hazard3 RV32IC Control Plane CPU (with Zifencei for LPDDR I-cache)
    // -------------------------------------------------------------------------
    wire [31:0] i_haddr, d_haddr, d_hwdata, i_hrdata, d_hrdata;
    wire [1:0]  i_htrans, d_htrans;
    wire [2:0]  i_hsize, d_hsize, i_hburst, d_hburst;
    wire [3:0]  i_hprot, d_hprot;
    wire [7:0]  i_hmaster, d_hmaster;
    wire        i_hwrite, d_hwrite, i_hmastlock, d_hmastlock, d_hexcl;
    wire        i_hready, i_hresp, d_hready, d_hresp;
    wire [31:0] i_hwdata_u;
    wire        fence_i_vld, fence_d_vld;

    reg fence_i_q = 1'b0;
    always @(posedge clk_25 or negedge rst_n) begin
        if (!rst_n) fence_i_q <= 1'b0;
        else        fence_i_q <= fence_i_vld && !fence_i_q;
    end

    wire [15:0] irq_to_cpu;
    wire        timer_irq_to_cpu;
    wire        gpio_btn_irq, uart_rx_irq, eth_irq_out, usb_irq_out, nimbus_irq_out;
    wire        flush_i_u, flush_d_u, soft_reset_u;

    hazard3_cpu_2port #(
        .RESET_VECTOR       (32'h0000_0000),
        .MTVEC_INIT         (32'h0000_0000),
        .EXTENSION_A        (0),
        .EXTENSION_C        (1),
        .EXTENSION_M        (0),
        .EXTENSION_ZBA      (0),
        .EXTENSION_ZBB      (0),
        .EXTENSION_ZBS      (0),
        .EXTENSION_ZIFENCEI (1),
        .U_MODE             (0),
        .MMU_TLB            (0),
        .CSR_M_MANDATORY    (1),
        .CSR_M_TRAP         (1),
        .CSR_COUNTER        (0),
        .DEBUG_SUPPORT      (0),
        .NUM_IRQS           (16),
        .REDUCED_BYPASS     (1),
        .MUL_FAST           (0),
        .MUL_FASTER         (0),
        .MULH_FAST          (0),
        .FAST_BRANCHCMP     (0),
        .BRANCH_PREDICTOR   (0),
        .RESET_REGFILE      (0)
    ) u_cpu (
        .clk                        (clk_25),
        .clk_always_on              (clk_25),
        .rst_n                      (rst_n),
        .pwrup_req                  (),
        .pwrup_ack                  (1'b1),
        .clk_en                     (),
        .unblock_out                (),
        .unblock_in                 (1'b1),
        .i_haddr                    (i_haddr),
        .i_hwrite                   (i_hwrite),
        .i_htrans                   (i_htrans),
        .i_hsize                    (i_hsize),
        .i_hburst                   (i_hburst),
        .i_hprot                    (i_hprot),
        .i_hmastlock                (i_hmastlock),
        .i_hmaster                  (i_hmaster),
        .i_hready                   (i_hready),
        .i_hresp                    (i_hresp),
        .i_hwdata                   (i_hwdata_u),
        .i_hrdata                   (i_hrdata),
        .d_haddr                    (d_haddr),
        .d_hwrite                   (d_hwrite),
        .d_htrans                   (d_htrans),
        .d_hsize                    (d_hsize),
        .d_hburst                   (d_hburst),
        .d_hprot                    (d_hprot),
        .d_hmastlock                (d_hmastlock),
        .d_hmaster                  (d_hmaster),
        .d_hexcl                    (d_hexcl),
        .d_hready                   (d_hready),
        .d_hresp                    (d_hresp),
        .d_hexokay                  (1'b1),
        .d_hwdata                   (d_hwdata),
        .d_hrdata                   (d_hrdata),
        .fence_i_vld                (fence_i_vld),
        .fence_d_vld                (fence_d_vld),
        .fence_rdy                  (1'b1),
        .dbg_req_halt               (1'b0),
        .dbg_req_halt_on_reset      (1'b0),
        .dbg_req_resume             (1'b0),
        .dbg_halted                 (),
        .dbg_running                (),
        .dbg_data0_rdata            (32'd0),
        .dbg_data0_wdata            (),
        .dbg_data0_wen              (),
        .dbg_instr_data             (32'd0),
        .dbg_instr_data_vld         (1'b0),
        .dbg_instr_data_rdy         (),
        .dbg_instr_caught_exception (),
        .dbg_instr_caught_ebreak    (),
        .dbg_sbus_addr              (32'd0),
        .dbg_sbus_write             (1'b0),
        .dbg_sbus_size              (2'd0),
        .dbg_sbus_vld               (1'b0),
        .dbg_sbus_rdy               (),
        .dbg_sbus_err               (),
        .dbg_sbus_wdata             (32'd0),
        .dbg_sbus_rdata             (),
        .mhartid_val                (32'd0),
        .eco_version                (4'd0),
        .irq                        (irq_to_cpu),
        .soft_irq                   (1'b0),
        .timer_irq                  (timer_irq_to_cpu)
    );

    // -------------------------------------------------------------------------
    // Instruction AHB-Lite Mux: boot_sram (0x0000_0000) vs icache_g1 (0x8000_0000)
    // -------------------------------------------------------------------------
    wire        i_sel_icache = i_haddr[31];
    reg         i_sel_icache_q;
    wire [31:0] ia_tcm_hrdata, ic_hrdata;
    wire        ia_tcm_hreadyout, ic_hreadyout, ia_tcm_hresp, ic_hresp;

    always @(posedge clk_25 or negedge rst_n) begin
        if (!rst_n)
            i_sel_icache_q <= 1'b0;
        else if (i_hready && i_htrans[1])
            i_sel_icache_q <= i_sel_icache;
    end

    assign i_hrdata = i_sel_icache_q ? ic_hrdata    : ia_tcm_hrdata;
    assign i_hready = i_sel_icache_q ? ic_hreadyout : ia_tcm_hreadyout;
    assign i_hresp  = 1'b0;

    // -------------------------------------------------------------------------
    // Data AHB-Lite Address Decoder
    // -------------------------------------------------------------------------
    localparam [3:0]
        SLV_NONE    = 4'd0,
        SLV_SRAM    = 4'd1,
        SLV_TIM     = 4'd2,
        SLV_GPIO    = 4'd3,
        SLV_SPI     = 4'd4,
        SLV_I2C_AUD = 4'd5,
        SLV_ETH     = 4'd6,
        SLV_NIMBUS  = 4'd7,
        SLV_USB     = 4'd8,
        SLV_DRAM    = 4'd9;

    wire is_sram    = (d_haddr[31:BOOT_ADDR_BITS+2] == {(30-BOOT_ADDR_BITS){1'b0}});
    wire is_mmio0   = (d_haddr[31:16] == 16'h1000);
    wire is_usb     = (d_haddr[31:19] == 13'h0400); // 0x2000_0000..0x2007_FFFF (512 KB)
    wire is_dram    = (d_haddr[31:28] == 4'h8);

    wire sram_hsel    = is_sram;
    wire tim_hsel     = is_mmio0 && (d_haddr[15:12] == 4'h0);
    wire gpio_hsel    = is_mmio0 && (d_haddr[15:12] == 4'h1);
    wire spi_hsel     = is_mmio0 && (d_haddr[15:12] == 4'h2);
    wire i2c_aud_hsel = is_mmio0 && (d_haddr[15:12] == 4'h3);
    wire eth_hsel     = is_mmio0 && (d_haddr[15:12] == 4'h5);
    wire nmb_reg_hsel = is_mmio0 && (d_haddr[15:12] == 4'h6);
    wire nmb_osd_hsel = is_mmio0 && (d_haddr[15:14] == 2'b10); // 0x1000_8000..BFFF
    wire nmb_any_hsel = nmb_reg_hsel || nmb_osd_hsel;
    wire usb_hsel     = is_usb;
    wire dram_hsel    = is_dram;

    reg [3:0] d_slv_dph;
    wire [3:0] d_slv_next = sram_hsel    ? SLV_SRAM    :
                            tim_hsel     ? SLV_TIM     :
                            gpio_hsel    ? SLV_GPIO    :
                            spi_hsel     ? SLV_SPI     :
                            i2c_aud_hsel ? SLV_I2C_AUD :
                            eth_hsel     ? SLV_ETH     :
                            nmb_any_hsel ? SLV_NIMBUS  :
                            usb_hsel     ? SLV_USB     :
                            dram_hsel    ? SLV_DRAM    : SLV_NONE;

    always @(posedge clk_25 or negedge rst_n) begin
        if (!rst_n)
            d_slv_dph <= SLV_NONE;
        else if (d_hready)
            d_slv_dph <= d_htrans[1] ? d_slv_next : SLV_NONE;
    end

    wire [31:0] db_hrdata, tim_hrdata, gpio_hrdata, spi_hrdata, i2c_aud_hrdata;
    wire [31:0] eth_hrdata, nmb_hrdata, usb_hrdata, dram_hrdata;
    wire        db_hreadyout, tim_hreadyout, gpio_hreadyout, spi_hreadyout, i2c_aud_hreadyout;
    wire        eth_hreadyout, nmb_hreadyout, usb_hreadyout, dram_hreadyout;
    wire        db_hresp, tim_hresp, gpio_hresp, spi_hresp, i2c_aud_hresp;
    wire        eth_hresp, nmb_hresp, usb_hresp, dram_hresp;

    reg [31:0] d_hrdata_mux;
    reg        d_hready_mux;
    reg        d_hresp_mux;

    always @(*) begin
        case (d_slv_dph)
            SLV_SRAM:    begin d_hrdata_mux = db_hrdata;      d_hready_mux = db_hreadyout;      d_hresp_mux = db_hresp;      end
            SLV_TIM:     begin d_hrdata_mux = tim_hrdata;     d_hready_mux = tim_hreadyout;     d_hresp_mux = tim_hresp;     end
            SLV_GPIO:    begin d_hrdata_mux = gpio_hrdata;    d_hready_mux = gpio_hreadyout;    d_hresp_mux = gpio_hresp;    end
            SLV_SPI:     begin d_hrdata_mux = spi_hrdata;     d_hready_mux = spi_hreadyout;     d_hresp_mux = spi_hresp;     end
            SLV_I2C_AUD: begin d_hrdata_mux = i2c_aud_hrdata; d_hready_mux = i2c_aud_hreadyout; d_hresp_mux = i2c_aud_hresp; end
            SLV_ETH:     begin d_hrdata_mux = eth_hrdata;     d_hready_mux = eth_hreadyout;     d_hresp_mux = eth_hresp;     end
            SLV_NIMBUS:  begin d_hrdata_mux = nmb_hrdata;     d_hready_mux = nmb_hreadyout;     d_hresp_mux = nmb_hresp;     end
            SLV_USB:     begin d_hrdata_mux = usb_hrdata;     d_hready_mux = usb_hreadyout;     d_hresp_mux = usb_hresp;     end
            SLV_DRAM:    begin d_hrdata_mux = dram_hrdata;    d_hready_mux = dram_hreadyout;    d_hresp_mux = dram_hresp;    end
            default:     begin d_hrdata_mux = 32'd0;          d_hready_mux = 1'b1;              d_hresp_mux = 1'b0;          end
        endcase
    end

    assign d_hrdata = d_hrdata_mux;
    assign d_hready = d_hready_mux;
    assign d_hresp  = d_hresp_mux;

    // -------------------------------------------------------------------------
    // 8 KB Boot/Data Dual-Port BRAM (4x RAMB16, PORTB_SHARED_RW=1)
    // -------------------------------------------------------------------------
    boot_sram #(
        .INIT_HEX        (BOOT_HEX),
        .ADDR_BITS       (BOOT_ADDR_BITS),
        .PORTB_SHARED_RW (1)
    ) u_tcm (
        .clk          (clk_25),
        .rst_n        (rst_n),
        .ia_hsel      (!i_sel_icache),
        .ia_htrans    (i_htrans),
        .ia_haddr     (i_haddr),
        .ia_hready_in (i_hready),
        .ia_hrdata    (ia_tcm_hrdata),
        .ia_hreadyout (ia_tcm_hreadyout),
        .ia_hresp     (ia_tcm_hresp),
        .db_hsel      (sram_hsel),
        .db_htrans    (d_htrans),
        .db_hwrite    (d_hwrite),
        .db_hsize     (d_hsize),
        .db_haddr     (d_haddr),
        .db_hwdata    (d_hwdata),
        .db_hready_in (d_hready),
        .db_hrdata    (db_hrdata),
        .db_hreadyout (db_hreadyout),
        .db_hresp     (db_hresp)
    );

    // -------------------------------------------------------------------------
    // 4 KB Direct-Mapped LPDDR Instruction Cache (3x RAMB16)
    // -------------------------------------------------------------------------
    wire                  ic_mem_req, ic_mem_we, ic_mem_burst, ic_mem_rvalid, ic_mem_ready;
    wire [MEM_ADDR_W-1:2] ic_mem_addr;
    wire [31:0]           ic_mem_wdata, ic_mem_rdata;
    wire [3:0]            ic_mem_wstrb;

    icache_g1 #(
        .MEM_ADDR_W (MEM_ADDR_W)
    ) u_icache (
        .clk        (clk_25),
        .rst_n      (rst_n),
        .hsel       (i_sel_icache),
        .htrans     (i_htrans),
        .haddr      (i_haddr),
        .hready_in  (i_hready),
        .hrdata     (ic_hrdata),
        .hreadyout  (ic_hreadyout),
        .hresp      (ic_hresp),
        .flush      (flush_i_u || fence_i_q),
        .mem_req    (ic_mem_req),
        .mem_we     (ic_mem_we),
        .mem_burst  (ic_mem_burst),
        .mem_addr   (ic_mem_addr),
        .mem_wdata  (ic_mem_wdata),
        .mem_wstrb  (ic_mem_wstrb),
        .mem_rdata  (ic_mem_rdata),
        .mem_rvalid (ic_mem_rvalid),
        .mem_ready  (ic_mem_ready)
    );

    // -------------------------------------------------------------------------
    // System Timer & IRQ Controller (0x1000_0000)
    // -------------------------------------------------------------------------
    timer_irq #(
        .SYS_ID_VAL (SYS_ID_VAL),
        .CLK_MHZ    (CLK_MHZ[7:0])
    ) u_timer_irq (
        .clk            (clk_25),
        .rst_n          (rst_n),
        .hsel           (tim_hsel),
        .htrans         (d_htrans),
        .hwrite         (d_hwrite),
        .haddr          (d_haddr),
        .hwdata         (d_hwdata),
        .hready_in      (d_hready),
        .hrdata         (tim_hrdata),
        .hreadyout      (tim_hreadyout),
        .hresp          (tim_hresp),
        .dcm_locked     (1'b1),
        .mem_init_done  (mem_init_done),
        .flush_i        (flush_i_u),
        .flush_d        (flush_d_u),
        .soft_reset_req (soft_reset_u),
        .lpddr_rd_tap   (dram_rd_tap),
        .irq_in         ({11'd0, nimbus_irq_out, usb_irq_out, eth_irq_out, uart_rx_irq, gpio_btn_irq}),
        .irq_out        (irq_to_cpu),
        .timer_irq_out  (timer_irq_to_cpu)
    );

    // -------------------------------------------------------------------------
    // GPIO + Debug/KVM UART (0x1000_1000)
    // -------------------------------------------------------------------------
    gpio_ctrl #(
        .CLK_MHZ        (CLK_MHZ),
        .BTN_ACTIVE_LOW (0),
        .LED_ACTIVE_LOW (1)
    ) u_gpio (
        .clk          (clk_25),
        .rst_n        (rst_n),
        .hsel         (gpio_hsel),
        .htrans       (d_htrans),
        .hwrite       (d_hwrite),
        .haddr        (d_haddr),
        .hwdata       (d_hwdata),
        .hready_in    (d_hready),
        .hrdata       (gpio_hrdata),
        .hreadyout    (gpio_hreadyout),
        .hresp        (gpio_hresp),
        .button       (button),
        .led_red      (led_red),
        .led_green    (led_green),
        .led_blue     (led_blue),
        .usb_rst_n    (usb_rst_n),
        .uhub_rst_n   (uhub_rst_n),
        .eth_rst_n    (eth_rst_n),
        .gpio_btn_irq (gpio_btn_irq),
        .uart_rx_irq  (uart_rx_irq),
        .uart_txd     (uart_txd),
        .uart_rxd     (uart_rxd)
    );

    // -------------------------------------------------------------------------
    // SPI Flash Master (0x1000_2000)
    // -------------------------------------------------------------------------
    spi_master u_spi (
        .clk       (clk_25),
        .rst_n     (rst_n),
        .hsel      (spi_hsel),
        .htrans    (d_htrans),
        .hwrite    (d_hwrite),
        .haddr     (d_haddr),
        .hwdata    (d_hwdata),
        .hready_in (d_hready),
        .hrdata    (spi_hrdata),
        .hreadyout (spi_hreadyout),
        .hresp     (spi_hresp),
        .spi_cs_n  (spi_cs_n),
        .spi_clk   (spi_clk),
        .spi_mosi  (spi_mosi),
        .spi_miso  (spi_miso)
    );

    // -------------------------------------------------------------------------
    // IDT ICS307M Serializer + WM8750BL Audio I2C (0x1000_3000)
    // -------------------------------------------------------------------------
    wire idt_mclk_sel_u;
    idt_i2c_ctrl #(.CLK_MHZ(CLK_MHZ)) u_i2c_aud (
        .clk           (clk_25),
        .rst_n         (rst_n),
        .hsel          (i2c_aud_hsel),
        .htrans        (d_htrans),
        .hwrite        (d_hwrite),
        .haddr         (d_haddr),
        .hwdata        (d_hwdata),
        .hready_in     (d_hready),
        .hrdata        (i2c_aud_hrdata),
        .hreadyout     (i2c_aud_hreadyout),
        .hresp         (i2c_aud_hresp),
        .audio_mclk_in (audio_mclk),
        .idt_sclk      (idt_sclk),
        .idt_data      (idt_data),
        .idt_strobe    (idt_strobe),
        .mclk_sel_44k1 (idt_mclk_sel_u),
        .audio_scl     (audio_scl),
        .audio_sda     (audio_sda)
`ifdef VERILATOR
        ,
        .sim_audio_scl_i    (sim_aud_scl_i),
        .sim_audio_scl_oe_n (sim_aud_scl_oe_n),
        .sim_audio_sda_i    (sim_aud_sda_i),
        .sim_audio_sda_oe_n (sim_aud_sda_oe_n)
`endif
    );

    // -------------------------------------------------------------------------
    // Micrel KSZ8721BL 10/100 MII Ethernet MAC (0x1000_5000, 3x RAMB16)
    // -------------------------------------------------------------------------
    wire [3:0] eth_txd_hi_u;
    wire       eth_gtx_clk_out_u;
    eth_mac #(
        .CLK_MHZ      (CLK_MHZ),
        .SUPPORT_GMII (0),
        .RX_RING_BITS (1),
        .TX_RING_BITS (0)
    ) u_eth (
        .clk             (clk_25),
        .rst_n           (rst_n),
        .hsel            (eth_hsel),
        .htrans          (d_htrans),
        .hwrite          (d_hwrite),
        .haddr           (d_haddr),
        .hwdata          (d_hwdata),
        .hready_in       (d_hready),
        .hrdata          (eth_hrdata),
        .hreadyout       (eth_hreadyout),
        .hresp           (eth_hresp),
        .eth_irq         (eth_irq_out),
        .eth_mdio        (eth_mdio),
        .eth_mdc         (eth_mdc),
        .eth_rxd         (eth_rxd),
        .eth_rxd_hi      (4'd0),
        .eth_rxdv        (eth_rxdv),
        .eth_rxc         (eth_rxc),
        .eth_rxer        (eth_rxer),
        .eth_txer        (eth_txer),
        .eth_txc         (eth_txc),
        .eth_txen        (eth_txen),
        .eth_txd         (eth_txd),
        .eth_txd_hi      (eth_txd_hi_u),
        .eth_gtx_clk_in  (1'b0),
        .eth_gtx_clk_out (eth_gtx_clk_out_u),
        .eth_col         (eth_col),
        .eth_crs         (eth_crs),
        .eth_int_n       (eth_int_n),
        .eth_link        (eth_link)
`ifdef VERILATOR
        ,
        .sim_mdio_i      (sim_mdio_i),
        .sim_mdio_o      (sim_mdio_o),
        .sim_mdio_oe     (sim_mdio_oe)
`endif
    );

    // -------------------------------------------------------------------------
    // NXP ISP1760BE + USB2513 16-bit Async Parallel Host Bridge (0x2000_0000)
    // -------------------------------------------------------------------------
    isp1760_bridge u_usb (
        .clk            (clk_25),
        .rst_n          (rst_n),
        .usb_dcm_locked (usb_dcm_locked),
        .hsel           (usb_hsel),
        .htrans         (d_htrans),
        .hwrite         (d_hwrite),
        .hsize          (d_hsize),
        .haddr          (d_haddr),
        .hwdata         (d_hwdata),
        .hready_in      (d_hready),
        .hrdata         (usb_hrdata),
        .hreadyout      (usb_hreadyout),
        .hresp          (usb_hresp),
        .usb_irq_out    (usb_irq_out),
        .usb_cs_n       (usb_cs_n),
        .usb_rd_n       (usb_rd_n),
        .usb_wr_n       (usb_wr_n),
        .usb_irq        (usb_irq),
        .usb_a          (usb_a),
        .usb_d          (usb_d),
        .uhub_hs_ind    (uhub_hs_ind),
        .uhub_scl       (uhub_scl),
        .uhub_sda       (uhub_sda)
`ifdef VERILATOR
        ,
        .sim_usb_d_i       (sim_usb_d_i),
        .sim_usb_d_o       (sim_usb_d_o),
        .sim_usb_d_oe      (sim_usb_d_oe),
        .sim_uhub_scl_i    (sim_uhub_scl_i),
        .sim_uhub_scl_oe_n (sim_uhub_scl_oe_n),
        .sim_uhub_sda_i    (sim_uhub_sda_i),
        .sim_uhub_sda_oe_n (sim_uhub_sda_oe_n)
`endif
    );

    // -------------------------------------------------------------------------
    // RM Nimbus PC-186 Bridge & Option A Low-BRAM Machine
    // -------------------------------------------------------------------------
    wire        nmb_cpu_hold_rst, nmb_pace_8mhz, nmb_ram_1536k, nmb_fpu_en, nmb_util_en, nmb_osd_en;
    wire        nmb_fpu_req, nmb_fpu_has_mem, nmb_fpu_done, nmb_inv_en;
    wire [7:0]  nmb_fpu_op, nmb_fpu_modrm, nmb_fpu_mcu80;
    wire [19:0] nmb_fpu_ea;
    wire [15:0] nmb_fpu_cs, nmb_fpu_ip;
    wire [11:0] nmb_inv_idx;
    wire        nmb_rtc_wr, nmb_rtc_sel;
    wire [31:0] nmb_rtc_wdata, nmb_rtc_time_r, nmb_rtc_date_r;
    wire [1:0]  nmb_fdc_present, nmb_fdc_wp;
    wire        nmb_rom_en, nmb_rom_wr;
    wire [13:0] nmb_rom_addr;
    wire [31:0] nmb_rom_wdata, nmb_rom_rdata;
    wire        nmb_nv_wr, nmb_dirty_clr, nmb_nv_dirty;
    wire [3:0]  nmb_nv_addr;
    wire [15:0] nmb_nv_wdata, nmb_nv_rdata;
    wire        nmb_osd_wr;
    wire [11:0] nmb_osd_addr;
    wire [15:0] nmb_osd_wdata;
    wire        nmb_kbd_push, nmb_kbd_full;
    wire [7:0]  nmb_kbd_scancode;
    wire        nmb_chb_rx_push, nmb_chb_rx_full, nmb_chb_tx_pop, nmb_chb_tx_empty;
    wire [7:0]  nmb_chb_rx_data, nmb_chb_tx_data;
    wire        nmb_mouse_wr, nmb_js_wr, nmb_js_port;
    wire signed [7:0] nmb_mouse_dx, nmb_mouse_dy;
    wire [2:0]  nmb_mouse_btn;
    wire [3:0]  nmb_js_dirs;
    wire        nmb_fdc_req, nmb_fdc_req_wr, nmb_fdc_req_drv, nmb_fdc_req_side;
    wire [7:0]  nmb_fdc_req_trk, nmb_fdc_req_sec;
    wire        nmb_fdc_done, nmb_fdc_err, nmb_fdc_bwr;
    wire [8:0]  nmb_fdc_baddr;
    wire [7:0]  nmb_fdc_bwdata, nmb_fdc_brdata;
    wire        nmb_sasi_cdb_req, nmb_sasi_data_req, nmb_sasi_resp_wr, nmb_sasi_resp_more;
    wire [79:0] nmb_sasi_cdb_flat;
    wire [2:0]  nmb_sasi_resp_phase;
    wire [9:0]  nmb_sasi_resp_len;
    wire [7:0]  nmb_sasi_resp_status;
    wire        nmb_sasi_bwr;
    wire [8:0]  nmb_sasi_baddr;
    wire [7:0]  nmb_sasi_bwdata, nmb_sasi_brdata;
    wire        nmb_ext_req, nmb_ext_we, nmb_ext_done;
    wire [18:0] nmb_ext_addr;
    wire [31:0] nmb_ext_wdata, nmb_ext_rdata;
    wire [3:0]  nmb_ext_wstrb;
    wire [7:0]  nmb_dbg_mcu80, nmb_dbg_reg92;
    wire        nmb_frame_tick;
    wire signed [15:0] nmb_pcm_l_u, nmb_pcm_r_u;

    nimbus_ahb_bridge u_nmb_bridge (
        .clk_50                (clk_25),
        .clk_25                (clk_25),
        .rst_n                 (rst_n),
        .hsel_reg              (nmb_reg_hsel),
        .hsel_osd              (nmb_osd_hsel),
        .hsel_rom              (1'b0),
        .htrans                (d_htrans),
        .hwrite                (d_hwrite),
        .hsize                 (d_hsize),
        .haddr                 (d_haddr),
        .hwdata                (d_hwdata),
        .hready_in             (d_hready),
        .hrdata                (nmb_hrdata),
        .hreadyout             (nmb_hreadyout),
        .hresp                 (nmb_hresp),
        .vid_sel_dyn           (pix_clk_sel_ext),
        .cpu_hold_rst          (nmb_cpu_hold_rst),
        .pace_8mhz_en          (nmb_pace_8mhz),
        .ram_1536k_en          (nmb_ram_1536k),
        .fpu_en                (nmb_fpu_en),
        .util_en               (nmb_util_en),
        .fpu_host_req          (nmb_fpu_req),
        .fpu_host_op           (nmb_fpu_op),
        .fpu_host_modrm        (nmb_fpu_modrm),
        .fpu_host_ea           (nmb_fpu_ea),
        .fpu_host_has_mem      (nmb_fpu_has_mem),
        .fpu_host_mcu80        (nmb_fpu_mcu80),
        .fpu_host_cs           (nmb_fpu_cs),
        .fpu_host_ip           (nmb_fpu_ip),
        .fpu_host_done         (nmb_fpu_done),
        .host_inv_en           (nmb_inv_en),
        .host_inv_idx          (nmb_inv_idx),
        .host_rtc_wr           (nmb_rtc_wr),
        .host_rtc_sel          (nmb_rtc_sel),
        .host_rtc_wdata        (nmb_rtc_wdata),
        .host_rtc_time_r       (nmb_rtc_time_r),
        .host_rtc_date_r       (nmb_rtc_date_r),
        .osd_en                (nmb_osd_en),
        .fdc_drv_present       (nmb_fdc_present),
        .fdc_drv_wp            (nmb_fdc_wp),
        .host_rom_en           (nmb_rom_en),
        .host_rom_wr           (nmb_rom_wr),
        .host_rom_addr         (nmb_rom_addr),
        .host_rom_wdata        (nmb_rom_wdata),
        .host_rom_rdata        (nmb_rom_rdata),
        .host_nv_wr            (nmb_nv_wr),
        .host_nv_addr          (nmb_nv_addr),
        .host_nv_wdata         (nmb_nv_wdata),
        .host_nv_rdata         (nmb_nv_rdata),
        .host_dirty_clr        (nmb_dirty_clr),
        .nvram_dirty           (nmb_nv_dirty),
        .osd_wr                (nmb_osd_wr),
        .osd_addr              (nmb_osd_addr),
        .osd_wdata             (nmb_osd_wdata),
        .host_kbd_push         (nmb_kbd_push),
        .host_kbd_scancode     (nmb_kbd_scancode),
        .host_kbd_full         (nmb_kbd_full),
        .chb_rx_push           (nmb_chb_rx_push),
        .chb_rx_data           (nmb_chb_rx_data),
        .chb_rx_full           (nmb_chb_rx_full),
        .chb_tx_pop            (nmb_chb_tx_pop),
        .chb_tx_data           (nmb_chb_tx_data),
        .chb_tx_empty          (nmb_chb_tx_empty),
        .host_mouse_wr         (nmb_mouse_wr),
        .host_mouse_dx         (nmb_mouse_dx),
        .host_mouse_dy         (nmb_mouse_dy),
        .host_mouse_btn        (nmb_mouse_btn),
        .host_js_wr            (nmb_js_wr),
        .host_js_port          (nmb_js_port),
        .host_js_dirs          (nmb_js_dirs),
        .fdc_host_req          (nmb_fdc_req),
        .fdc_host_req_wr       (nmb_fdc_req_wr),
        .fdc_host_req_drv      (nmb_fdc_req_drv),
        .fdc_host_req_side     (nmb_fdc_req_side),
        .fdc_host_req_track    (nmb_fdc_req_trk),
        .fdc_host_req_sector   (nmb_fdc_req_sec),
        .fdc_host_done         (nmb_fdc_done),
        .fdc_host_err          (nmb_fdc_err),
        .fdc_buf_wr            (nmb_fdc_bwr),
        .fdc_buf_addr          (nmb_fdc_baddr),
        .fdc_buf_wdata         (nmb_fdc_bwdata),
        .fdc_buf_rdata         (nmb_fdc_brdata),
        .sasi_host_cdb_req     (nmb_sasi_cdb_req),
        .sasi_host_data_req    (nmb_sasi_data_req),
        .sasi_host_cdb_flat    (nmb_sasi_cdb_flat),
        .sasi_host_resp_wr     (nmb_sasi_resp_wr),
        .sasi_host_resp_phase  (nmb_sasi_resp_phase),
        .sasi_host_resp_len    (nmb_sasi_resp_len),
        .sasi_host_resp_status (nmb_sasi_resp_status),
        .sasi_host_resp_more   (nmb_sasi_resp_more),
        .sasi_buf_wr           (nmb_sasi_bwr),
        .sasi_buf_addr         (nmb_sasi_baddr),
        .sasi_buf_wdata        (nmb_sasi_bwdata),
        .sasi_buf_rdata        (nmb_sasi_brdata),
        .dbg_cs                (dbg_nimbus_cs),
        .dbg_ip                (dbg_nimbus_ip),
        .dbg_halt              (dbg_nimbus_halt),
        .dbg_mcu80             (nmb_dbg_mcu80),
        .dbg_reg92             (nmb_dbg_reg92),
        .dbg_umcs_base         (10'h3C0),
        .vid_frame_tick        (nmb_frame_tick),
        .nimbus_irq            (nimbus_irq_out)
    );

    nimbus_machine #(
        .BIOS_IN_EXT  (1),
        .L1_ADDR_BITS (10),
        .OSD_COMPACT  (1),
        .MCLK_USB_12M (1),
        .CLK_DIV3     ((CLK_MHZ <= 18) ? 1 : 0)
    ) u_nimbus (
        .clk_cpu               (clk_25),
        .rst_n                 (rst_n),
        .cpu_hold_rst          (nmb_cpu_hold_rst),
        .pace_8mhz_en          (nmb_pace_8mhz),
        .ram_1536k_en          (nmb_ram_1536k),
        .fpu_en                (nmb_fpu_en),
        .util_en               (nmb_util_en),
        .fpu_host_req          (nmb_fpu_req),
        .fpu_host_op           (nmb_fpu_op),
        .fpu_host_modrm        (nmb_fpu_modrm),
        .fpu_host_ea           (nmb_fpu_ea),
        .fpu_host_has_mem      (nmb_fpu_has_mem),
        .fpu_host_mcu80        (nmb_fpu_mcu80),
        .fpu_host_cs           (nmb_fpu_cs),
        .fpu_host_ip           (nmb_fpu_ip),
        .fpu_host_done         (nmb_fpu_done),
        .host_inv_en           (nmb_inv_en),
        .host_inv_idx          (nmb_inv_idx),
        .host_rtc_wr           (nmb_rtc_wr),
        .host_rtc_sel          (nmb_rtc_sel),
        .host_rtc_wdata        (nmb_rtc_wdata),
        .host_rtc_time_r       (nmb_rtc_time_r),
        .host_rtc_date_r       (nmb_rtc_date_r),
        .host_rom_en           (1'b0),
        .host_rom_wr           (1'b0),
        .host_rom_addr         (14'd0),
        .host_rom_wdata        (32'd0),
        .host_rom_rdata        (nmb_rom_rdata),
        .host_nv_wr            (nmb_nv_wr),
        .host_nv_addr          (nmb_nv_addr),
        .host_nv_wdata         (nmb_nv_wdata),
        .host_nv_rdata         (nmb_nv_rdata),
        .host_dirty_clr        (nmb_dirty_clr),
        .nvram_dirty           (nmb_nv_dirty),
        .osd_clk               (clk_25),
        .osd_en                (nmb_osd_en),
        .osd_wr                (nmb_osd_wr),
        .osd_addr              (nmb_osd_addr),
        .osd_wdata             (nmb_osd_wdata),
        .host_kbd_push         (nmb_kbd_push),
        .host_kbd_scancode     (nmb_kbd_scancode),
        .host_kbd_full         (nmb_kbd_full),
        .chb_rx_push           (nmb_chb_rx_push),
        .chb_rx_data           (nmb_chb_rx_data),
        .chb_rx_full           (nmb_chb_rx_full),
        .chb_tx_pop            (nmb_chb_tx_pop),
        .chb_tx_data           (nmb_chb_tx_data),
        .chb_tx_empty          (nmb_chb_tx_empty),
        .host_mouse_wr         (nmb_mouse_wr),
        .host_mouse_dx         (nmb_mouse_dx),
        .host_mouse_dy         (nmb_mouse_dy),
        .host_mouse_btn        (nmb_mouse_btn),
        .host_js_wr            (nmb_js_wr),
        .host_js_port          (nmb_js_port),
        .host_js_dirs          (nmb_js_dirs),
        .fdc_drv_present       (nmb_fdc_present),
        .fdc_drv_wp            (nmb_fdc_wp),
        .fdc_host_req          (nmb_fdc_req),
        .fdc_host_req_wr       (nmb_fdc_req_wr),
        .fdc_host_req_drv      (nmb_fdc_req_drv),
        .fdc_host_req_side     (nmb_fdc_req_side),
        .fdc_host_req_track    (nmb_fdc_req_trk),
        .fdc_host_req_sector   (nmb_fdc_req_sec),
        .fdc_host_done         (nmb_fdc_done),
        .fdc_host_err          (nmb_fdc_err),
        .fdc_buf_wr            (nmb_fdc_bwr),
        .fdc_buf_addr          (nmb_fdc_baddr),
        .fdc_buf_wdata         (nmb_fdc_bwdata),
        .fdc_buf_rdata         (nmb_fdc_brdata),
        .sasi_host_cdb_req     (nmb_sasi_cdb_req),
        .sasi_host_data_req    (nmb_sasi_data_req),
        .sasi_host_cdb_flat    (nmb_sasi_cdb_flat),
        .sasi_host_resp_wr     (nmb_sasi_resp_wr),
        .sasi_host_resp_phase  (nmb_sasi_resp_phase),
        .sasi_host_resp_len    (nmb_sasi_resp_len),
        .sasi_host_resp_status (nmb_sasi_resp_status),
        .sasi_host_resp_more   (nmb_sasi_resp_more),
        .sasi_buf_wr           (nmb_sasi_bwr),
        .sasi_buf_addr         (nmb_sasi_baddr),
        .sasi_buf_wdata        (nmb_sasi_bwdata),
        .sasi_buf_rdata        (nmb_sasi_brdata),
        .ext_req               (nmb_ext_req),
        .ext_we                (nmb_ext_we),
        .ext_dword_addr        (nmb_ext_addr),
        .ext_wdata             (nmb_ext_wdata),
        .ext_wstrb             (nmb_ext_wstrb),
        .ext_rdata             (nmb_ext_rdata),
        .ext_done              (nmb_ext_done),
        .pix_clk               (pix_clk),
        .pix_rst_n             (pix_rst_n),
        .vid_hsync             (vid_hsync),
        .vid_vsync             (vid_vsync),
        .vid_de                (vid_de),
        .vid_r                 (vid_r),
        .vid_g                 (vid_g),
        .vid_b                 (vid_b),
        .vid_frame_tick        (nmb_frame_tick),
        .audio_mclk            (audio_mclk),
        .audio_rst_n           (audio_rst_n),
        .audio_bclk            (audio_bclk),
        .audio_daclrc          (audio_daclrc),
        .audio_dacdat          (audio_dacdat),
        .audio_adclrc          (audio_adclrc),
        .dbg_pcm_l             (nmb_pcm_l_u),
        .dbg_pcm_r             (nmb_pcm_r_u),
        .dbg_cs                (dbg_nimbus_cs),
        .dbg_ip                (dbg_nimbus_ip),
        .dbg_halt              (dbg_nimbus_halt),
        .dbg_mcu80             (nmb_dbg_mcu80),
        .dbg_reg92             (nmb_dbg_reg92)
    );

    // -------------------------------------------------------------------------
    // Shared 3-Port 32 MB LPDDR Arbiter (icache_g1 + Nimbus RAM/BIOS + Hazard3 AHB)
    // -------------------------------------------------------------------------
    lpddr_arbiter #(
        .MEM_ADDR_W (MEM_ADDR_W)
    ) u_lpddr_arb (
        .clk            (clk_25),
        .rst_n          (rst_n),
        .ic_req         (ic_mem_req),
        .ic_we          (ic_mem_we),
        .ic_burst       (ic_mem_burst),
        .ic_addr        (ic_mem_addr),
        .ic_wdata       (ic_mem_wdata),
        .ic_wstrb       (ic_mem_wstrb),
        .ic_rdata       (ic_mem_rdata),
        .ic_rvalid      (ic_mem_rvalid),
        .ic_ready       (ic_mem_ready),
        .nmb_req        (nmb_ext_req),
        .nmb_we         (nmb_ext_we),
        .nmb_dword_addr (nmb_ext_addr),
        .nmb_wdata      (nmb_ext_wdata),
        .nmb_wstrb      (nmb_ext_wstrb),
        .nmb_rdata      (nmb_ext_rdata),
        .nmb_done       (nmb_ext_done),
        .cpu_hsel       (dram_hsel),
        .cpu_htrans     (d_htrans),
        .cpu_hwrite     (d_hwrite),
        .cpu_hsize      (d_hsize),
        .cpu_haddr      (d_haddr),
        .cpu_hwdata     (d_hwdata),
        .cpu_hready_in  (d_hready),
        .cpu_hrdata     (dram_hrdata),
        .cpu_hreadyout  (dram_hreadyout),
        .cpu_hresp      (dram_hresp),
        .mem_init_done  (mem_init_done),
        .mem_req        (mem_req),
        .mem_we         (mem_we),
        .mem_burst      (mem_burst),
        .mem_addr       (mem_addr),
        .mem_wdata      (mem_wdata),
        .mem_wstrb      (mem_wstrb),
        .mem_rdata      (mem_rdata),
        .mem_rvalid     (mem_rvalid),
        .mem_ready      (mem_ready)
    );

endmodule
