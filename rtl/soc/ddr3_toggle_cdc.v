// SPDX-License-Identifier: GPL-3.0-or-later
// NimbusPrime — 1-Deep Toggle CDC Bridge (usr_clk 18 MHz <-> QuickDDR3 ASYNC_CLK=0 clk_x1 74.25 MHz)
// Replaces QuickDDR3's dual-clock async FIFOs (74 RAM16s) for 1-in-flight ddr3_arbiter traffic.

`timescale 1ns / 1ps

module ddr3_toggle_cdc #(
    parameter integer ADDR_W = 23,
    parameter integer DATA_W = 128,
    parameter integer STRB_W = 16
) (
    // User clock domain (clk_25 = 18 MHz)
    input  wire              usr_clk,
    input  wire              usr_rst_n,
    output wire              usr_init_done,
    output wire              usr_calib_err,

    input  wire              usr_req_valid,
    output wire              usr_req_ready,
    input  wire              usr_req_we,
    input  wire [ADDR_W-1:0] usr_req_addr,
    input  wire [DATA_W-1:0] usr_req_wdata,
    input  wire [STRB_W-1:0] usr_req_wstrb,

    output reg               usr_rd_valid,
    input  wire              usr_rd_ready,
    output reg  [DATA_W-1:0] usr_rd_data,

    // DDR3 controller clock domain (clk_x1 = 74.25 MHz, ASYNC_CLK=0)
    input  wire              ddr_clk,
    input  wire              ddr_rst,       // Active-high sys_rst from quickddr3.rst_out
    input  wire              ddr_init_done,
    input  wire              ddr_calib_err,

    output reg               ddr_req_valid,
    input  wire              ddr_req_ready,
    output reg               ddr_req_we,
    output reg  [ADDR_W-1:0] ddr_req_addr,
    output reg  [DATA_W-1:0] ddr_req_wdata,
    output reg  [STRB_W-1:0] ddr_req_wstrb,

    input  wire              ddr_rd_valid,
    input  wire [DATA_W-1:0] ddr_rd_data
);

    // -------------------------------------------------------------------------
    // Shared Static Request/Response Buffers (held stable during toggle active)
    // -------------------------------------------------------------------------
    reg              l_we;
    reg [ADDR_W-1:0] l_addr;
    reg [DATA_W-1:0] l_wdata;
    reg [STRB_W-1:0] l_wstrb;
    reg [DATA_W-1:0] l_rdata;

    reg req_tog;
    reg ack_tog;

    // -------------------------------------------------------------------------
    // User Clock Domain
    // -------------------------------------------------------------------------
    (* syn_srlstyle = "registers" *) reg [1:0] init_sync = 2'b00;
    (* syn_srlstyle = "registers" *) reg [1:0] err_sync  = 2'b00;
    (* syn_srlstyle = "registers" *) reg [1:0] ack_sync  = 2'b00;
    reg ack_prev;

    assign usr_init_done = init_sync[1];
    assign usr_calib_err = err_sync[1];
    assign usr_req_ready = usr_init_done && (req_tog == ack_sync[1]) && (ack_sync[1] == ack_prev);

    always @(posedge usr_clk or negedge usr_rst_n) begin
        if (!usr_rst_n) begin
            init_sync    <= 2'b00;
            err_sync     <= 2'b00;
            ack_sync     <= 2'b00;
            ack_prev     <= 1'b0;
            req_tog      <= 1'b0;
            l_we         <= 1'b0;
            l_addr       <= {ADDR_W{1'b0}};
            l_wdata      <= {DATA_W{1'b0}};
            l_wstrb      <= {STRB_W{1'b0}};
            usr_rd_valid <= 1'b0;
            usr_rd_data  <= {DATA_W{1'b0}};
        end else begin
            init_sync <= {init_sync[0], ddr_init_done};
            err_sync  <= {err_sync[0],  ddr_calib_err};
            ack_sync  <= {ack_sync[0],  ack_tog};

            if (usr_rd_valid && usr_rd_ready)
                usr_rd_valid <= 1'b0;

            if (ack_sync[1] != ack_prev) begin
                ack_prev <= ack_sync[1];
                if (!l_we) begin
                    usr_rd_valid <= 1'b1;
                    usr_rd_data  <= l_rdata;
                end
            end else if (usr_req_valid && usr_req_ready) begin
                l_we    <= usr_req_we;
                l_addr  <= usr_req_addr;
                l_wdata <= usr_req_wdata;
                l_wstrb <= usr_req_wstrb;
                req_tog <= ~req_tog;
            end
        end
    end

    // -------------------------------------------------------------------------
    // DDR3 Controller Clock Domain
    // -------------------------------------------------------------------------
    localparam [1:0]
        S_IDLE   = 2'd0,
        S_ISSUE  = 2'd1,
        S_RDWAIT = 2'd2;

    (* syn_srlstyle = "registers" *) reg [1:0] req_sync = 2'b00;
    reg [1:0] st;

    always @(posedge ddr_clk or posedge ddr_rst) begin
        if (ddr_rst) begin
            req_sync      <= 2'b00;
            ack_tog       <= 1'b0;
            st            <= S_IDLE;
            ddr_req_valid <= 1'b0;
            ddr_req_we    <= 1'b0;
            ddr_req_addr  <= {ADDR_W{1'b0}};
            ddr_req_wdata <= {DATA_W{1'b0}};
            ddr_req_wstrb <= {STRB_W{1'b0}};
            l_rdata       <= {DATA_W{1'b0}};
        end else begin
            req_sync <= {req_sync[0], req_tog};

            case (st)
                S_IDLE: begin
                    if (ddr_init_done && (req_sync[1] != ack_tog)) begin
                        ddr_req_valid <= 1'b1;
                        ddr_req_we    <= l_we;
                        ddr_req_addr  <= l_addr;
                        ddr_req_wdata <= l_wdata;
                        ddr_req_wstrb <= l_wstrb;
                        st            <= S_ISSUE;
                    end
                end

                S_ISSUE: begin
                    if (ddr_req_valid && ddr_req_ready) begin
                        ddr_req_valid <= 1'b0;
                        if (l_we) begin
                            ack_tog <= req_sync[1];
                            st      <= S_IDLE;
                        end else begin
                            st      <= S_RDWAIT;
                        end
                    end
                end

                S_RDWAIT: begin
                    if (ddr_rd_valid) begin
                        l_rdata <= ddr_rd_data;
                        ack_tog <= req_sync[1];
                        st      <= S_IDLE;
                    end
                end

                default: st <= S_IDLE;
            endcase
        end
    end

endmodule
