// SPDX-License-Identifier: GPL-3.0-or-later
// NimbusPrime — 3-Port Shared 128 MB DDR3 Arbiter (clk_25 domain -> QuickDDR3 128-bit port)
// Arbitrates:
//   Port 0 (Highest): icache_xip 4-word CWF burst refill
//   Port 1 (Medium) : nimbus_machine 1.5 MB RAM + 64 KB BIOS ROM (0x000000..0x18FFFF)
//   Port 2 (Lowest) : Hazard3 RV32IC AHB-Lite Direct 128 MB Window (0x8000_0000..0x87FF_FFFF)

`timescale 1ns / 1ps

module ddr3_arbiter #(
    parameter integer MEM_ADDR_W = 27 // 128 MB byte address -> [26:4] 16-byte burst address
) (
    input  wire                  clk,
    input  wire                  rst_n,

    // Port 0: icache_xip Read-Only BL=4 CWF Burst Port
    input  wire                  ic_req,
    input  wire [MEM_ADDR_W-1:2] ic_addr,
    output reg  [31:0]           ic_rdata,
    output reg                   ic_rvalid,
    output wire                  ic_ready,

    // Port 1: RM Nimbus PC-186 Main RAM + BIOS ROM (0x000000..0x18FFFF)
    input  wire                  nmb_req,
    input  wire                  nmb_we,
    input  wire [18:0]           nmb_dword_addr,
    input  wire [31:0]           nmb_wdata,
    input  wire [3:0]            nmb_wstrb,
    output reg  [31:0]           nmb_rdata,
    output reg                   nmb_done,

    // Port 2: Hazard3 AHB-Lite Direct 128 MB DDR3 Window
    input  wire                  cpu_hsel,
    input  wire [1:0]            cpu_htrans,
    input  wire                  cpu_hwrite,
    input  wire [2:0]            cpu_hsize,
    input  wire [31:0]           cpu_haddr,
    input  wire [31:0]           cpu_hwdata,
    input  wire                  cpu_hready_in,
    output reg  [31:0]           cpu_hrdata,
    output wire                  cpu_hreadyout,
    output wire                  cpu_hresp,

    // Downstream QuickDDR3 Native 128-bit Burst Port (ASYNC_CLK=1, clk domain)
    input  wire                  ddr_init_done,
    output reg                   ddr_req_valid,
    input  wire                  ddr_req_ready,
    output reg                   ddr_req_we,
    output reg  [MEM_ADDR_W-1:4] ddr_req_addr,
    output reg  [127:0]          ddr_req_wdata,
    output reg  [15:0]           ddr_req_wstrb,
    input  wire                  ddr_rd_valid,
    output wire                  ddr_rd_ready,
    input  wire [127:0]          ddr_rd_data
);

    assign cpu_hresp    = 1'b0;
    assign ddr_rd_ready = 1'b1;

    function [3:0] calc_wstrb;
        input [2:0] hsize;
        input [1:0] alo;
        begin
            case (hsize)
                3'b000:  calc_wstrb = 4'b0001 << alo;
                3'b001:  calc_wstrb = alo[1] ? 4'b1100 : 4'b0011;
                default: calc_wstrb = 4'b1111;
            endcase
        end
    endfunction

    function [127:0] lane_wdata;
        input [1:0]  lane;
        input [31:0] w;
        begin
            case (lane)
                2'd0: lane_wdata = {96'd0, w};
                2'd1: lane_wdata = {64'd0, w, 32'd0};
                2'd2: lane_wdata = {32'd0, w, 64'd0};
                default: lane_wdata = {w, 96'd0};
            endcase
        end
    endfunction

    function [15:0] lane_wstrb;
        input [1:0] lane;
        input [3:0] s;
        begin
            case (lane)
                2'd0: lane_wstrb = {12'd0, s};
                2'd1: lane_wstrb = {8'd0, s, 4'd0};
                2'd2: lane_wstrb = {4'd0, s, 8'd0};
                default: lane_wstrb = {s, 12'd0};
            endcase
        end
    endfunction

    function [31:0] lane_rdata;
        input [127:0] d;
        input [1:0]   lane;
        begin
            case (lane)
                2'd0: lane_rdata = d[31:0];
                2'd1: lane_rdata = d[63:32];
                2'd2: lane_rdata = d[95:64];
                default: lane_rdata = d[127:96];
            endcase
        end
    endfunction

    // Port 1 (Nimbus) request latch
    reg        nmb_pending;
    reg        nmb_pend_we;
    reg [18:0] nmb_pend_addr;
    reg [31:0] nmb_pend_wdata;
    reg [3:0]  nmb_pend_wstrb;

    // Port 2 (Hazard3) AHB-Lite request latch
    reg                  cpu_pending;
    reg                  cpu_pend_we;
    reg [MEM_ADDR_W-1:2] cpu_pend_addr;
    reg [3:0]            cpu_pend_wstrb;
    reg                  cpu_need_wdata;
    reg [31:0]           cpu_pend_wdata;

    assign cpu_hreadyout = !cpu_pending;
    wire   cpu_ready_to_go = cpu_pending && (!cpu_pend_we || !cpu_need_wdata);

    // Arbiter FSM
    localparam [2:0]
        ST_IDLE     = 3'd0,
        ST_IC_REQ   = 3'd1,
        ST_IC_WAIT  = 3'd2,
        ST_IC_BEAT  = 3'd3,
        ST_NMB_REQ  = 3'd4,
        ST_NMB_WAIT = 3'd5,
        ST_CPU_REQ  = 3'd6,
        ST_CPU_WAIT = 3'd7;

    reg [2:0]  state;
    reg [1:0]  act_lane;
    reg        act_we;
    reg [1:0]  ic_beat_cnt;
    reg [1:0]  ic_cur_off;
    reg [31:0] ic_buf [0:3];

    assign ic_ready = (state == ST_IDLE) && ddr_init_done;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            state          <= ST_IDLE;
            act_lane       <= 2'd0;
            act_we         <= 1'b0;
            ic_beat_cnt    <= 2'd0;
            ic_cur_off     <= 2'd0;
            ic_buf[0]      <= 32'd0;
            ic_buf[1]      <= 32'd0;
            ic_buf[2]      <= 32'd0;
            ic_buf[3]      <= 32'd0;
            ic_rdata       <= 32'd0;
            ic_rvalid      <= 1'b0;
            nmb_pending    <= 1'b0;
            nmb_pend_we    <= 1'b0;
            nmb_pend_addr  <= 19'd0;
            nmb_pend_wdata <= 32'd0;
            nmb_pend_wstrb <= 4'd0;
            nmb_rdata      <= 32'd0;
            nmb_done       <= 1'b0;
            cpu_pending    <= 1'b0;
            cpu_pend_we    <= 1'b0;
            cpu_pend_addr  <= {(MEM_ADDR_W-2){1'b0}};
            cpu_pend_wstrb <= 4'd0;
            cpu_need_wdata <= 1'b0;
            cpu_pend_wdata <= 32'd0;
            cpu_hrdata     <= 32'd0;
            ddr_req_valid  <= 1'b0;
            ddr_req_we     <= 1'b0;
            ddr_req_addr   <= {(MEM_ADDR_W-4){1'b0}};
            ddr_req_wdata  <= 128'd0;
            ddr_req_wstrb  <= 16'd0;
        end else begin
            ic_rvalid <= 1'b0;
            nmb_done  <= 1'b0;

            if (nmb_req) begin
                nmb_pending    <= 1'b1;
                nmb_pend_we    <= nmb_we;
                nmb_pend_addr  <= nmb_dword_addr;
                nmb_pend_wdata <= nmb_wdata;
                nmb_pend_wstrb <= nmb_wstrb;
            end

            if (cpu_pending && cpu_pend_we && cpu_need_wdata) begin
                cpu_pend_wdata <= cpu_hwdata;
                cpu_need_wdata <= 1'b0;
            end

            if (!cpu_pending && cpu_hsel && cpu_htrans[1] && cpu_hready_in) begin
                cpu_pending    <= 1'b1;
                cpu_pend_we    <= cpu_hwrite;
                cpu_pend_addr  <= cpu_haddr[MEM_ADDR_W-1:2];
                cpu_pend_wstrb <= calc_wstrb(cpu_hsize, cpu_haddr[1:0]);
                cpu_need_wdata <= cpu_hwrite;
            end

            case (state)
                ST_IDLE: begin
                    if (ddr_init_done) begin
                        if (ic_req) begin
                            ddr_req_valid <= 1'b1;
                            ddr_req_we    <= 1'b0;
                            ddr_req_addr  <= ic_addr[MEM_ADDR_W-1:4];
                            ddr_req_wdata <= 128'd0;
                            ddr_req_wstrb <= 16'd0;
                            ic_cur_off    <= ic_addr[3:2];
                            state         <= ST_IC_REQ;
                        end else if (nmb_pending) begin
                            nmb_pending   <= 1'b0;
                            ddr_req_valid <= 1'b1;
                            ddr_req_we    <= nmb_pend_we;
                            ddr_req_addr  <= {{(MEM_ADDR_W-21){1'b0}}, nmb_pend_addr[18:2]};
                            ddr_req_wdata <= lane_wdata(nmb_pend_addr[1:0], nmb_pend_wdata);
                            ddr_req_wstrb <= nmb_pend_we ? lane_wstrb(nmb_pend_addr[1:0], nmb_pend_wstrb) : 16'd0;
                            act_lane      <= nmb_pend_addr[1:0];
                            act_we        <= nmb_pend_we;
                            state         <= ST_NMB_REQ;
                        end else if (cpu_ready_to_go) begin
                            ddr_req_valid <= 1'b1;
                            ddr_req_we    <= cpu_pend_we;
                            ddr_req_addr  <= cpu_pend_addr[MEM_ADDR_W-1:4];
                            ddr_req_wdata <= lane_wdata(cpu_pend_addr[3:2], cpu_pend_wdata);
                            ddr_req_wstrb <= cpu_pend_we ? lane_wstrb(cpu_pend_addr[3:2], cpu_pend_wstrb) : 16'd0;
                            act_lane      <= cpu_pend_addr[3:2];
                            act_we        <= cpu_pend_we;
                            state         <= ST_CPU_REQ;
                        end
                    end
                end

                ST_IC_REQ: begin
                    if (ddr_req_valid && ddr_req_ready) begin
                        ddr_req_valid <= 1'b0;
                        state         <= ST_IC_WAIT;
                    end
                end

                ST_IC_WAIT: begin
                    if (ddr_rd_valid) begin
                        ic_buf[0]   <= ddr_rd_data[31:0];
                        ic_buf[1]   <= ddr_rd_data[63:32];
                        ic_buf[2]   <= ddr_rd_data[95:64];
                        ic_buf[3]   <= ddr_rd_data[127:96];
                        ic_beat_cnt <= 2'd0;
                        state       <= ST_IC_BEAT;
                    end
                end

                ST_IC_BEAT: begin
                    ic_rvalid  <= 1'b1;
                    ic_rdata   <= ic_buf[ic_cur_off];
                    ic_cur_off <= ic_cur_off + 2'd1;
                    if (ic_beat_cnt == 2'd3)
                        state <= ST_IDLE;
                    else
                        ic_beat_cnt <= ic_beat_cnt + 2'd1;
                end

                ST_NMB_REQ: begin
                    if (ddr_req_valid && ddr_req_ready) begin
                        ddr_req_valid <= 1'b0;
                        if (act_we) begin
                            nmb_done <= 1'b1;
                            state    <= ST_IDLE;
                        end else begin
                            state    <= ST_NMB_WAIT;
                        end
                    end
                end

                ST_NMB_WAIT: begin
                    if (ddr_rd_valid) begin
                        nmb_rdata <= lane_rdata(ddr_rd_data, act_lane);
                        nmb_done  <= 1'b1;
                        state     <= ST_IDLE;
                    end
                end

                ST_CPU_REQ: begin
                    if (ddr_req_valid && ddr_req_ready) begin
                        ddr_req_valid <= 1'b0;
                        if (act_we) begin
                            cpu_pending <= 1'b0;
                            state       <= ST_IDLE;
                        end else begin
                            state       <= ST_CPU_WAIT;
                        end
                    end
                end

                ST_CPU_WAIT: begin
                    if (ddr_rd_valid) begin
                        cpu_hrdata  <= lane_rdata(ddr_rd_data, act_lane);
                        cpu_pending <= 1'b0;
                        state       <= ST_IDLE;
                    end
                end

                default: state <= ST_IDLE;
            endcase
        end
    end

endmodule
