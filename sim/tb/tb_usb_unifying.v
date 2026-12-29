// SPDX-License-Identifier: GPL-3.0-or-later
// NimbusPrime — M4 Self-Checking Testbench for ULPI USB3317 Host:
//   Scenario A: Direct Full-Speed Logitech Unifying Receiver (046d:c52b, 8B EP0, Kbd EP1, Mouse EP2)
//   Scenario B: High-Speed USB 2.0 Hub + Downstream TT SPLIT HID + HS Bulk MSC

`timescale 1ns / 1ps

module tb_usb_unifying;
    reg clk      = 1'b0; // 25 MHz SoC bus clock
    reg ulpi_clk = 1'b0; // 60 MHz ULPI PHY clock
    reg rst_n    = 1'b0;

    always #20     clk      = ~clk;
    always #8.333  ulpi_clk = ~ulpi_clk;

    reg         hsel   = 1'b0;
    reg  [1:0]  htrans = 2'd0;
    reg         hwrite = 1'b0;
    reg  [31:0] haddr  = 32'd0;
    reg  [31:0] hwdata = 32'd0;
    wire [31:0] hrdata;
    wire        hready, hresp, usb_irq, usb_rst_n;

    reg         ulpi_dir = 1'b0;
    reg         ulpi_nxt = 1'b0;
    wire        ulpi_stp;
    reg  [7:0]  phy_tx_d = 8'd0;
    wire [7:0]  ulpi_data = ulpi_dir ? phy_tx_d : 8'hzz;

    wire        wcb_drain_u, inv_vld_u, dma_req_u, dma_we_u, dma_burst_u;
    wire [10:0] inv_idx_u;
    wire [26:2] dma_addr_u;
    wire [31:0] dma_wd0, dma_wd1, dma_wd2, dma_wd3;
    wire [3:0]  dma_ws0, dma_ws1, dma_ws2, dma_ws3;

    ulpi_usb_host #(
        .SIM_FAST_CHIRP   (1),
        .MEM_ADDR_W       (27),
        .ENABLE_DMA       (0),
        .ENABLE_DBG_TRACE (0),
        .TX_READBACK      (0)
    ) dut (
        .clk           (clk),
        .rst_n         (rst_n),
        .hsel          (hsel),
        .htrans        (htrans),
        .hwrite        (hwrite),
        .haddr         (haddr),
        .hwdata        (hwdata),
        .hready_in     (hready),
        .hrdata        (hrdata),
        .hreadyout     (hready),
        .hresp         (hresp),
        .usb_irq       (usb_irq),
        .wcb_drain_req (wcb_drain_u),
        .wcb_busy      (1'b0),
        .inv_valid     (inv_vld_u),
        .inv_index     (inv_idx_u),
        .inv_busy      (1'b0),
        .dma_req       (dma_req_u),
        .dma_we        (dma_we_u),
        .dma_burst     (dma_burst_u),
        .dma_addr      (dma_addr_u),
        .dma_wdata0    (dma_wd0),
        .dma_wdata1    (dma_wd1),
        .dma_wdata2    (dma_wd2),
        .dma_wdata3    (dma_wd3),
        .dma_wstrb0    (dma_ws0),
        .dma_wstrb1    (dma_ws1),
        .dma_wstrb2    (dma_ws2),
        .dma_wstrb3    (dma_ws3),
        .dma_rdata     (32'd0),
        .dma_rvalid    (1'b0),
        .dma_ready     (1'b1),
        .ulpi_clk      (ulpi_clk),
        .ulpi_dir      (ulpi_dir),
        .ulpi_nxt      (ulpi_nxt),
        .ulpi_stp      (ulpi_stp),
        .ulpi_data     (ulpi_data),
        .usb_rst_n     (usb_rst_n)
    );

    // -------------------------------------------------------------------------
    // Behavioral USB3317 ULPI PHY + Dual-Topology USB Device Model
    // -------------------------------------------------------------------------
    reg [7:0] phy_otg_ctrl  = 8'h00;
    reg [7:0] phy_func_ctrl = 8'h41;

    // Testbench scenario knobs
    reg       tb_hs_capable = 1'b0;
    reg       tb_inj_rxcmd  = 1'b0;
    reg [7:0] tb_rxcmd_val  = 8'h0D; // VbusValid + LineState=J

    // Responder payload queue
    reg       resp_arm      = 1'b0;
    reg       resp_is_data  = 1'b0;
    reg [3:0] resp_pid      = 4'h2; // ACK / DATA0 / DATA1
    reg [9:0] resp_len      = 10'd0;
    reg [7:0] resp_buf [0:63];

    // Captured host packet log
    reg [7:0]  cap_buf [0:63];
    integer    cap_len = 0;
    reg [3:0]  last_tok_pid  = 4'd0;
    reg [6:0]  last_tok_addr = 7'd0;
    reg [3:0]  last_tok_ep   = 4'd0;
    reg        saw_split_tok = 1'b0;
    reg        last_split_sc = 1'b0;
    reg [6:0]  last_split_hub = 7'd0;
    reg [6:0]  last_split_port = 7'd0;
    reg [1:0]  last_split_et = 2'd0;
    reg        expect_data_after_tok = 1'b0;
    reg        host_ack_seen = 1'b0;

    // Internal PHY FSM
    localparam [3:0]
        P_IDLE      = 4'd0,
        P_REG_R_TA  = 4'd1,
        P_REG_R_DAT = 4'd2,
        P_REG_W_DAT = 4'd3,
        P_TX_PKT    = 4'd4,
        P_RXCMD_TA  = 4'd5,
        P_RXCMD_DAT = 4'd6,
        P_RESP_DLY  = 4'd7,
        P_RESP_TA   = 4'd8,
        P_RESP_PID  = 4'd9,
        P_RESP_DAT  = 4'd10,
        P_RESP_CRC0 = 4'd11,
        P_RESP_CRC1 = 4'd12;

    reg [3:0]  p_state = P_IDLE;
    reg [5:0]  p_reg_addr = 6'd0;
    reg [7:0]  p_reg_rdata = 8'd0;
    reg [3:0]  p_cur_pid = 4'd0;
    reg [15:0] p_crc16 = 16'hFFFF;
    integer    p_idx = 0;
    integer    p_cnt = 0;

    function [15:0] crc16_step;
        input [15:0] c_in;
        input [7:0]  b;
        integer bi;
        reg [15:0] c;
        reg fb;
        begin
            c = c_in;
            for (bi = 0; bi < 8; bi = bi + 1) begin
                fb = b[bi] ^ c[0];
                c  = {1'b0, c[15:1]} ^ (fb ? 16'hA001 : 16'h0000);
            end
            crc16_step = c;
        end
    endfunction

    reg       pending_rxcmd = 1'b0;
    reg [7:0] pending_rxcmd_val = 8'h0D;
    reg       chirp_req_k = 1'b0;
    reg [7:0] chirp_se0_cnt = 8'd0;
    reg       resp_trigger = 1'b0;

    always @(posedge ulpi_clk or negedge usb_rst_n) begin
        if (!usb_rst_n) begin
            p_state        <= P_IDLE;
            ulpi_dir       <= 1'b0;
            ulpi_nxt       <= 1'b0;
            phy_tx_d       <= 8'd0;
            phy_otg_ctrl   <= 8'h00;
            phy_func_ctrl  <= 8'h41;
            pending_rxcmd  <= 1'b0;
            chirp_req_k    <= 1'b0;
            chirp_se0_cnt  <= 8'd0;
            resp_trigger   <= 1'b0;
            expect_data_after_tok <= 1'b0;
        end else begin
            if (tb_inj_rxcmd) begin
                pending_rxcmd     <= 1'b1;
                pending_rxcmd_val <= tb_rxcmd_val;
            end
            if (chirp_se0_cnt != 8'd0) begin
                if (chirp_se0_cnt == 8'd1) begin
                    pending_rxcmd     <= 1'b1;
                    pending_rxcmd_val <= 8'h4C; // VbusValid + LineState=SE0(00)
                end
                chirp_se0_cnt <= chirp_se0_cnt - 8'd1;
            end

            case (p_state)
                P_IDLE: begin
                    ulpi_dir <= 1'b0;
                    ulpi_nxt <= 1'b0;
                    if (!ulpi_stp && ulpi_data[7:6] == 2'b11) begin
                        // ULPI Reg Read
                        p_reg_addr <= ulpi_data[5:0];
                        ulpi_nxt   <= 1'b1;
                        p_state    <= P_REG_R_TA;
                    end else if (!ulpi_stp && ulpi_data[7:6] == 2'b10) begin
                        // ULPI Reg Write
                        p_reg_addr <= ulpi_data[5:0];
                        ulpi_nxt   <= 1'b1;
                        p_state    <= P_REG_W_DAT;
                    end else if (!ulpi_stp && ulpi_data[7:6] == 2'b01) begin
                        // ULPI TX CMD
                        p_cur_pid <= ulpi_data[3:0];
                        cap_len   <= 0;
                        ulpi_nxt  <= 1'b1;
                        p_state   <= P_TX_PKT;
                    end else if (resp_trigger && resp_arm) begin
                        resp_trigger <= 1'b0;
                        p_cnt        <= 6;
                        p_state      <= P_RESP_DLY;
                    end else if (chirp_req_k) begin
                        chirp_req_k       <= 1'b0;
                        chirp_se0_cnt     <= 8'd200;
                        pending_rxcmd     <= 1'b0;
                        pending_rxcmd_val <= 8'h4E; // VbusValid + LineState=K(10)
                        ulpi_dir          <= 1'b1;
                        ulpi_nxt          <= 1'b0;
                        phy_tx_d          <= 8'd0;
                        p_state           <= P_RXCMD_DAT;
                    end else if (pending_rxcmd) begin
                        pending_rxcmd <= 1'b0;
                        ulpi_dir      <= 1'b1;
                        ulpi_nxt      <= 1'b0;
                        phy_tx_d      <= 8'd0;
                        p_state       <= P_RXCMD_DAT;
                    end
                end

                P_REG_R_TA: begin
                    ulpi_nxt <= 1'b0;
                    ulpi_dir <= 1'b1;
                    phy_tx_d <= 8'd0;
                    case (p_reg_addr)
                        6'h00: p_reg_rdata <= 8'h24; // Microchip/SMSC VID_LO = 0x24
                        6'h04: p_reg_rdata <= phy_func_ctrl;
                        6'h0A: p_reg_rdata <= phy_otg_ctrl;
                        default: p_reg_rdata <= 8'h00;
                    endcase
                    p_state <= P_REG_R_DAT;
                end

                P_REG_R_DAT: begin
                    ulpi_dir <= 1'b1;
                    ulpi_nxt <= 1'b0;
                    phy_tx_d <= p_reg_rdata;
                    p_state  <= P_RXCMD_TA;
                end

                P_RXCMD_TA: begin
                    ulpi_dir <= 1'b0;
                    ulpi_nxt <= 1'b0;
                    p_state  <= P_IDLE;
                end

                P_RXCMD_DAT: begin
                    ulpi_dir <= 1'b1;
                    ulpi_nxt <= 1'b0;
                    phy_tx_d <= pending_rxcmd_val;
                    p_state  <= P_RXCMD_TA;
                end

                P_REG_W_DAT: begin
                    if (ulpi_stp) begin
                        ulpi_nxt <= 1'b0;
                        p_state  <= P_IDLE;
                        if (p_reg_addr == 6'h04 && cap_buf[0] == 8'h50 && tb_hs_capable)
                            chirp_req_k <= 1'b1;
                    end else begin
                        cap_buf[0] <= ulpi_data;
                        if (p_reg_addr == 6'h04) phy_func_ctrl <= ulpi_data;
                        if (p_reg_addr == 6'h0A) phy_otg_ctrl  <= ulpi_data;
                    end
                end

                P_TX_PKT: begin
                    if (ulpi_stp) begin
                        ulpi_nxt <= 1'b0;
                        p_state  <= P_IDLE;
                        // Decode completed USB packet
                        if (p_cur_pid == 4'h8 && cap_len >= 4) begin
                            // SPLIT token
                            saw_split_tok   <= 1'b1;
                            last_split_hub  <= cap_buf[1][6:0];
                            last_split_sc   <= cap_buf[1][7];
                            last_split_port <= cap_buf[2][6:0];
                            last_split_et   <= cap_buf[3][1:0];
                        end else if (p_cur_pid == 4'hD || p_cur_pid == 4'h1 || p_cur_pid == 4'h9) begin
                            // SETUP(D) / OUT(1) / IN(9) token
                            last_tok_pid  <= p_cur_pid;
                            last_tok_addr <= cap_buf[1][6:0];
                            last_tok_ep   <= {cap_buf[2][2:0], cap_buf[1][7]};
                            if (p_cur_pid == 4'h9) begin
                                // IN triggers device response immediately (unless SSPLIT which already had ACK or here simplified)
                                resp_trigger          <= 1'b1;
                                expect_data_after_tok <= 1'b0;
                            end else if (saw_split_tok && last_split_sc) begin
                                // CSPLIT for SETUP/OUT triggers handshake immediately
                                resp_trigger          <= 1'b1;
                                expect_data_after_tok <= 1'b0;
                            end else begin
                                expect_data_after_tok <= 1'b1;
                            end
                        end else if ((p_cur_pid == 4'h3 || p_cur_pid == 4'hB) && expect_data_after_tok) begin
                            expect_data_after_tok <= 1'b0;
                            resp_trigger          <= 1'b1;
                        end else if (p_cur_pid == 4'h2) begin
                            host_ack_seen <= 1'b1;
                        end
                    end else if (ulpi_nxt && cap_len < 64) begin
                        cap_buf[cap_len] <= ulpi_data;
                        cap_len <= cap_len + 1;
                    end
                end

                P_RESP_DLY: begin
                    if (p_cnt == 0) begin
                        ulpi_dir <= 1'b1;
                        ulpi_nxt <= 1'b0;
                        phy_tx_d <= 8'd0;
                        p_state  <= P_RESP_PID;
                    end else begin
                        p_cnt <= p_cnt - 1;
                    end
                end

                P_RESP_PID: begin
                    ulpi_dir <= 1'b1;
                    ulpi_nxt <= 1'b1;
                    phy_tx_d <= {4'h4, resp_pid};
                    p_crc16  <= 16'hFFFF;
                    p_idx    <= 0;
                    if (resp_is_data)
                        p_state <= P_RESP_DAT;
                    else
                        p_state <= P_RXCMD_TA;
                end

                P_RESP_DAT: begin
                    if (p_idx < resp_len) begin
                        phy_tx_d <= resp_buf[p_idx];
                        p_crc16  <= crc16_step(p_crc16, resp_buf[p_idx]);
                        p_idx    <= p_idx + 1;
                    end else begin
                        phy_tx_d <= ~p_crc16[7:0];
                        p_state  <= P_RESP_CRC1;
                    end
                end

                P_RESP_CRC1: begin
                    phy_tx_d <= ~p_crc16[15:8];
                    p_state  <= P_RXCMD_TA;
                end

                default: p_state <= P_IDLE;
            endcase
        end
    end

    // AHB helpers
    task ahb_wr;
        input [31:0] addr;
        input [31:0] data;
        begin
            @(posedge clk);
            hsel <= 1'b1; htrans <= 2'b10; hwrite <= 1'b1; haddr <= addr;
            @(posedge clk);
            hsel <= 1'b0; htrans <= 2'b00; hwrite <= 1'b0; hwdata <= data;
            @(posedge clk);
        end
    endtask

    task ahb_rd;
        input  [31:0] addr;
        output [31:0] data;
        begin
            @(posedge clk);
            hsel <= 1'b1; htrans <= 2'b10; hwrite <= 1'b0; haddr <= addr;
            @(posedge clk);
            hsel <= 1'b0; htrans <= 2'b00;
            @(posedge clk);
            data = hrdata;
        end
    endtask

    task wait_ulpi_done;
        output [31:0] stat;
        integer t;
        begin
            t = 0;
            stat = 32'd1;
            while ((stat & 32'd1) != 0 && t < 5000) begin
                ahb_rd(32'h2000_0008, stat);
                t = t + 1;
            end
            if ((stat & 32'd1) != 0) $fatal(1, "FAIL: ULPI busy timeout");
        end
    endtask

    task set_resp_ack;
        input [3:0] pid;
        begin
            resp_is_data = 1'b0;
            resp_pid     = pid;
            resp_arm     = 1'b1;
        end
    endtask

    reg [31:0] r, w0, w1;
    integer idx;

    initial begin
        rst_n = 1'b0;
        repeat (10) @(posedge clk);
        rst_n = 1'b1;
        repeat (10) @(posedge clk);

        ahb_rd(32'h2000_0000, r);
        if (r !== 32'h554C_5049) $fatal(1, "FAIL USB_ID=%h", r);

        // =====================================================================
        // Scenario A: Direct Full-Speed Logitech Unifying (046d:c52b)
        // =====================================================================
        tb_hs_capable = 1'b0;
        ahb_wr(32'h2000_0004, 32'h0000_0001); // phy_rst_n=1
        repeat (10) @(posedge clk);

        // Write OTG_CTRL=0x26, inject RXCMD LineState=J (FS attach), read VID_LO=0x24
        ahb_wr(32'h2000_000C, 32'h0000_0A26);
        wait_ulpi_done(r);
        @(posedge ulpi_clk); tb_rxcmd_val <= 8'h0D; tb_inj_rxcmd <= 1'b1;
        @(posedge ulpi_clk); tb_inj_rxcmd <= 1'b0;
        repeat (10) @(posedge clk);

        ahb_wr(32'h2000_000C, 32'h0000_4000); // Read VID_LO (addr 0)
        wait_ulpi_done(r);
        ahb_rd(32'h2000_000C, r);
        if (r[7:0] !== 8'h24) $fatal(1, "FAIL Scenario A VID_LO=%h", r[7:0]);
        ahb_rd(32'h2000_0008, r);
        if (r[2:1] !== 2'b01) $fatal(1, "FAIL Scenario A line_st=%b", r[2:1]);

        // Attempt HS chirp with tb_hs_capable=0 -> expect chirp_ok=0 & timeout fallback
        ahb_wr(32'h2000_000C, 32'h0000_0450); // FUNC_CTRL=0x50
        wait_ulpi_done(r);
        ahb_wr(32'h2000_0004, 32'h0000_0025); // CHIRP_GO
        wait_ulpi_done(r);
        if ((r & 32'h80) !== 0) $fatal(1, "FAIL Scenario A expected chirp_ok=0");

        // Switch to FS Normal (FUNC_CTRL=0x45) and USB_CTRL=0x05 (FS mode + SOF)
        ahb_wr(32'h2000_000C, 32'h0000_0445);
        wait_ulpi_done(r);
        ahb_wr(32'h2000_0004, 32'h0000_0005);
        repeat (20) @(posedge clk);

        // A1. SETUP(GET_DESCRIPTOR Device len=8) at addr=0 -> ACK
        ahb_wr(32'h2000_0400, 32'h0100_0680);
        ahb_wr(32'h2000_0404, 32'h0008_0000);
        set_resp_ack(4'h2);
        ahb_wr(32'h2000_0010, (0 << 28) | (1 << 23) | (4'hD << 18) | (0 << 11) | (0 << 7) | 8);
        wait_ulpi_done(r);
        if (r[11:8] !== 4'h2) $fatal(1, "FAIL A1 SETUP pid=%h", r[11:8]);

        // A2. IN(addr=0, ep=0, DATA1, send_ack=1) returning 8-byte Unifying Device Desc (bMaxPacketSize0=8)
        resp_buf[0]=8'h12; resp_buf[1]=8'h01; resp_buf[2]=8'h00; resp_buf[3]=8'h02;
        resp_buf[4]=8'h00; resp_buf[5]=8'h00; resp_buf[6]=8'h00; resp_buf[7]=8'h08;
        resp_len = 8; resp_pid = 4'hB; resp_is_data = 1'b1; resp_arm = 1'b1;
        host_ack_seen = 1'b0;
        ahb_wr(32'h2000_0010, (1 << 24) | (1 << 22) | (4'h9 << 18));
        wait_ulpi_done(r);
        if (!r[4] || r[11:8] !== 4'hB) $fatal(1, "FAIL A2 IN stat=%h", r);
        ahb_rd(32'h2000_0800, w0);
        ahb_rd(32'h2000_0804, w1);
        if (w0 !== 32'h0200_0112 || w1 !== 32'h0800_0000) $fatal(1, "FAIL A2 data w0=%h w1=%h", w0, w1);

        // A3. Direct FS Interrupt IN to Unifying Kbd (addr=1, ep=1)
        resp_buf[0]=8'h02; resp_buf[1]=8'h00; resp_buf[2]=8'h04; resp_buf[3]=8'h00;
        resp_buf[4]=8'h00; resp_buf[5]=8'h00; resp_buf[6]=8'h00; resp_buf[7]=8'h00;
        resp_len = 8; resp_pid = 4'h3; resp_is_data = 1'b1; resp_arm = 1'b1;
        ahb_wr(32'h2000_0010, (1 << 24) | (4'h9 << 18) | (1 << 11) | (1 << 7));
        wait_ulpi_done(r);
        if (!r[4]) $fatal(1, "FAIL A3 Kbd IN stat=%h", r);
        ahb_rd(32'h2000_0800, w0);
        if (w0 !== 32'h0004_0002) $fatal(1, "FAIL A3 Kbd w0=%h", w0);

        // A4. Direct FS Interrupt IN to Unifying Mouse (addr=1, ep=2)
        resp_buf[0]=8'h01; resp_buf[1]=8'h05; resp_buf[2]=8'hFD; resp_buf[3]=8'h00;
        resp_len = 4; resp_pid = 4'h3; resp_is_data = 1'b1; resp_arm = 1'b1;
        ahb_wr(32'h2000_0010, (1 << 24) | (4'h9 << 18) | (1 << 11) | (2 << 7));
        wait_ulpi_done(r);
        if (!r[4]) $fatal(1, "FAIL A4 Mouse IN stat=%h", r);
        ahb_rd(32'h2000_0800, w0);
        if (w0 !== 32'h00FD_0501) $fatal(1, "FAIL A4 Mouse w0=%h", w0);

        // =====================================================================
        // Scenario B: High-Speed USB 2.0 Hub + TT SPLIT + HS Bulk MSC
        // =====================================================================
        tb_hs_capable = 1'b1;
        ahb_wr(32'h2000_000C, 32'h0000_0450); // Triggers PHY Chirp-K responder
        wait_ulpi_done(r);
        ahb_wr(32'h2000_0004, 32'h0000_0025); // CHIRP_GO
        wait_ulpi_done(r);
        if ((r & 32'h80) == 0) $fatal(1, "FAIL Scenario B HS chirp failed stat=%h dbg=%h", r, dut.u_err_state);
        ahb_wr(32'h2000_0004, 32'h0000_0015); // HS mode + SOF
        repeat (10) @(posedge clk);

        // B1. SSPLIT(IN hub=1 port=2 et=3) + IN(addr=2, ep=1) -> ACK
        saw_split_tok = 1'b0;
        set_resp_ack(4'h2);
        ahb_wr(32'h2000_0014, (3 << 17) | (2 << 8) | 1); // sc=0
        ahb_wr(32'h2000_0010, (1 << 28) | (4'h9 << 18) | (2 << 11) | (1 << 7));
        wait_ulpi_done(r);
        if (!saw_split_tok || last_split_sc || last_split_port !== 7'd2 || r[11:8] !== 4'h2)
            $fatal(1, "FAIL B1 SSPLIT tok=%b sc=%b port=%d pid=%h", saw_split_tok, last_split_sc, last_split_port, r[11:8]);

        // B2. CSPLIT(IN hub=1 port=2 et=3) -> DATA0 8B
        saw_split_tok = 1'b0;
        resp_buf[0]=8'h04; resp_buf[1]=8'h00; resp_buf[2]=8'h1E; resp_buf[3]=8'h00;
        resp_buf[4]=8'h00; resp_buf[5]=8'h00; resp_buf[6]=8'h00; resp_buf[7]=8'h00;
        resp_len = 8; resp_pid = 4'h3; resp_is_data = 1'b1; resp_arm = 1'b1;
        ahb_wr(32'h2000_0014, (3 << 17) | (2 << 8) | (1 << 7) | 1); // sc=1
        ahb_wr(32'h2000_0010, (1 << 28) | (4'h9 << 18) | (2 << 11) | (1 << 7));
        wait_ulpi_done(r);
        if (!saw_split_tok || !last_split_sc || !r[4])
            $fatal(1, "FAIL B2 CSPLIT tok=%b sc=%b rxok=%b", saw_split_tok, last_split_sc, r[4]);
        ahb_rd(32'h2000_0800, w0);
        if (w0 !== 32'h001E_0004) $fatal(1, "FAIL B2 CSPLIT w0=%h", w0);

        // B3. HS Bulk IN (addr=3, ep=1, 64 bytes DATA0)
        for (idx = 0; idx < 64; idx = idx + 1)
            resp_buf[idx] = 8'hC0 ^ idx[7:0];
        resp_len = 64; resp_pid = 4'h3; resp_is_data = 1'b1; resp_arm = 1'b1;
        ahb_wr(32'h2000_0010, (1 << 24) | (4'h9 << 18) | (3 << 11) | (1 << 7));
        wait_ulpi_done(r);
        if (!r[4]) $fatal(1, "FAIL B3 HS Bulk IN stat=%h", r);
        ahb_rd(32'h2000_0800, w0);
        if (w0 !== 32'hC3C2_C1C0) $fatal(1, "FAIL B3 Bulk w0=%h", w0);

        $display("PASS: tb_usb_unifying (Direct FS Logitech Unifying 046d:c52b + HS Hub SPLIT & Bulk)");
        $finish(0);
    end
endmodule
