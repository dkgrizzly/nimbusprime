// SPDX-License-Identifier: GPL-3.0-or-later
// NimbusPrime — Milestone 2 Testbench for ddr3_arbiter + icache_xip + quickddr3_sim

`timescale 1ns / 1ps

module tb_ddr3_arbiter;
    reg clk = 1'b0;
    reg rst_n = 1'b0;
    always #20 clk = ~clk;

    // icache_xip AHB interface
    reg         ic_hsel = 1'b0;
    reg  [1:0]  ic_htrans = 2'd0;
    reg  [31:0] ic_haddr = 32'd0;
    wire [31:0] ic_hrdata;
    wire        ic_hready, ic_hresp;
    reg         ic_flush = 1'b0;

    wire        ic_req, ic_we_u, ic_burst_u, ic_rvalid, ic_ready;
    wire [26:2] ic_addr;
    wire [31:0] ic_wdata_u, ic_rdata;
    wire [3:0]  ic_wstrb_u;

    // Nimbus port
    reg         nmb_req = 1'b0, nmb_we = 1'b0;
    reg  [18:0] nmb_dword_addr = 19'd0;
    reg  [31:0] nmb_wdata = 32'd0;
    reg  [3:0]  nmb_wstrb = 4'd0;
    wire [31:0] nmb_rdata;
    wire        nmb_done;

    // CPU AHB port
    reg         cpu_hsel = 1'b0, cpu_hwrite = 1'b0;
    reg  [1:0]  cpu_htrans = 2'd0;
    reg  [2:0]  cpu_hsize = 3'd2;
    reg  [31:0] cpu_haddr = 32'd0, cpu_hwdata = 32'd0;
    wire [31:0] cpu_hrdata;
    wire        cpu_hready, cpu_hresp;

    // QuickDDR3 interface
    wire        ddr_init_done, ddr_calib_err, ddr_req_valid, ddr_req_ready, ddr_req_we;
    wire [31:0] ddr_calib_info;
    wire [22:0] ddr_req_addr;
    wire [127:0] ddr_req_wdata, ddr_rd_data;
    wire [15:0] ddr_req_wstrb;
    wire        ddr_rd_valid, ddr_rd_ready;

    icache_xip #(.MEM_ADDR_W(27)) u_icache (
        .clk(clk), .rst_n(rst_n),
        .hsel(ic_hsel), .htrans(ic_htrans), .haddr(ic_haddr), .hready_in(ic_hready),
        .hrdata(ic_hrdata), .hreadyout(ic_hready), .hresp(ic_hresp),
        .flush(ic_flush),
        .mem_req(ic_req), .mem_we(ic_we_u), .mem_burst(ic_burst_u),
        .mem_addr(ic_addr), .mem_wdata(ic_wdata_u), .mem_wstrb(ic_wstrb_u),
        .mem_rdata(ic_rdata), .mem_rvalid(ic_rvalid), .mem_ready(ic_ready)
    );

    ddr3_arbiter #(.MEM_ADDR_W(27)) u_arb (
        .clk(clk), .rst_n(rst_n),
        .ic_req(ic_req), .ic_addr(ic_addr), .ic_rdata(ic_rdata), .ic_rvalid(ic_rvalid), .ic_ready(ic_ready),
        .nmb_req(nmb_req), .nmb_we(nmb_we), .nmb_dword_addr(nmb_dword_addr),
        .nmb_wdata(nmb_wdata), .nmb_wstrb(nmb_wstrb), .nmb_rdata(nmb_rdata), .nmb_done(nmb_done),
        .cpu_hsel(cpu_hsel), .cpu_htrans(cpu_htrans), .cpu_hwrite(cpu_hwrite), .cpu_hsize(cpu_hsize),
        .cpu_haddr(cpu_haddr), .cpu_hwdata(cpu_hwdata), .cpu_hready_in(cpu_hready),
        .cpu_hrdata(cpu_hrdata), .cpu_hreadyout(cpu_hready), .cpu_hresp(cpu_hresp),
        .ddr_init_done(ddr_init_done),
        .ddr_req_valid(ddr_req_valid), .ddr_req_ready(ddr_req_ready),
        .ddr_req_we(ddr_req_we), .ddr_req_addr(ddr_req_addr),
        .ddr_req_wdata(ddr_req_wdata), .ddr_req_wstrb(ddr_req_wstrb),
        .ddr_rd_valid(ddr_rd_valid), .ddr_rd_ready(ddr_rd_ready), .ddr_rd_data(ddr_rd_data)
    );

    quickddr3_sim #(.ADDR_W(23), .WORDS_128(65536), .RD_LATENCY(4)) u_ddr (
        .clk(clk), .rst_n(rst_n),
        .init_done(ddr_init_done), .calib_err(ddr_calib_err), .calib_info(ddr_calib_info),
        .req_valid(ddr_req_valid), .req_ready(ddr_req_ready),
        .req_we(ddr_req_we), .req_addr(ddr_req_addr),
        .req_wdata(ddr_req_wdata), .req_wstrb(ddr_req_wstrb),
        .rd_valid(ddr_rd_valid), .rd_ready(ddr_rd_ready), .rd_data(ddr_rd_data)
    );

    task cpu_write;
        input [31:0] addr;
        input [2:0]  sz;
        input [31:0] data;
        begin
            @(posedge clk);
            while (!cpu_hready) @(posedge clk);
            cpu_hsel   <= 1'b1;
            cpu_htrans <= 2'b10;
            cpu_hwrite <= 1'b1;
            cpu_hsize  <= sz;
            cpu_haddr  <= addr;
            @(posedge clk);
            cpu_hsel   <= 1'b0;
            cpu_htrans <= 2'b00;
            cpu_hwdata <= data;
            @(posedge clk);
            while (!cpu_hready) @(posedge clk);
        end
    endtask

    task cpu_read;
        input  [31:0] addr;
        output [31:0] data;
        begin
            @(posedge clk);
            while (!cpu_hready) @(posedge clk);
            cpu_hsel   <= 1'b1;
            cpu_htrans <= 2'b10;
            cpu_hwrite <= 1'b0;
            cpu_hsize  <= 3'd2;
            cpu_haddr  <= addr;
            @(posedge clk);
            cpu_hsel   <= 1'b0;
            cpu_htrans <= 2'b00;
            @(posedge clk);
            while (!cpu_hready) @(posedge clk);
            data = cpu_hrdata;
        end
    endtask

    task ic_read;
        input  [31:0] addr;
        output [31:0] data;
        begin
            @(posedge clk);
            while (!ic_hready) @(posedge clk);
            ic_hsel   <= 1'b1;
            ic_htrans <= 2'b10;
            ic_haddr  <= addr;
            @(posedge clk);
            ic_hsel   <= 1'b0;
            ic_htrans <= 2'b00;
            @(posedge clk);
            while (!ic_hready) @(posedge clk);
            data = ic_hrdata;
        end
    endtask

    reg [31:0] got;
    reg [31:0] got_ic, got_nmb, got_cpu;
    reg        got_ic_done, got_nmb_done, got_cpu_done;
    integer k;

    initial begin
        rst_n = 1'b0;
        repeat (5) @(posedge clk);
        rst_n = 1'b1;
        while (!ddr_init_done) @(posedge clk);

        // 1. CPU 32-bit, 16-bit, 8-bit writes & readbacks across all 4 lanes of 0x8019_0000
        cpu_write(32'h8019_0000, 3'd2, 32'h1122_3344);
        cpu_write(32'h8019_0004, 3'd2, 32'h5566_7788);
        cpu_write(32'h8019_0008, 3'd1, 32'hAABB_CCDD); // lower halfword -> 0000_CCDD
        cpu_write(32'h8019_000A, 3'd1, 32'h9988_0000); // upper halfword -> 9988_CCDD
        cpu_write(32'h8019_000C, 3'd0, 32'h0000_00EF);
        cpu_write(32'h8019_000F, 3'd0, 32'hBE00_0000);

        cpu_read(32'h8019_0000, got);
        if (got !== 32'h1122_3344) begin $display("FAIL lane0: %h", got); $fatal(1, "tb_ddr3_arbiter failed"); end
        cpu_read(32'h8019_0004, got);
        if (got !== 32'h5566_7788) begin $display("FAIL lane1: %h", got); $fatal(1, "tb_ddr3_arbiter failed"); end
        cpu_read(32'h8019_0008, got);
        if (got !== 32'h9988_CCDD) begin $display("FAIL lane2: %h", got); $fatal(1, "tb_ddr3_arbiter failed"); end
        cpu_read(32'h8019_000C, got);
        if (got !== 32'hBE00_00EF) begin $display("FAIL lane3: %h", got); $fatal(1, "tb_ddr3_arbiter failed"); end

        // 2. icache_xip CWF wrap fetch starting at offset 2 (0x8019_0008), then hits at 0x0C, 0x00, 0x04
        ic_read(32'h8019_0008, got);
        if (got !== 32'h9988_CCDD) begin $display("FAIL icache miss CWF: %h", got); $fatal(1, "tb_ddr3_arbiter failed"); end
        ic_read(32'h8019_000C, got);
        if (got !== 32'hBE00_00EF) begin $display("FAIL icache hit3: %h", got); $fatal(1, "tb_ddr3_arbiter failed"); end
        ic_read(32'h8019_0000, got);
        if (got !== 32'h1122_3344) begin $display("FAIL icache hit0: %h", got); $fatal(1, "tb_ddr3_arbiter failed"); end
        ic_read(32'h8019_0004, got);
        if (got !== 32'h5566_7788) begin $display("FAIL icache hit1: %h", got); $fatal(1, "tb_ddr3_arbiter failed"); end

        // 3. Nimbus Port 1 write & readback (0x0001_2340 and BIOS ROM 0x180000)
        @(posedge clk);
        nmb_req <= 1'b1; nmb_we <= 1'b1; nmb_dword_addr <= 19'h048D0;
        nmb_wdata <= 32'hCAFE_BABE; nmb_wstrb <= 4'hF;
        @(posedge clk);
        nmb_req <= 1'b0;
        while (!nmb_done) @(posedge clk);

        @(posedge clk);
        nmb_req <= 1'b1; nmb_we <= 1'b0; nmb_dword_addr <= 19'h048D0;
        @(posedge clk);
        nmb_req <= 1'b0;
        while (!nmb_done) @(posedge clk);
        if (nmb_rdata !== 32'hCAFE_BABE) begin $display("FAIL nmb rd: %h", nmb_rdata); $fatal(1, "tb_ddr3_arbiter failed"); end

        // 4. Simultaneous Port 0 (icache miss) + Port 1 (Nimbus) + Port 2 (CPU) contention
        cpu_write(32'h8019_0010, 3'd2, 32'hDEAD_BEEF);
        cpu_write(32'h8019_0020, 3'd2, 32'h1357_2468);
        @(posedge clk);
        while (!ic_hready || !cpu_hready) @(posedge clk);
        ic_hsel <= 1'b1; ic_htrans <= 2'b10; ic_haddr <= 32'h8019_0010;
        nmb_req <= 1'b1; nmb_we <= 1'b0; nmb_dword_addr <= 19'h048D0;
        cpu_hsel <= 1'b1; cpu_htrans <= 2'b10; cpu_hwrite <= 1'b0; cpu_haddr <= 32'h8019_0020;
        @(posedge clk);
        ic_hsel <= 1'b0; ic_htrans <= 2'b00;
        nmb_req <= 1'b0;
        cpu_hsel <= 1'b0; cpu_htrans <= 2'b00;

        got_ic_done  = 1'b0;
        got_nmb_done = 1'b0;
        got_cpu_done = 1'b0;
        for (k = 0; k < 60; k = k + 1) begin
            @(posedge clk);
            if (!got_ic_done && ic_hready) begin
                got_ic      = ic_hrdata;
                got_ic_done = 1'b1;
            end
            if (!got_nmb_done && nmb_done) begin
                got_nmb      = nmb_rdata;
                got_nmb_done = 1'b1;
            end
            if (!got_cpu_done && cpu_hready) begin
                got_cpu      = cpu_hrdata;
                got_cpu_done = 1'b1;
            end
        end
        if (!got_ic_done || !got_nmb_done || !got_cpu_done ||
            got_ic !== 32'hDEAD_BEEF || got_nmb !== 32'hCAFE_BABE || got_cpu !== 32'h1357_2468) begin
            $display("FAIL contention: done=%b%b%b ic=%h nmb=%h cpu=%h",
                     got_ic_done, got_nmb_done, got_cpu_done, got_ic, got_nmb, got_cpu);
            $fatal(1, "tb_ddr3_arbiter contention failed");
        end

        $display("PASS: tb_ddr3_arbiter (CPU AHB + icache_xip CWF + Nimbus Port + 3-port contention)");
        $finish(0);
    end
endmodule
