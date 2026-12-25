// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus — 1.000 MHz User 6522 VIA ($0480-$049F -> 80186 INT3 vector 0x0F)

`timescale 1ns / 1ps

module nimbus_via6522 (
    input  wire       clk,       // 25.000 MHz
    input  wire       rst_n,

    // Nimbus CPU I/O interface ($0480-$049F, reg = addr[4:1])
    input  wire       io_rd,
    input  wire       io_wr,
    input  wire [3:0] io_reg,
    input  wire [7:0] io_wdata,
    output reg  [7:0] io_rdata,

    // External User Port pins (optional)
    input  wire [7:0] pa_in,
    output wire [7:0] pa_out,
    input  wire [7:0] pb_in,
    output wire [7:0] pb_out,

    output wire       via_irq
);

    reg [4:0]  div25;
    wire       tick_1mhz = (div25 == 5'd24);

    reg [7:0]  ora, orb, ddra, ddrb;
    reg [15:0] t1c, t1l, t2c;
    reg [7:0]  t2ll, sr, acr, pcr, ifr, ier;
    reg        t1_active, t2_active;

    assign pa_out  = (ora & ddra) | ~ddra;
    assign pb_out  = (orb & ddrb) | ~ddrb;
    assign via_irq = |(ifr[6:0] & ier[6:0]);

    always @(*) begin
        case (io_reg)
            4'h0: io_rdata = (orb & ddrb) | (pb_in & ~ddrb);
            4'h1, 4'hF: io_rdata = (ora & ddra) | (pa_in & ~ddra);
            4'h2: io_rdata = ddrb;
            4'h3: io_rdata = ddra;
            4'h4: io_rdata = t1c[7:0];
            4'h5: io_rdata = t1c[15:8];
            4'h6: io_rdata = t1l[7:0];
            4'h7: io_rdata = t1l[15:8];
            4'h8: io_rdata = t2c[7:0];
            4'h9: io_rdata = t2c[15:8];
            4'hA: io_rdata = sr;
            4'hB: io_rdata = acr;
            4'hC: io_rdata = pcr;
            4'hD: io_rdata = {via_irq, ifr[6:0]};
            4'hE: io_rdata = {1'b1, ier[6:0]};
            default: io_rdata = 8'hFF;
        endcase
    end

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            div25     <= 5'd0;
            ora       <= 8'h00; orb <= 8'h00; ddra <= 8'h00; ddrb <= 8'h00;
            t1c       <= 16'hFFFF; t1l <= 16'hFFFF;
            t2c       <= 16'hFFFF; t2ll <= 8'hFF;
            sr        <= 8'h00; acr <= 8'h00; pcr <= 8'h00;
            ifr       <= 8'h00; ier <= 8'h00;
            t1_active <= 1'b0;  t2_active <= 1'b0;
        end else begin
            div25 <= tick_1mhz ? 5'd0 : (div25 + 5'd1);

            if (tick_1mhz) begin
                if (t1c == 16'd0) begin
                    if (t1_active) begin
                        ifr[6] <= 1'b1;
                        if (acr[6]) t1c <= t1l;
                        else begin t1c <= 16'hFFFF; t1_active <= 1'b0; end
                    end else begin
                        t1c <= 16'hFFFF;
                    end
                end else begin
                    t1c <= t1c - 16'd1;
                end

                if (t2c == 16'd0) begin
                    if (t2_active) begin
                        ifr[5]    <= 1'b1;
                        t2_active <= 1'b0;
                    end
                    t2c <= 16'hFFFF;
                end else begin
                    t2c <= t2c - 16'd1;
                end
            end

            if (io_rd) begin
                case (io_reg)
                    4'h0: ifr[4:3] <= 2'b00;
                    4'h1: ifr[1:0] <= 2'b00;
                    4'h4: ifr[6]   <= 1'b0;
                    4'h8: ifr[5]   <= 1'b0;
                    4'hA: ifr[2]   <= 1'b0;
                    default: ;
                endcase
            end

            if (io_wr) begin
                case (io_reg)
                    4'h0: begin orb <= io_wdata; ifr[4:3] <= 2'b00; end
                    4'h1: begin ora <= io_wdata; ifr[1:0] <= 2'b00; end
                    4'h2: ddrb <= io_wdata;
                    4'h3: ddra <= io_wdata;
                    4'h4, 4'h6: t1l[7:0] <= io_wdata;
                    4'h5: begin
                        t1l[15:8] <= io_wdata;
                        t1c       <= {io_wdata, t1l[7:0]};
                        ifr[6]    <= 1'b0;
                        t1_active <= 1'b1;
                    end
                    4'h7: begin t1l[15:8] <= io_wdata; ifr[6] <= 1'b0; end
                    4'h8: t2ll <= io_wdata;
                    4'h9: begin
                        t2c       <= {io_wdata, t2ll};
                        ifr[5]    <= 1'b0;
                        t2_active <= 1'b1;
                    end
                    4'hA: begin sr <= io_wdata; ifr[2] <= 1'b0; end
                    4'hB: acr <= io_wdata;
                    4'hC: pcr <= io_wdata;
                    4'hD: ifr[6:0] <= ifr[6:0] & ~io_wdata[6:0];
                    4'hE: begin
                        if (io_wdata[7]) ier[6:0] <= ier[6:0] |  io_wdata[6:0];
                        else             ier[6:0] <= ier[6:0] & ~io_wdata[6:0];
                    end
                    4'hF: ora <= io_wdata;
                    default: ;
                endcase
            end
        end
    end
endmodule
