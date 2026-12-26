// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus G1 — Single-Clock (clk_25) 3-Port 32 MB LPDDR Arbiter
//   Port 0 (Highest): icache_g1 read-only BL=4 burst fill
//   Port 1 (Medium) : nimbus_machine RAM + external BIOS ROM (0x000000..0x18FFFF)
//   Port 2 (Lowest) : Hazard3 AHB-Lite direct 32 MB LPDDR window (0x8000_0000..0x81FF_FFFF)

`timescale 1ns / 1ps

module lpddr_arbiter #(
    parameter integer MEM_ADDR_W = 25 // 32 MB (25-bit byte addr -> [24:2] dword)
) (
    input  wire                  clk,
    input  wire                  rst_n,

    // Port 0: icache_g1 BL=4 burst reads
    input  wire                  ic_req,
    input  wire                  ic_we,
    input  wire                  ic_burst,
    input  wire [MEM_ADDR_W-1:2] ic_addr,
    input  wire [31:0]           ic_wdata,
    input  wire [3:0]            ic_wstrb,
    output reg  [31:0]           ic_rdata,
    output reg                   ic_rvalid,
    output wire                  ic_ready,

    // Port 1: RM Nimbus PC-186 Main RAM + External BIOS ROM
    input  wire                  nmb_req,
    input  wire                  nmb_we,
    input  wire [18:0]           nmb_dword_addr,
    input  wire [31:0]           nmb_wdata,
    input  wire [3:0]            nmb_wstrb,
    output reg  [31:0]           nmb_rdata,
    output reg                   nmb_done,

    // Port 2: Hazard3 AHB-Lite Direct LPDDR Window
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

    // Downstream lpddr_ctrl Slave (clk_25 domain)
    input  wire                  mem_init_done,
    output reg                   mem_req,
    output reg                   mem_we,
    output reg                   mem_burst,
    output reg  [MEM_ADDR_W-1:2] mem_addr,
    output reg  [31:0]           mem_wdata,
    output reg  [3:0]            mem_wstrb,
    input  wire [31:0]           mem_rdata,
    input  wire                  mem_rvalid,
    input  wire                  mem_ready
);

    assign cpu_hresp = 1'b0;

    // Latch single-cycle nmb_req if arbiter is busy
    reg        nmb_pending;
    reg        nmb_pend_we;
    reg [18:0] nmb_pend_addr;
    reg [31:0] nmb_pend_wdata;
    reg [3:0]  nmb_pend_wstrb;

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

    reg                  cpu_pending;
    reg                  cpu_pend_we;
    reg [MEM_ADDR_W-1:2] cpu_pend_addr;
    reg [3:0]            cpu_pend_wstrb;
    reg                  cpu_need_wdata;
    reg [31:0]           cpu_pend_wdata;

    assign cpu_hreadyout = !cpu_pending;
    wire cpu_ready_to_go = cpu_pending && (!cpu_pend_we || !cpu_need_wdata);

    localparam [2:0]
        ST_IDLE   = 3'd0,
        ST_IC_RD  = 3'd1,
        ST_NMB_RD = 3'd2,
        ST_NMB_WR = 3'd3,
        ST_CPU_RD = 3'd4,
        ST_CPU_WR = 3'd5;

    reg [2:0] state;
    reg [2:0] ic_beats;

    assign ic_ready = (state == ST_IDLE) && mem_init_done && mem_ready;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            state          <= ST_IDLE;
            ic_beats       <= 3'd0;
            mem_req        <= 1'b0;
            mem_we         <= 1'b0;
            mem_burst      <= 1'b0;
            mem_addr       <= {(MEM_ADDR_W-2){1'b0}};
            mem_wdata      <= 32'd0;
            mem_wstrb      <= 4'd0;
            ic_rdata       <= 32'd0;
            ic_rvalid      <= 1'b0;
            nmb_pending    <= 1'b0;
            nmb_pend_we    <= 1'b0;
            nmb_pend_addr  <= 19'd0;
            nmb_pend_wdata <= 32'd0;
            nmb_pend_wstrb <= 4'd0;
            nmb_rdata      <= 32'd0;
            nmb_done       <= 1'b0;
            cpu_hrdata     <= 32'd0;
            cpu_pending    <= 1'b0;
            cpu_pend_we    <= 1'b0;
            cpu_pend_addr  <= {(MEM_ADDR_W-2){1'b0}};
            cpu_pend_wstrb <= 4'd0;
            cpu_need_wdata <= 1'b0;
            cpu_pend_wdata <= 32'd0;
        end else begin
            ic_rvalid <= 1'b0;
            nmb_done  <= 1'b0;
            mem_req   <= 1'b0;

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
                    mem_burst <= 1'b0;
                    if (mem_init_done && mem_ready) begin
                        if (ic_req) begin
                            mem_req   <= 1'b1;
                            mem_we    <= 1'b0;
                            mem_burst <= ic_burst;
                            mem_addr  <= ic_addr;
                            mem_wdata <= ic_wdata;
                            mem_wstrb <= ic_wstrb;
                            ic_beats  <= ic_burst ? 3'd4 : 3'd1;
                            state     <= ST_IC_RD;
                        end else if (nmb_pending) begin
                            nmb_pending <= 1'b0;
                            mem_req     <= 1'b1;
                            mem_we      <= nmb_pend_we;
                            mem_burst   <= 1'b0;
                            mem_addr    <= {{(MEM_ADDR_W-21){1'b0}}, nmb_pend_addr};
                            mem_wdata   <= nmb_pend_wdata;
                            mem_wstrb   <= nmb_pend_wstrb;
                            state       <= nmb_pend_we ? ST_NMB_WR : ST_NMB_RD;
                        end else if (cpu_ready_to_go) begin
                            mem_req   <= 1'b1;
                            mem_we    <= cpu_pend_we;
                            mem_burst <= 1'b0;
                            mem_addr  <= cpu_pend_addr;
                            mem_wdata <= cpu_pend_wdata;
                            mem_wstrb <= cpu_pend_wstrb;
                            state     <= cpu_pend_we ? ST_CPU_WR : ST_CPU_RD;
                        end
                    end
                end

                ST_IC_RD: begin
                    if (mem_rvalid) begin
                        ic_rdata  <= mem_rdata;
                        ic_rvalid <= 1'b1;
                        if (ic_beats == 3'd1)
                            state <= ST_IDLE;
                        else
                            ic_beats <= ic_beats - 3'd1;
                    end
                end

                ST_NMB_RD: begin
                    if (mem_rvalid) begin
                        nmb_rdata <= mem_rdata;
                        nmb_done  <= 1'b1;
                        state     <= ST_IDLE;
                    end
                end

                ST_NMB_WR: begin
                    if (mem_ready) begin
                        nmb_done <= 1'b1;
                        state    <= ST_IDLE;
                    end
                end

                ST_CPU_RD: begin
                    if (mem_rvalid) begin
                        cpu_hrdata  <= mem_rdata;
                        cpu_pending <= 1'b0;
                        state       <= ST_IDLE;
                    end
                end

                ST_CPU_WR: begin
                    if (mem_ready) begin
                        cpu_pending <= 1'b0;
                        state       <= ST_IDLE;
                    end
                end

                default: state <= ST_IDLE;
            endcase
        end
    end

endmodule
