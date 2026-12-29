// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus — 2.000 MHz AY-3-8910 PSG ($00E0-$00EF), Keyboard IPC Bit-Bang FSM,
// & Philips I2S Master TX for Wolfson WM8750BL (audio_mclk = 12.288 / 11.290 MHz).

`timescale 1ns / 1ps

module nimbus_ay8910 #(
    parameter integer MCLK_USB_12M     = 0, // 0 = 12.288 MHz / 256 (G2), 1 = 12.000 MHz / 250 (G1 USB mode)
    parameter integer AUDIO_DAC_PT8211 = 0  // 0 = Philips I2S (WM8750), 1 = PT8211 16-bit LSBJ @ clk_25/512
) (
    input  wire        clk_cpu,          // 25.000 MHz Nimbus clock
    input  wire        rst_n,
    input  wire        tick_2mhz,        // Exact 2.000 MHz tick strobe

    // Nimbus CPU I/O interface ($00E0-$00EF)
    input  wire        io_rd,
    input  wire        io_wr,
    input  wire        io_is_data,       // cpu_addr[1]: 0=Addr Latch, 1=Data Write
    input  wire [7:0]  io_wdata,
    output reg  [7:0]  io_rdata,

    // Keyboard IPC bit-bang reply -> nimbus_sio Ch A RX
    output reg         kbd_reply_push,
    output reg         kbd_reply_fire_irq,
    output reg  [7:0]  kbd_reply_data,

    // Philips I2S Master Output (audio_mclk domain -> WM8750BL slave)
    input  wire        audio_mclk,
    input  wire        audio_rst_n,
    input  wire [3:0]  audio_atten,
    input  wire        audio_mute,
    output reg         audio_bclk,
    output reg         audio_daclrc,
    output reg         audio_dacdat,
    output wire        audio_adclrc,

    // Debug / Testbench PCM tap (clk_cpu domain)
    output reg signed [15:0] dbg_pcm_l,
    output reg signed [15:0] dbg_pcm_r
);

    assign audio_adclrc = audio_daclrc;

    // -------------------------------------------------------------------------
    // AY-3-8910 Register File (R0..R15) & Keyboard IPC Bit-Bang State
    // -------------------------------------------------------------------------
    reg [3:0] psg_addr;
    reg [7:0] r [0:15];

    reg       ipc_bb_active;
    reg       ipc_bb_clk;
    reg [3:0] ipc_bb_bits;
    reg [7:0] ipc_bb_byte;
    reg       ipc_expect_arg;

    // -------------------------------------------------------------------------
    // Tone (3ch), Noise (17-bit LFSR), & Envelope Generators (125 kHz = 2 MHz / 16)
    // -------------------------------------------------------------------------
    reg [3:0]  div16;
    wire       psg_step = tick_2mhz && (div16 == 4'd15);

    reg [11:0] cnt_a, cnt_b, cnt_c;
    reg        out_a, out_b, out_c;

    reg [4:0]  cnt_n;
    reg [16:0] lfsr;
    wire       out_n = lfsr[0];

    reg [15:0] cnt_e;
    reg [3:0]  env_vol;
    reg        env_up;
    reg        env_hold;

    wire [11:0] per_a = {r[1][3:0], r[0]};
    wire [11:0] per_b = {r[3][3:0], r[2]};
    wire [11:0] per_c = {r[5][3:0], r[4]};
    wire [4:0]  per_n = r[6][4:0];
    wire [15:0] per_e = {r[12], r[11]};
    wire [7:0]  mixer = r[7];

    function [13:0] dac_lut;
        input [3:0] v;
        begin
            case (v)
                4'd0:  dac_lut = 14'd0;
                4'd1:  dac_lut = 14'd90;
                4'd2:  dac_lut = 14'd135;
                4'd3:  dac_lut = 14'd200;
                4'd4:  dac_lut = 14'd300;
                4'd5:  dac_lut = 14'd440;
                4'd6:  dac_lut = 14'd640;
                4'd7:  dac_lut = 14'd920;
                4'd8:  dac_lut = 14'd1320;
                4'd9:  dac_lut = 14'd1880;
                4'd10: dac_lut = 14'd2680;
                4'd11: dac_lut = 14'd3800;
                4'd12: dac_lut = 14'd5200;
                4'd13: dac_lut = 14'd6800;
                4'd14: dac_lut = 14'd8400;
                4'd15: dac_lut = 14'd10200;
            endcase
        end
    endfunction

    wire ch_a_hi = (out_a | mixer[0]) & (out_n | mixer[3]);
    wire ch_b_hi = (out_b | mixer[1]) & (out_n | mixer[4]);
    wire ch_c_hi = (out_c | mixer[2]) & (out_n | mixer[5]);

    wire [3:0] vol_a = r[8][4]  ? env_vol : r[8][3:0];
    wire [3:0] vol_b = r[9][4]  ? env_vol : r[9][3:0];
    wire [3:0] vol_c = r[10][4] ? env_vol : r[10][3:0];

    wire [15:0] mix_sum = {2'b00, ch_a_hi ? dac_lut(vol_a) : 14'd0} +
                          {2'b00, ch_b_hi ? dac_lut(vol_b) : 14'd0} +
                          {2'b00, ch_c_hi ? dac_lut(vol_c) : 14'd0};
    wire signed [15:0] pcm_signed = $signed({1'b0, mix_sum[15:1]}) - 16'sd8192;
    wire [4:0]         audio_gain = audio_mute ? 5'd0 : (5'd16 - {1'b0, audio_atten});
    wire signed [21:0] pcm_scaled_full = pcm_signed * $signed({1'b0, audio_gain});
    wire signed [15:0] pcm_scaled = pcm_scaled_full[19:4];

    always @(*) begin
        if (psg_addr == 4'd14)
            io_rdata = r[14];
        else if (psg_addr == 4'd15)
            io_rdata = ipc_bb_active ? (ipc_bb_clk ? 8'h02 : 8'h00) : 8'h02;
        else
            io_rdata = r[psg_addr];
    end

    integer k;
    always @(posedge clk_cpu or negedge rst_n) begin
        if (!rst_n) begin
            psg_addr           <= 4'd0;
            for (k = 0; k < 16; k = k + 1)
                r[k] <= 8'h00;
            r[7]               <= 8'h3F; // All tones/noise muted at reset
            ipc_bb_active      <= 1'b0;
            ipc_bb_clk         <= 1'b0;
            ipc_bb_bits        <= 4'd0;
            ipc_bb_byte        <= 8'h00;
            ipc_expect_arg     <= 1'b0;
            kbd_reply_push     <= 1'b0;
            kbd_reply_fire_irq <= 1'b0;
            kbd_reply_data     <= 8'h00;

            div16    <= 4'd0;
            cnt_a    <= 12'd0; cnt_b <= 12'd0; cnt_c <= 12'd0;
            out_a    <= 1'b0;  out_b <= 1'b0;  out_c <= 1'b0;
            cnt_n    <= 5'd0;  lfsr  <= 17'h1FFFF;
            cnt_e    <= 16'd0; env_vol <= 4'd0; env_up <= 1'b0; env_hold <= 1'b1;
            dbg_pcm_l <= 16'sd0;
            dbg_pcm_r <= 16'sd0;
        end else begin
            kbd_reply_push <= 1'b0;

            if (tick_2mhz)
                div16 <= div16 + 4'd1;

            if (psg_step) begin
                // Tone A
                if (cnt_a + 12'd1 >= ((per_a == 12'd0) ? 12'd1 : per_a)) begin
                    cnt_a <= 12'd0;
                    out_a <= ~out_a;
                end else begin
                    cnt_a <= cnt_a + 12'd1;
                end
                // Tone B
                if (cnt_b + 12'd1 >= ((per_b == 12'd0) ? 12'd1 : per_b)) begin
                    cnt_b <= 12'd0;
                    out_b <= ~out_b;
                end else begin
                    cnt_b <= cnt_b + 12'd1;
                end
                // Tone C
                if (cnt_c + 12'd1 >= ((per_c == 12'd0) ? 12'd1 : per_c)) begin
                    cnt_c <= 12'd0;
                    out_c <= ~out_c;
                end else begin
                    cnt_c <= cnt_c + 12'd1;
                end
                // Noise LFSR (polynomial x^17 + x^3 + 1)
                if (cnt_n + 5'd1 >= ((per_n == 5'd0) ? 5'd1 : per_n)) begin
                    cnt_n <= 5'd0;
                    lfsr  <= {lfsr[0] ^ lfsr[3], lfsr[16:1]};
                end else begin
                    cnt_n <= cnt_n + 5'd1;
                end
                // Envelope
                if (!env_hold) begin
                    if (cnt_e + 16'd1 >= ((per_e == 16'd0) ? 16'd1 : per_e)) begin
                        cnt_e <= 16'd0;
                        if (env_up) begin
                            if (env_vol == 4'd15) begin
                                if (!r[13][3]) begin env_vol <= 4'd0; env_hold <= 1'b1; end
                                else if (r[13][0]) begin env_vol <= r[13][1] ? 4'd0 : 4'd15; env_hold <= 1'b1; end
                                else if (r[13][1]) begin env_up <= 1'b0; end
                                else begin env_vol <= 4'd0; end
                            end else begin
                                env_vol <= env_vol + 4'd1;
                            end
                        end else begin
                            if (env_vol == 4'd0) begin
                                if (!r[13][3]) begin env_vol <= 4'd0; env_hold <= 1'b1; end
                                else if (r[13][0]) begin env_vol <= r[13][1] ? 4'd15 : 4'd0; env_hold <= 1'b1; end
                                else if (r[13][1]) begin env_up <= 1'b1; end
                                else begin env_vol <= 4'd15; end
                            end else begin
                                env_vol <= env_vol - 4'd1;
                            end
                        end
                    end else begin
                        cnt_e <= cnt_e + 16'd1;
                    end
                end

                dbg_pcm_l <= (!audio_mute && (vol_a != 4'd0 || vol_b != 4'd0 || vol_c != 4'd0)) ? pcm_scaled : 16'sd0;
                dbg_pcm_r <= (!audio_mute && (vol_a != 4'd0 || vol_b != 4'd0 || vol_c != 4'd0)) ? pcm_scaled : 16'sd0;
            end

            // CPU I/O write
            if (io_wr) begin
                if (!io_is_data) begin
                    psg_addr <= io_wdata[3:0];
                end else begin
                    r[psg_addr] <= io_wdata;
                    if (psg_addr == 4'd13) begin
                        cnt_e    <= 16'd0;
                        env_hold <= 1'b0;
                        env_up   <= io_wdata[2];
                        env_vol  <= io_wdata[2] ? 4'd0 : 4'd15;
                    end else if (psg_addr == 4'd14) begin
                        // Keyboard IPC bit-bang state machine on Port A
                        if (!io_wdata[3]) begin
                            ipc_bb_active <= 1'b0;
                            ipc_bb_clk    <= 1'b0;
                        end else if (!r[14][3] || (!r[14][1] && io_wdata[1])) begin
                            ipc_bb_active <= 1'b1;
                            ipc_bb_clk    <= 1'b0;
                            ipc_bb_bits   <= 4'd0;
                            ipc_bb_byte   <= 8'h00;
                        end else if (ipc_bb_active && ((r[14] & 8'h0A) == 8'h0A) && ((io_wdata & 8'h0A) == 8'h0A)) begin
                            if (ipc_bb_bits < 4'd8 && io_wdata[0])
                                ipc_bb_byte <= ipc_bb_byte | (8'h01 << ipc_bb_bits[2:0]);
                            ipc_bb_bits <= ipc_bb_bits + 4'd1;
                            ipc_bb_clk  <= 1'b1;
                        end
                    end
                end
            end

            // CPU I/O read on Port B advances bit-bang clock & emits SIO Ch A reply
            if (io_rd && (psg_addr == 4'd15) && ipc_bb_active) begin
                if (ipc_bb_bits >= 4'd10) begin
                    if (ipc_bb_bits == 4'd10 && ipc_bb_clk) begin
                        ipc_bb_clk  <= 1'b0;
                        ipc_bb_bits <= 4'd11;
                    end else if (ipc_bb_bits == 4'd11 && !ipc_bb_clk) begin
                        ipc_bb_clk  <= 1'b1;
                        ipc_bb_bits <= 4'd12;
                    end else if (ipc_bb_bits >= 4'd12 && ipc_bb_clk) begin
                        ipc_bb_clk    <= 1'b0;
                        ipc_bb_active <= 1'b0;
                        if (!ipc_expect_arg) begin
                            if (ipc_bb_byte == 8'hED) begin
                                ipc_expect_arg     <= 1'b1;
                                kbd_reply_push     <= 1'b1;
                                kbd_reply_fire_irq <= 1'b1;
                                kbd_reply_data     <= 8'hFA;
                            end else begin
                                kbd_reply_push     <= 1'b1;
                                kbd_reply_fire_irq <= 1'b0;
                                kbd_reply_data     <= 8'h80;
                            end
                        end else begin
                            ipc_expect_arg     <= 1'b0;
                            kbd_reply_push     <= 1'b1;
                            kbd_reply_fire_irq <= 1'b1;
                            kbd_reply_data     <= 8'hFA;
                        end
                    end
                end else if (ipc_bb_clk) begin
                    ipc_bb_clk <= 1'b0;
                end
            end
        end
    end

    // -------------------------------------------------------------------------
    // Audio DAC Master TX: Philips I2S (WM8750) or PT8211 16-bit LSBJ
    // -------------------------------------------------------------------------
    generate
        if (AUDIO_DAC_PT8211 == 0) begin : gen_i2s
            reg [7:0]  i2s_cnt;
            reg [15:0] pcm_l_s1, pcm_l_s2;
            reg [15:0] pcm_r_s1, pcm_r_s2;
            reg [15:0] shift_l, shift_r;

            wire [7:0] half_cnt = (MCLK_USB_12M == 0) ? {1'b0, i2s_cnt[6:0]} :
                                  (i2s_cnt >= 8'd125) ? (i2s_cnt - 8'd125) : i2s_cnt;
            wire       ch_right = (MCLK_USB_12M == 0) ? i2s_cnt[7] : (i2s_cnt >= 8'd125);

            always @(posedge audio_mclk or negedge audio_rst_n) begin
                if (!audio_rst_n) begin
                    i2s_cnt      <= 8'd0;
                    pcm_l_s1     <= 16'd0; pcm_l_s2 <= 16'd0;
                    pcm_r_s1     <= 16'd0; pcm_r_s2 <= 16'd0;
                    shift_l      <= 16'd0; shift_r  <= 16'd0;
                    audio_bclk   <= 1'b0;
                    audio_daclrc <= 1'b0;
                    audio_dacdat <= 1'b0;
                end else begin
                    pcm_l_s1 <= dbg_pcm_l;
                    pcm_l_s2 <= pcm_l_s1;
                    pcm_r_s1 <= dbg_pcm_r;
                    pcm_r_s2 <= pcm_r_s1;

                    if (MCLK_USB_12M == 0)
                        i2s_cnt <= i2s_cnt + 8'd1;
                    else
                        i2s_cnt <= (i2s_cnt == 8'd249) ? 8'd0 : (i2s_cnt + 8'd1);

                    audio_bclk   <= half_cnt[1]; // MCLK / 4
                    audio_daclrc <= ch_right;    // 48.000 kHz exact

                    if (i2s_cnt == 8'd0) begin
                        shift_l <= pcm_l_s2;
                        shift_r <= pcm_r_s2;
                    end

                    // Philips I2S: 1-BCLK delay after LRC edge, MSB first on falling BCLK
                    if (half_cnt[1:0] == 2'b11) begin
                        if (!ch_right) begin
                            if (half_cnt[6:2] >= 5'd1 && half_cnt[6:2] <= 5'd16)
                                audio_dacdat <= shift_l[5'd16 - half_cnt[6:2]];
                            else
                                audio_dacdat <= 1'b0;
                        end else begin
                            if (half_cnt[6:2] >= 5'd1 && half_cnt[6:2] <= 5'd16)
                                audio_dacdat <= shift_r[5'd16 - half_cnt[6:2]];
                            else
                                audio_dacdat <= 1'b0;
                        end
                    end
                end
            end
        end else begin : gen_pt8211
            // PT8211 16-bit right-justified/MSB-first Japanese format @ clk_25 / 512 (48.828 kHz)
            // WS=1 Left, WS=0 Right; data shifted on falling BCK, latched by PT8211 on rising BCK.
            reg [8:0]  pt_cnt;
            reg [15:0] pcm_l_s1, pcm_l_s2;
            reg [15:0] pcm_r_s1, pcm_r_s2;
            reg [15:0] shift_l, shift_r;

            always @(posedge audio_mclk or negedge audio_rst_n) begin
                if (!audio_rst_n) begin
                    pt_cnt       <= 9'd0;
                    pcm_l_s1     <= 16'd0; pcm_l_s2 <= 16'd0;
                    pcm_r_s1     <= 16'd0; pcm_r_s2 <= 16'd0;
                    shift_l      <= 16'd0; shift_r  <= 16'd0;
                    audio_bclk   <= 1'b0;
                    audio_daclrc <= 1'b1;
                    audio_dacdat <= 1'b0;
                end else begin
                    pcm_l_s1 <= dbg_pcm_l;
                    pcm_l_s2 <= pcm_l_s1;
                    pcm_r_s1 <= dbg_pcm_r;
                    pcm_r_s2 <= pcm_r_s1;

                    pt_cnt <= pt_cnt + 9'd1;
                    if (pt_cnt == 9'd0) begin
                        shift_l <= pcm_l_s2;
                        shift_r <= pcm_r_s2;
                    end

                    if (pt_cnt[3:0] == 4'd0) begin
                        audio_bclk   <= 1'b0;
                        audio_daclrc <= ~pt_cnt[8];
                        audio_dacdat <= (!pt_cnt[8])
                            ? ((pt_cnt == 9'd0) ? pcm_l_s2[15] : shift_l[4'd15 - pt_cnt[7:4]])
                            : shift_r[4'd15 - pt_cnt[7:4]];
                    end else if (pt_cnt[3:0] == 4'd8) begin
                        audio_bclk <= 1'b1;
                    end
                end
            end
        end
    endgenerate
endmodule
