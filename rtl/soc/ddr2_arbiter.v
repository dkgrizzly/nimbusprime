// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus — 3-Port Shared 128 MB DDR2 Arbiter (clk_50 + synchronous clk_25 bridge)
// Arbitrates:
//   Port 0 (Highest): ulpi_usb_host BL=4 burst DMA (clk_50)
//   Port 1 (Medium) : nimbus_machine 1.5 MB main RAM (clk_25 -> clk_50 toggle handshake, 0x000000..0x17FFFF)
//   Port 2 (Lowest) : Hazard3 RV32 AHB-Lite direct 128 MB window (0x8000_0000..0x87FF_FFFF, clk_50)

`timescale 1ns / 1ps

module ddr2_arbiter #(
    parameter integer MEM_ADDR_W = 27 // 128 MB (27-bit byte address -> [26:2] dword address)
) (
    input  wire                  clk_50,
    input  wire                  clk_25,
    input  wire                  rst_n,

    // Port 0: ULPI USB Host BL=4 Burst DMA (clk_50 domain)
    input  wire                  usb_req,
    input  wire                  usb_we,
    input  wire                  usb_burst,
    input  wire [MEM_ADDR_W-1:2] usb_addr,
    input  wire [31:0]           usb_wdata0,
    input  wire [31:0]           usb_wdata1,
    input  wire [31:0]           usb_wdata2,
    input  wire [31:0]           usb_wdata3,
    input  wire [3:0]            usb_wstrb0,
    input  wire [3:0]            usb_wstrb1,
    input  wire [3:0]            usb_wstrb2,
    input  wire [3:0]            usb_wstrb3,
    output reg  [31:0]           usb_rdata,
    output reg                   usb_rvalid,
    output wire                  usb_ready,

    // Port 1: RM Nimbus PC-186 Main RAM (clk_25 domain, 1.5 MB @ DDR2 0x000000)
    input  wire                  nmb_req,
    input  wire                  nmb_we,
    input  wire [18:0]           nmb_dword_addr,
    input  wire [31:0]           nmb_wdata,
    input  wire [3:0]            nmb_wstrb,
    output reg  [31:0]           nmb_rdata,
    output reg                   nmb_done,

    // Port 2: Hazard3 AHB-Lite Direct DDR2 Window (clk_50 domain)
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

    // Downstream Dual-Bank DDR2 Controller (clk_50 domain)
    input  wire                  mem_init_done,
    output reg                   mem_req,
    output reg                   mem_we,
    output reg                   mem_burst,
    output reg  [MEM_ADDR_W-1:2] mem_addr,
    output reg  [31:0]           mem_wdata,
    output reg  [31:0]           mem_wdata1,
    output reg  [31:0]           mem_wdata2,
    output reg  [31:0]           mem_wdata3,
    output reg  [3:0]            mem_wstrb,
    output reg  [3:0]            mem_wstrb1,
    output reg  [3:0]            mem_wstrb2,
    output reg  [3:0]            mem_wstrb3,
    input  wire [31:0]           mem_rdata,
    input  wire                  mem_rvalid,
    input  wire                  mem_ready
);

    assign cpu_hresp = 1'b0;

    // -------------------------------------------------------------------------
    // Synchronous clk_25 <-> clk_50 Nimbus Request Bridge (Glitch-Free Toggle)
    // -------------------------------------------------------------------------
    reg        nmb_req_tog;
    reg        nmb_we_q;
    reg [18:0] nmb_addr_q;
    reg [31:0] nmb_wdata_q;
    reg [3:0]  nmb_wstrb_q;

    reg        nmb_ack_tog;
    reg [31:0] nmb_rdata_q;
    reg        nmb_done_tog;

    always @(posedge clk_25 or negedge rst_n) begin
        if (!rst_n) begin
            nmb_req_tog  <= 1'b0;
            nmb_we_q     <= 1'b0;
            nmb_addr_q   <= 19'd0;
            nmb_wdata_q  <= 32'd0;
            nmb_wstrb_q  <= 4'd0;
            nmb_done_tog <= 1'b0;
            nmb_rdata    <= 32'd0;
            nmb_done     <= 1'b0;
        end else begin
            nmb_done <= 1'b0;
            if (nmb_req) begin
                nmb_req_tog <= ~nmb_req_tog;
                nmb_we_q    <= nmb_we;
                nmb_addr_q  <= nmb_dword_addr;
                nmb_wdata_q <= nmb_wdata;
                nmb_wstrb_q <= nmb_wstrb;
            end
            if (nmb_ack_tog != nmb_done_tog) begin
                nmb_done_tog <= nmb_ack_tog;
                nmb_rdata    <= nmb_rdata_q;
                nmb_done     <= 1'b1;
            end
        end
    end

    wire nmb_pend_50 = (nmb_req_tog != nmb_ack_tog);

    // -------------------------------------------------------------------------
    // Hazard3 AHB-Lite Slave Capture (clk_50)
    // -------------------------------------------------------------------------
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

    // -------------------------------------------------------------------------
    // Arbiter FSM (clk_50)
    // -------------------------------------------------------------------------
    localparam [2:0]
        ST_IDLE   = 3'd0,
        ST_USB_RD = 3'd1,
        ST_USB_WR = 3'd2,
        ST_NMB_RD = 3'd3,
        ST_NMB_WR = 3'd4,
        ST_CPU_RD = 3'd5,
        ST_CPU_WR = 3'd6;

    reg [2:0] state;
    reg [2:0] usb_beats;

    assign usb_ready = (state == ST_IDLE) && mem_init_done && mem_ready;

    always @(posedge clk_50 or negedge rst_n) begin
        if (!rst_n) begin
            state          <= ST_IDLE;
            usb_beats      <= 3'd0;
            mem_req        <= 1'b0;
            mem_we         <= 1'b0;
            mem_burst      <= 1'b0;
            mem_addr       <= {(MEM_ADDR_W-2){1'b0}};
            mem_wdata      <= 32'd0;
            mem_wdata1     <= 32'd0;
            mem_wdata2     <= 32'd0;
            mem_wdata3     <= 32'd0;
            mem_wstrb      <= 4'd0;
            mem_wstrb1     <= 4'd0;
            mem_wstrb2     <= 4'd0;
            mem_wstrb3     <= 4'd0;
            usb_rdata      <= 32'd0;
            usb_rvalid     <= 1'b0;
            nmb_ack_tog    <= 1'b0;
            nmb_rdata_q    <= 32'd0;
            cpu_hrdata     <= 32'd0;
            cpu_pending    <= 1'b0;
            cpu_pend_we    <= 1'b0;
            cpu_pend_addr  <= {(MEM_ADDR_W-2){1'b0}};
            cpu_pend_wstrb <= 4'd0;
            cpu_need_wdata <= 1'b0;
            cpu_pend_wdata <= 32'd0;
        end else begin
            usb_rvalid <= 1'b0;

            // Capture Hazard3 AHB write data on data phase
            if (cpu_pending && cpu_pend_we && cpu_need_wdata) begin
                cpu_pend_wdata <= cpu_hwdata;
                cpu_need_wdata <= 1'b0;
            end

            // Accept new Hazard3 AHB transfer
            if (!cpu_pending && cpu_hsel && cpu_htrans[1] && cpu_hready_in) begin
                cpu_pending    <= 1'b1;
                cpu_pend_we    <= cpu_hwrite;
                cpu_pend_addr  <= cpu_haddr[MEM_ADDR_W-1:2];
                cpu_pend_wstrb <= calc_wstrb(cpu_hsize, cpu_haddr[1:0]);
                cpu_need_wdata <= cpu_hwrite;
            end

            case (state)
                ST_IDLE: begin
                    mem_req   <= 1'b0;
                    mem_we    <= 1'b0;
                    mem_burst <= 1'b0;
                    if (mem_init_done && mem_ready) begin
                        if (usb_req) begin
                            mem_req    <= 1'b1;
                            mem_we     <= usb_we;
                            mem_burst  <= usb_burst;
                            mem_addr   <= usb_addr;
                            mem_wdata  <= usb_wdata0;
                            mem_wdata1 <= usb_wdata1;
                            mem_wdata2 <= usb_wdata2;
                            mem_wdata3 <= usb_wdata3;
                            mem_wstrb  <= usb_wstrb0;
                            mem_wstrb1 <= usb_wstrb1;
                            mem_wstrb2 <= usb_wstrb2;
                            mem_wstrb3 <= usb_wstrb3;
                            usb_beats  <= usb_burst ? 3'd4 : 3'd1;
                            state      <= usb_we ? ST_USB_WR : ST_USB_RD;
                        end else if (nmb_pend_50) begin
                            mem_req    <= 1'b1;
                            mem_we     <= nmb_we_q;
                            mem_burst  <= 1'b0;
                            mem_addr   <= {{(MEM_ADDR_W-21){1'b0}}, nmb_addr_q};
                            mem_wdata  <= nmb_wdata_q;
                            mem_wstrb  <= nmb_wstrb_q;
                            state      <= nmb_we_q ? ST_NMB_WR : ST_NMB_RD;
                        end else if (cpu_ready_to_go) begin
                            mem_req    <= 1'b1;
                            mem_we     <= cpu_pend_we;
                            mem_burst  <= 1'b0;
                            mem_addr   <= cpu_pend_addr;
                            mem_wdata  <= cpu_pend_wdata;
                            mem_wstrb  <= cpu_pend_wstrb;
                            state      <= cpu_pend_we ? ST_CPU_WR : ST_CPU_RD;
                        end
                    end
                end

                ST_USB_RD: begin
                    mem_req <= 1'b0;
                    if (mem_rvalid) begin
                        usb_rdata  <= mem_rdata;
                        usb_rvalid <= 1'b1;
                        if (usb_beats <= 3'd1)
                            state <= ST_IDLE;
                        else
                            usb_beats <= usb_beats - 3'd1;
                    end
                end

                ST_USB_WR: begin
                    mem_req <= 1'b0;
                    mem_we  <= 1'b0;
                    if (!mem_req && mem_ready)
                        state <= ST_IDLE;
                end

                ST_NMB_RD: begin
                    mem_req <= 1'b0;
                    if (mem_rvalid) begin
                        nmb_rdata_q <= mem_rdata;
                        nmb_ack_tog <= nmb_req_tog;
                        state       <= ST_IDLE;
                    end
                end

                ST_NMB_WR: begin
                    mem_req <= 1'b0;
                    mem_we  <= 1'b0;
                    if (!mem_req && mem_ready) begin
                        nmb_ack_tog <= nmb_req_tog;
                        state       <= ST_IDLE;
                    end
                end

                ST_CPU_RD: begin
                    mem_req <= 1'b0;
                    if (mem_rvalid) begin
                        cpu_hrdata  <= mem_rdata;
                        cpu_pending <= 1'b0;
                        state       <= ST_IDLE;
                    end
                end

                ST_CPU_WR: begin
                    mem_req <= 1'b0;
                    mem_we  <= 1'b0;
                    if (!mem_req && mem_ready) begin
                        cpu_pending <= 1'b0;
                        state       <= ST_IDLE;
                    end
                end

                default: state <= ST_IDLE;
            endcase
        end
    end

endmodule
