// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus Milestone 0 — Panologic G2 RevB / RevC Smoke Testbench

`timescale 1ns / 1ps

module tb_smoke_g2;
    reg  osc_clk = 1'b0;
    reg  button  = 1'b1; // G2 button is active-low
    wire eth_rst_n, led_green, led_blue, led_red;

    always #4 osc_clk = ~osc_clk; // 125 MHz

    smoke_g2_top #(
        .BLINK_BIT (6)
    ) dut (
        .osc_clk   (osc_clk),
        .button    (button),
        .eth_rst_n (eth_rst_n),
        .led_green (led_green),
        .led_blue  (led_blue),
        .led_red   (led_red)
    );

    integer cyc;
    reg saw_green_on  = 1'b0;
    reg saw_green_off = 1'b0;

    initial begin
        for (cyc = 0; cyc < 2000; cyc = cyc + 1) begin
            @(posedge osc_clk);
            if (eth_rst_n !== 1'b1) begin
                $display("FAIL: G2 eth_rst_n dropped low (must stay HIGH for Y13 CLK125)");
                $finish(1);
            end
            if (led_red === 1'b1) begin
                $display("FAIL: G2 smoke self-test asserted led_red (active-high)");
                $finish(1);
            end
            if (led_green === 1'b1) saw_green_on  = 1'b1;
            if (led_green === 1'b0) saw_green_off = 1'b1;
        end

        if (!saw_green_on || !saw_green_off) begin
            $display("FAIL: G2 green heartbeat did not toggle (on=%0d off=%0d)", saw_green_on, saw_green_off);
            $finish(1);
        end

        // Active-low button press should light active-high blue LED
        button = 1'b0;
        repeat (32) @(posedge osc_clk);
        if (led_blue !== 1'b1) begin
            $display("FAIL: G2 button press did not assert led_blue (got %b)", led_blue);
            $finish(1);
        end

        button = 1'b1;
        repeat (32) @(posedge osc_clk);
        if (led_blue !== 1'b0) begin
            $display("FAIL: G2 button release did not clear led_blue (got %b)", led_blue);
            $finish(1);
        end

        $display("PASS: PanoNimbus G2 RevB/RevC smoke test (XC6SLX150/100 eth_rst_n + BRAM + DSP + heartbeat + button)");
        $finish(0);
    end
endmodule
