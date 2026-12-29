// SPDX-License-Identifier: GPL-3.0-or-later
// NimbusPrime — M3 Self-Checking Testbench for RMII 10/100 Ethernet MAC (RTL8201F mode)

`timescale 1ns / 1ps

module tb_eth_rmii;
    reg clk     = 1'b0; // 25 MHz SoC clock
    reg ref_clk = 1'b0; // 50 MHz RMII REF_CLK
    reg rst_n   = 1'b0;

    always #20 clk     = ~clk;
    always #10 ref_clk = ~ref_clk;

    reg         hsel   = 1'b0;
    reg  [1:0]  htrans = 2'd0;
    reg         hwrite = 1'b0;
    reg  [31:0] haddr  = 32'd0;
    reg  [31:0] hwdata = 32'd0;
    wire [31:0] hrdata;
    wire        hready, hresp;
    wire        eth_irq;

    // External injector vs internal TX loopback
    reg         ext_inj    = 1'b0;
    reg  [1:0]  ext_rxd    = 2'd0;
    reg         ext_crs_dv = 1'b0;

    wire        eth_txen;
    wire [3:0]  eth_txd;
    wire [3:0]  eth_txd_hi_u;
    wire        eth_txer_u, eth_gtx_clk_out_u;
    wire        eth_mdc;
    wire        eth_mdio;

    wire [3:0]  mac_rxd    = {2'b00, ext_inj ? ext_rxd : eth_txd[1:0]};
    wire        mac_crs_dv = ext_inj ? ext_crs_dv : eth_txen;

    // Behavioral RTL8201F MDIO slave (PHY addr 1, reg 2 -> 0x001C, reg 0 writable)
    reg         mdio_drv_en = 1'b0;
    reg         mdio_drv_v  = 1'b1;
    assign eth_mdio = mdio_drv_en ? mdio_drv_v : 1'bz;

    eth_mac #(
        .CLK_MHZ      (25),
        .RMII_MODE    (1),
        .SUPPORT_GMII (0),
        .RX_RING_BITS (1),
        .TX_RING_BITS (0)
    ) dut (
        .clk             (clk),
        .rst_n           (rst_n),
        .hsel            (hsel),
        .htrans          (htrans),
        .hwrite          (hwrite),
        .haddr           (haddr),
        .hwdata          (hwdata),
        .hready_in       (hready),
        .hrdata          (hrdata),
        .hreadyout       (hready),
        .hresp           (hresp),
        .eth_irq         (eth_irq),
        .eth_mdio        (eth_mdio),
        .eth_mdc         (eth_mdc),
        .eth_rxd         (mac_rxd),
        .eth_rxd_hi      (4'd0),
        .eth_rxdv        (mac_crs_dv),
        .eth_rxc         (ref_clk),
        .eth_rxer        (1'b0),
        .eth_txer        (eth_txer_u),
        .eth_txc         (ref_clk),
        .eth_txen        (eth_txen),
        .eth_txd         (eth_txd),
        .eth_txd_hi      (eth_txd_hi_u),
        .eth_gtx_clk_in  (1'b0),
        .eth_gtx_clk_out (eth_gtx_clk_out_u),
        .eth_col         (1'b0),
        .eth_crs         (1'b0),
        .eth_int_n       (1'b1),
        .eth_link        (1'b1)
    );

    // Simple MDIO responder on eth_mdc
    reg [15:0] phy_reg0 = 16'h1100;
    integer    md_bit = -1;
    reg [31:0] md_shift = 32'd0;
    reg [15:0] md_out = 16'd0;
    reg        md_is_rd = 1'b0;
    reg        md_match = 1'b0;
    reg        md_prev_pre = 1'b0;

    always @(posedge eth_mdc) begin
        if (md_bit < 0) begin
            mdio_drv_en <= 1'b0;
            if (md_prev_pre && eth_mdio === 1'b0) begin
                // Saw start bit '0' after idle '1' -> frame starts, wait next bit
                md_bit   <= 1;
                md_shift <= {31'd0, 1'b0};
            end
            md_prev_pre <= (eth_mdio === 1'b1);
        end else begin
            md_prev_pre <= 1'b0;
            if (md_bit < 14) begin
                md_shift <= {md_shift[30:0], eth_mdio};
                if (md_bit == 13) begin
                    // bits captured so far (14 bits total): ST(2), OP(2), PA(5), RA(5)
                    // Wait: ST[1:0] at [13:12]=01, OP at [11:10] (10=read,01=write)
                    // Here check PA == 5'd1
                    md_match <= (md_shift[8:4] == 5'd1);
                    md_is_rd <= (md_shift[10:9] == 2'b10);
                    if (md_shift[10:9] == 2'b10 && md_shift[8:4] == 5'd1) begin
                        case ({md_shift[3:0], eth_mdio})
                            5'd0: md_out <= phy_reg0;
                            5'd2: md_out <= 16'h001C;
                            default: md_out <= 16'h0000;
                        endcase
                    end
                end
                md_bit <= md_bit + 1;
            end else if (md_bit == 14) begin
                // After TA0 rising edge: drive TA1='0' for reads
                if (md_is_rd && md_match) begin
                    mdio_drv_en <= 1'b1;
                    mdio_drv_v  <= 1'b0;
                end
                md_bit <= 15;
            end else if (md_bit < 31) begin
                if (md_is_rd && md_match) begin
                    mdio_drv_en <= 1'b1;
                    mdio_drv_v  <= md_out[30 - md_bit];
                end else begin
                    md_shift <= {md_shift[30:0], eth_mdio};
                end
                md_bit <= md_bit + 1;
            end else begin
                if (!md_is_rd && md_match && md_shift[19:15] == 5'd0)
                    phy_reg0 <= {md_shift[14:0], eth_mdio};
                mdio_drv_en <= 1'b0;
                md_bit <= -1;
            end
        end
    end

    always @(negedge eth_mdc) begin
        if (md_bit < 0)
            mdio_drv_en <= 1'b0;
    end

    task ahb_wr;
        input [31:0] addr;
        input [31:0] data;
        begin
            @(posedge clk);
            hsel   <= 1'b1; htrans <= 2'b10; hwrite <= 1'b1; haddr <= addr;
            @(posedge clk);
            hsel   <= 1'b0; htrans <= 2'b00; hwrite <= 1'b0; hwdata <= data;
            @(posedge clk);
        end
    endtask

    task ahb_rd;
        input  [31:0] addr;
        output [31:0] data;
        begin
            @(posedge clk);
            hsel   <= 1'b1; htrans <= 2'b10; hwrite <= 1'b0; haddr <= addr;
            @(posedge clk);
            hsel   <= 1'b0; htrans <= 2'b00;
            @(posedge clk);
            data = hrdata;
        end
    endtask

    // Build and inject a 64-byte RMII frame externally (with optional CRS_DV toggle & bad CRC)
    reg [7:0]  inj_buf [0:63];
    task inject_rmii_frame;
        input integer len;
        input         toggle_end;
        input         bad_crc;
        integer i, d;
        reg [31:0] crc;
        reg [31:0] fcs;
        reg        fb;
        begin
            crc = 32'hFFFF_FFFF;
            for (i = 0; i < len - 4; i = i + 1) begin
                for (d = 0; d < 8; d = d + 1) begin
                    fb  = inj_buf[i][d] ^ crc[0];
                    crc = {1'b0, crc[31:1]} ^ (fb ? 32'hEDB88320 : 32'd0);
                end
            end
            fcs = ~crc;
            if (bad_crc) fcs = fcs ^ 32'h0000_0001;
            inj_buf[len-4] = fcs[7:0];
            inj_buf[len-3] = fcs[15:8];
            inj_buf[len-2] = fcs[23:16];
            inj_buf[len-1] = fcs[31:24];

            ext_inj = 1'b1;
            // Preamble (31 dibits 01) + SFD (1 dibit 11)
            for (i = 0; i < 31; i = i + 1) begin
                @(posedge ref_clk);
                ext_crs_dv <= 1'b1;
                ext_rxd    <= 2'b01;
            end
            @(posedge ref_clk);
            ext_crs_dv <= 1'b1;
            ext_rxd    <= 2'b11;

            // Data + FCS
            for (i = 0; i < len; i = i + 1) begin
                for (d = 0; d < 4; d = d + 1) begin
                    @(posedge ref_clk);
                    ext_rxd <= inj_buf[i][d*2 +: 2];
                    if (toggle_end && (i == len - 1)) begin
                        // RMII v1.2 CRS_DV 0-1-0-1 toggle (CRS=0 first half, RX_DV=1 second half of each nibble)
                        ext_crs_dv <= (d[0] == 1'b1);
                    end else begin
                        ext_crs_dv <= 1'b1;
                    end
                end
            end
            // End with CRS_DV low for >=4 clocks
            repeat (6) begin
                @(posedge ref_clk);
                ext_crs_dv <= 1'b0;
                ext_rxd    <= 2'b00;
            end
            ext_inj = 1'b0;
        end
    endtask

    reg [31:0] r, exp, got;
    integer idx, tmo;

    initial begin
        rst_n = 1'b0;
        repeat (10) @(posedge clk);
        rst_n = 1'b1;
        repeat (30) @(posedge clk);

        // Enable RX + TX at 100BASE-TX RMII
        ahb_wr(32'h1000_5000, 32'h0000_0003);
        repeat (20) @(posedge clk);

        // Test 1: 100M RMII TX -> RX Loopback (64-byte frame: 16 words)
        for (idx = 0; idx < 16; idx = idx + 1) begin
            exp = (((idx*4+3) & 8'hFF) << 24) | (((idx*4+2) & 8'hFF) << 16) | (((idx*4+1) & 8'hFF) << 8) | ((idx*4) & 8'hFF);
            ahb_wr(32'h1000_5800 + (idx << 2), exp);
        end
        ahb_wr(32'h1000_5010, 32'd64);

        tmo = 0;
        r = 32'd0;
        while ((r & 32'h1) == 0 && tmo < 400) begin
            ahb_rd(32'h1000_5004, r);
            tmo = tmo + 1;
        end
        if ((r & 32'h1) == 0) $fatal(1, "FAIL Test 1: 100M loopback RX timeout");

        ahb_rd(32'h1000_5008, r);
        if (r[10:0] !== 11'd64) $fatal(1, "FAIL Test 1: rx_len=%0d expected 64", r[10:0]);
        for (idx = 0; idx < 16; idx = idx + 1) begin
            exp = (((idx*4+3) & 8'hFF) << 24) | (((idx*4+2) & 8'hFF) << 16) | (((idx*4+1) & 8'hFF) << 8) | ((idx*4) & 8'hFF);
            ahb_rd(32'h1000_5800 + (idx << 2), got);
            if (got !== exp) $fatal(1, "FAIL Test 1 word %0d: got=%h exp=%h", idx, got, exp);
        end
        ahb_wr(32'h1000_500C, 32'd1); // RX_POP
        repeat (5) @(posedge clk);

        // Test 2: External RMII v1.2 CRS_DV toggle on last byte (valid CRC)
        for (idx = 0; idx < 60; idx = idx + 1)
            inj_buf[idx] = 8'hA0 + idx[7:0];
        inject_rmii_frame(64, 1'b1, 1'b0);
        repeat (20) @(posedge clk);
        ahb_rd(32'h1000_5004, r);
        if ((r & 32'h1) == 0) $fatal(1, "FAIL Test 2: CRS_DV toggle frame not accepted");
        ahb_rd(32'h1000_5008, r);
        if (r[10:0] !== 11'd60) $fatal(1, "FAIL Test 2: rx_len=%0d expected 60", r[10:0]);
        ahb_rd(32'h1000_5800, got);
        if (got !== 32'hA3A2A1A0) $fatal(1, "FAIL Test 2 word0=%h", got);
        ahb_wr(32'h1000_500C, 32'd1);
        repeat (5) @(posedge clk);

        // Test 3: Bad-CRC frame drop
        inject_rmii_frame(64, 1'b0, 1'b1);
        repeat (20) @(posedge clk);
        ahb_rd(32'h1000_5004, r);
        if ((r & 32'h1) != 0) $fatal(1, "FAIL Test 3: bad CRC frame should be dropped");
        ahb_rd(32'h1000_501C, r); // rx_drop_cnt
        if (r !== 32'd1) $fatal(1, "FAIL Test 3: rx_drop_cnt=%0d expected 1", r);

        // Test 4: 10BASE-T RMII mode (ETH_CTRL[5]=1) TX -> RX Loopback (60-byte frame)
        ahb_wr(32'h1000_5000, 32'h0000_0023);
        repeat (30) @(posedge clk);
        for (idx = 0; idx < 15; idx = idx + 1)
            ahb_wr(32'h1000_5800 + (idx << 2), 32'h5500_0000 + idx);
        ahb_wr(32'h1000_5010, 32'd60);
        tmo = 0;
        r = 32'd0;
        while ((r & 32'h1) == 0 && tmo < 3000) begin
            ahb_rd(32'h1000_5004, r);
            tmo = tmo + 1;
        end
        if ((r & 32'h1) == 0) $fatal(1, "FAIL Test 4: 10BASE-T loopback timeout");
        ahb_rd(32'h1000_5008, r);
        if (r[10:0] !== 11'd60) $fatal(1, "FAIL Test 4: 10M rx_len=%0d expected 60", r[10:0]);
        ahb_rd(32'h1000_5804, got);
        if (got !== 32'h5500_0001) $fatal(1, "FAIL Test 4: 10M word1=%h", got);
        ahb_wr(32'h1000_500C, 32'd1);

        ahb_rd(32'h1000_5024, r); // rx_ok_cnt
        if (r !== 32'd3) $fatal(1, "FAIL rx_ok_cnt=%0d expected 3", r);

        // Test 5: MDIO read of PHY addr 1, reg 2 (expect 0x001C) & write/read reg 0
        ahb_wr(32'h1000_5014, 32'h0000_0422); // READ(bit10) | PHY=1([9:5]) | REG=2([4:0])
        tmo = 0;
        r = 32'h0001_0000;
        while ((r & 32'h0001_0000) != 0 && tmo < 500) begin
            ahb_rd(32'h1000_5018, r);
            tmo = tmo + 1;
        end
        if (r[15:0] !== 16'h001C) $fatal(1, "FAIL Test 5 MDIO reg2=%h expected 001C", r[15:0]);

        ahb_wr(32'h1000_5014, 32'h1200_0020); // WRITE data=0x1200 | PHY=1 | REG=0
        tmo = 0;
        r = 32'h0001_0000;
        while ((r & 32'h0001_0000) != 0 && tmo < 500) begin
            ahb_rd(32'h1000_5018, r);
            tmo = tmo + 1;
        end
        ahb_wr(32'h1000_5014, 32'h0000_0420); // READ PHY=1 REG=0
        tmo = 0;
        r = 32'h0001_0000;
        while ((r & 32'h0001_0000) != 0 && tmo < 500) begin
            ahb_rd(32'h1000_5018, r);
            tmo = tmo + 1;
        end
        if (r[15:0] !== 16'h1200) $fatal(1, "FAIL Test 5 MDIO reg0=%h expected 1200", r[15:0]);

        $display("PASS: tb_eth_rmii (100M/10M RMII loopback, CRS_DV toggle, bad-CRC drop, MDIO R/W)");
        $finish(0);
    end
endmodule
