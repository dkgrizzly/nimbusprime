// SPDX-License-Identifier: GPL-3.0-or-later
// NimbusPrime — GW2A-18C Resource Budget Synthesis Probe (M2: includes QuickDDR3 + ddr3_arbiter + MicroSD SPI)

`timescale 1ns / 1ps

module budget_probe_top (
    input  wire        clk_27,
    input  wire        btn_n,
    output wire [5:0]  led_n,
    output wire        uart_tx,
    input  wire        uart_rx,

    // Onboard SPI Flash + Core MicroSD SPI
    output wire        spi_cs_n,
    output wire        spi_clk,
    output wire        spi_mosi,
    input  wire        spi_miso,
    output wire        sd_cs_n,
    output wire        sd_clk,
    output wire        sd_mosi,
    input  wire        sd_miso,
    input  wire        sd_cd_n,

    // Dock HDMI
    output wire        tmds_clk_p,
    output wire        tmds_clk_n,
    output wire [2:0]  tmds_d_p,
    output wire [2:0]  tmds_d_n,

    // Dock USB3317 ULPI
    input  wire        ulpi_clk,
    input  wire        ulpi_dir,
    input  wire        ulpi_nxt,
    output wire        ulpi_stp,
    inout  wire [7:0]  ulpi_data,

    // Dock RTL8201F RMII Ethernet
    inout  wire        eth_mdio,
    output wire        eth_mdc,
    input  wire        eth_ref_clk,
    input  wire        eth_crs_dv,
    input  wire [1:0]  eth_rxd,
    output wire        eth_txen,
    output wire [1:0]  eth_txd,
    output wire        phy_rst_n,

    // Dock PT8211 Audio
    output wire        hp_bck,
    output wire        hp_ws,
    output wire        hp_din,
    output wire        pa_en,

    // Core 128 MB DDR3
    output wire        ddr_ck_p,
    output wire        ddr_ck_n,
    output wire        ddr_reset_n,
    output wire        ddr_cke,
    output wire        ddr_cs_n,
    output wire        ddr_ras_n,
    output wire        ddr_cas_n,
    output wire        ddr_we_n,
    output wire        ddr_odt,
    output wire [2:0]  ddr_ba,
    output wire [13:0] ddr_addr,
    output wire [1:0]  ddr_dm,
    inout  wire [15:0] ddr_dq,
    inout  wire [1:0]  ddr_dqs_p,
    inout  wire [1:0]  ddr_dqs_n
);

    assign ddr_addr[13] = 1'b0;

    wire clk_150_u, clk_25, pix_clk, clk_tmds_5x;
    wire pll_locked, rst_n, rst_pix_n, rst_hdmi_n;

    tp20k_clock_reset #(.VIDEO_MODE(0)) u_clk_rst (
        .clk_27      (clk_27),
        .btn_rst_n   (btn_n),
        .clk_150     (clk_150_u),
        .clk_25      (clk_25),
        .pix_clk     (pix_clk),
        .clk_tmds_5x (clk_tmds_5x),
        .pll_locked  (pll_locked),
        .rst_soc_n   (rst_n),
        .rst_pix_n   (rst_pix_n),
        .rst_hdmi_n  (rst_hdmi_n),
        .phy_rst_n   (phy_rst_n)
    );

    // QuickDDR3 (GW2A, 128 MB, ASYNC_CLK=1 -> usr_clk=clk_25)
    wire         ddr_clk_u, ddr_rst_u, ddr_pll_lock_u;
    wire         ddr_init_done, ddr_calib_err;
    wire [31:0]  ddr_calib_info;
    wire         ddr_req_valid, ddr_req_ready, ddr_req_we;
    wire [22:0]  ddr_req_addr;
    wire [127:0] ddr_req_wdata, ddr_rd_data;
    wire [15:0]  ddr_req_wstrb;
    wire         ddr_rd_valid, ddr_rd_ready;

    quickddr3 #(
        .PHY_FAMILY ("GW2A"),
        .DEVICE     ("GW2A-18C"),
        .FREQ_MODE  (0),
        .LOOKAHEAD  (0),
        .ASYNC_CLK  (1),
        .ROW_BITS   (13),
        .COL_BITS   (10),
        .BA_BITS    (3),
        .LANES      (2),
        .TAG_BITS   (4),
        .ADDR_MAP   ("RBC"),
        .DENSITY_GB (1),
        .SIM_FAST   (0)
    ) u_qddr3 (
        .clkin       (clk_27),
        .rst_n       (btn_n),
        .psda_in     (4'd4),
        .clk_out     (ddr_clk_u),
        .rst_out     (ddr_rst_u),
        .pll_lock    (ddr_pll_lock_u),
        .usr_clk     (clk_25),
        .usr_rst     (~rst_n),
        .init_done   (ddr_init_done),
        .calib_err   (ddr_calib_err),
        .calib_info  (ddr_calib_info),
        .req_valid   (ddr_req_valid),
        .req_ready   (ddr_req_ready),
        .req_we      (ddr_req_we),
        .req_addr    (ddr_req_addr),
        .req_wdata   (ddr_req_wdata),
        .req_wstrb   (ddr_req_wstrb),
        .req_tag     (4'd0),
        .rd_valid    (ddr_rd_valid),
        .rd_ready    (ddr_rd_ready),
        .rd_data     (ddr_rd_data),
        .rd_tag      (),
        .ddr_ck_p    (ddr_ck_p),
        .ddr_ck_n    (ddr_ck_n),
        .ddr_reset_n (ddr_reset_n),
        .ddr_cke     (ddr_cke),
        .ddr_cs_n    (ddr_cs_n),
        .ddr_ras_n   (ddr_ras_n),
        .ddr_cas_n   (ddr_cas_n),
        .ddr_we_n    (ddr_we_n),
        .ddr_odt     (ddr_odt),
        .ddr_ba      (ddr_ba),
        .ddr_addr    (ddr_addr[12:0]),
        .ddr_dm      (ddr_dm),
        .ddr_dq      (ddr_dq),
        .ddr_dqs_p   (ddr_dqs_p),
        .ddr_dqs_n   (ddr_dqs_n)
    );

    // Hazard3 RV32IC + Zifencei
    wire [31:0] i_haddr, d_haddr, d_hwdata, i_hrdata, d_hrdata, i_hwdata_u;
    wire [1:0]  i_htrans, d_htrans;
    wire [2:0]  i_hsize, d_hsize, i_hburst, d_hburst;
    wire [3:0]  i_hprot, d_hprot;
    wire [7:0]  i_hmaster, d_hmaster;
    wire        i_hwrite, d_hwrite, i_hmastlock, d_hmastlock, d_hexcl;
    wire        i_hready, i_hresp, d_hready, d_hresp;
    wire        fence_i_vld, fence_d_vld;
    wire        timer_irq_to_cpu, gpio_btn_irq, uart_rx_irq, eth_irq_out, usb_irq_out, nmb_irq_u;
    wire [5:0]  irq_to_cpu = {1'b0, nmb_irq_u, eth_irq_out, usb_irq_out, uart_rx_irq, gpio_btn_irq};

    reg fence_i_q = 1'b0;
    always @(posedge clk_25 or negedge rst_n) begin
        if (!rst_n) fence_i_q <= 1'b0;
        else        fence_i_q <= fence_i_vld && !fence_i_q;
    end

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
        .NUM_IRQS           (6),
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

    // Instruction AHB Mux
    wire        i_sel_ic   = i_haddr[31];
    reg         i_sel_ic_q = 1'b0;
    wire [31:0] ia_hrdata, ic_hrdata;
    wire        ia_hready, ic_hready, ia_hresp, ic_hresp;
    always @(posedge clk_25 or negedge rst_n) begin
        if (!rst_n) i_sel_ic_q <= 1'b0;
        else if (i_hready) i_sel_ic_q <= i_sel_ic;
    end
    assign i_hrdata = i_sel_ic_q ? ic_hrdata : ia_hrdata;
    assign i_hready = ia_hready & ic_hready;
    assign i_hresp  = ia_hresp  | ic_hresp;

    // Data AHB Decoder
    wire d_sel_sram = (d_haddr[31:16] == 16'h0000);
    wire d_sel_tim  = (d_haddr[31:12] == 20'h10000);
    wire d_sel_gpio = (d_haddr[31:12] == 20'h10001);
    wire d_sel_spi  = (d_haddr[31:12] == 20'h10002);
    wire d_sel_sd   = (d_haddr[31:12] == 20'h10003);
    wire d_sel_eth  = (d_haddr[31:12] == 20'h10005);
    wire d_sel_nmb  = (d_haddr[31:12] == 20'h10006);
    wire d_sel_osd  = (d_haddr[31:14] == 18'h04002);
    wire d_sel_rom  = (d_haddr[31:16] == 16'h1001);
    wire d_sel_usb  = (d_haddr[31:12] == 20'h20000);
    wire d_sel_ddr  = d_haddr[31];

    reg [3:0] d_slv_q = 4'd0;
    always @(posedge clk_25 or negedge rst_n) begin
        if (!rst_n) d_slv_q <= 4'd0;
        else if (d_hready) begin
            if      (d_sel_sram) d_slv_q <= 4'd1;
            else if (d_sel_tim)  d_slv_q <= 4'd2;
            else if (d_sel_gpio) d_slv_q <= 4'd3;
            else if (d_sel_spi)  d_slv_q <= 4'd4;
            else if (d_sel_sd)   d_slv_q <= 4'd8;
            else if (d_sel_eth)  d_slv_q <= 4'd5;
            else if (d_sel_nmb || d_sel_osd || d_sel_rom) d_slv_q <= 4'd6;
            else if (d_sel_usb)  d_slv_q <= 4'd7;
            else if (d_sel_ddr)  d_slv_q <= 4'd9;
            else                 d_slv_q <= 4'd0;
        end
    end

    wire [31:0] sram_hrdata, tim_hrdata, gpio_hrdata, spi_hrdata, sd_hrdata, eth_hrdata, nmb_hrdata, usb_hrdata, ddr_hrdata;
    wire        sram_hrdy, tim_hrdy, gpio_hrdy, spi_hrdy, sd_hrdy, eth_hrdy, nmb_hrdy, usb_hrdy, ddr_hrdy;
    assign d_hrdata = (d_slv_q == 4'd1) ? sram_hrdata :
                      (d_slv_q == 4'd2) ? tim_hrdata  :
                      (d_slv_q == 4'd3) ? gpio_hrdata :
                      (d_slv_q == 4'd4) ? spi_hrdata  :
                      (d_slv_q == 4'd8) ? sd_hrdata   :
                      (d_slv_q == 4'd5) ? eth_hrdata  :
                      (d_slv_q == 4'd6) ? nmb_hrdata  :
                      (d_slv_q == 4'd7) ? usb_hrdata  :
                      (d_slv_q == 4'd9) ? ddr_hrdata  : 32'd0;
    assign d_hready = sram_hrdy & tim_hrdy & gpio_hrdy & spi_hrdy & sd_hrdy & eth_hrdy & nmb_hrdy & usb_hrdy & ddr_hrdy;
    assign d_hresp  = 1'b0;

    boot_sram #(.INIT_HEX(""), .ADDR_BITS(11), .PORTB_SHARED_RW(1)) u_sram (
        .clk(clk_25), .rst_n(rst_n),
        .ia_hsel(!i_sel_ic), .ia_htrans(i_htrans), .ia_haddr(i_haddr), .ia_hready_in(i_hready),
        .ia_hrdata(ia_hrdata), .ia_hreadyout(ia_hready), .ia_hresp(ia_hresp),
        .db_hsel(d_sel_sram), .db_htrans(d_htrans), .db_hwrite(d_hwrite), .db_hsize(d_hsize),
        .db_haddr(d_haddr), .db_hwdata(d_hwdata), .db_hready_in(d_hready),
        .db_hrdata(sram_hrdata), .db_hreadyout(sram_hrdy), .db_hresp()
    );

    wire        ic_mem_req, ic_mem_we_u, ic_mem_burst_u, ic_mem_rvalid, ic_mem_ready;
    wire [26:2] ic_mem_addr;
    wire [31:0] ic_mem_wdata_u, ic_mem_rdata;
    wire [3:0]  ic_mem_wstrb_u;
    icache_xip #(.MEM_ADDR_W(27)) u_icache (
        .clk(clk_25), .rst_n(rst_n),
        .hsel(i_sel_ic), .htrans(i_htrans), .haddr(i_haddr), .hready_in(i_hready),
        .hrdata(ic_hrdata), .hreadyout(ic_hready), .hresp(ic_hresp),
        .flush(fence_i_q),
        .mem_req(ic_mem_req), .mem_we(ic_mem_we_u), .mem_burst(ic_mem_burst_u),
        .mem_addr(ic_mem_addr), .mem_wdata(ic_mem_wdata_u), .mem_wstrb(ic_mem_wstrb_u),
        .mem_rdata(ic_mem_rdata), .mem_rvalid(ic_mem_rvalid), .mem_ready(ic_mem_ready)
    );

    wire        nmb_ext_req, nmb_ext_we, nmb_ext_done;
    wire [18:0] nmb_ext_addr;
    wire [31:0] nmb_ext_wdata, nmb_ext_rdata;
    wire [3:0]  nmb_ext_wstrb;

    ddr3_arbiter #(.MEM_ADDR_W(27)) u_arb (
        .clk(clk_25), .rst_n(rst_n),
        .ic_req(ic_mem_req), .ic_addr(ic_mem_addr), .ic_rdata(ic_mem_rdata),
        .ic_rvalid(ic_mem_rvalid), .ic_ready(ic_mem_ready),
        .nmb_req(nmb_ext_req), .nmb_we(nmb_ext_we), .nmb_dword_addr(nmb_ext_addr),
        .nmb_wdata(nmb_ext_wdata), .nmb_wstrb(nmb_ext_wstrb), .nmb_rdata(nmb_ext_rdata), .nmb_done(nmb_ext_done),
        .cpu_hsel(d_sel_ddr), .cpu_htrans(d_htrans), .cpu_hwrite(d_hwrite), .cpu_hsize(d_hsize),
        .cpu_haddr(d_haddr), .cpu_hwdata(d_hwdata), .cpu_hready_in(d_hready),
        .cpu_hrdata(ddr_hrdata), .cpu_hreadyout(ddr_hrdy), .cpu_hresp(),
        .ddr_init_done(ddr_init_done),
        .ddr_req_valid(ddr_req_valid), .ddr_req_ready(ddr_req_ready),
        .ddr_req_we(ddr_req_we), .ddr_req_addr(ddr_req_addr),
        .ddr_req_wdata(ddr_req_wdata), .ddr_req_wstrb(ddr_req_wstrb),
        .ddr_rd_valid(ddr_rd_valid), .ddr_rd_ready(ddr_rd_ready), .ddr_rd_data(ddr_rd_data)
    );

    wire led_r, led_g, led_b, u_rst_u, uh_rst_u, e_rst_u;
    assign led_n = ~{pll_locked, ddr_init_done, ddr_calib_err, led_b, led_g, led_r};

    gpio_ctrl #(.CLK_MHZ(25), .BTN_ACTIVE_LOW(1), .LED_ACTIVE_LOW(0), .ENABLE_PWM(0)) u_gpio (
        .clk(clk_25), .rst_n(rst_n),
        .hsel(d_sel_gpio), .htrans(d_htrans), .hwrite(d_hwrite), .haddr(d_haddr),
        .hwdata(d_hwdata), .hready_in(d_hready), .hrdata(gpio_hrdata), .hreadyout(gpio_hrdy), .hresp(),
        .button(btn_n), .sd_cd_n(sd_cd_n),
        .led_red(led_r), .led_green(led_g), .led_blue(led_b),
        .usb_rst_n(u_rst_u), .uhub_rst_n(uh_rst_u), .eth_rst_n(e_rst_u),
        .gpio_btn_irq(gpio_btn_irq), .uart_rx_irq(uart_rx_irq),
        .uart_txd(uart_tx), .uart_rxd(uart_rx)
    );

    wire [4:0]  dram_tap_u;
    wire        flush_i_u, flush_d_u, soft_rst_u;
    wire [15:0] tim_irq_out_u;
    timer_irq #(.SYS_ID_VAL(32'h4E50_2001), .CLK_MHZ(25)) u_tim (
        .clk(clk_25), .rst_n(rst_n),
        .hsel(d_sel_tim), .htrans(d_htrans), .hwrite(d_hwrite), .haddr(d_haddr),
        .hwdata(d_hwdata), .hready_in(d_hready), .hrdata(tim_hrdata), .hreadyout(tim_hrdy), .hresp(),
        .dcm_locked(pll_locked), .mem_init_done(ddr_init_done),
        .mem_calib_err(1'b0), .mem_calib_info(32'd0),
        .flush_i(flush_i_u), .flush_d(flush_d_u), .soft_reset_req(soft_rst_u),
        .lpddr_rd_tap(dram_tap_u),
        .irq_in({10'd0, irq_to_cpu}), .irq_out(tim_irq_out_u), .timer_irq_out(timer_irq_to_cpu)
    );

    spi_master u_spi (
        .clk(clk_25), .rst_n(rst_n),
        .hsel(d_sel_spi), .htrans(d_htrans), .hwrite(d_hwrite), .haddr(d_haddr),
        .hwdata(d_hwdata), .hready_in(d_hready), .hrdata(spi_hrdata), .hreadyout(spi_hrdy), .hresp(),
        .spi_cs_n(spi_cs_n), .spi_clk(spi_clk), .spi_mosi(spi_mosi), .spi_miso(spi_miso)
    );

    spi_master u_sd_spi (
        .clk(clk_25), .rst_n(rst_n),
        .hsel(d_sel_sd), .htrans(d_htrans), .hwrite(d_hwrite), .haddr(d_haddr),
        .hwdata(d_hwdata), .hready_in(d_hready), .hrdata(sd_hrdata), .hreadyout(sd_hrdy), .hresp(),
        .spi_cs_n(sd_cs_n), .spi_clk(sd_clk), .spi_mosi(sd_mosi), .spi_miso(sd_miso)
    );

    wire [3:0] eth_txd_4, eth_txd_hi_u;
    wire       eth_gtx_clk_out_u, eth_txer_u;
    assign eth_txd = eth_txd_4[1:0];
    eth_mac #(.CLK_MHZ(25), .RMII_MODE(1), .SUPPORT_GMII(0), .RX_RING_BITS(1), .TX_RING_BITS(0)) u_eth (
        .clk(clk_25), .rst_n(rst_n),
        .hsel(d_sel_eth), .htrans(d_htrans), .hwrite(d_hwrite), .haddr(d_haddr),
        .hwdata(d_hwdata), .hready_in(d_hready), .hrdata(eth_hrdata), .hreadyout(eth_hrdy), .hresp(),
        .eth_irq(eth_irq_out),
        .eth_mdio(eth_mdio), .eth_mdc(eth_mdc),
        .eth_rxd({2'b00, eth_rxd}), .eth_rxd_hi(4'd0), .eth_rxdv(eth_crs_dv), .eth_rxc(eth_ref_clk),
        .eth_rxer(1'b0), .eth_txer(eth_txer_u), .eth_txc(eth_ref_clk), .eth_txen(eth_txen),
        .eth_txd(eth_txd_4), .eth_txd_hi(eth_txd_hi_u), .eth_gtx_clk_in(1'b0), .eth_gtx_clk_out(eth_gtx_clk_out_u),
        .eth_col(1'b0), .eth_crs(1'b0), .eth_int_n(1'b1), .eth_link(1'b1)
    );

    wire        usb_inv_vld, usb_dma_req, usb_dma_we, usb_dma_burst, usb_rst_u;
    wire [10:0] usb_inv_idx;
    wire [26:2] usb_dma_addr;
    wire [31:0] usb_dma_wd0, usb_dma_wd1, usb_dma_wd2, usb_dma_wd3;
    wire [3:0]  usb_dma_ws0, usb_dma_ws1, usb_dma_ws2, usb_dma_ws3;
    ulpi_usb_host #(.MEM_ADDR_W(27), .ENABLE_DMA(0), .ENABLE_DBG_TRACE(0), .TX_READBACK(0)) u_usb (
        .clk(clk_25), .rst_n(rst_n),
        .hsel(d_sel_usb), .htrans(d_htrans), .hwrite(d_hwrite), .haddr(d_haddr),
        .hwdata(d_hwdata), .hready_in(d_hready), .hrdata(usb_hrdata), .hreadyout(usb_hrdy), .hresp(),
        .usb_irq(usb_irq_out),
        .wcb_drain_req(), .wcb_busy(1'b0),
        .inv_valid(usb_inv_vld), .inv_index(usb_inv_idx), .inv_busy(1'b0),
        .dma_req(usb_dma_req), .dma_we(usb_dma_we), .dma_burst(usb_dma_burst),
        .dma_addr(usb_dma_addr),
        .dma_wdata0(usb_dma_wd0), .dma_wdata1(usb_dma_wd1), .dma_wdata2(usb_dma_wd2), .dma_wdata3(usb_dma_wd3),
        .dma_wstrb0(usb_dma_ws0), .dma_wstrb1(usb_dma_ws1), .dma_wstrb2(usb_dma_ws2), .dma_wstrb3(usb_dma_ws3),
        .dma_rdata(32'd0), .dma_rvalid(1'b0), .dma_ready(1'b1),
        .ulpi_clk(ulpi_clk), .ulpi_dir(ulpi_dir), .ulpi_nxt(ulpi_nxt), .ulpi_stp(ulpi_stp),
        .ulpi_data(ulpi_data), .usb_rst_n(usb_rst_u)
    );

    // RM Nimbus PC-186 Option A + AHB Bridge
    wire        vid_sel_dyn_u, cpu_hold_rst, pace_8mhz_en, ram_1536k_en, fpu_en, util_en, osd_en;
    wire [1:0]  fdc_drv_present, fdc_drv_wp;
    wire        fpu_host_req, fpu_host_has_mem, fpu_host_done;
    wire [7:0]  fpu_host_op, fpu_host_modrm, fpu_host_mcu80;
    wire [19:0] fpu_host_ea;
    wire [15:0] fpu_host_cs, fpu_host_ip;
    wire        host_inv_en, host_rtc_wr, host_rtc_sel;
    wire [11:0] host_inv_idx;
    wire [31:0] host_rtc_wdata, host_rtc_time_r, host_rtc_date_r;
    wire        host_rom_en, host_rom_wr;
    wire [13:0] host_rom_addr;
    wire [31:0] host_rom_wdata, host_rom_rdata;
    wire        host_nv_wr, host_dirty_clr, nvram_dirty;
    wire [3:0]  host_nv_addr;
    wire [15:0] host_nv_wdata, host_nv_rdata;
    wire        osd_wr;
    wire [11:0] osd_addr;
    wire [15:0] osd_wdata;
    wire        host_kbd_push, host_kbd_full, chb_rx_push, chb_rx_full, chb_tx_pop, chb_tx_empty;
    wire [7:0]  host_kbd_scancode, chb_rx_data, chb_tx_data;
    wire        host_mouse_wr, host_js_wr, host_js_port;
    wire signed [7:0] host_mouse_dx, host_mouse_dy;
    wire [2:0]  host_mouse_btn;
    wire [3:0]  host_js_dirs;
    wire        fdc_host_req, fdc_host_req_wr, fdc_host_req_drv, fdc_host_req_side, fdc_host_done, fdc_host_err, fdc_buf_wr;
    wire [7:0]  fdc_host_req_track, fdc_host_req_sector, fdc_buf_wdata, fdc_buf_rdata;
    wire [8:0]  fdc_buf_addr;
    wire        sasi_host_cdb_req, sasi_host_data_req, sasi_host_resp_wr, sasi_host_resp_more, sasi_buf_wr;
    wire [79:0] sasi_host_cdb_flat;
    wire [2:0]  sasi_host_resp_phase;
    wire [9:0]  sasi_host_resp_len;
    wire [7:0]  sasi_host_resp_status, sasi_buf_wdata, sasi_buf_rdata;
    wire [8:0]  sasi_buf_addr;
    wire [15:0] dbg_cs, dbg_ip;
    wire        dbg_halt;
    wire [7:0]  dbg_mcu80, dbg_reg92;
    wire        vid_hsync, vid_vsync, vid_de, vid_frame_tick;
    wire [7:0]  vid_r, vid_g, vid_b;

    nimbus_ahb_bridge u_nmb_br (
        .clk_50(clk_25), .clk_25(clk_25), .rst_n(rst_n),
        .hsel_reg(d_sel_nmb), .hsel_osd(d_sel_osd), .hsel_rom(d_sel_rom),
        .htrans(d_htrans), .hwrite(d_hwrite), .hsize(d_hsize), .haddr(d_haddr),
        .hwdata(d_hwdata), .hready_in(d_hready), .hrdata(nmb_hrdata), .hreadyout(nmb_hrdy), .hresp(),
        .vid_sel_dyn(vid_sel_dyn_u),
        .cpu_hold_rst(cpu_hold_rst), .pace_8mhz_en(pace_8mhz_en), .ram_1536k_en(ram_1536k_en),
        .fpu_en(fpu_en), .util_en(util_en), .osd_en(osd_en),
        .fdc_drv_present(fdc_drv_present), .fdc_drv_wp(fdc_drv_wp),
        .fpu_host_req(fpu_host_req), .fpu_host_op(fpu_host_op), .fpu_host_modrm(fpu_host_modrm),
        .fpu_host_ea(fpu_host_ea), .fpu_host_has_mem(fpu_host_has_mem), .fpu_host_mcu80(fpu_host_mcu80),
        .fpu_host_cs(fpu_host_cs), .fpu_host_ip(fpu_host_ip), .fpu_host_done(fpu_host_done),
        .host_inv_en(host_inv_en), .host_inv_idx(host_inv_idx),
        .host_rtc_wr(host_rtc_wr), .host_rtc_sel(host_rtc_sel), .host_rtc_wdata(host_rtc_wdata),
        .host_rtc_time_r(host_rtc_time_r), .host_rtc_date_r(host_rtc_date_r),
        .host_rom_en(host_rom_en), .host_rom_wr(host_rom_wr), .host_rom_addr(host_rom_addr),
        .host_rom_wdata(host_rom_wdata), .host_rom_rdata(host_rom_rdata),
        .host_nv_wr(host_nv_wr), .host_nv_addr(host_nv_addr), .host_nv_wdata(host_nv_wdata),
        .host_nv_rdata(host_nv_rdata), .host_dirty_clr(host_dirty_clr), .nvram_dirty(nvram_dirty),
        .osd_wr(osd_wr), .osd_addr(osd_addr), .osd_wdata(osd_wdata),
        .host_kbd_push(host_kbd_push), .host_kbd_scancode(host_kbd_scancode), .host_kbd_full(host_kbd_full),
        .chb_rx_push(chb_rx_push), .chb_rx_data(chb_rx_data), .chb_rx_full(chb_rx_full),
        .chb_tx_pop(chb_tx_pop), .chb_tx_data(chb_tx_data), .chb_tx_empty(chb_tx_empty),
        .host_mouse_wr(host_mouse_wr), .host_mouse_dx(host_mouse_dx), .host_mouse_dy(host_mouse_dy),
        .host_mouse_btn(host_mouse_btn), .host_js_wr(host_js_wr), .host_js_port(host_js_port),
        .host_js_dirs(host_js_dirs),
        .fdc_host_req(fdc_host_req), .fdc_host_req_wr(fdc_host_req_wr), .fdc_host_req_drv(fdc_host_req_drv),
        .fdc_host_req_side(fdc_host_req_side), .fdc_host_req_track(fdc_host_req_track), .fdc_host_req_sector(fdc_host_req_sector),
        .fdc_host_done(fdc_host_done), .fdc_host_err(fdc_host_err),
        .fdc_buf_wr(fdc_buf_wr), .fdc_buf_addr(fdc_buf_addr), .fdc_buf_wdata(fdc_buf_wdata), .fdc_buf_rdata(fdc_buf_rdata),
        .sasi_host_cdb_req(sasi_host_cdb_req), .sasi_host_data_req(sasi_host_data_req), .sasi_host_cdb_flat(sasi_host_cdb_flat),
        .sasi_host_resp_wr(sasi_host_resp_wr), .sasi_host_resp_phase(sasi_host_resp_phase), .sasi_host_resp_len(sasi_host_resp_len),
        .sasi_host_resp_status(sasi_host_resp_status), .sasi_host_resp_more(sasi_host_resp_more),
        .sasi_buf_wr(sasi_buf_wr), .sasi_buf_addr(sasi_buf_addr), .sasi_buf_wdata(sasi_buf_wdata), .sasi_buf_rdata(sasi_buf_rdata),
        .dbg_cs(dbg_cs), .dbg_ip(dbg_ip), .dbg_halt(dbg_halt), .dbg_mcu80(dbg_mcu80), .dbg_reg92(dbg_reg92),
        .dbg_umcs_base(10'd0), .vid_frame_tick(vid_frame_tick),
        .nimbus_irq(nmb_irq_u)
    );

    wire signed [15:0] dbg_pcm_l, dbg_pcm_r;
    wire        audio_adclrc_u;

`ifdef DISABLE_FPU
    localparam integer FPU_EN_CFG = 0;
`else
    localparam integer FPU_EN_CFG = 1;
`endif

    nimbus_machine #(
        .BIOS_IN_EXT      (1),
        .L1_ADDR_BITS     (10),
        .OSD_COMPACT      (1),
        .MCLK_USB_12M     (0),
        .CLK_DIV3         (0),
        .ENABLE_FPU       (FPU_EN_CFG),
        .AUDIO_DAC_PT8211 (1)
    ) u_nimbus (
        .clk_cpu(clk_25), .rst_n(rst_n),
        .cpu_hold_rst(cpu_hold_rst), .pace_8mhz_en(pace_8mhz_en), .ram_1536k_en(ram_1536k_en),
        .fpu_en(fpu_en), .util_en(util_en),
        .fpu_host_req(fpu_host_req), .fpu_host_op(fpu_host_op), .fpu_host_modrm(fpu_host_modrm),
        .fpu_host_ea(fpu_host_ea), .fpu_host_has_mem(fpu_host_has_mem), .fpu_host_mcu80(fpu_host_mcu80),
        .fpu_host_cs(fpu_host_cs), .fpu_host_ip(fpu_host_ip), .fpu_host_done(fpu_host_done),
        .host_inv_en(host_inv_en), .host_inv_idx(host_inv_idx),
        .host_rtc_wr(host_rtc_wr), .host_rtc_sel(host_rtc_sel), .host_rtc_wdata(host_rtc_wdata),
        .host_rtc_time_r(host_rtc_time_r), .host_rtc_date_r(host_rtc_date_r),
        .host_rom_en(host_rom_en), .host_rom_wr(host_rom_wr), .host_rom_addr(host_rom_addr),
        .host_rom_wdata(host_rom_wdata), .host_rom_rdata(host_rom_rdata),
        .host_nv_wr(host_nv_wr), .host_nv_addr(host_nv_addr), .host_nv_wdata(host_nv_wdata),
        .host_nv_rdata(host_nv_rdata), .host_dirty_clr(host_dirty_clr), .nvram_dirty(nvram_dirty),
        .osd_clk(clk_25), .osd_en(osd_en), .osd_wr(osd_wr), .osd_addr(osd_addr), .osd_wdata(osd_wdata),
        .host_kbd_push(host_kbd_push), .host_kbd_scancode(host_kbd_scancode), .host_kbd_full(host_kbd_full),
        .chb_rx_push(chb_rx_push), .chb_rx_data(chb_rx_data), .chb_rx_full(chb_rx_full),
        .chb_tx_pop(chb_tx_pop), .chb_tx_data(chb_tx_data), .chb_tx_empty(chb_tx_empty),
        .host_mouse_wr(host_mouse_wr), .host_mouse_dx(host_mouse_dx), .host_mouse_dy(host_mouse_dy),
        .host_mouse_btn(host_mouse_btn), .host_js_wr(host_js_wr), .host_js_port(host_js_port),
        .host_js_dirs(host_js_dirs),
        .fdc_drv_present(fdc_drv_present), .fdc_drv_wp(fdc_drv_wp),
        .fdc_host_req(fdc_host_req), .fdc_host_req_wr(fdc_host_req_wr), .fdc_host_req_drv(fdc_host_req_drv),
        .fdc_host_req_side(fdc_host_req_side), .fdc_host_req_track(fdc_host_req_track), .fdc_host_req_sector(fdc_host_req_sector),
        .fdc_host_done(fdc_host_done), .fdc_host_err(fdc_host_err),
        .fdc_buf_wr(fdc_buf_wr), .fdc_buf_addr(fdc_buf_addr), .fdc_buf_wdata(fdc_buf_wdata), .fdc_buf_rdata(fdc_buf_rdata),
        .sasi_host_cdb_req(sasi_host_cdb_req), .sasi_host_data_req(sasi_host_data_req), .sasi_host_cdb_flat(sasi_host_cdb_flat),
        .sasi_host_resp_wr(sasi_host_resp_wr), .sasi_host_resp_phase(sasi_host_resp_phase), .sasi_host_resp_len(sasi_host_resp_len),
        .sasi_host_resp_status(sasi_host_resp_status), .sasi_host_resp_more(sasi_host_resp_more),
        .sasi_buf_wr(sasi_buf_wr), .sasi_buf_addr(sasi_buf_addr), .sasi_buf_wdata(sasi_buf_wdata), .sasi_buf_rdata(sasi_buf_rdata),
        .ext_req(nmb_ext_req), .ext_we(nmb_ext_we), .ext_dword_addr(nmb_ext_addr),
        .ext_wdata(nmb_ext_wdata), .ext_wstrb(nmb_ext_wstrb), .ext_rdata(nmb_ext_rdata), .ext_done(nmb_ext_done),
        .pix_clk(pix_clk), .pix_rst_n(rst_pix_n),
        .vid_hsync(vid_hsync), .vid_vsync(vid_vsync), .vid_de(vid_de),
        .vid_r(vid_r), .vid_g(vid_g), .vid_b(vid_b), .vid_frame_tick(vid_frame_tick),
        .audio_mclk(clk_25), .audio_rst_n(rst_n),
        .audio_atten(4'd0), .audio_mute(1'b0),
        .audio_bclk(hp_bck), .audio_daclrc(hp_ws), .audio_dacdat(hp_din), .audio_adclrc(audio_adclrc_u),
        .dbg_pcm_l(dbg_pcm_l), .dbg_pcm_r(dbg_pcm_r),
        .dbg_cs(dbg_cs), .dbg_ip(dbg_ip), .dbg_halt(dbg_halt), .dbg_mcu80(dbg_mcu80), .dbg_reg92(dbg_reg92)
    );

    assign pa_en = 1'b1;

    dvi_tx_gowin u_dvi_tx (
        .pix_clk(pix_clk), .clk_tmds_5x(clk_tmds_5x), .rst_n(rst_pix_n), .rst_oser_n(rst_hdmi_n),
        .hsync_in(vid_hsync), .vsync_in(vid_vsync), .de_in(vid_de),
        .r_in(vid_r), .g_in(vid_g), .b_in(vid_b),
        .tmds_clk_p(tmds_clk_p), .tmds_clk_n(tmds_clk_n),
        .tmds_d_p(tmds_d_p), .tmds_d_n(tmds_d_n)
    );

endmodule
