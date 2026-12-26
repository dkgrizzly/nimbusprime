// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus G1 — 4 KB Direct-Mapped Instruction Cache (256 lines x 16 B, 3x RAMB16)
// AHB-Lite read-only slave on Hazard3 I-port; 4-word CWF BL=4 burst master on LPDDR arbiter.

`timescale 1ns / 1ps

module icache_g1 #(
    parameter integer MEM_ADDR_W = 25 // 32 MB LPDDR
) (
    input  wire                  clk,
    input  wire                  rst_n,

    // AHB-Lite Slave (Instruction Fetch)
    input  wire                  hsel,
    input  wire [1:0]            htrans,
    input  wire [31:0]           haddr,
    input  wire                  hready_in,
    output reg  [31:0]           hrdata,
    output reg                   hreadyout,
    output wire                  hresp,

    // Cache Invalidate (fence.i)
    input  wire                  flush,

    // LPDDR Arbiter Port 0 Master (read-only BL=4 CWF)
    output reg                   mem_req,
    output wire                  mem_we,
    output wire                  mem_burst,
    output wire [MEM_ADDR_W-1:2] mem_addr,
    output wire [31:0]           mem_wdata,
    output wire [3:0]            mem_wstrb,
    input  wire [31:0]           mem_rdata,
    input  wire                  mem_rvalid,
    input  wire                  mem_ready
);

    localparam integer TAG_W = MEM_ADDR_W - 12; // 13 bits for 32 MB / 4 KB

    localparam [1:0]
        ST_IDLE        = 2'd0,
        ST_FILL_REQ    = 2'd1,
        ST_FILL_WAIT   = 2'd2,
        ST_PEND_LOOKUP = 2'd3;

    (* ram_style = "block" *) reg [31:0]      data_mem [0:1023]; // 2x RAMB16
    (* ram_style = "block" *) reg [TAG_W-1:0] tag_mem  [0:255];  // 1x RAMB16
    reg [255:0] valid_vec = 256'd0;

    reg [1:0]            state       = ST_IDLE;
    reg                  dph_active  = 1'b0;
    reg [MEM_ADDR_W-1:2] req_addr    = {(MEM_ADDR_W-2){1'b0}};
    reg [1:0]            beat_cnt    = 2'd0;
    reg [1:0]            fill_off    = 2'd0;
    reg                  cwf_acked   = 1'b0;
    reg                  pend_active = 1'b0;
    reg [MEM_ADDR_W-1:2] pend_addr   = {(MEM_ADDR_W-2){1'b0}};
    reg                  flush_pend  = 1'b0;

    wire [7:0]       ahb_idx   = haddr[11:4];
    wire [9:0]       ahb_didx  = haddr[11:2];
    wire [7:0]       pend_idx  = pend_addr[11:4];
    wire [9:0]       pend_didx = pend_addr[11:2];
    wire [7:0]       req_idx   = req_addr[11:4];
    wire [TAG_W-1:0] req_tag   = req_addr[MEM_ADDR_W-1:12];
    wire [1:0]       req_off   = req_addr[3:2];

    reg [31:0]      data_ram_q  = 32'd0;
    reg [TAG_W-1:0] tag_ram_q   = {TAG_W{1'b0}};
    reg             valid_q     = 1'b0;
    (* keep = "true", equivalent_register_removal = "no" *) reg [TAG_W-1:0] req_tag_cmp = {TAG_W{1'b0}};

    wire hit_now = (state == ST_IDLE) && dph_active && !flush && !flush_pend
                   && valid_q && (tag_ram_q == req_tag_cmp);

    wire in_fill       = (state == ST_FILL_REQ || state == ST_FILL_WAIT);
    wire ram_we_fill   = in_fill && mem_rvalid;
    wire cwf_beat0_hit = in_fill && !cwf_acked && mem_rvalid;
    wire stream_hit    = in_fill && cwf_acked && pend_active && mem_rvalid && !flush && !flush_pend
                         && (pend_addr[MEM_ADDR_W-1:4] == req_addr[MEM_ADDR_W-1:4])
                         && (pend_addr[3:2] == fill_off);
    wire fill_ready    = cwf_beat0_hit || (in_fill && cwf_acked && !pend_active) || stream_hit;

    wire       imem_re_pend = (state == ST_PEND_LOOKUP);
    wire       imem_re_ahb  = (state == ST_IDLE) && hsel && htrans[1] && hready_in;
    wire       imem_re      = imem_re_pend || imem_re_ahb;
    wire [9:0] imem_raddr   = imem_re_pend ? pend_didx : ahb_didx;
    wire [7:0] itag_raddr   = imem_re_pend ? pend_idx  : ahb_idx;

    always @(posedge clk) begin
        if (ram_we_fill) begin
            data_mem[{req_idx, fill_off}] <= mem_rdata;
            if (beat_cnt == 2'd3)
                tag_mem[req_idx] <= req_tag;
        end
    end

    always @(posedge clk) begin
        if (imem_re) begin
            data_ram_q <= data_mem[imem_raddr];
            tag_ram_q  <= tag_mem[itag_raddr];
        end
    end

    always @(*) begin
        if (state == ST_IDLE) begin
            if (dph_active) begin
                hrdata    = data_ram_q;
                hreadyout = hit_now;
            end else begin
                hrdata    = 32'd0;
                hreadyout = 1'b1;
            end
        end else if (in_fill) begin
            hrdata    = mem_rdata;
            hreadyout = fill_ready;
        end else begin
            hrdata    = 32'd0;
            hreadyout = 1'b0;
        end
    end

    wire                  next_pend_on_end = (fill_ready && hready_in) ? (hsel && htrans[1]) : pend_active;
    wire [MEM_ADDR_W-1:2] next_addr_on_end = (fill_ready && hready_in) ? haddr[MEM_ADDR_W-1:2] : pend_addr;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            state       <= ST_IDLE;
            dph_active  <= 1'b0;
            req_addr    <= {(MEM_ADDR_W-2){1'b0}};
            req_tag_cmp <= {TAG_W{1'b0}};
            valid_q     <= 1'b0;
            beat_cnt    <= 2'd0;
            fill_off    <= 2'd0;
            cwf_acked   <= 1'b0;
            pend_active <= 1'b0;
            pend_addr   <= {(MEM_ADDR_W-2){1'b0}};
            valid_vec   <= 256'd0;
            mem_req     <= 1'b0;
            flush_pend  <= 1'b0;
        end else begin
            if (flush) begin
                valid_vec <= 256'd0;
                valid_q   <= 1'b0;
                if (state != ST_IDLE)
                    flush_pend <= 1'b1;
            end

            case (state)
                ST_IDLE: begin
                    if (dph_active && !hit_now) begin
                        state       <= ST_FILL_REQ;
                        mem_req     <= 1'b1;
                        beat_cnt    <= 2'd0;
                        fill_off    <= req_off;
                        cwf_acked   <= 1'b0;
                        pend_active <= 1'b0;
                        flush_pend  <= 1'b0;
                    end else if (hready_in) begin
                        dph_active  <= hsel && htrans[1];
                        req_addr    <= haddr[MEM_ADDR_W-1:2];
                        req_tag_cmp <= haddr[MEM_ADDR_W-1:12];
                        valid_q     <= flush ? 1'b0 : valid_vec[ahb_idx];
                        flush_pend  <= 1'b0;
                    end
                end

                ST_FILL_REQ, ST_FILL_WAIT: begin
                    if (state == ST_FILL_REQ && mem_ready) begin
                        mem_req <= 1'b0;
                        state   <= ST_FILL_WAIT;
                    end

                    if (fill_ready && hready_in) begin
                        if (cwf_beat0_hit)
                            cwf_acked <= 1'b1;
                        pend_active <= hsel && htrans[1];
                        pend_addr   <= haddr[MEM_ADDR_W-1:2];
                    end

                    if (mem_rvalid) begin
                        if (beat_cnt == 2'd3) begin
                            if (!flush && !flush_pend)
                                valid_vec[req_idx] <= 1'b1;
                            mem_req <= 1'b0;
                            if (next_pend_on_end) begin
                                pend_active <= 1'b1;
                                pend_addr   <= next_addr_on_end;
                                state       <= ST_PEND_LOOKUP;
                            end else begin
                                dph_active  <= 1'b0;
                                pend_active <= 1'b0;
                                state       <= ST_IDLE;
                            end
                        end else begin
                            beat_cnt <= beat_cnt + 2'd1;
                            fill_off <= fill_off + 2'd1;
                        end
                    end
                end

                ST_PEND_LOOKUP: begin
                    dph_active  <= 1'b1;
                    req_addr    <= pend_addr;
                    req_tag_cmp <= pend_addr[MEM_ADDR_W-1:12];
                    valid_q     <= flush ? 1'b0 : valid_vec[pend_idx];
                    pend_active <= 1'b0;
                    flush_pend  <= 1'b0;
                    state       <= ST_IDLE;
                end

                default: state <= ST_IDLE;
            endcase
        end
    end

    assign mem_we    = 1'b0;
    assign mem_burst = 1'b1;
    assign mem_addr  = req_addr;
    assign mem_wdata = 32'd0;
    assign mem_wstrb = 4'b0000;
    assign hresp     = 1'b0;

endmodule
