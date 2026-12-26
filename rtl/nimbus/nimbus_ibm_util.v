// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus — Clean-Room RM Nimbus PC-186 IBM Mode Utility Board (PN 20162)
// Implements:
//   - I/O ports $0030-$003F: trap control/status, 2-slot trapped bus capture, word-OUT splitting
//   - Combinational 0-slip synchronous NMI generation for trapped IBM-PC I/O ranges
//   - Philips PCF8573 I2C slave RTC (0xD0 W / 0xD1 R) on $0034 bits [15:13] / $0030 bit [15]
//   - Hazard3 host RTC read/write interface

`timescale 1ns / 1ps

module nimbus_ibm_util #(
    parameter integer SEC_CYCLES = 25000000 // 1 Hz @ 25.000 MHz clk_cpu
) (
    input  wire        clk,
    input  wire        rst_n,
    input  wire        util_en,         // 1 = Utility Board fitted/enabled

    // Utility Board register interface ($0030-$003F)
    input  wire        io_rd,
    input  wire        io_wr,
    input  wire        io_word,
    input  wire [3:0]  io_addr,         // cpu_addr[3:0]
    input  wire [15:0] io_wdata,
    output reg  [15:0] io_rdata,

    // Snoop bus for IBM-PC I/O port trapping
    input  wire        snoop_io_rd,
    input  wire        snoop_io_wr,
    input  wire        snoop_word,
    input  wire [15:0] snoop_addr,
    input  wire [15:0] snoop_wdata,

    // 0-slip synchronous NMI output to Next186_CPU + active trap flag
    output wire        trap_en_out,
    output wire        sync_nmi,

    // Hazard3 host RTC read/write interface
    input  wire        host_rtc_wr,
    input  wire        host_rtc_sel,    // 0 = TIME, 1 = DATE
    input  wire [31:0] host_rtc_wdata,
    output wire [31:0] host_rtc_time_r,
    output wire [31:0] host_rtc_date_r
);

    // -------------------------------------------------------------------------
    // Trap Control & 2-Slot Captured Cycle Registers
    // -------------------------------------------------------------------------
    reg        trap_en;
    reg        slot0_valid;
    reg [10:0] slot0_addr;
    reg        slot0_is_wr;
    reg        slot0_bhe_n;
    reg        slot0_has_second;
    reg [15:0] slot0_wdata;

    reg [10:0] slot1_addr;
    reg        slot1_is_wr;
    reg        slot1_bhe_n;
    reg [15:0] slot1_wdata;

    // -------------------------------------------------------------------------
    // Philips PCF8573 I2C Master Bit-Bang Lines ($0034[15:13] / $0030[15])
    // -------------------------------------------------------------------------
    reg        i2c_sda_out;
    reg        i2c_sda_oe;
    reg        i2c_scl;
    reg        slave_sda_low;

    wire host_sda   = i2c_sda_oe ? i2c_sda_out : 1'b1;
    wire i2c_sda_in = host_sda && !slave_sda_low;

    // -------------------------------------------------------------------------
    // IBM-PC Trapped I/O Address Decode
    //   $0021 (odd PIC IMR only — never $0020)
    //   $0040-$0043 (PIT), $0060-$0063 (PPI)
    //   $0378-$037F (LPT1), $03B4-$03BA (MDA), $03D4-$03DA (CGA), $03F8-$03FF (COM1)
    // -------------------------------------------------------------------------
    wire trap_port_hit =
        (snoop_addr == 16'h0021) ||
        (snoop_addr >= 16'h0040 && snoop_addr <= 16'h0043) ||
        (snoop_addr >= 16'h0060 && snoop_addr <= 16'h0063) ||
        (snoop_addr >= 16'h0378 && snoop_addr <= 16'h037F) ||
        (snoop_addr >= 16'h03B4 && snoop_addr <= 16'h03BA) ||
        (snoop_addr >= 16'h03D4 && snoop_addr <= 16'h03DA) ||
        (snoop_addr >= 16'h03F8 && snoop_addr <= 16'h03FF);

    assign trap_en_out = util_en && trap_en;
    assign sync_nmi    = util_en && trap_en && trap_port_hit && (snoop_io_rd || snoop_io_wr);

    wire [15:0] snoop_wdata_bus = snoop_word
                                  ? snoop_wdata
                                  : (snoop_addr[0] ? {snoop_wdata[7:0], 8'h00} : {8'h00, snoop_wdata[7:0]});
    wire snoop_bhe_n = !(snoop_word || snoop_addr[0]);

    // -------------------------------------------------------------------------
    // Register Read Mux ($0030/$0034/$0038/$003C)
    // -------------------------------------------------------------------------
    always @(*) begin
        if (!util_en) begin
            io_rdata = 16'hFFFF;
        end else begin
            case (io_addr[3:2])
                2'b00:   io_rdata = {i2c_sda_in, slot0_is_wr, slot0_bhe_n, slot0_has_second, trap_en, slot0_addr};
                2'b01:   io_rdata = slot0_wdata;
                2'b10:   io_rdata = {1'b1, slot1_is_wr, slot1_bhe_n, 1'b0, trap_en, slot1_addr};
                default: io_rdata = slot1_wdata;
            endcase
        end
    end

    // -------------------------------------------------------------------------
    // PCF8573 Real-Time Clock Registers & BCD Helpers
    //   reg 0: hours (BCD 00..23)   reg 1: minutes (BCD 00..59)
    //   reg 2: days  (BCD 01..31)   reg 3: months  (BCD 01..12)
    //   reg 5: year - 1900 (binary) reg 7: last month (BCD 01..12)
    // -------------------------------------------------------------------------
    reg [7:0]  rtc_reg [0:7];
    reg        rtc_pf;
    reg [5:0]  rtc_sec;
    reg [24:0] sec_cnt;

    assign host_rtc_time_r = {7'd0, rtc_pf, 2'd0, rtc_sec, rtc_reg[1], rtc_reg[0]};
    assign host_rtc_date_r = {rtc_reg[7], rtc_reg[5], rtc_reg[3], rtc_reg[2]};

    function [7:0] bcd_inc;
        input [7:0] v;
        begin
            if (v[3:0] == 4'd9)
                bcd_inc = {v[7:4] + 4'd1, 4'd0};
            else
                bcd_inc = {v[7:4], v[3:0] + 4'd1};
        end
    endfunction

    function [7:0] days_in_month_bcd;
        input [7:0] m_bcd;
        input [7:0] yr_bin;
        begin
            case (m_bcd)
                8'h02:   days_in_month_bcd = (yr_bin[1:0] == 2'b00) ? 8'h29 : 8'h28;
                8'h04, 8'h06, 8'h09, 8'h11: days_in_month_bcd = 8'h30;
                default: days_in_month_bcd = 8'h31;
            endcase
        end
    endfunction

    // I2C Slave FSM
    localparam [2:0]
        I2C_IDLE     = 3'd0,
        I2C_ADDR     = 3'd1,
        I2C_ADDR_ACK = 3'd2,
        I2C_RX_DATA  = 3'd3,
        I2C_RX_ACK   = 3'd4,
        I2C_TX_DATA  = 3'd5,
        I2C_TX_ACK   = 3'd6;

    reg [2:0] i2c_st;
    reg [2:0] i2c_bit;
    reg [3:0] i2c_rx_cnt;
    reg [7:0] i2c_sh;
    reg [2:0] rtc_ptr;
    reg       rtc_stat_mode;
    reg       rtc_first_wr;
    reg       i2c_rd_dir;
    reg       prev_scl;
    reg       prev_sda;

    wire scl_rise   = (!prev_scl && i2c_scl);
    wire scl_fall   = (prev_scl && !i2c_scl);
    wire i2c_start  = (prev_scl && i2c_scl && prev_sda && !host_sda);
    wire i2c_stop   = (prev_scl && i2c_scl && !prev_sda && host_sda);

    integer ri;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            trap_en          <= 1'b0;
            slot0_valid      <= 1'b0;
            slot0_addr       <= 11'h030;
            slot0_is_wr      <= 1'b0;
            slot0_bhe_n      <= 1'b0;
            slot0_has_second <= 1'b0;
            slot0_wdata      <= 16'd0;
            slot1_addr       <= 11'h030;
            slot1_is_wr      <= 1'b0;
            slot1_bhe_n      <= 1'b0;
            slot1_wdata      <= 16'd0;

            i2c_sda_out      <= 1'b1;
            i2c_sda_oe       <= 1'b1;
            i2c_scl          <= 1'b1;
            slave_sda_low    <= 1'b0;
            prev_scl         <= 1'b1;
            prev_sda         <= 1'b1;

            i2c_st           <= I2C_IDLE;
            i2c_bit          <= 3'd0;
            i2c_rx_cnt       <= 4'd0;
            i2c_sh           <= 8'd0;
            rtc_ptr          <= 3'd0;
            rtc_stat_mode    <= 1'b0;
            rtc_first_wr     <= 1'b1;
            i2c_rd_dir       <= 1'b0;

            for (ri = 0; ri < 8; ri = ri + 1)
                rtc_reg[ri] <= 8'h00;
            rtc_reg[0]       <= 8'h12; // 12:00:00
            rtc_reg[1]       <= 8'h00;
            rtc_reg[2]       <= 8'h14; // 14 March 1989
            rtc_reg[3]       <= 8'h03;
            rtc_reg[5]       <= 8'd89;
            rtc_reg[7]       <= 8'h03;
            rtc_pf           <= 1'b0;  // Battery OK
            rtc_sec          <= 6'd0;
            sec_cnt          <= 25'd0;
        end else begin
            // 1 Hz RTC counter
            if (sec_cnt + 25'd1 >= SEC_CYCLES[24:0]) begin
                sec_cnt <= 25'd0;
                if (rtc_sec == 6'd59) begin
                    rtc_sec <= 6'd0;
                    if (rtc_reg[1] == 8'h59) begin
                        rtc_reg[1] <= 8'h00;
                        if (rtc_reg[0] == 8'h23) begin
                            rtc_reg[0] <= 8'h00;
                            if (rtc_reg[2] >= days_in_month_bcd(rtc_reg[3], rtc_reg[5])) begin
                                rtc_reg[2] <= 8'h01;
                                if (rtc_reg[3] == 8'h12) begin
                                    rtc_reg[3] <= 8'h01;
                                    rtc_reg[5] <= rtc_reg[5] + 8'd1;
                                end else begin
                                    rtc_reg[3] <= bcd_inc(rtc_reg[3]);
                                end
                            end else begin
                                rtc_reg[2] <= bcd_inc(rtc_reg[2]);
                            end
                        end else begin
                            rtc_reg[0] <= bcd_inc(rtc_reg[0]);
                        end
                    end else begin
                        rtc_reg[1] <= bcd_inc(rtc_reg[1]);
                    end
                end else begin
                    rtc_sec <= rtc_sec + 6'd1;
                end
            end else begin
                sec_cnt <= sec_cnt + 25'd1;
            end

            // Host RTC register writes (Hazard3)
            if (host_rtc_wr) begin
                if (!host_rtc_sel) begin
                    rtc_reg[0] <= host_rtc_wdata[7:0];
                    rtc_reg[1] <= host_rtc_wdata[15:8];
                    rtc_sec    <= host_rtc_wdata[21:16];
                    rtc_pf     <= host_rtc_wdata[24];
                end else begin
                    rtc_reg[2] <= host_rtc_wdata[7:0];
                    rtc_reg[3] <= host_rtc_wdata[15:8];
                    rtc_reg[5] <= host_rtc_wdata[23:16];
                    rtc_reg[7] <= host_rtc_wdata[31:24];
                end
            end

            // Utility Board register writes ($0030 / $0034)
            if (util_en && io_wr) begin
                if (io_addr[3:2] == 2'b00) begin
                    // Write $0030: update trap enable & clear latched trap state
                    trap_en          <= io_word ? io_wdata[11] : 1'b0;
                    slot0_valid      <= 1'b0;
                    slot0_addr       <= 11'h030;
                    slot0_is_wr      <= 1'b0;
                    slot0_bhe_n      <= 1'b0;
                    slot0_has_second <= 1'b0;
                end else if (io_addr[3:2] == 2'b01) begin
                    // Write $0034: I2C bit-bang lines
                    i2c_sda_out <= io_wdata[15];
                    i2c_sda_oe  <= io_wdata[14];
                    i2c_scl     <= io_wdata[13];
                end
            end

            // IBM-PC I/O Port Trap Capture (Slot 0 + Slot 1 / word-OUT split)
            if (sync_nmi) begin
                if (!slot0_valid) begin
                    slot0_valid <= 1'b1;
                    slot0_addr  <= snoop_addr[10:0];
                    slot0_is_wr <= snoop_io_wr;
                    slot0_bhe_n <= snoop_bhe_n;
                    slot0_wdata <= snoop_wdata_bus;
                    if (snoop_io_wr && snoop_word && !snoop_addr[0]) begin
                        slot0_has_second <= 1'b1;
                        slot1_addr       <= snoop_addr[10:0] + 11'd1;
                        slot1_is_wr      <= 1'b1;
                        slot1_bhe_n      <= 1'b0;
                        slot1_wdata      <= snoop_wdata_bus;
                    end else begin
                        slot0_has_second <= 1'b0;
                    end
                end else begin
                    slot0_has_second <= 1'b1;
                    slot1_addr       <= snoop_addr[10:0];
                    slot1_is_wr      <= snoop_io_wr;
                    slot1_bhe_n      <= snoop_bhe_n;
                    slot1_wdata      <= snoop_wdata_bus;
                end
            end

            // PCF8573 I2C Slave FSM
            prev_scl <= i2c_scl;
            prev_sda <= host_sda;

            if (i2c_start) begin
                i2c_st        <= I2C_ADDR;
                i2c_bit       <= 3'd7;
                i2c_rx_cnt    <= 4'd0;
                slave_sda_low <= 1'b0;
            end else if (i2c_stop) begin
                i2c_st        <= I2C_IDLE;
                slave_sda_low <= 1'b0;
            end else begin
                case (i2c_st)
                    I2C_ADDR: begin
                        if (scl_rise) begin
                            i2c_sh[3'd7 - i2c_rx_cnt[2:0]] <= host_sda;
                            if (i2c_rx_cnt == 4'd7)
                                i2c_rd_dir <= host_sda;
                            i2c_rx_cnt <= i2c_rx_cnt + 4'd1;
                        end
                        if (scl_fall && i2c_rx_cnt == 4'd8) begin
                            if (i2c_sh[7:1] == 7'b1101_000) begin
                                slave_sda_low <= 1'b1; // ACK 0xD0 / 0xD1
                                i2c_st        <= I2C_ADDR_ACK;
                            end else begin
                                slave_sda_low <= 1'b0;
                                i2c_st        <= I2C_IDLE;
                            end
                        end
                    end

                    I2C_ADDR_ACK: begin
                        if (scl_fall) begin
                            if (i2c_rd_dir) begin
                                i2c_sh        <= rtc_stat_mode ? {7'd0, rtc_pf} : rtc_reg[rtc_ptr];
                                slave_sda_low <= !(rtc_stat_mode ? 1'b0 : rtc_reg[rtc_ptr][7]);
                                i2c_bit       <= 3'd7;
                                i2c_st        <= I2C_TX_DATA;
                            end else begin
                                slave_sda_low <= 1'b0;
                                rtc_first_wr  <= 1'b1;
                                i2c_rx_cnt    <= 4'd0;
                                i2c_st        <= I2C_RX_DATA;
                            end
                        end
                    end

                    I2C_RX_DATA: begin
                        if (scl_rise) begin
                            i2c_sh[3'd7 - i2c_rx_cnt[2:0]] <= host_sda;
                            i2c_rx_cnt <= i2c_rx_cnt + 4'd1;
                        end
                        if (scl_fall && i2c_rx_cnt == 4'd8) begin
                            slave_sda_low <= 1'b1; // ACK byte
                            if (rtc_first_wr) begin
                                rtc_first_wr <= 1'b0;
                                if (i2c_sh == 8'h10) begin
                                    rtc_stat_mode <= 1'b1;
                                end else if (i2c_sh == 8'h20) begin
                                    rtc_pf        <= 1'b0;
                                    rtc_sec       <= 6'd0;
                                    sec_cnt       <= 25'd0;
                                    rtc_stat_mode <= 1'b0;
                                end else begin
                                    rtc_ptr       <= i2c_sh[2:0];
                                    rtc_stat_mode <= 1'b0;
                                end
                            end else begin
                                rtc_reg[rtc_ptr] <= i2c_sh;
                                rtc_ptr          <= rtc_ptr + 3'd1;
                            end
                            i2c_st <= I2C_RX_ACK;
                        end
                    end

                    I2C_RX_ACK: begin
                        if (scl_fall) begin
                            slave_sda_low <= 1'b0;
                            i2c_rx_cnt    <= 4'd0;
                            i2c_st        <= I2C_RX_DATA;
                        end
                    end

                    I2C_TX_DATA: begin
                        if (scl_fall) begin
                            if (i2c_bit == 3'd0) begin
                                slave_sda_low <= 1'b0; // Release SDA for master ACK/NACK
                                i2c_st        <= I2C_TX_ACK;
                            end else begin
                                i2c_bit       <= i2c_bit - 3'd1;
                                slave_sda_low <= ~i2c_sh[i2c_bit - 3'd1];
                            end
                        end
                    end

                    I2C_TX_ACK: begin
                        if (scl_rise) begin
                            if (!host_sda) begin
                                // Master ACK: continue with next register
                                if (!rtc_stat_mode)
                                    rtc_ptr <= rtc_ptr + 3'd1;
                                i2c_rd_dir <= 1'b1;
                            end else begin
                                // Master NACK: end read
                                i2c_rd_dir <= 1'b0;
                            end
                        end
                        if (scl_fall) begin
                            if (i2c_rd_dir) begin
                                i2c_sh        <= rtc_stat_mode ? {7'd0, rtc_pf} : rtc_reg[rtc_ptr];
                                slave_sda_low <= !(rtc_stat_mode ? 1'b0 : rtc_reg[rtc_ptr][7]);
                                i2c_bit       <= 3'd7;
                                i2c_st        <= I2C_TX_DATA;
                            end else begin
                                slave_sda_low <= 1'b0;
                                i2c_st        <= I2C_IDLE;
                            end
                        end
                    end

                    default: begin
                        slave_sda_low <= 1'b0;
                        i2c_st        <= I2C_IDLE;
                    end
                endcase
            end
        end
    end
endmodule
