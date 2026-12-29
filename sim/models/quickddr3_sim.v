// SPDX-License-Identifier: GPL-3.0-or-later
// NimbusPrime — Behavioral QuickDDR3 128-bit Burst Simulation Model

`timescale 1ns / 1ps

module quickddr3_sim #(
    parameter integer ADDR_W     = 23,
    parameter integer WORDS_128  = 262144, // 4 MB backing array for fast unit/SoC sim
    parameter integer RD_LATENCY = 4
) (
    input  wire              clk,
    input  wire              rst_n,

    output reg               init_done,
    output wire              calib_err,
    output wire [31:0]       calib_info,

    input  wire              req_valid,
    output wire              req_ready,
    input  wire              req_we,
    input  wire [ADDR_W-1:0] req_addr,
    input  wire [127:0]      req_wdata,
    input  wire [15:0]       req_wstrb,

    output reg               rd_valid,
    input  wire              rd_ready,
    output reg  [127:0]      rd_data
);

    assign calib_err  = 1'b0;
    assign calib_info = 32'h3333_4242;

    reg [127:0] mem [0:WORDS_128-1];
    integer i;
    initial begin
        for (i = 0; i < WORDS_128; i = i + 1)
            mem[i] = 128'd0;
    end

    reg [3:0]   init_cnt = 4'd0;
    reg [7:0]   rd_pipe_v = 8'd0;
    reg [127:0] rd_pipe_d [0:7];

    assign req_ready = init_done;

    wire [31:0] idx_eff = req_addr % WORDS_128;

    integer b;
    reg [127:0] next_line;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            init_cnt  <= 4'd0;
            init_done <= 1'b0;
            rd_valid  <= 1'b0;
            rd_data   <= 128'd0;
            rd_pipe_v <= 8'd0;
        end else begin
            if (!init_done) begin
                if (init_cnt == 4'd7)
                    init_done <= 1'b1;
                else
                    init_cnt <= init_cnt + 4'd1;
            end

            rd_valid <= 1'b0;
            for (b = 7; b > 0; b = b - 1) begin
                rd_pipe_v[b] <= rd_pipe_v[b-1];
                rd_pipe_d[b] <= rd_pipe_d[b-1];
            end
            rd_pipe_v[0] <= 1'b0;

            if (rd_pipe_v[RD_LATENCY-1]) begin
                rd_valid <= 1'b1;
                rd_data  <= rd_pipe_d[RD_LATENCY-1];
            end

            if (init_done && req_valid && req_ready) begin
                if (req_we) begin
                    next_line = mem[idx_eff];
                    for (b = 0; b < 16; b = b + 1) begin
                        if (req_wstrb[b])
                            next_line[b*8 +: 8] = req_wdata[b*8 +: 8];
                    end
                    mem[idx_eff] <= next_line;
                end else begin
                    rd_pipe_v[0] <= 1'b1;
                    rd_pipe_d[0] <= mem[idx_eff];
                end
            end
        end
    end

endmodule
