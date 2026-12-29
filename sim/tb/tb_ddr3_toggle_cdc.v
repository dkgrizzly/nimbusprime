// SPDX-License-Identifier: GPL-3.0-or-later
// NimbusPrime — Asynchronous Testbench for ddr3_toggle_cdc (18 MHz <-> 74.25 MHz) + quickddr3_sim

`timescale 1ns / 1ps

module tb_ddr3_toggle_cdc;
    reg usr_clk   = 1'b0;
    reg ddr_clk   = 1'b0;
    reg usr_rst_n = 1'b0;
    reg ddr_rst   = 1'b1;

    always #27.78 usr_clk = ~usr_clk; // ~18.00 MHz
    always #6.73  ddr_clk = ~ddr_clk; // ~74.29 MHz

    wire         usr_init_done, usr_calib_err;
    reg          usr_req_valid = 1'b0;
    wire         usr_req_ready;
    reg          usr_req_we    = 1'b0;
    reg  [22:0]  usr_req_addr  = 23'd0;
    reg  [127:0] usr_req_wdata = 128'd0;
    reg  [15:0]  usr_req_wstrb = 16'd0;
    wire         usr_rd_valid;
    wire [127:0] usr_rd_data;

    wire         ddr_init_done, ddr_calib_err;
    wire [31:0]  ddr_calib_info;
    wire         ddr_req_valid, ddr_req_ready, ddr_req_we;
    wire [22:0]  ddr_req_addr;
    wire [127:0] ddr_req_wdata, ddr_rd_data;
    wire [15:0]  ddr_req_wstrb;
    wire         ddr_rd_valid;

    ddr3_toggle_cdc u_dut (
        .usr_clk       (usr_clk),
        .usr_rst_n     (usr_rst_n),
        .usr_init_done (usr_init_done),
        .usr_calib_err (usr_calib_err),
        .usr_req_valid (usr_req_valid),
        .usr_req_ready (usr_req_ready),
        .usr_req_we    (usr_req_we),
        .usr_req_addr  (usr_req_addr),
        .usr_req_wdata (usr_req_wdata),
        .usr_req_wstrb (usr_req_wstrb),
        .usr_rd_valid  (usr_rd_valid),
        .usr_rd_ready  (1'b1),
        .usr_rd_data   (usr_rd_data),
        .ddr_clk       (ddr_clk),
        .ddr_rst       (ddr_rst),
        .ddr_init_done (ddr_init_done),
        .ddr_calib_err (ddr_calib_err),
        .ddr_req_valid (ddr_req_valid),
        .ddr_req_ready (ddr_req_ready),
        .ddr_req_we    (ddr_req_we),
        .ddr_req_addr  (ddr_req_addr),
        .ddr_req_wdata (ddr_req_wdata),
        .ddr_req_wstrb (ddr_req_wstrb),
        .ddr_rd_valid  (ddr_rd_valid),
        .ddr_rd_data   (ddr_rd_data)
    );

    quickddr3_sim #(.ADDR_W(23), .WORDS_128(1024), .RD_LATENCY(4)) u_mem (
        .clk        (ddr_clk),
        .rst_n      (~ddr_rst),
        .init_done  (ddr_init_done),
        .calib_err  (ddr_calib_err),
        .calib_info (ddr_calib_info),
        .req_valid  (ddr_req_valid),
        .req_ready  (ddr_req_ready),
        .req_we     (ddr_req_we),
        .req_addr   (ddr_req_addr),
        .req_wdata  (ddr_req_wdata),
        .req_wstrb  (ddr_req_wstrb),
        .rd_valid   (ddr_rd_valid),
        .rd_ready   (1'b1),
        .rd_data    (ddr_rd_data)
    );

    task cdc_write;
        input [22:0]  addr;
        input [127:0] data;
        input [15:0]  strb;
        begin
            while (!usr_req_ready) @(posedge usr_clk);
            @(negedge usr_clk);
            usr_req_valid = 1'b1;
            usr_req_we    = 1'b1;
            usr_req_addr  = addr;
            usr_req_wdata = data;
            usr_req_wstrb = strb;
            @(posedge usr_clk);
            @(negedge usr_clk);
            usr_req_valid = 1'b0;
        end
    endtask

    task cdc_read;
        input  [22:0]  addr;
        output [127:0] data;
        integer tmo;
        begin
            while (!usr_req_ready) @(posedge usr_clk);
            @(negedge usr_clk);
            usr_req_valid = 1'b1;
            usr_req_we    = 1'b0;
            usr_req_addr  = addr;
            usr_req_wdata = 128'd0;
            usr_req_wstrb = 16'd0;
            @(posedge usr_clk);
            @(negedge usr_clk);
            usr_req_valid = 1'b0;
            tmo = 0;
            while (!usr_rd_valid && tmo < 200) begin
                @(posedge usr_clk);
                tmo = tmo + 1;
            end
            if (!usr_rd_valid)
                $fatal(1, "FAIL: CDC read timeout @ addr %h", addr);
            data = usr_rd_data;
        end
    endtask

    reg [127:0] got;
    integer idx;

    initial begin
        #120;
        usr_rst_n = 1'b1;
        ddr_rst   = 1'b0;

        while (!usr_init_done) @(posedge usr_clk);
        if (usr_calib_err !== 1'b0)
            $fatal(1, "FAIL: unexpected calib_err");

        // 1. Full 128-bit write + readback
        cdc_write(23'h000123, 128'hDEADBEEF_CAFEBABE_11223344_55667788, 16'hFFFF);
        cdc_read(23'h000123, got);
        if (got !== 128'hDEADBEEF_CAFEBABE_11223344_55667788)
            $fatal(1, "FAIL: full write mismatch got=%h", got);

        // 2. Partial byte-strobe masked writes
        cdc_write(23'h000123, 128'hAABBCCDD_00000000_00000000_00000000, 16'hF000);
        cdc_write(23'h000123, 128'h00000000_00000000_99887766_00000000, 16'h00F0);
        cdc_read(23'h000123, got);
        if (got !== 128'hAABBCCDD_CAFEBABE_99887766_55667788)
            $fatal(1, "FAIL: masked write mismatch got=%h", got);

        // 3. Back-to-back multi-address sweep
        for (idx = 0; idx < 8; idx = idx + 1)
            cdc_write(idx[22:0], {4{32'hA5000000 + idx}}, 16'hFFFF);
        for (idx = 0; idx < 8; idx = idx + 1) begin
            cdc_read(idx[22:0], got);
            if (got !== {4{32'hA5000000 + idx}})
                $fatal(1, "FAIL: sweep idx=%0d got=%h", idx, got);
        end

        $display("PASS: tb_ddr3_toggle_cdc (18MHz <-> 74.25MHz async toggle bridge)");
        $finish;
    end
endmodule
