// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus M7 Unit Test — Clean-Room RM Nimbus IBM Mode Utility Board (PN 20162)
// Verifies:
//   1. CLOCK.SYS Utility Board presence probe (toggle $0030 bit 11)
//   2. Philips PCF8573 I2C RTC (0xD0 W / 0xD1 R): status=0x00, TIME_SET, write & read back, 1 Hz tick
//   3. SETPC3 I/O port trapping: 0-slip sync_nmi, even byte IN ($0060), 16-bit word OUT split ($03D4/$03D5),
//      $0021 odd PIC IMR trap (never $0020), and trap clear on $0030 write

`timescale 1ns / 1ps

module tb_nimbus_m7_unit;
    reg         clk = 0;
    reg         rst_n = 0;
    reg         util_en = 1;
    reg         io_rd = 0, io_wr = 0, io_word = 1;
    reg  [3:0]  io_addr = 0;
    reg  [15:0] io_wdata = 0;
    wire [15:0] io_rdata;
    reg         snoop_io_rd = 0, snoop_io_wr = 0, snoop_word = 0;
    reg  [15:0] snoop_addr = 0, snoop_wdata = 0;
    wire        trap_en_out, sync_nmi;
    reg         host_rtc_wr = 0, host_rtc_sel = 0;
    reg  [31:0] host_rtc_wdata = 0;
    wire [31:0] host_rtc_time_r, host_rtc_date_r;

    integer errs = 0;

    nimbus_ibm_util #(.SEC_CYCLES(1000)) u_dut (
        .clk             (clk),
        .rst_n           (rst_n),
        .util_en         (util_en),
        .io_rd           (io_rd),
        .io_wr           (io_wr),
        .io_word         (io_word),
        .io_addr         (io_addr),
        .io_wdata        (io_wdata),
        .io_rdata        (io_rdata),
        .snoop_io_rd     (snoop_io_rd),
        .snoop_io_wr     (snoop_io_wr),
        .snoop_word      (snoop_word),
        .snoop_addr      (snoop_addr),
        .snoop_wdata     (snoop_wdata),
        .trap_en_out     (trap_en_out),
        .sync_nmi        (sync_nmi),
        .host_rtc_wr     (host_rtc_wr),
        .host_rtc_sel    (host_rtc_sel),
        .host_rtc_wdata  (host_rtc_wdata),
        .host_rtc_time_r (host_rtc_time_r),
        .host_rtc_date_r (host_rtc_date_r)
    );

    always #5 clk = ~clk;

    task util_write(input [3:0] a, input [15:0] d);
        begin
            @(negedge clk);
            io_addr = a; io_wdata = d; io_word = 1; io_wr = 1;
            @(posedge clk);
            @(negedge clk);
            io_wr = 0;
            @(posedge clk); // Let 1-cycle edge-detector FSM settle (real CPU takes >=4 cycles between IN/OUT)
        end
    endtask

    task util_read(input [3:0] a, output [15:0] d);
        begin
            @(negedge clk);
            io_addr = a; io_rd = 1;
            #1; d = io_rdata;
            @(posedge clk);
            @(negedge clk);
            io_rd = 0;
        end
    endtask

    // Exact CLOCK.SYS I2C bit-bang helpers on $0034[15:13] / $0030[15]
    task i2c_start;
        begin
            util_write(4'h4, 16'hE000);
            util_write(4'h4, 16'h2000);
            util_write(4'h4, 16'h6000);
            util_write(4'h4, 16'h4000);
        end
    endtask

    task i2c_stop;
        begin
            util_write(4'h4, 16'h4000);
            util_write(4'h4, 16'h6000);
            util_write(4'h4, 16'hE000);
        end
    endtask

    task i2c_tx_byte(input [7:0] val, output ack_ok);
        integer i;
        reg [15:0] b, st;
        begin
            for (i = 7; i >= 0; i = i - 1) begin
                b = val[i] ? 16'h8000 : 16'h0000;
                util_write(4'h4, b | 16'h4000);
                util_write(4'h4, b | 16'h6000);
                util_write(4'h4, b | 16'h4000);
            end
            util_write(4'h4, 16'h0000);
            util_read(4'h0, st);
            ack_ok = (st[15] == 1'b0);
            util_write(4'h4, 16'h2000);
            util_write(4'h4, 16'h0000);
        end
    endtask

    task i2c_rx_byte(input send_ack, output [7:0] val);
        integer i;
        reg [15:0] st;
        begin
            val = 8'h00;
            for (i = 7; i >= 0; i = i - 1) begin
                util_write(4'h4, 16'h2000);
                util_read(4'h0, st);
                val[i] = st[15];
                util_write(4'h4, 16'h0000);
            end
            if (send_ack) begin
                util_write(4'h4, 16'h4000);
                util_write(4'h4, 16'h6000);
                util_write(4'h4, 16'h4000);
            end else begin
                util_write(4'h4, 16'hC000);
                util_write(4'h4, 16'hE000);
                util_write(4'h4, 16'hC000);
            end
        end
    endtask

    reg [15:0] v, v2;
    reg ack;
    reg [7:0] rb0, rb1, rb2, rb3, rb5;

    initial begin
        repeat (4) @(posedge clk);
        rst_n = 1;
        repeat (2) @(posedge clk);

        // 1. CLOCK.SYS Utility Board presence probe (toggle bit 11 of $0030)
        util_write(4'h0, 16'h2000);
        util_read(4'h0, v);
        if (v[11] !== 1'b0) begin $display("FAIL: probe clear bit11 got %h", v); errs = errs + 1; end
        util_write(4'h0, 16'h2800);
        util_read(4'h0, v);
        if (v[11] !== 1'b1) begin $display("FAIL: probe set bit11 got %h", v); errs = errs + 1; end

        // 2. SETPC3 probe: IN 0x60 while trap_en=1
        @(negedge clk);
        snoop_addr = 16'h0060; snoop_word = 0; snoop_io_rd = 1;
        #1;
        if (!sync_nmi) begin $display("FAIL: sync_nmi did not assert on IN 0x60"); errs = errs + 1; end
        @(posedge clk);
        @(negedge clk);
        snoop_io_rd = 0;
        util_read(4'h0, v);
        if (v[10:0] !== 11'h060 || v[14] !== 1'b0 || v[13] !== 1'b1 || v[12] !== 1'b0) begin
            $display("FAIL: Slot0 IN 0x60 mismatch: %h", v); errs = errs + 1;
        end

        // Verify $0020 does NOT trap, $0021 DOES trap
        util_write(4'h0, 16'h2800);
        @(negedge clk);
        snoop_addr = 16'h0020; snoop_word = 0; snoop_io_wr = 1; snoop_wdata = 16'h00FF;
        #1;
        if (sync_nmi) begin $display("FAIL: $0020 must NOT trap!"); errs = errs + 1; end
        @(posedge clk); @(negedge clk);
        snoop_addr = 16'h0021;
        #1;
        if (!sync_nmi) begin $display("FAIL: $0021 DID NOT trap!"); errs = errs + 1; end
        @(posedge clk); @(negedge clk); snoop_io_wr = 0;
        util_read(4'h0, v);
        if (v[10:0] !== 11'h021 || v[14] !== 1'b1 || v[13] !== 1'b0) begin
            $display("FAIL: Slot0 OUT 0x21 mismatch: %h", v); errs = errs + 1;
        end

        // 3. 16-bit Word OUT split on CGA $03D4 (e.g. OUT 0x3D4, 0x050E)
        util_write(4'h0, 16'h2800);
        @(negedge clk);
        snoop_addr = 16'h03D4; snoop_word = 1; snoop_io_wr = 1; snoop_wdata = 16'h050E;
        #1;
        if (!sync_nmi) begin $display("FAIL: word OUT 0x3D4 did not assert sync_nmi"); errs = errs + 1; end
        @(posedge clk); @(negedge clk); snoop_io_wr = 0;
        util_read(4'h0, v);
        util_read(4'h4, v2);
        if (v[10:0] !== 11'h3D4 || v[12] !== 1'b1 || v[14] !== 1'b1 || v2 !== 16'h050E) begin
            $display("FAIL: Slot0 word OUT 0x3D4 mismatch: s0=%h d0=%h", v, v2); errs = errs + 1;
        end
        util_read(4'h8, v);
        util_read(4'hC, v2);
        if (v[10:0] !== 11'h3D5 || v[14] !== 1'b1 || v2 !== 16'h050E) begin
            $display("FAIL: Slot1 word OUT 0x3D5 mismatch: s1=%h d1=%h", v, v2); errs = errs + 1;
        end

        // Disarm clears slot0_addr back to 0x030
        util_write(4'h0, 16'h2000);
        util_read(4'h0, v);
        if (v[10:0] !== 11'h030 || v[11] !== 1'b0) begin
            $display("FAIL: disarm reset mismatch: %h", v); errs = errs + 1;
        end

        // 4. Philips PCF8573 I2C RTC: status read (0x10 -> 0x00)
        i2c_start();
        i2c_tx_byte(8'hD0, ack); if (!ack) begin $display("FAIL: no ACK on 0xD0"); errs = errs + 1; end
        i2c_tx_byte(8'h10, ack); if (!ack) begin $display("FAIL: no ACK on 0x10"); errs = errs + 1; end
        i2c_start();
        i2c_tx_byte(8'hD1, ack); if (!ack) begin $display("FAIL: no ACK on 0xD1"); errs = errs + 1; end
        i2c_rx_byte(0, rb0);
        i2c_stop();
        if (rb0 !== 8'h00) begin $display("FAIL: PCF8573 status=%h expected 00", rb0); errs = errs + 1; end

        // Write time/date: ptr 0x00 -> 15:42, 25/12, ptr 0x05 -> 95 (1995)
        i2c_start();
        i2c_tx_byte(8'hD0, ack);
        i2c_tx_byte(8'h00, ack);
        i2c_tx_byte(8'h15, ack);
        i2c_tx_byte(8'h42, ack);
        i2c_tx_byte(8'h25, ack);
        i2c_tx_byte(8'h12, ack);
        i2c_stop();

        i2c_start();
        i2c_tx_byte(8'hD0, ack);
        i2c_tx_byte(8'h05, ack);
        i2c_tx_byte(8'd95, ack);
        i2c_stop();

        // Read back regs 0..3 and 5
        i2c_start();
        i2c_tx_byte(8'hD0, ack);
        i2c_tx_byte(8'h00, ack);
        i2c_start();
        i2c_tx_byte(8'hD1, ack);
        i2c_rx_byte(1, rb0);
        i2c_rx_byte(1, rb1);
        i2c_rx_byte(1, rb2);
        i2c_rx_byte(0, rb3);
        i2c_stop();

        i2c_start();
        i2c_tx_byte(8'hD0, ack);
        i2c_tx_byte(8'h05, ack);
        i2c_start();
        i2c_tx_byte(8'hD1, ack);
        i2c_rx_byte(0, rb5);
        i2c_stop();

        if (rb0 !== 8'h15 || rb1 !== 8'h42 || rb2 !== 8'h25 || rb3 !== 8'h12 || rb5 !== 8'd95) begin
            $display("FAIL: RTC readback %h %h %h %h %d", rb0, rb1, rb2, rb3, rb5);
            errs = errs + 1;
        end

        // Verify 1 Hz counter advances rtc_sec
        repeat (1100) @(posedge clk);
        if (host_rtc_time_r[21:16] == 6'd0) begin
            $display("FAIL: RTC seconds did not tick: %h", host_rtc_time_r);
            errs = errs + 1;
        end

        if (errs == 0)
            $display("PASS: tb_nimbus_m7_unit (PN 20162 Utility Board + PCF8573 RTC + 0-slip NMI trap)");
        else
            $display("FAIL: tb_nimbus_m7_unit (%0d errors)", errs);
        $finish;
    end
endmodule
