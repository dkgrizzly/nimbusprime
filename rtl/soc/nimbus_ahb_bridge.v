// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus — Hazard3 AHB-Lite Control & Media Bridge to nimbus_machine
// Maps:
//   0x1000_6000..0x1000_6FFF : Control/Status, NVRAM, KBD/Mouse/JS, SIO-B, FDC & SASI Doorbells + 512B Buffers
//   0x1000_8000..0x1000_BFFF : 80x32 Hardware OSD Character Cell BRAM (2560 x 16-bit @ osd_clk=clk_50)
//   0x1001_0000..0x1001_FFFF : 64 KB Nimbus BIOS ROM BRAM (16384 x 32-bit R/W)
// Uses synchronous clk_50 <-> clk_25 toggle handshakes so every strobe executes
// cleanly for exactly 1 clk_25 cycle with zero metastability or missed pulses.

`timescale 1ns / 1ps

module nimbus_ahb_bridge #(
    parameter integer ENABLE_FPU = 1
) (
    input  wire        clk_50,
    input  wire        clk_25,
    input  wire        rst_n,

    // AHB-Lite Slave (0x1000_6000..0x1001_FFFF)
    input  wire        hsel_reg,       // 0x1000_6000..0x1000_6FFF
    input  wire        hsel_osd,       // 0x1000_8000..0x1000_BFFF
    input  wire        hsel_rom,       // 0x1001_0000..0x1001_FFFF
    input  wire [1:0]  htrans,
    input  wire        hwrite,
    input  wire [2:0]  hsize,
    input  wire [31:0] haddr,
    input  wire [31:0] hwdata,
    input  wire        hready_in,
    output reg  [31:0] hrdata,
    output wire        hreadyout,
    output wire        hresp,

    // Video Clockgen Dynamic Select Output
    output reg         vid_sel_dyn,

    // Control & Configuration Outputs to nimbus_machine
    output reg         cpu_hold_rst,
    output reg         pace_8mhz_en,
    output reg         ram_1536k_en,
    output reg         fpu_en,
    output reg         util_en,
    output reg  [3:0]  audio_atten,
    output reg         audio_mute,
    output reg         osd_en,
    output reg  [1:0]  fdc_drv_present,
    output reg  [1:0]  fdc_drv_wp,

    // 8087 FPU Coprocessor Handshake, L1 Invalidate & Utility Board RTC (clk_25 domain)
    input  wire        fpu_host_req,
    input  wire [7:0]  fpu_host_op,
    input  wire [7:0]  fpu_host_modrm,
    input  wire [19:0] fpu_host_ea,
    input  wire        fpu_host_has_mem,
    input  wire [7:0]  fpu_host_mcu80,
    input  wire [15:0] fpu_host_cs,
    input  wire [15:0] fpu_host_ip,
    output reg         fpu_host_done,
    output reg         host_inv_en,
    output reg  [11:0] host_inv_idx,
    output reg         host_rtc_wr,
    output reg         host_rtc_sel,
    output reg  [31:0] host_rtc_wdata,
    input  wire [31:0] host_rtc_time_r,
    input  wire [31:0] host_rtc_date_r,

    // BIOS ROM BRAM Port (clk_25 domain)
    output reg         host_rom_en,
    output reg         host_rom_wr,
    output reg  [13:0] host_rom_addr,
    output reg  [31:0] host_rom_wdata,
    input  wire [31:0] host_rom_rdata,

    // NVRAM Persistence Port (clk_25 domain)
    output reg         host_nv_wr,
    output reg  [3:0]  host_nv_addr,
    output reg  [15:0] host_nv_wdata,
    input  wire [15:0] host_nv_rdata,
    output reg         host_dirty_clr,
    input  wire        nvram_dirty,

    // OSD Character Cell BRAM Port (clk_50 domain)
    output reg         osd_wr,
    output reg  [11:0] osd_addr,
    output reg  [15:0] osd_wdata,

    // Keyboard, SIO-B, Mouse, Joystick Injection (clk_25 domain)
    output reg         host_kbd_push,
    output reg  [7:0]  host_kbd_scancode,
    input  wire        host_kbd_full,
    output reg         chb_rx_push,
    output reg  [7:0]  chb_rx_data,
    input  wire        chb_rx_full,
    output reg         chb_tx_pop,
    input  wire [7:0]  chb_tx_data,
    input  wire        chb_tx_empty,
    output reg         host_mouse_wr,
    output reg signed [7:0] host_mouse_dx,
    output reg signed [7:0] host_mouse_dy,
    output reg  [2:0]  host_mouse_btn,
    output reg         host_js_wr,
    output reg         host_js_port,
    output reg  [3:0]  host_js_dirs,

    // FDC Block Server Port (clk_25 domain)
    input  wire        fdc_host_req,
    input  wire        fdc_host_req_wr,
    input  wire        fdc_host_req_drv,
    input  wire        fdc_host_req_side,
    input  wire [7:0]  fdc_host_req_track,
    input  wire [7:0]  fdc_host_req_sector,
    output reg         fdc_host_done,
    output reg         fdc_host_err,
    output reg         fdc_buf_wr,
    output reg  [8:0]  fdc_buf_addr,
    output reg  [7:0]  fdc_buf_wdata,
    input  wire [7:0]  fdc_buf_rdata,

    // SASI Block Server Port (clk_25 domain)
    input  wire        sasi_host_cdb_req,
    input  wire        sasi_host_data_req,
    input  wire [79:0] sasi_host_cdb_flat,
    output reg         sasi_host_resp_wr,
    output reg  [2:0]  sasi_host_resp_phase,
    output reg  [9:0]  sasi_host_resp_len,
    output reg  [7:0]  sasi_host_resp_status,
    output reg         sasi_host_resp_more,
    output reg         sasi_buf_wr,
    output reg  [8:0]  sasi_buf_addr,
    output reg  [7:0]  sasi_buf_wdata,
    input  wire [7:0]  sasi_buf_rdata,

    // Telemetry Inputs
    input  wire [15:0] dbg_cs,
    input  wire [15:0] dbg_ip,
    input  wire        dbg_halt,
    input  wire [7:0]  dbg_mcu80,
    input  wire [7:0]  dbg_reg92,
    input  wire [9:0]  dbg_umcs_base,
    input  wire        vid_frame_tick,
    output wire        nimbus_irq
);

    assign hresp = 1'b0;
    assign nimbus_irq = ((ENABLE_FPU != 0) && fpu_host_req) || fdc_host_req || sasi_host_cdb_req || sasi_host_data_req || !chb_tx_empty;

    // -------------------------------------------------------------------------
    // clk_50 <-> clk_25 Operation Command Channel
    // -------------------------------------------------------------------------
    localparam [4:0]
        OP_NONE      = 5'd0,
        OP_ROM_WR    = 5'd1,
        OP_ROM_RD    = 5'd2,
        OP_NV_WR     = 5'd3,
        OP_NV_RD     = 5'd4,
        OP_NV_CLR    = 5'd5,
        OP_KBD_PUSH  = 5'd6,
        OP_MOUSE_WR  = 5'd7,
        OP_JS_WR     = 5'd8,
        OP_CHB_PUSH  = 5'd9,
        OP_CHB_POP   = 5'd10,
        OP_FDC_DONE  = 5'd11,
        OP_FDC_BWR   = 5'd12,
        OP_FDC_BRD   = 5'd13,
        OP_SASI_RESP = 5'd14,
        OP_SASI_BWR  = 5'd15,
        OP_FPU_DONE  = 5'd16,
        OP_MMU_INV   = 5'd17,
        OP_RTC_WR    = 5'd18,
        OP_RTC_RD    = 5'd19;

    // Additional SASI buffer read uses op_sasi_brd flag
    reg        op_req_tog;
    reg [4:0]  op_code;
    reg        op_sasi_brd;
    reg [15:0] op_addr;
    reg [31:0] op_wdata;

    reg        op_ack_tog;
    reg [31:0] op_rdata;

    // -------------------------------------------------------------------------
    // clk_25 Execution Engine (1-cycle clean strobes into nimbus_machine)
    // -------------------------------------------------------------------------
    reg [1:0]  op25_st;
    reg        op25_ack_r;

    always @(posedge clk_25 or negedge rst_n) begin
        if (!rst_n) begin
            op25_st               <= 2'd0;
            op_ack_tog            <= 1'b0;
            op_rdata              <= 32'd0;
            host_rom_en           <= 1'b0;
            host_rom_wr           <= 1'b0;
            host_rom_addr         <= 14'd0;
            host_rom_wdata        <= 32'd0;
            host_nv_wr            <= 1'b0;
            host_nv_addr          <= 4'd0;
            host_nv_wdata         <= 16'd0;
            host_dirty_clr        <= 1'b0;
            host_kbd_push         <= 1'b0;
            host_kbd_scancode     <= 8'd0;
            chb_rx_push           <= 1'b0;
            chb_rx_data           <= 8'd0;
            chb_tx_pop            <= 1'b0;
            host_mouse_wr         <= 1'b0;
            host_mouse_dx         <= 8'sd0;
            host_mouse_dy         <= 8'sd0;
            host_mouse_btn        <= 3'd0;
            host_js_wr            <= 1'b0;
            host_js_port          <= 1'b0;
            host_js_dirs          <= 4'd0;
            fdc_host_done         <= 1'b0;
            fdc_host_err          <= 1'b0;
            fdc_buf_wr            <= 1'b0;
            fdc_buf_addr          <= 9'd0;
            fdc_buf_wdata         <= 8'd0;
            sasi_host_resp_wr     <= 1'b0;
            sasi_host_resp_phase  <= 3'd0;
            sasi_host_resp_len    <= 10'd0;
            sasi_host_resp_status <= 8'd0;
            sasi_host_resp_more   <= 1'b0;
            sasi_buf_wr           <= 1'b0;
            sasi_buf_addr         <= 9'd0;
            sasi_buf_wdata        <= 8'd0;
            fpu_host_done         <= 1'b0;
            host_inv_en           <= 1'b0;
            host_inv_idx          <= 12'd0;
            host_rtc_wr           <= 1'b0;
            host_rtc_sel          <= 1'b0;
            host_rtc_wdata        <= 32'd0;
        end else begin
            // Default all 1-cycle strobes LOW
            host_rom_en       <= 1'b0;
            host_rom_wr       <= 1'b0;
            host_nv_wr        <= 1'b0;
            host_dirty_clr    <= 1'b0;
            host_kbd_push     <= 1'b0;
            chb_rx_push       <= 1'b0;
            chb_tx_pop        <= 1'b0;
            host_mouse_wr     <= 1'b0;
            host_js_wr        <= 1'b0;
            fdc_host_done     <= 1'b0;
            fdc_buf_wr        <= 1'b0;
            sasi_host_resp_wr <= 1'b0;
            sasi_buf_wr       <= 1'b0;
            fpu_host_done     <= 1'b0;
            host_inv_en       <= 1'b0;
            host_rtc_wr       <= 1'b0;

            case (op25_st)
                2'd0: begin
                    if (op_req_tog != op_ack_tog) begin
                        if (op_sasi_brd) begin
                            sasi_buf_addr <= op_addr[8:0];
                            op25_st       <= 2'd2;
                        end else begin
                            case (op_code)
                                OP_ROM_WR: begin
                                    host_rom_en    <= 1'b1;
                                    host_rom_wr    <= 1'b1;
                                    host_rom_addr  <= op_addr[13:0];
                                    host_rom_wdata <= op_wdata;
                                    op_ack_tog     <= op_req_tog;
                                end
                                OP_ROM_RD: begin
                                    host_rom_en   <= 1'b1;
                                    host_rom_wr   <= 1'b0;
                                    host_rom_addr <= op_addr[13:0];
                                    op25_st       <= 2'd2;
                                end
                                OP_NV_WR: begin
                                    host_nv_wr    <= 1'b1;
                                    host_nv_addr  <= op_addr[3:0];
                                    host_nv_wdata <= op_wdata[15:0];
                                    op_ack_tog    <= op_req_tog;
                                end
                                OP_NV_RD: begin
                                    host_nv_addr <= op_addr[3:0];
                                    op25_st      <= 2'd1;
                                end
                                OP_NV_CLR: begin
                                    host_dirty_clr <= 1'b1;
                                    op_ack_tog     <= op_req_tog;
                                end
                                OP_KBD_PUSH: begin
                                    host_kbd_push     <= 1'b1;
                                    host_kbd_scancode <= op_wdata[7:0];
                                    op_ack_tog        <= op_req_tog;
                                end
                                OP_MOUSE_WR: begin
                                    host_mouse_wr  <= 1'b1;
                                    host_mouse_dx  <= op_wdata[7:0];
                                    host_mouse_dy  <= op_wdata[15:8];
                                    host_mouse_btn <= op_wdata[18:16];
                                    op_ack_tog     <= op_req_tog;
                                end
                                OP_JS_WR: begin
                                    host_js_wr   <= 1'b1;
                                    host_js_dirs <= op_wdata[3:0];
                                    host_js_port <= op_wdata[4];
                                    op_ack_tog   <= op_req_tog;
                                end
                                OP_CHB_PUSH: begin
                                    chb_rx_push <= 1'b1;
                                    chb_rx_data <= op_wdata[7:0];
                                    op_ack_tog  <= op_req_tog;
                                end
                                OP_CHB_POP: begin
                                    op_rdata   <= {23'd0, !chb_tx_empty, chb_tx_data};
                                    chb_tx_pop <= !chb_tx_empty;
                                    op_ack_tog <= op_req_tog;
                                end
                                OP_FDC_DONE: begin
                                    fdc_host_done <= 1'b1;
                                    fdc_host_err  <= op_wdata[1];
                                    op_ack_tog    <= op_req_tog;
                                end
                                OP_FDC_BWR: begin
                                    fdc_buf_wr    <= 1'b1;
                                    fdc_buf_addr  <= op_addr[8:0];
                                    fdc_buf_wdata <= op_wdata[7:0];
                                    op_ack_tog    <= op_req_tog;
                                end
                                OP_FDC_BRD: begin
                                    fdc_buf_addr <= op_addr[8:0];
                                    op25_st      <= 2'd2;
                                end
                                OP_SASI_RESP: begin
                                    sasi_host_resp_wr     <= 1'b1;
                                    sasi_host_resp_phase  <= op_wdata[2:0];
                                    sasi_host_resp_len    <= op_wdata[12:3];
                                    sasi_host_resp_status <= op_wdata[20:13];
                                    sasi_host_resp_more   <= op_wdata[21];
                                    op_ack_tog            <= op_req_tog;
                                end
                                OP_SASI_BWR: begin
                                    sasi_buf_wr    <= 1'b1;
                                    sasi_buf_addr  <= op_addr[8:0];
                                    sasi_buf_wdata <= op_wdata[7:0];
                                    op_ack_tog     <= op_req_tog;
                                end
                                OP_FPU_DONE: begin
                                    if (ENABLE_FPU != 0)
                                        fpu_host_done <= 1'b1;
                                    op_ack_tog    <= op_req_tog;
                                end
                                OP_MMU_INV: begin
                                    host_inv_en  <= 1'b1;
                                    host_inv_idx <= op_wdata[11:0];
                                    op_ack_tog   <= op_req_tog;
                                end
                                OP_RTC_WR: begin
                                    host_rtc_wr    <= 1'b1;
                                    host_rtc_sel   <= op_addr[0];
                                    host_rtc_wdata <= op_wdata;
                                    op_ack_tog     <= op_req_tog;
                                end
                                OP_RTC_RD: begin
                                    op_rdata   <= op_addr[0] ? host_rtc_date_r : host_rtc_time_r;
                                    op_ack_tog <= op_req_tog;
                                end
                                default: begin
                                    op_ack_tog <= op_req_tog;
                                end
                            endcase
                        end
                    end
                end
                2'd1: begin
                    // Wait 1 clk_25 cycle for synchronous BRAM / mux settle
                    if (op_sasi_brd)
                        op_rdata <= {24'd0, sasi_buf_rdata};
                    else if (op_code == OP_ROM_RD)
                        op_rdata <= host_rom_rdata;
                    else if (op_code == OP_NV_RD)
                        op_rdata <= {16'd0, host_nv_rdata};
                    else
                        op_rdata <= {24'd0, fdc_buf_rdata};
                    op_ack_tog <= op_req_tog;
                    op25_st    <= 2'd0;
                end
                2'd2: begin
                    // Wait 1 extra clk_25 cycle for registered host_rom_en -> bios_rom BRAM read
                    op25_st <= 2'd1;
                end
                default: op25_st <= 2'd0;
            endcase
        end
    end

    // -------------------------------------------------------------------------
    // AHB-Lite Slave FSM (clk_50)
    // -------------------------------------------------------------------------
    localparam [1:0]
        AHB_IDLE  = 2'd0,
        AHB_DATA  = 2'd1,
        AHB_WAIT  = 2'd2;

    reg [1:0]  ahb_st;
    reg        d_sel_reg, d_sel_osd, d_sel_rom;
    reg        d_write;
    reg [15:0] d_addr;
    reg [2:0]  d_size;
    reg        d_is_byte_buf;

    wire [7:0] hwdata_byte = (d_addr[1:0] == 2'd0) ? hwdata[7:0]   :
                             (d_addr[1:0] == 2'd1) ? hwdata[15:8]  :
                             (d_addr[1:0] == 2'd2) ? hwdata[23:16] :
                                                     hwdata[31:24];

    // Replicate byte read across all 4 lanes so Hazard3 LBU works at any byte offset
    wire [31:0] op_rdata_rep = {op_rdata[7:0], op_rdata[7:0], op_rdata[7:0], op_rdata[7:0]};

    assign hreadyout = (ahb_st == AHB_IDLE);

    always @(posedge clk_50 or negedge rst_n) begin
        if (!rst_n) begin
            ahb_st          <= AHB_IDLE;
            d_sel_reg       <= 1'b0;
            d_sel_osd       <= 1'b0;
            d_sel_rom       <= 1'b0;
            d_write         <= 1'b0;
            d_addr          <= 16'd0;
            d_size          <= 3'd0;
            d_is_byte_buf   <= 1'b0;
            hrdata          <= 32'd0;
            op_req_tog      <= 1'b0;
            op_code         <= OP_NONE;
            op_sasi_brd     <= 1'b0;
            op_addr         <= 16'd0;
            op_wdata        <= 32'd0;
            cpu_hold_rst    <= 1'b1; // Hold 80186 in reset until Hazard3 loads BIOS
            pace_8mhz_en    <= 1'b0; // Default Turbo (user can toggle 8 MHz in OSD)
            ram_1536k_en    <= 1'b0; // Default 1024 KB (960 KB main + 64 KB VRAM)
            fpu_en          <= 1'b1; // Default Intel 8087 FPU enabled
            util_en         <= 1'b1; // Default IBM Mode Utility Board (PN 20162) enabled
            audio_atten     <= 4'd0; // Default 0 = 100% volume
            audio_mute      <= 1'b0; // Default unmuted
            osd_en          <= 1'b0;
            fdc_drv_present <= 2'b00;
            fdc_drv_wp      <= 2'b00;
            vid_sel_dyn     <= 1'b1; // Default 108 MHz 1280x1024@60
            osd_wr          <= 1'b0;
            osd_addr        <= 12'd0;
            osd_wdata       <= 16'd0;
        end else begin
            osd_wr <= 1'b0;

            case (ahb_st)
                AHB_IDLE: begin
                    if ((hsel_reg || hsel_osd || hsel_rom) && htrans[1] && hready_in) begin
                        d_sel_reg <= hsel_reg;
                        d_sel_osd <= hsel_osd;
                        d_sel_rom <= hsel_rom;
                        d_write   <= hwrite;
                        d_addr    <= haddr[15:0];
                        d_size    <= hsize;
                        d_is_byte_buf <= hsel_reg && (haddr[11:9] == 3'b010 || haddr[11:9] == 3'b100);
                        ahb_st    <= AHB_DATA;
                    end
                end

                AHB_DATA: begin
                    if (d_sel_osd) begin
                        if (d_write) begin
                            osd_wr    <= 1'b1;
                            osd_addr  <= d_addr[13:2];
                            osd_wdata <= hwdata[15:0];
                        end
                        hrdata <= 32'd0;
                        ahb_st <= AHB_IDLE;
                    end else if (d_sel_rom) begin
                        op_code     <= d_write ? OP_ROM_WR : OP_ROM_RD;
                        op_sasi_brd <= 1'b0;
                        op_addr     <= {2'd0, d_addr[15:2]};
                        op_wdata    <= hwdata;
                        op_req_tog  <= ~op_req_tog;
                        ahb_st      <= AHB_WAIT;
                    end else if (d_sel_reg) begin
                        if (d_addr[11:9] == 3'b010) begin
                            // 0x400..0x5FF: FDC 512 B Sector Buffer (byte-addressed)
                            op_code     <= d_write ? OP_FDC_BWR : OP_FDC_BRD;
                            op_sasi_brd <= 1'b0;
                            op_addr     <= {7'd0, d_addr[8:0]};
                            op_wdata    <= {24'd0, hwdata_byte};
                            op_req_tog  <= ~op_req_tog;
                            ahb_st      <= AHB_WAIT;
                        end else if (d_addr[11:9] == 3'b100) begin
                            // 0x800..0x9FF: SASI 512 B Data Buffer (byte-addressed)
                            op_code     <= d_write ? OP_SASI_BWR : OP_NONE;
                            op_sasi_brd <= !d_write;
                            op_addr     <= {7'd0, d_addr[8:0]};
                            op_wdata    <= {24'd0, hwdata_byte};
                            op_req_tog  <= ~op_req_tog;
                            ahb_st      <= AHB_WAIT;
                        end else if (d_addr[11:6] == 6'b0000_01) begin
                            // 0x40..0x7C: ER59256 NVRAM (16 words)
                            op_code     <= d_write ? OP_NV_WR : OP_NV_RD;
                            op_sasi_brd <= 1'b0;
                            op_addr     <= {12'd0, d_addr[5:2]};
                            op_wdata    <= {16'd0, hwdata[15:0]};
                            op_req_tog  <= ~op_req_tog;
                            ahb_st      <= AHB_WAIT;
                        end else if (d_addr[11:5] == 7'b0000_100) begin
                            // 0x80..0x9C: 8087 FPU Bridge, L1 Invalidate & Utility Board RTC
                            if (d_write) begin
                                case (d_addr[4:2])
                                    3'h3: begin // 0x8C: FPU_ACK
                                        if (ENABLE_FPU != 0) begin
                                            op_code     <= OP_FPU_DONE;
                                            op_sasi_brd <= 1'b0;
                                            op_wdata    <= hwdata;
                                            op_req_tog  <= ~op_req_tog;
                                            ahb_st      <= AHB_WAIT;
                                        end else begin
                                            ahb_st <= AHB_IDLE;
                                        end
                                    end
                                    3'h4: begin // 0x90: MMU_INV
                                        op_code     <= OP_MMU_INV;
                                        op_sasi_brd <= 1'b0;
                                        op_wdata    <= hwdata;
                                        op_req_tog  <= ~op_req_tog;
                                        ahb_st      <= AHB_WAIT;
                                    end
                                    3'h5, 3'h6: begin // 0x94: RTC_TIME, 0x98: RTC_DATE
                                        op_code     <= OP_RTC_WR;
                                        op_sasi_brd <= 1'b0;
                                        op_addr     <= {15'd0, d_addr[3]};
                                        op_wdata    <= hwdata;
                                        op_req_tog  <= ~op_req_tog;
                                        ahb_st      <= AHB_WAIT;
                                    end
                                    default: ahb_st <= AHB_IDLE;
                                endcase
                            end else begin
                                case (d_addr[4:2])
                                    3'h0: begin // 0x80: FPU_CMD
                                        hrdata <= (ENABLE_FPU != 0) ? {4'd0, fpu_host_mcu80, fpu_host_has_mem, 3'd0, fpu_host_modrm, fpu_host_op} : 32'd0;
                                        ahb_st <= AHB_IDLE;
                                    end
                                    3'h1: begin // 0x84: FPU_EA
                                        hrdata <= (ENABLE_FPU != 0) ? {12'd0, fpu_host_ea} : 32'd0;
                                        ahb_st <= AHB_IDLE;
                                    end
                                    3'h2: begin // 0x88: FPU_CSIP
                                        hrdata <= (ENABLE_FPU != 0) ? {fpu_host_cs, fpu_host_ip} : 32'd0;
                                        ahb_st <= AHB_IDLE;
                                    end
                                    3'h5, 3'h6: begin // 0x94: RTC_TIME, 0x98: RTC_DATE
                                        op_code     <= OP_RTC_RD;
                                        op_sasi_brd <= 1'b0;
                                        op_addr     <= {15'd0, d_addr[3]};
                                        op_req_tog  <= ~op_req_tog;
                                        ahb_st      <= AHB_WAIT;
                                    end
                                    default: begin
                                        hrdata <= 32'd0;
                                        ahb_st <= AHB_IDLE;
                                    end
                                endcase
                            end
                        end else begin
                            // Control / Status / Doorbell Registers (0x00..0x3C)
                            if (d_write) begin
                                case (d_addr[5:2])
                                    4'h0: begin // CTRL
                                        cpu_hold_rst    <= hwdata[0];
                                        pace_8mhz_en    <= hwdata[1];
                                        ram_1536k_en    <= hwdata[2];
                                        osd_en          <= hwdata[3];
                                        fdc_drv_present <= hwdata[5:4];
                                        fdc_drv_wp      <= hwdata[7:6];
                                        vid_sel_dyn     <= hwdata[8];
                                        fpu_en          <= hwdata[9];
                                        util_en         <= hwdata[10];
                                        audio_mute      <= hwdata[11];
                                        audio_atten     <= hwdata[15:12];
                                        ahb_st          <= AHB_IDLE;
                                    end
                                    4'h3: begin // FDC_ACK
                                        op_code     <= OP_FDC_DONE;
                                        op_sasi_brd <= 1'b0;
                                        op_wdata    <= hwdata;
                                        op_req_tog  <= ~op_req_tog;
                                        ahb_st      <= AHB_WAIT;
                                    end
                                    4'h7: begin // SASI_RESP
                                        op_code     <= OP_SASI_RESP;
                                        op_sasi_brd <= 1'b0;
                                        op_wdata    <= hwdata;
                                        op_req_tog  <= ~op_req_tog;
                                        ahb_st      <= AHB_WAIT;
                                    end
                                    4'h8: begin // KBD_PUSH
                                        op_code     <= OP_KBD_PUSH;
                                        op_sasi_brd <= 1'b0;
                                        op_wdata    <= hwdata;
                                        op_req_tog  <= ~op_req_tog;
                                        ahb_st      <= AHB_WAIT;
                                    end
                                    4'h9: begin // MOUSE_INJ
                                        op_code     <= OP_MOUSE_WR;
                                        op_sasi_brd <= 1'b0;
                                        op_wdata    <= hwdata;
                                        op_req_tog  <= ~op_req_tog;
                                        ahb_st      <= AHB_WAIT;
                                    end
                                    4'hA: begin // JS_INJ
                                        op_code     <= OP_JS_WR;
                                        op_sasi_brd <= 1'b0;
                                        op_wdata    <= hwdata;
                                        op_req_tog  <= ~op_req_tog;
                                        ahb_st      <= AHB_WAIT;
                                    end
                                    4'hB: begin // CHB_DATA (push RX into Nimbus SIO Ch B)
                                        op_code     <= OP_CHB_PUSH;
                                        op_sasi_brd <= 1'b0;
                                        op_wdata    <= hwdata;
                                        op_req_tog  <= ~op_req_tog;
                                        ahb_st      <= AHB_WAIT;
                                    end
                                    4'hC: begin // NV_DIRTY_CLR
                                        op_code     <= OP_NV_CLR;
                                        op_sasi_brd <= 1'b0;
                                        op_req_tog  <= ~op_req_tog;
                                        ahb_st      <= AHB_WAIT;
                                    end
                                    default: ahb_st <= AHB_IDLE;
                                endcase
                            end else begin
                                case (d_addr[5:2])
                                    4'h0: begin
                                        hrdata <= {16'd0, audio_atten, audio_mute, util_en, fpu_en, vid_sel_dyn, fdc_drv_wp, fdc_drv_present,
                                                   osd_en, ram_1536k_en, pace_8mhz_en, cpu_hold_rst};
                                        ahb_st <= AHB_IDLE;
                                    end
                                    4'h1: begin
                                        hrdata <= {19'd0, ((ENABLE_FPU != 0) && fpu_host_req), vid_frame_tick, dbg_halt, chb_tx_empty,
                                                   chb_rx_full, host_kbd_full, nvram_dirty,
                                                   sasi_host_data_req, sasi_host_cdb_req,
                                                   fdc_host_req_side, fdc_host_req_drv,
                                                   fdc_host_req_wr, fdc_host_req};
                                        ahb_st <= AHB_IDLE;
                                    end
                                    4'h2: begin
                                        hrdata <= {16'd0, fdc_host_req_track, fdc_host_req_sector};
                                        ahb_st <= AHB_IDLE;
                                    end
                                    4'h4: begin
                                        hrdata <= sasi_host_cdb_flat[31:0];
                                        ahb_st <= AHB_IDLE;
                                    end
                                    4'h5: begin
                                        hrdata <= sasi_host_cdb_flat[63:32];
                                        ahb_st <= AHB_IDLE;
                                    end
                                    4'h6: begin
                                        hrdata <= {16'd0, sasi_host_cdb_flat[79:64]};
                                        ahb_st <= AHB_IDLE;
                                    end
                                    4'hB: begin // CHB_DATA (pop TX from Nimbus SIO Ch B)
                                        op_code     <= OP_CHB_POP;
                                        op_sasi_brd <= 1'b0;
                                        op_req_tog  <= ~op_req_tog;
                                        ahb_st      <= AHB_WAIT;
                                    end
                                    4'hD: begin
                                        hrdata <= {dbg_cs, dbg_ip};
                                        ahb_st <= AHB_IDLE;
                                    end
                                    4'hE: begin
                                        hrdata <= {6'd0, dbg_umcs_base, dbg_reg92, dbg_mcu80};
                                        ahb_st <= AHB_IDLE;
                                    end
                                    default: begin
                                        hrdata <= 32'd0;
                                        ahb_st <= AHB_IDLE;
                                    end
                                endcase
                            end
                        end
                    end else begin
                        ahb_st <= AHB_IDLE;
                    end
                end

                AHB_WAIT: begin
                    if (op_ack_tog == op_req_tog) begin
                        hrdata <= d_is_byte_buf ? op_rdata_rep : op_rdata;
                        ahb_st <= AHB_IDLE;
                    end
                end

                default: ahb_st <= AHB_IDLE;
            endcase
        end
    end

endmodule
