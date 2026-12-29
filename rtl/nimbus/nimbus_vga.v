// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus — RM Nimbus PC-186 Video Gate Array ($0000-$0031), 40 KB Dual-Port BRAM VRAM,
// 1280x1024@60 (108.000 MHz) Exact Integer Scaler (2xH x 4xV / 4xH x 4xV), & 80x32 HW OSD.
//
// VRAM is stored as 10240 x 32-bit (20 x RAMB16 via 4 byte lanes):
//   row_word_base(y) = y * 40 = (y << 5) + (y << 3)   (y = 0..249, 40 dwords = 160 B/line)
//   dword[31:24]=byte0 (leftmost), dword[23:16]=byte1, dword[15:8]=byte2, dword[7:0]=byte3.

`timescale 1ns / 1ps

module nimbus_vga #(
    parameter integer OSD_COMPACT = 0, // 0 = 80x32 (4 RAMB16), 1 = 80x25 (2 RAMB16, G1)
    parameter integer VIDEO_MODE  = 0  // 0 = 1280x1024@60, 1 = 1280x720@60, 2 = 640x512@60
) (
    // Port A: Nimbus CPU I/O Domain (clk_25 = 25.000 MHz)
    input  wire        clk_cpu,
    input  wire        rst_n,
    input  wire        io_rd_raw,     // Ungated read strobe (for combinational-loop-free sync BRAM read)
    input  wire        io_rd,
    input  wire        io_wr,
    input  wire        io_word,
    input  wire [5:0]  io_addr,       // cpu_addr[5:0] ($0000-$0031)
    input  wire [15:0] io_wdata,
    output reg  [15:0] io_rdata,
    output wire        io_wait,

    // Hazard3 OSD Control Port (clk_50 or clk_cpu)
    input  wire        osd_clk,
    input  wire        osd_en,
    input  wire        osd_wr,
    input  wire [11:0] osd_addr,      // 0..2559 (80 x 32 cells)
    input  wire [15:0] osd_wdata,     // {attr[7:0], ascii[7:0]}

    // Port B: Pixel Scanout Domain (pix_clk = 108.000 MHz for 1280x1024@60)
    input  wire        pix_clk,
    input  wire        pix_rst_n,
    output reg         vid_hsync,
    output reg         vid_vsync,
    output reg         vid_de,
    output reg  [7:0]  vid_r,
    output reg  [7:0]  vid_g,
    output reg  [7:0]  vid_b,
    output wire        vid_frame_tick // 1-cycle pix_clk pulse at start of VBlank
);

    // -------------------------------------------------------------------------
    // Dual-Port 40 KB VRAM (8192 + 2048 dwords = 20 x 18 Kb BSRAM, 0 rounding waste)
    // -------------------------------------------------------------------------
    (* ram_style = "block" *) reg [7:0] vram0_lo [0:8191];
    (* ram_style = "block" *) reg [7:0] vram1_lo [0:8191];
    (* ram_style = "block" *) reg [7:0] vram2_lo [0:8191];
    (* ram_style = "block" *) reg [7:0] vram3_lo [0:8191];

    (* ram_style = "block" *) reg [7:0] vram0_hi [0:2047];
    (* ram_style = "block" *) reg [7:0] vram1_hi [0:2047];
    (* ram_style = "block" *) reg [7:0] vram2_hi [0:2047];
    (* ram_style = "block" *) reg [7:0] vram3_hi [0:2047];

    reg  [13:0] pa_addr;
    reg  [3:0]  pa_we;
    reg  [31:0] pa_wdata;
    reg         pa_hi_q;
    reg  [7:0]  pa_r0_lo, pa_r1_lo, pa_r2_lo, pa_r3_lo;
    reg  [7:0]  pa_r0_hi, pa_r1_hi, pa_r2_hi, pa_r3_hi;
    wire [31:0] pa_rdata = pa_hi_q
                           ? {pa_r0_hi, pa_r1_hi, pa_r2_hi, pa_r3_hi}
                           : {pa_r0_lo, pa_r1_lo, pa_r2_lo, pa_r3_lo};

    wire [13:0] pb_addr;
    reg         pb_hi_q;
    reg  [31:0] pb_rdata_lo, pb_rdata_hi;
    wire [31:0] pb_rdata = pb_hi_q ? pb_rdata_hi : pb_rdata_lo;

    // NO_CHANGE mode on Port A
    always @(posedge clk_cpu) begin
        pa_hi_q <= pa_addr[13];
        if (!pa_addr[13] && pa_we[3]) vram0_lo[pa_addr[12:0]] <= pa_wdata[31:24]; else pa_r0_lo <= vram0_lo[pa_addr[12:0]];
        if (!pa_addr[13] && pa_we[2]) vram1_lo[pa_addr[12:0]] <= pa_wdata[23:16]; else pa_r1_lo <= vram1_lo[pa_addr[12:0]];
        if (!pa_addr[13] && pa_we[1]) vram2_lo[pa_addr[12:0]] <= pa_wdata[15:8];  else pa_r2_lo <= vram2_lo[pa_addr[12:0]];
        if (!pa_addr[13] && pa_we[0]) vram3_lo[pa_addr[12:0]] <= pa_wdata[7:0];   else pa_r3_lo <= vram3_lo[pa_addr[12:0]];
        if ( pa_addr[13] && pa_we[3]) vram0_hi[pa_addr[10:0]] <= pa_wdata[31:24]; else pa_r0_hi <= vram0_hi[pa_addr[10:0]];
        if ( pa_addr[13] && pa_we[2]) vram1_hi[pa_addr[10:0]] <= pa_wdata[23:16]; else pa_r1_hi <= vram1_hi[pa_addr[10:0]];
        if ( pa_addr[13] && pa_we[1]) vram2_hi[pa_addr[10:0]] <= pa_wdata[15:8];  else pa_r2_hi <= vram2_hi[pa_addr[10:0]];
        if ( pa_addr[13] && pa_we[0]) vram3_hi[pa_addr[10:0]] <= pa_wdata[7:0];   else pa_r3_hi <= vram3_hi[pa_addr[10:0]];
    end

    always @(posedge pix_clk) begin
        pb_hi_q     <= pb_addr[13];
        pb_rdata_lo <= {vram0_lo[pb_addr[12:0]], vram1_lo[pb_addr[12:0]], vram2_lo[pb_addr[12:0]], vram3_lo[pb_addr[12:0]]};
        pb_rdata_hi <= {vram0_hi[pb_addr[10:0]], vram1_hi[pb_addr[10:0]], vram2_hi[pb_addr[10:0]], vram3_hi[pb_addr[10:0]]};
    end

    // -------------------------------------------------------------------------
    // Dual-Port OSD Character Buffer
    //   OSD_COMPACT=0: 80x32 (2560 x 16-bit -> 4096 x 16 = 4x RAMB16)
    //   OSD_COMPACT=1: 80x25 (2000 x 16-bit -> 2048 x 16 = 2x RAMB16)
    // -------------------------------------------------------------------------
    wire [11:0] osd_pb_addr;
    wire [15:0] osd_pb_cell;

    generate
        if (OSD_COMPACT == 0) begin : gen_osd_full
            (* ram_style = "block" *) reg [15:0] osd_ram [0:4095];
            reg [15:0] osd_pb_cell_r;

            always @(posedge osd_clk) begin
                if (osd_wr)
                    osd_ram[osd_addr] <= osd_wdata;
            end

            always @(posedge pix_clk) begin
                osd_pb_cell_r <= osd_ram[osd_pb_addr];
            end

            assign osd_pb_cell = osd_pb_cell_r;
        end else begin : gen_osd_compact
            (* ram_style = "block" *) reg [15:0] osd_ram [0:2047];
            reg [15:0] osd_pb_cell_r;

            always @(posedge osd_clk) begin
                if (osd_wr && !osd_addr[11])
                    osd_ram[osd_addr[10:0]] <= osd_wdata;
            end

            always @(posedge pix_clk) begin
                osd_pb_cell_r <= osd_ram[osd_pb_addr[10:0]];
            end

            assign osd_pb_cell = osd_pb_cell_r;
        end
    endgenerate

    // -------------------------------------------------------------------------
    // VGA Registers & Palette (clk_cpu domain)
    // -------------------------------------------------------------------------
    reg [15:0] vga_x;
    reg [15:0] vga_y;
    reg [7:0]  vga_yline;
    reg [3:0]  vga_upmode;
    reg [7:0]  vga_colours;
    reg [7:0]  vga_mode;
    reg [3:0]  vga_pal [0:15];

    // Sync HBlank / VBlank status from pix_clk into clk_cpu (2-FF sync)
    reg pix_hblank, pix_vblank;
    reg hb_s1, hb_s2, vb_s1, vb_s2;
    always @(posedge clk_cpu or negedge rst_n) begin
        if (!rst_n) begin
            hb_s1 <= 1'b0; hb_s2 <= 1'b0;
            vb_s1 <= 1'b0; vb_s2 <= 1'b0;
        end else begin
            hb_s1 <= pix_hblank; hb_s2 <= hb_s1;
            vb_s1 <= pix_vblank; vb_s2 <= vb_s1;
        end
    end

    // -------------------------------------------------------------------------
    // VGA Port A Pixel Engine FSM (clk_cpu)
    //   Supports all 7 RM Nimbus update modes + XOR + pixel readback
    // -------------------------------------------------------------------------
    wire [4:0] off = io_addr[5:1];
    wire [15:0] wdata_eff = io_word ? io_wdata : {8'h00, io_wdata[7:0]};

    // Compute updated X/Y for port $0000-$001F accesses
    reg [15:0] nx_wr, ny_wr;
    always @(*) begin
        nx_wr = vga_x;
        ny_wr = vga_y;
        case (off[2:0])
            3'd1: nx_wr = wdata_eff;
            3'd2: ny_wr = vga_y + 16'd1;
            3'd3: begin nx_wr = wdata_eff; ny_wr = vga_y + 16'd1; end
            3'd5: nx_wr = vga_x + 16'd1;
            3'd6: ny_wr = wdata_eff;
            3'd7: begin ny_wr = wdata_eff; nx_wr = vga_x + 16'd1; end
            default: ;
        endcase
    end

    reg [15:0] nx_rd, ny_rd;
    always @(*) begin
        nx_rd = vga_x;
        ny_rd = vga_y;
        if (off == 5'd2 || off == 5'd10)      ny_rd = vga_y + 16'd1;
        else if (off == 5'd5 || off == 5'd13) nx_rd = vga_x + 16'd1;
    end

    wire [3:0] fg = vga_colours[3:0];
    wire [3:0] bg = vga_colours[7:4];
    wire [2:0] up_mode = vga_upmode[2:0];
    wire       is_xor  = vga_upmode[3];

    wire is_fill_port = (off == 5'd9 || off == 5'd11 || off == 5'd14 || off == 5'd15);
    wire [15:0] fill_val = vga_mode[4] ? ((fg != 4'd0) ? 16'hFFFF : 16'h0000) : {fg, fg, fg, fg};
    wire [15:0] pix_wdata_in = is_fill_port ? fill_val : wdata_eff;

    // Helper: row_base(y) = y * 40 = (y << 5) + (y << 3)
    function [13:0] row_base;
        input [7:0] y;
        begin
            row_base = ({1'b0, y, 5'd0}) + ({3'd0, y, 3'd0});
        end
    endfunction

    // Helper: compute 4-byte expansion for 40_TEXT (mode 0)
    function [31:0] expand_40text;
        input [7:0] bits;
        input [3:0] f;
        input [3:0] b;
        begin
            expand_40text = {
                bits[7] ? f : b, bits[6] ? f : b,
                bits[5] ? f : b, bits[4] ? f : b,
                bits[3] ? f : b, bits[2] ? f : b,
                bits[1] ? f : b, bits[0] ? f : b
            };
        end
    endfunction

    // Helper: compute 2-byte expansion for 80_TEXT (mode 1)
    function [15:0] expand_80text;
        input [7:0] bits;
        input [3:0] f;
        input [3:0] b;
        reg [3:0] c0, c1, c2, c3, c4, c5, c6, c7;
        begin
            c0 = bits[7] ? f : b; c1 = bits[6] ? f : b;
            c2 = bits[5] ? f : b; c3 = bits[4] ? f : b;
            c4 = bits[3] ? f : b; c5 = bits[2] ? f : b;
            c6 = bits[1] ? f : b; c7 = bits[0] ? f : b;
            expand_80text = {
                c0[3:2], c1[1:0], c2[3:2], c3[1:0],
                c4[3:2], c5[1:0], c6[3:2], c7[1:0]
            };
        end
    endfunction

    // Helper: compute byte mask & value for LO_PIXEL (mode 2) and HI_PIXEL (mode 3)
    localparam [2:0]
        ST_IDLE      = 3'd0,
        ST_CLR       = 3'd1,
        ST_RMW_WAIT  = 3'd2,
        ST_RMW_WR    = 3'd3,
        ST_RD_WAIT   = 3'd4,
        ST_RD_DONE   = 3'd5,
        ST_STAT_WAIT = 3'd6;

    reg [2:0]  st;
    reg [13:0] clr_ptr;
    reg [6:0]  stat_wait_cnt;
    reg [15:0] lat_x, lat_y, lat_data;
    reg [7:0]  lat_yline;
    reg [2:0]  lat_mode;
    reg        lat_xor;
    reg [3:0]  lat_fg, lat_bg;
    reg [15:0] rd_result;
    reg        rd_hold_release;

    wire pix_wr_hit  = (st == ST_IDLE) && io_wr && (off <= 5'd15) && off[3];
    wire pix_rd_hit  = (st == ST_IDLE) && io_rd_raw && (off <= 5'd15) && !rd_hold_release;
    wire stat_rd_hit = (st == ST_IDLE) && io_rd_raw && (off == 5'd20) && !rd_hold_release;

    // Determine target dword address & bounds for pixel access
    function [13:0] calc_vram_addr;
        input [2:0]  m;
        input [15:0] x;
        input [7:0]  y;
        begin
            case (m)
                3'd0: calc_vram_addr = row_base(y) + {8'd0, x[5:0]};       // 40_TEXT: x*4 bytes = x dwords
                3'd1: calc_vram_addr = row_base(y) + {8'd0, x[6:1]};       // 80_TEXT: x*2 bytes = (x>>1) dwords
                3'd2: calc_vram_addr = row_base(y) + {7'd0, x[8:3]};       // LO_PIXEL: x/2 bytes = (x>>3) dwords
                3'd3: calc_vram_addr = row_base(y) + {8'd0, x[9:4]};       // HI_PIXEL: x/4 bytes = (x>>4) dwords
                3'd4: calc_vram_addr = row_base(y) + {8'd0, x[7:2]};       // ANIMATION: x bytes = (x>>2) dwords
                3'd5: calc_vram_addr = row_base(y) + {8'd0, x[5:0]};       // SCROLL: x*4 bytes = x dwords
                3'd6: calc_vram_addr = row_base(y) + {8'd0, x[6:1]};       // DIRECT: x*2 bytes = (x>>1) dwords
                default: calc_vram_addr = row_base(y);
            endcase
        end
    endfunction

    function pix_in_bounds;
        input [2:0]  m;
        input [15:0] x;
        input [15:0] y;
        begin
            if (y >= 16'd250) begin
                pix_in_bounds = 1'b0;
            end else begin
                case (m)
                    3'd0: pix_in_bounds = ({2'b00, x[5:0]} < 8'd40);
                    3'd1: pix_in_bounds = ({1'b0,  x[6:0]} < 8'd80);
                    3'd2: pix_in_bounds = (x < 16'd320);
                    3'd3: pix_in_bounds = (x < 16'd640);
                    3'd4: pix_in_bounds = (x[7:0] < 8'd160);
                    3'd5: pix_in_bounds = ({2'b00, x[5:0]} < 8'd40);
                    3'd6: pix_in_bounds = ({1'b0,  x[6:0]} < 8'd80);
                    default: pix_in_bounds = 1'b0;
                endcase
            end
        end
    endfunction

    // Fast 1-cycle write eligibility: non-XOR modes 0, 1, 6
    wire fast_wr_ok = !is_xor && (up_mode == 3'd0 || up_mode == 3'd1 || up_mode == 3'd6);

    // Hold CPU on multi-cycle RMW/SCROLL/Read, $0028 status pacing, or reset VRAM clear
    assign io_wait = (st != ST_IDLE) || pix_rd_hit || stat_rd_hit;

    // Decode readback pixel from pa_rdata
    reg [15:0] decoded_rd_pix;
    reg [7:0]  rd_b0, rd_b1, rd_b2, rd_b3, rd_sel_b;
    reg [15:0] rd_sel_w;
    always @(*) begin
        rd_b0 = pa_rdata[31:24];
        rd_b1 = pa_rdata[23:16];
        rd_b2 = pa_rdata[15:8];
        rd_b3 = pa_rdata[7:0];
        rd_sel_w = lat_x[0] ? {rd_b2, rd_b3} : {rd_b0, rd_b1};
        case (lat_x[1:0])
            2'd0: rd_sel_b = rd_b0;
            2'd1: rd_sel_b = rd_b1;
            2'd2: rd_sel_b = rd_b2;
            default: rd_sel_b = rd_b3;
        endcase
        if (lat_y >= 16'd250 || !pix_in_bounds(lat_mode, lat_x, lat_y)) begin
            decoded_rd_pix = 16'h0000;
        end else if (lat_mode == 3'd0) begin
            decoded_rd_pix = {8'h00,
                (rd_b0[7:4] != lat_bg), (rd_b0[3:0] != lat_bg),
                (rd_b1[7:4] != lat_bg), (rd_b1[3:0] != lat_bg),
                (rd_b2[7:4] != lat_bg), (rd_b2[3:0] != lat_bg),
                (rd_b3[7:4] != lat_bg), (rd_b3[3:0] != lat_bg)
            };
        end else if (lat_mode == 3'd1) begin
            decoded_rd_pix = {8'h00,
                (rd_sel_w[15:14] != lat_bg[3:2]), (rd_sel_w[13:12] != lat_bg[1:0]),
                (rd_sel_w[11:10] != lat_bg[3:2]), (rd_sel_w[9:8]   != lat_bg[1:0]),
                (rd_sel_w[7:6]   != lat_bg[3:2]), (rd_sel_w[5:4]   != lat_bg[1:0]),
                (rd_sel_w[3:2]   != lat_bg[3:2]), (rd_sel_w[1:0]   != lat_bg[1:0])
            };
        end else if (lat_mode == 3'd4) begin
            decoded_rd_pix = {8'h00, rd_sel_b};
        end else begin
            decoded_rd_pix = rd_sel_w;
        end
    end

    // Combinational Port A BRAM driver
    reg [31:0] rmw_wdata;
    reg [3:0]  rmw_we;
    reg [7:0]  cur_b, new_b, anim_pix, anim_msk;
    reg [2:0]  hi_sh;
    reg [1:0]  hi_c2;
    reg [15:0] exp80_w;
    always @(*) begin
        pa_addr  = 14'd0;
        pa_we    = 4'b0000;
        pa_wdata = 32'd0;
        rmw_wdata = pa_rdata;
        rmw_we    = 4'b0000;
        cur_b     = 8'd0;
        new_b     = 8'd0;
        anim_pix  = lat_data[7:0];
        anim_msk  = lat_data[15:8];
        hi_sh     = {1'b0, (2'd3 - lat_x[1:0])} << 1;
        hi_c2     = lat_x[0] ? lat_fg[1:0] : lat_fg[3:2];
        exp80_w   = expand_80text(lat_data[7:0], lat_fg, lat_bg);

        case (st)
            ST_CLR: begin
                pa_addr  = clr_ptr;
                pa_we    = 4'b1111;
                pa_wdata = 32'd0;
            end
            ST_IDLE: begin
                if (pix_wr_hit && pix_in_bounds(up_mode, nx_wr, ny_wr)) begin
                    pa_addr = calc_vram_addr(up_mode, nx_wr, ny_wr[7:0]);
                    if (fast_wr_ok) begin
                        case (up_mode)
                            3'd0: begin
                                pa_we    = 4'b1111;
                                pa_wdata = expand_40text(pix_wdata_in[7:0], fg, bg);
                            end
                            3'd1: begin
                                pa_we    = nx_wr[0] ? 4'b0011 : 4'b1100;
                                pa_wdata = {expand_80text(pix_wdata_in[7:0], fg, bg),
                                            expand_80text(pix_wdata_in[7:0], fg, bg)};
                            end
                            3'd6: begin
                                pa_we    = nx_wr[0] ? 4'b0011 : 4'b1100;
                                pa_wdata = {pix_wdata_in, pix_wdata_in};
                            end
                            default: ;
                        endcase
                    end
                end else if (pix_rd_hit) begin
                    pa_addr = calc_vram_addr(up_mode, nx_rd, ny_rd[7:0]);
                end
            end
            ST_RMW_WR: begin
                pa_addr = (lat_mode == 3'd5)
                          ? (row_base(lat_yline) + {8'd0, lat_x[5:0]})
                          : calc_vram_addr(lat_mode, lat_x, lat_y[7:0]);
                case (lat_mode)
                    3'd0: begin // 40_TEXT XOR
                        rmw_we    = 4'b1111;
                        rmw_wdata = pa_rdata ^ expand_40text(lat_data[7:0], lat_fg, lat_bg);
                    end
                    3'd1: begin // 80_TEXT XOR
                        rmw_we    = lat_x[0] ? 4'b0011 : 4'b1100;
                        rmw_wdata = pa_rdata ^ {exp80_w, exp80_w};
                    end
                    3'd2: begin // LO_PIXEL (4bpp)
                        case (lat_x[2:1])
                            2'd0: begin cur_b = pa_rdata[31:24]; rmw_we = 4'b1000; end
                            2'd1: begin cur_b = pa_rdata[23:16]; rmw_we = 4'b0100; end
                            2'd2: begin cur_b = pa_rdata[15:8];  rmw_we = 4'b0010; end
                            default: begin cur_b = pa_rdata[7:0]; rmw_we = 4'b0001; end
                        endcase
                        if (!lat_x[0])
                            new_b = lat_xor ? (cur_b ^ {lat_fg, 4'd0}) : {lat_fg, cur_b[3:0]};
                        else
                            new_b = lat_xor ? (cur_b ^ {4'd0, lat_fg}) : {cur_b[7:4], lat_fg};
                        rmw_wdata = {new_b, new_b, new_b, new_b};
                    end
                    3'd3: begin // HI_PIXEL (2bpp)
                        case (lat_x[3:2])
                            2'd0: begin cur_b = pa_rdata[31:24]; rmw_we = 4'b1000; end
                            2'd1: begin cur_b = pa_rdata[23:16]; rmw_we = 4'b0100; end
                            2'd2: begin cur_b = pa_rdata[15:8];  rmw_we = 4'b0010; end
                            default: begin cur_b = pa_rdata[7:0]; rmw_we = 4'b0001; end
                        endcase
                        new_b = lat_xor ? (cur_b ^ ({6'd0, hi_c2} << hi_sh))
                                        : ((cur_b & ~(8'h03 << hi_sh)) | ({6'd0, hi_c2} << hi_sh));
                        rmw_wdata = {new_b, new_b, new_b, new_b};
                    end
                    3'd4: begin // ANIMATION (byte mask)
                        case (lat_x[1:0])
                            2'd0: begin cur_b = pa_rdata[31:24]; rmw_we = 4'b1000; end
                            2'd1: begin cur_b = pa_rdata[23:16]; rmw_we = 4'b0100; end
                            2'd2: begin cur_b = pa_rdata[15:8];  rmw_we = 4'b0010; end
                            default: begin cur_b = pa_rdata[7:0]; rmw_we = 4'b0001; end
                        endcase
                        new_b = lat_xor ? (cur_b ^ (anim_pix & anim_msk))
                                        : ((cur_b & ~anim_msk) | (anim_pix & anim_msk));
                        rmw_wdata = {new_b, new_b, new_b, new_b};
                    end
                    3'd5: begin // SCROLL (copy 4 bytes from y to yline)
                        if (lat_yline < 8'd250) begin
                            rmw_we    = 4'b1111;
                            rmw_wdata = pa_rdata;
                        end
                    end
                    3'd6: begin // DIRECT XOR
                        rmw_we    = lat_x[0] ? 4'b0011 : 4'b1100;
                        rmw_wdata = pa_rdata ^ {lat_data, lat_data};
                    end
                    default: ;
                endcase
                pa_we    = rmw_we;
                pa_wdata = rmw_wdata;
            end
            default: ;
        endcase
    end

    // CPU I/O Read Mux
    always @(*) begin
        if (off <= 5'd15) begin
            io_rdata = rd_result;
        end else begin
            case (off)
                5'd16: io_rdata = {8'h00, vga_yline};
                5'd17: io_rdata = {12'h000, vga_upmode};
                5'd18: io_rdata = {8'h00, vga_colours};
                5'd19: io_rdata = {8'h00, vga_mode};
                5'd20: io_rdata = {12'h000, !vb_s2, vb_s2, !hb_s2, hb_s2};
                5'd21: io_rdata = vga_x;
                5'd22: io_rdata = vga_y;
                default: io_rdata = 16'hFFFF;
            endcase
        end
    end

    integer pi;
    always @(posedge clk_cpu or negedge rst_n) begin
        if (!rst_n) begin
            st              <= ST_CLR;
            clr_ptr         <= 14'd0;
            stat_wait_cnt   <= 7'd0;
            vga_x           <= 16'd0;
            vga_y           <= 16'd0;
            vga_yline       <= 8'd0;
            vga_upmode      <= 4'd1;
            vga_colours     <= 8'h0F;
            vga_mode        <= 8'h10;
            rd_result       <= 16'd0;
            rd_hold_release <= 1'b0;
            lat_x           <= 16'd0;
            lat_y           <= 16'd0;
            lat_data        <= 16'd0;
            lat_yline       <= 8'd0;
            lat_mode        <= 3'd0;
            lat_xor         <= 1'b0;
            lat_fg          <= 4'd0;
            lat_bg          <= 4'd0;
            for (pi = 0; pi < 16; pi = pi + 1)
                vga_pal[pi] <= pi[3:0];
        end else begin
            if (io_rd || !io_rd_raw)
                rd_hold_release <= 1'b0;
            case (st)
                ST_CLR: begin
                    if (clr_ptr == 14'd10239)
                        st <= ST_IDLE;
                    else
                        clr_ptr <= clr_ptr + 14'd1;
                end

                ST_IDLE: begin
                    if (io_wr) begin
                        if (off <= 5'd15) begin
                            vga_x <= nx_wr;
                            vga_y <= ny_wr;
                            if (off[3] && !fast_wr_ok && pix_in_bounds(up_mode, nx_wr, ny_wr)) begin
                                lat_x     <= nx_wr;
                                lat_y     <= ny_wr;
                                lat_data  <= pix_wdata_in;
                                lat_yline <= vga_yline;
                                lat_mode  <= up_mode;
                                lat_xor   <= is_xor;
                                lat_fg    <= fg;
                                lat_bg    <= bg;
                                st        <= ST_RMW_WR;
                            end
                        end else begin
                            case (off)
                                5'd16: vga_yline   <= wdata_eff[7:0];
                                5'd17: vga_upmode  <= wdata_eff[3:0];
                                5'd18: vga_colours <= wdata_eff[7:0];
                                5'd19: vga_mode    <= wdata_eff[7:0];
                                5'd20: begin
                                    vga_pal[0] <= wdata_eff[3:0];
                                    vga_pal[1] <= wdata_eff[7:4];
                                    vga_pal[2] <= wdata_eff[11:8];
                                    vga_pal[3] <= wdata_eff[15:12];
                                end
                                5'd21: begin
                                    vga_pal[4] <= wdata_eff[3:0];
                                    vga_pal[5] <= wdata_eff[7:4];
                                    vga_pal[6] <= wdata_eff[11:8];
                                    vga_pal[7] <= wdata_eff[15:12];
                                end
                                5'd22: begin
                                    vga_pal[8]  <= wdata_eff[3:0];
                                    vga_pal[9]  <= wdata_eff[7:4];
                                    vga_pal[10] <= wdata_eff[11:8];
                                    vga_pal[11] <= wdata_eff[15:12];
                                end
                                5'd23: begin
                                    vga_pal[12] <= wdata_eff[3:0];
                                    vga_pal[13] <= wdata_eff[7:4];
                                    vga_pal[14] <= wdata_eff[11:8];
                                    vga_pal[15] <= wdata_eff[15:12];
                                end
                                default: ;
                            endcase
                        end
                    end else if (pix_rd_hit) begin
                        vga_x    <= nx_rd;
                        vga_y    <= ny_rd;
                        lat_x    <= nx_rd;
                        lat_y    <= ny_rd;
                        lat_mode <= up_mode;
                        lat_bg   <= bg;
                        st       <= ST_RD_DONE;
                    end else if (stat_rd_hit) begin
                        // Pace $0028 status reads (~3.84 us @ 25 MHz) so BIOS 6500-iter VBlank
                        // timeout (~25 ms on stock 8 MHz 80186) sees genuine 60 Hz scanout VBlank.
                        stat_wait_cnt <= 7'd95;
                        st            <= ST_STAT_WAIT;
                    end
                end

                ST_RMW_WR: begin
                    st <= ST_IDLE;
                end

                ST_RD_DONE: begin
                    rd_result       <= decoded_rd_pix;
                    rd_hold_release <= 1'b1;
                    st              <= ST_IDLE;
                end

                ST_STAT_WAIT: begin
                    if (stat_wait_cnt == 7'd0) begin
                        rd_hold_release <= 1'b1;
                        st              <= ST_IDLE;
                    end else begin
                        stat_wait_cnt <= stat_wait_cnt - 7'd1;
                    end
                end

                default: st <= ST_IDLE;
            endcase
        end
    end

    // -------------------------------------------------------------------------
    // Port B: VESA 1280x1024@60 Scanout (108.000 MHz) + 80x32 Hardware OSD
    //   H: 1280 active, 48 FP, 112 sync (+), 248 BP -> 1688 total
    //   V: 1024 active,  1 FP,   3 sync (+),  38 BP -> 1066 total
    //   Active Nimbus: 1280 x 1000 centered vertically (y = 12..1011, 12px border)
    // -------------------------------------------------------------------------
    localparam [10:0] H_ACTIVE = (VIDEO_MODE == 2) ? 11'd640  : 11'd1280;
    localparam [10:0] H_SS     = (VIDEO_MODE == 0) ? 11'd1328 : (VIDEO_MODE == 1) ? 11'd1390 : 11'd664;
    localparam [10:0] H_SE     = (VIDEO_MODE == 0) ? 11'd1440 : (VIDEO_MODE == 1) ? 11'd1430 : 11'd728;
    localparam [10:0] H_TOTAL  = (VIDEO_MODE == 0) ? 11'd1688 : (VIDEO_MODE == 1) ? 11'd1650 : 11'd840;

    localparam [10:0] V_ACTIVE = (VIDEO_MODE == 0) ? 11'd1024 : (VIDEO_MODE == 1) ? 11'd720  : 11'd512;
    localparam [10:0] V_SS     = (VIDEO_MODE == 0) ? 11'd1025 : (VIDEO_MODE == 1) ? 11'd725  : 11'd515;
    localparam [10:0] V_SE     = (VIDEO_MODE == 0) ? 11'd1028 : (VIDEO_MODE == 1) ? 11'd730  : 11'd519;
    localparam [10:0] V_TOTAL  = (VIDEO_MODE == 0) ? 11'd1066 : (VIDEO_MODE == 1) ? 11'd750  : 11'd536;

    reg [10:0] h_cnt = 11'd0;
    reg [10:0] v_cnt = 11'd0;

    assign vid_frame_tick = (v_cnt == V_ACTIVE) && (h_cnt == 11'd0);

    // Sync vga_mode & osd_en into pix_clk
    reg [7:0] mode_p1 = 8'h10, mode_p2 = 8'h10;
    reg       osd_en_p1 = 1'b0, osd_en_p2 = 1'b0;

    always @(posedge pix_clk or negedge pix_rst_n) begin
        if (!pix_rst_n) begin
            h_cnt      <= 11'd0;
            v_cnt      <= 11'd0;
            pix_hblank <= 1'b0;
            pix_vblank <= 1'b0;
            mode_p1    <= 8'h10;
            mode_p2    <= 8'h10;
            osd_en_p1  <= 1'b0;
            osd_en_p2  <= 1'b0;
        end else begin
            mode_p1   <= vga_mode;
            mode_p2   <= mode_p1;
            osd_en_p1 <= osd_en;
            osd_en_p2 <= osd_en_p1;

            if (h_cnt == H_TOTAL - 11'd1) begin
                h_cnt <= 11'd0;
                if (v_cnt == V_TOTAL - 11'd1)
                    v_cnt <= 11'd0;
                else
                    v_cnt <= v_cnt + 11'd1;
            end else begin
                h_cnt <= h_cnt + 11'd1;
            end
            pix_hblank <= (h_cnt >= H_ACTIVE);
            pix_vblank <= (v_cnt >= V_ACTIVE);
        end
    end

    // Stage 0a: Register vertical offset subtraction and cell coordinates
    wire [9:0] nim_y_sub_c = (VIDEO_MODE == 0) ? (v_cnt[9:0] - 10'd12)
                           : (VIDEO_MODE == 1) ? (v_cnt[9:0] - 10'd110)
                           :                     (v_cnt[9:0] - 10'd6);
    wire [9:0] osd_y_sub_c = (VIDEO_MODE == 1) ? (v_cnt[9:0] - 10'd160)
                                               : (v_cnt[9:0] - 10'd56);
    reg        de_s0a, hs_s0a, vs_s0a, in_nim_y_s0a, osd_in_rows_s0a;
    reg [7:0]  nim_y_s0a;
    reg [5:0]  nim_wx_s0a;
    reg [4:0]  osd_row_s0a;
    reg [6:0]  osd_col_s0a;
    reg [4:0]  h_sub_s0a;
    reg [2:0]  osd_fy_s0a, osd_fx_s0a;

    always @(posedge pix_clk or negedge pix_rst_n) begin
        if (!pix_rst_n) begin
            de_s0a          <= 1'b0;
            hs_s0a          <= 1'b0;
            vs_s0a          <= 1'b0;
            in_nim_y_s0a    <= 1'b0;
            osd_in_rows_s0a <= 1'b0;
            nim_y_s0a       <= 8'd0;
            nim_wx_s0a      <= 6'd0;
            osd_row_s0a     <= 5'd0;
            osd_col_s0a     <= 7'd0;
            h_sub_s0a       <= 5'd0;
            osd_fy_s0a      <= 3'd0;
            osd_fx_s0a      <= 3'd0;
        end else begin
            de_s0a          <= (h_cnt < H_ACTIVE) && (v_cnt < V_ACTIVE);
            hs_s0a          <= (h_cnt >= H_SS) && (h_cnt < H_SE);
            vs_s0a          <= (v_cnt >= V_SS) && (v_cnt < V_SE);
            if (VIDEO_MODE == 0) begin
                in_nim_y_s0a    <= (v_cnt >= 11'd12) && (v_cnt < 11'd1012);
                osd_in_rows_s0a <= (OSD_COMPACT == 0) ? 1'b1 : (v_cnt[9:5] < 5'd25);
                nim_y_s0a       <= nim_y_sub_c[9:2]; // / 4 -> 0..249
                osd_row_s0a     <= v_cnt[9:5];
                osd_fy_s0a      <= v_cnt[4:2];       // 32px cell height / 4 -> 8 font rows
                nim_wx_s0a      <= h_cnt[10:5];      // / 32 -> 0..39 (80-col & 40-col)
                osd_col_s0a     <= h_cnt[10:4];
                h_sub_s0a       <= h_cnt[4:0];
                osd_fx_s0a      <= h_cnt[3:1];       // 16px cell width  / 2 -> 8 font cols
            end else if (VIDEO_MODE == 1) begin
                in_nim_y_s0a    <= (v_cnt >= 11'd110) && (v_cnt < 11'd610);
                osd_in_rows_s0a <= (v_cnt >= 11'd160) && (v_cnt < 11'd560);
                nim_y_s0a       <= nim_y_sub_c[8:1]; // / 2 -> 0..249 (2xV)
                osd_row_s0a     <= osd_y_sub_c[8:4]; // 0..24
                osd_fy_s0a      <= osd_y_sub_c[3:1]; // 16px cell height / 2 -> 8 font rows
                nim_wx_s0a      <= h_cnt[10:5];      // / 32 -> 0..39 (80-col & 40-col)
                osd_col_s0a     <= h_cnt[10:4];
                h_sub_s0a       <= h_cnt[4:0];
                osd_fx_s0a      <= h_cnt[3:1];       // 16px cell width  / 2 -> 8 font cols
            end else begin
                in_nim_y_s0a    <= (v_cnt >= 11'd6) && (v_cnt < 11'd506);
                nim_y_s0a       <= nim_y_sub_c[8:1]; // / 2 -> 0..249 (2xV)
                nim_wx_s0a      <= h_cnt[9:4];       // / 16 -> 0..39 (640px = 40 dwords x 16px)
                h_sub_s0a       <= {h_cnt[3:0], 1'b0}; // 1xH hi-res / 2xH lo-res
                if (OSD_COMPACT == 0) begin
                    osd_in_rows_s0a <= 1'b1;
                    osd_row_s0a     <= v_cnt[8:4];       // 0..31
                    osd_fy_s0a      <= v_cnt[3:1];       // 16px cell height / 2 -> 8 font rows
                end else begin
                    osd_in_rows_s0a <= (v_cnt >= 11'd56) && (v_cnt < 11'd456);
                    osd_row_s0a     <= osd_y_sub_c[8:4]; // 0..24
                    osd_fy_s0a      <= osd_y_sub_c[3:1]; // 16px cell height / 2 -> 8 font rows
                end
                osd_col_s0a     <= h_cnt[9:3];       // 8px cell width -> 0..79
                osd_fx_s0a      <= h_cnt[2:0];       // 1xH -> 8 font cols
            end
        end
    end

    // Stage 0b: Register VRAM & OSD BRAM addresses (0 LUT levels into RAMB16 ADDRB)
    reg [13:0] pb_addr_r;
    reg [11:0] osd_pb_addr_r;
    reg        de_s0b, hs_s0b, vs_s0b, in_nim_s0b, osd_in_rows_s0b;
    reg [4:0]  h_sub_s0b;
    reg [2:0]  osd_fy_s0b, osd_fx_s0b;

    assign pb_addr     = pb_addr_r;
    assign osd_pb_addr = osd_pb_addr_r;

    always @(posedge pix_clk or negedge pix_rst_n) begin
        if (!pix_rst_n) begin
            pb_addr_r       <= 14'd0;
            osd_pb_addr_r   <= 12'd0;
            de_s0b          <= 1'b0;
            hs_s0b          <= 1'b0;
            vs_s0b          <= 1'b0;
            in_nim_s0b      <= 1'b0;
            osd_in_rows_s0b <= 1'b0;
            h_sub_s0b       <= 5'd0;
            osd_fy_s0b      <= 3'd0;
            osd_fx_s0b      <= 3'd0;
        end else begin
            pb_addr_r       <= in_nim_y_s0a ? (row_base(nim_y_s0a) + {8'd0, nim_wx_s0a}) : 14'd0;
            osd_pb_addr_r   <= osd_in_rows_s0a
                               ? (({1'b0, osd_row_s0a, 6'd0}) + ({3'd0, osd_row_s0a, 4'd0}) + {5'd0, osd_col_s0a})
                               : 12'd0;
            de_s0b          <= de_s0a;
            hs_s0b          <= hs_s0a;
            vs_s0b          <= vs_s0a;
            in_nim_s0b      <= in_nim_y_s0a;
            osd_in_rows_s0b <= osd_in_rows_s0a;
            h_sub_s0b       <= h_sub_s0a;
            osd_fy_s0b      <= osd_fy_s0a;
            osd_fx_s0b      <= osd_fx_s0a;
        end
    end

    // Pipeline stage 1 (aligned with pb_rdata & osd_pb_cell BRAM outputs)
    reg       de_s1, hs_s1, vs_s1, in_nim_s1, osd_in_rows_s1;
    reg [4:0] h_sub_s1;
    reg [2:0] osd_fy_s1, osd_fx_s1;

    always @(posedge pix_clk or negedge pix_rst_n) begin
        if (!pix_rst_n) begin
            de_s1          <= 1'b0;
            hs_s1          <= 1'b0;
            vs_s1          <= 1'b0;
            in_nim_s1      <= 1'b0;
            osd_in_rows_s1 <= 1'b0;
            h_sub_s1       <= 5'd0;
            osd_fy_s1      <= 3'd0;
            osd_fx_s1      <= 3'd0;
        end else begin
            de_s1          <= de_s0b;
            hs_s1          <= hs_s0b;
            vs_s1          <= vs_s0b;
            in_nim_s1      <= in_nim_s0b;
            osd_in_rows_s1 <= osd_in_rows_s0b;
            h_sub_s1       <= h_sub_s0b;
            osd_fy_s1      <= osd_fy_s0b;
            osd_fx_s1      <= osd_fx_s0b;
        end
    end

    // Pipeline stage 2: VRAM byte select (2 LUTs) + OSD cell latch (0-1 LUTs)
    reg       de_s2, hs_s2, vs_s2, in_nim_s2;
    reg [7:0] nim_byte_s2;
    reg [2:0] h_sub_s2;
    reg [6:0] osd_ch_s2;
    reg [7:0] osd_attr_s2;
    reg [2:0] osd_fy_s2, osd_fx_s2;

    always @(posedge pix_clk or negedge pix_rst_n) begin
        if (!pix_rst_n) begin
            de_s2       <= 1'b0;
            hs_s2       <= 1'b0;
            vs_s2       <= 1'b0;
            in_nim_s2   <= 1'b0;
            nim_byte_s2 <= 8'd0;
            h_sub_s2    <= 3'd0;
            osd_ch_s2   <= 7'd0;
            osd_attr_s2 <= 8'd0;
            osd_fy_s2   <= 3'd0;
            osd_fx_s2   <= 3'd0;
        end else begin
            de_s2       <= de_s1;
            hs_s2       <= hs_s1;
            vs_s2       <= vs_s1;
            in_nim_s2   <= in_nim_s1;
            case (h_sub_s1[4:3])
                2'd0:    nim_byte_s2 <= pb_rdata[31:24];
                2'd1:    nim_byte_s2 <= pb_rdata[23:16];
                2'd2:    nim_byte_s2 <= pb_rdata[15:8];
                default: nim_byte_s2 <= pb_rdata[7:0];
            endcase
            h_sub_s2    <= h_sub_s1[2:0];
            osd_ch_s2   <= osd_pb_cell[6:0];
            osd_attr_s2 <= (osd_en_p2 && osd_in_rows_s1) ? osd_pb_cell[15:8] : 8'h00;
            osd_fy_s2   <= osd_fy_s1;
            osd_fx_s2   <= osd_fx_s1;
        end
    end

    // Pipeline stage 3: Synchronous font BRAM lookup + pixel color index mux
    wire [7:0] osd_font_px_s3;
    nimbus_osd_font u_osd_font (
        .clk       (pix_clk),
        .char_code (osd_ch_s2),
        .row       (osd_fy_s2),
        .pixels    (osd_font_px_s3)
    );

    reg       de_s3, hs_s3, vs_s3;
    reg [3:0] nim_pal_idx_s3;
    reg [7:0] osd_attr_s3;
    reg [2:0] osd_fx_s3;

    always @(posedge pix_clk or negedge pix_rst_n) begin
        if (!pix_rst_n) begin
            de_s3          <= 1'b0;
            hs_s3          <= 1'b0;
            vs_s3          <= 1'b0;
            nim_pal_idx_s3 <= 4'd0;
            osd_attr_s3    <= 8'd0;
            osd_fx_s3      <= 3'd0;
        end else begin
            de_s3       <= de_s2;
            hs_s3       <= hs_s2;
            vs_s3       <= vs_s2;
            osd_attr_s3 <= osd_attr_s2;
            osd_fx_s3   <= osd_fx_s2;
            if (!in_nim_s2) begin
                nim_pal_idx_s3 <= mode_p2[3:0]; // Border color
            end else if (mode_p2[4]) begin
                case (h_sub_s2[2:1])
                    2'd0:    nim_pal_idx_s3 <= {nim_byte_s2[7:6], 2'b00};
                    2'd1:    nim_pal_idx_s3 <= {nim_byte_s2[5:4], 2'b00};
                    2'd2:    nim_pal_idx_s3 <= {nim_byte_s2[3:2], 2'b00};
                    default: nim_pal_idx_s3 <= {nim_byte_s2[1:0], 2'b00};
                endcase
            end else begin
                nim_pal_idx_s3 <= h_sub_s2[2] ? nim_byte_s2[3:0] : nim_byte_s2[7:4];
            end
        end
    end

    // Pipeline stage 4: Palette mux + OSD font bit select
    reg       de_s4, hs_s4, vs_s4;
    reg [3:0] nim_igrb_s4;
    reg       osd_bit_s4;
    reg [7:0] osd_attr_s4;

    always @(posedge pix_clk or negedge pix_rst_n) begin
        if (!pix_rst_n) begin
            de_s4       <= 1'b0;
            hs_s4       <= 1'b0;
            vs_s4       <= 1'b0;
            nim_igrb_s4 <= 4'd0;
            osd_bit_s4  <= 1'b0;
            osd_attr_s4 <= 8'd0;
        end else begin
            de_s4       <= de_s3;
            hs_s4       <= hs_s3;
            vs_s4       <= vs_s3;
            nim_igrb_s4 <= vga_pal[nim_pal_idx_s3];
            osd_bit_s4  <= osd_font_px_s3[3'd7 - osd_fx_s3];
            osd_attr_s4 <= osd_attr_s3;
        end
    end

    // Convert 4-bit IGRB {I(3), G(2), R(1), B(0)} -> 24-bit RGB888
    function [23:0] igrb_to_rgb;
        input [3:0] igrb;
        reg [7:0] r, g, b;
        begin
            r = igrb[1] ? (igrb[3] ? 8'hFF : 8'hAA) : (igrb[3] ? 8'h55 : 8'h00);
            g = igrb[2] ? (igrb[3] ? 8'hFF : 8'hAA) : (igrb[3] ? 8'h55 : 8'h00);
            b = igrb[0] ? (igrb[3] ? 8'hFF : 8'hAA) : (igrb[3] ? 8'h55 : 8'h00);
            igrb_to_rgb = {r, g, b};
        end
    endfunction

    wire [23:0] nim_rgb    = igrb_to_rgb(nim_igrb_s4);
    wire        osd_active = (osd_attr_s4 != 8'h00);
    wire [23:0] osd_fg_rgb = igrb_to_rgb(osd_attr_s4[3:0]);
    wire [23:0] osd_bg_rgb = osd_attr_s4[7]
                             ? {1'b0, nim_rgb[23:17], 1'b0, nim_rgb[15:9], 1'b0, nim_rgb[7:1]} // 50% dim translucency
                             : igrb_to_rgb({1'b0, osd_attr_s4[6:4]});
    wire [23:0] final_rgb  = osd_active ? (osd_bit_s4 ? osd_fg_rgb : osd_bg_rgb) : nim_rgb;

    // Stage 5 Output Registers
    always @(posedge pix_clk or negedge pix_rst_n) begin
        if (!pix_rst_n) begin
            vid_hsync <= 1'b0;
            vid_vsync <= 1'b0;
            vid_de    <= 1'b0;
            vid_r     <= 8'd0;
            vid_g     <= 8'd0;
            vid_b     <= 8'd0;
        end else begin
            vid_hsync <= hs_s4;
            vid_vsync <= vs_s4;
            vid_de    <= de_s4;
            vid_r     <= de_s4 ? final_rgb[23:16] : 8'd0;
            vid_g     <= de_s4 ? final_rgb[15:8]  : 8'd0;
            vid_b     <= de_s4 ? final_rgb[7:0]   : 8'd0;
        end
    end

endmodule
