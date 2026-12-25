// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus — Quadrature Mouse & Dual 4-Way Digital Joysticks ($00A0-$00A5)
// Accepts relative (dx, dy, buttons) packets from Hazard3 (USB HID / DDC2 KVM)
// and paces authentic 2-bit Gray quadrature states + cascade IRQs 0x88-0x8B.

`timescale 1ns / 1ps

module nimbus_mouse_js (
    input  wire        clk,
    input  wire        rst_n,
    input  wire        mouse_irq_en,   // iou_reg092[3]

    // Nimbus CPU I/O interface ($00A0-$00A5)
    input  wire        io_rd,
    input  wire        io_wr,
    input  wire [2:0]  io_addr,        // cpu_addr[2:0]: 0=$A0, 2=$A2, 4=$A4
    input  wire [7:0]  io_wdata,
    output reg  [7:0]  io_rdata,

    // Cascade IRQ pulse -> nimbus_irq_ctrl
    output reg         mouse_irq_pulse,
    output reg  [7:0]  mouse_irq_vec,

    // Hazard3 Host Injection Port (USB HID Mouse/Gamepad or DDC2 KVM)
    input  wire        host_mouse_wr,
    input  wire signed [7:0] host_dx,
    input  wire signed [7:0] host_dy,
    input  wire [2:0]  host_buttons,   // [0]=Left, [1]=Right, [2]=Middle
    input  wire        host_js_wr,
    input  wire        host_js_port,
    input  wire [3:0]  host_js_dirs    // Active-low: [0]=Up, [1]=Down, [2]=Left, [3]=Right
);

    reg        js_sel;
    reg [3:0]  js_state [0:1];
    reg [2:0]  mouse_btn;
    reg [1:0]  qidx_x, qidx_y;
    reg        x_pol, y_pol;
    reg        last_x_ch, last_y_ch;
    reg signed [8:0] rem_x, rem_y;
    reg [9:0]  step_div;
    reg        alt_axis;

    function [1:0] gray2;
        input [1:0] idx;
        begin
            case (idx)
                2'd0: gray2 = 2'b00;
                2'd1: gray2 = 2'b01;
                2'd2: gray2 = 2'b11;
                2'd3: gray2 = 2'b10;
            endcase
        end
    endfunction

    wire [3:0] quad_bits = {gray2(qidx_x), gray2(qidx_y)};

    always @(*) begin
        if (io_addr[2])
            io_rdata = {2'b00, mouse_btn[0], mouse_btn[1], quad_bits};
        else
            io_rdata = {4'hF, js_state[js_sel]};
    end

    wire signed [9:0] nx_sum = $signed({rem_x[8], rem_x}) + $signed({{2{host_dx[7]}}, host_dx});
    wire signed [9:0] ny_sum = $signed({rem_y[8], rem_y}) + $signed({{2{host_dy[7]}}, host_dy});

    reg        want_inc, next_ch;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            js_sel          <= 1'b0;
            js_state[0]     <= 4'hF;
            js_state[1]     <= 4'hF;
            mouse_btn       <= 3'd0;
            qidx_x          <= 2'd0;
            qidx_y          <= 2'd0;
            x_pol           <= 1'b0;
            y_pol           <= 1'b0;
            last_x_ch       <= 1'b0;
            last_y_ch       <= 1'b0;
            rem_x           <= 9'sd0;
            rem_y           <= 9'sd0;
            step_div        <= 10'd0;
            alt_axis        <= 1'b0;
            mouse_irq_pulse <= 1'b0;
            mouse_irq_vec   <= 8'h88;
        end else begin
            mouse_irq_pulse <= 1'b0;
            step_div        <= step_div + 10'd1;

            if (host_js_wr)
                js_state[host_js_port] <= host_js_dirs;

            if (host_mouse_wr) begin
                mouse_btn <= host_buttons;
                if (mouse_irq_en) begin
                    if (nx_sum > 10'sd127)       rem_x <= 9'sd127;
                    else if (nx_sum < -10'sd128) rem_x <= -9'sd128;
                    else                         rem_x <= nx_sum[8:0];

                    if (ny_sum > 10'sd127)       rem_y <= 9'sd127;
                    else if (ny_sum < -10'sd128) rem_y <= -9'sd128;
                    else                         rem_y <= ny_sum[8:0];
                end
            end

            if (!mouse_irq_en) begin
                rem_x <= 9'sd0;
                rem_y <= 9'sd0;
            end else if (step_div == 10'd0 && (rem_x != 9'sd0 || rem_y != 9'sd0)) begin
                alt_axis <= ~alt_axis;
                if ((rem_x != 9'sd0) && (!alt_axis || rem_y == 9'sd0)) begin
                    want_inc = (rem_x > 9'sd0);
                    rem_x    <= want_inc ? (rem_x - 9'sd1) : (rem_x + 9'sd1);
                    qidx_x   <= want_inc ? (qidx_x + 2'd1) : (qidx_x - 2'd1);
                    next_ch  = (want_inc != x_pol) ? ~last_x_ch : last_x_ch;
                    last_x_ch       <= next_ch;
                    x_pol           <= ~x_pol;
                    mouse_irq_pulse <= 1'b1;
                    mouse_irq_vec   <= next_ch ? 8'h8A : 8'h8B;
                end else if (rem_y != 9'sd0) begin
                    // USB dy < 0 moves cursor up (increments Nimbus bottom-origin Y)
                    want_inc = (rem_y < 9'sd0);
                    rem_y    <= (rem_y > 9'sd0) ? (rem_y - 9'sd1) : (rem_y + 9'sd1);
                    qidx_y   <= want_inc ? (qidx_y + 2'd1) : (qidx_y - 2'd1);
                    next_ch  = (want_inc != y_pol) ? ~last_y_ch : last_y_ch;
                    last_y_ch       <= next_ch;
                    y_pol           <= ~y_pol;
                    mouse_irq_pulse <= 1'b1;
                    mouse_irq_vec   <= next_ch ? 8'h88 : 8'h89;
                end
            end

            if (io_wr) begin
                if (!io_addr[2]) begin
                    js_sel <= io_addr[1];
                end else begin
                    qidx_x    <= 2'd0;
                    qidx_y    <= 2'd0;
                    x_pol     <= 1'b0;
                    y_pol     <= 1'b0;
                    last_x_ch <= 1'b0;
                    last_y_ch <= 1'b0;
                    rem_x     <= 9'sd0;
                    rem_y     <= 9'sd0;
                end
            end
            if (io_rd || io_wdata[0]) begin end
        end
    end
endmodule
