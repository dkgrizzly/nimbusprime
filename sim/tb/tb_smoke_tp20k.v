// SPDX-License-Identifier: GPL-3.0-or-later
// NimbusPrime — Icarus Verilog Testbench for Tang Primer 20K Dock Smoke Top

`timescale 1ns / 1ps

module tb_smoke_tp20k;
    reg  clk_27 = 1'b0;
    reg  btn_n  = 1'b1;
    wire [5:0] led_n;
    wire uart_tx;
    reg  uart_rx = 1'b1;
    wire tmds_clk_p, tmds_clk_n;
    wire [2:0] tmds_d_p, tmds_d_n;
    wire hp_bck, hp_ws, hp_din, pa_en;
    wire phy_rst_n;

    always #18.5 clk_27 = ~clk_27;

    smoke_tp20k_top #(
        .VIDEO_MODE (0),
        .SIM_FAST   (1)
    ) dut (
        .clk_27     (clk_27),
        .btn_n      (btn_n),
        .led_n      (led_n),
        .uart_tx    (uart_tx),
        .uart_rx    (uart_rx),
        .tmds_clk_p (tmds_clk_p),
        .tmds_clk_n (tmds_clk_n),
        .tmds_d_p   (tmds_d_p),
        .tmds_d_n   (tmds_d_n),
        .hp_bck     (hp_bck),
        .hp_ws      (hp_ws),
        .hp_din     (hp_din),
        .pa_en      (pa_en),
        .phy_rst_n  (phy_rst_n)
    );

    integer uart_edges = 0;
    integer tmds_edges = 0;
    integer led_changes = 0;
    reg prev_uart = 1'b1;
    reg prev_tmds = 1'b0;
    reg [5:0] prev_led = 6'h3F;

    always @(posedge dut.clk_25) begin
        if (uart_tx !== prev_uart) begin
            uart_edges = uart_edges + 1;
            prev_uart = uart_tx;
        end
        if (led_n !== prev_led) begin
            led_changes = led_changes + 1;
            prev_led = led_n;
        end
    end

    always @(posedge dut.pix_clk) begin
        if (tmds_d_p[0] !== prev_tmds) begin
            tmds_edges = tmds_edges + 1;
            prev_tmds = tmds_d_p[0];
        end
    end

    initial begin
        #150000;
        if (!dut.rst_soc_n || !dut.rst_pix_n || !phy_rst_n) begin
            $display("FAIL: Reset did not release (rst_soc_n=%b rst_pix_n=%b phy_rst_n=%b)",
                     dut.rst_soc_n, dut.rst_pix_n, phy_rst_n);
            $finish(1);
        end
        if (uart_edges < 10) begin
            $display("FAIL: UART TX had too few transitions (%0d)", uart_edges);
            $finish(1);
        end
        if (tmds_edges < 10) begin
            $display("FAIL: TMDS data channel 0 had too few transitions (%0d)", tmds_edges);
            $finish(1);
        end
        if (led_changes < 2) begin
            $display("FAIL: LED heartbeat did not toggle (%0d)", led_changes);
            $finish(1);
        end
        if (pa_en !== 1'b0 || hp_bck !== 1'b0 || hp_ws !== 1'b0 || hp_din !== 1'b0) begin
            $display("FAIL: Audio idle outputs not zero");
            $finish(1);
        end
        $display("PASS: tb_smoke_tp20k (uart_edges=%0d, tmds_edges=%0d, led_changes=%0d)",
                 uart_edges, tmds_edges, led_changes);
        $finish(0);
    end
endmodule
