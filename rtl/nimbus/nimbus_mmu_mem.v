// SPDX-License-Identifier: GPL-3.0-or-later
// PanoNimbus — Port $0080 RAM Banking MMU, 64 KB Zero-Wait BIOS BRAM,
// and 16 KB Direct-Mapped Write-Through L1 Cache over External RAM/DDR2.

`timescale 1ns / 1ps

module nimbus_mmu_mem #(
    parameter integer BIOS_IN_EXT  = 0,  // 1 = BIOS ROM lives in external RAM @ 0x180000 (0 BRAM)
    parameter integer L1_ADDR_BITS = 12  // 12 = 16 KB (10 BRAM), 10 = 4 KB (3 BRAM)
) (
    input  wire        clk,             // 25.000 MHz Nimbus clock
    input  wire        rst_n,

    // Port $0080 Banking Register & Configuration
    input  wire        mcu80_wr,
    input  wire [7:0]  mcu80_wdata,
    output reg  [7:0]  mcu80_rdata,
    input  wire        ram_1536k_en,
    input  wire [9:0]  rom_base_a19_10, // From PCB UMCS

    // CPU / DMA 32-bit Memory Request Interface (1-cycle synchronous read when hit/ROM)
    input  wire        req_en,          // Asserted when CPU/DMA issues a memory cycle
    input  wire        req_wr,
    input  wire [17:0] req_dword_addr,  // 20-bit byte addr >> 2
    input  wire [31:0] req_wdata,
    input  wire [3:0]  req_wmask,
    output wire [31:0] req_rdata,
    output wire        req_stall,       // High while waiting on external RAM/DDR2 refill or write

    // Hazard3 Host Dual-Port BIOS ROM Loader (64 KB = 16384 x 32-bit, 32x RAMB16)
    input  wire        host_rom_en,
    input  wire        host_rom_wr,
    input  wire [13:0] host_rom_addr,
    input  wire [31:0] host_rom_wdata,
    output reg  [31:0] host_rom_rdata,

    // Hazard3 Host L1 Cache Invalidation (for 8087 FPU DDR2 write coherence)
    input  wire        host_inv_en,
    input  wire [11:0] host_inv_idx,

    // External 32-bit RAM / DDR2 Bus (clk domain, adapted to clk_50 DDR2 arbiter in top SoC)
    output reg         ext_req,
    output reg         ext_we,
    output reg  [18:0] ext_dword_addr,  // 21-bit physical byte addr >> 2 (0x000000..0x17FFFF)
    output reg  [31:0] ext_wdata,
    output reg  [3:0]  ext_wstrb,
    input  wire [31:0] ext_rdata,
    input  wire        ext_done
);

    // -------------------------------------------------------------------------
    // 64 KB Dual-Port BIOS ROM BRAM (16384 x 32-bit = 32 x RAMB16)
    // When BIOS_IN_EXT=1, BIOS ROM resides in external LPDDR at 0x180000..0x18FFFF
    // and is read-only cached through the L1 cache (0 BRAM).
    // -------------------------------------------------------------------------
    wire [31:0] rom_dout_cpu;

    generate
        if (BIOS_IN_EXT == 0) begin : gen_bios_bram
            (* ram_style = "block" *) reg [31:0] bios_rom [0:16383];
            reg [31:0] rom_dout_cpu_r;
            reg [31:0] host_rom_rdata_r;

            always @(posedge clk) begin
                if (req_en)
                    rom_dout_cpu_r <= bios_rom[req_dword_addr[13:0]];
            end

            always @(posedge clk) begin
                if (host_rom_en) begin
                    if (host_rom_wr)
                        bios_rom[host_rom_addr] <= host_rom_wdata;
                    host_rom_rdata_r <= bios_rom[host_rom_addr];
                end
            end

            assign rom_dout_cpu = rom_dout_cpu_r;
            always @(*) host_rom_rdata = host_rom_rdata_r;
        end else begin : gen_bios_ext
            assign rom_dout_cpu = 32'hFFFFFFFF;
            always @(*) host_rom_rdata = 32'hFFFFFFFF;
        end
    endgenerate

    // -------------------------------------------------------------------------
    // Port $0080 Address Translation
    // -------------------------------------------------------------------------
    wire in_rom = (req_dword_addr[17:8] >= rom_base_a19_10);

    reg [18:0] phys_dword;
    reg        unmapped;
    always @(*) begin
        unmapped = 1'b0;
        if (in_rom) begin
            phys_dword = {5'b11000, req_dword_addr[13:0]}; // Ext RAM BIOS @ 0x180000..0x18FFFF
        end else begin
            case (mcu80_rdata[4:0])
                5'h07: begin
                    if (req_dword_addr[17:15] == 3'b000)
                        phys_dword = {2'b00, req_dword_addr[16:0]};
                    else if (req_dword_addr[17:15] == 3'b001)
                        phys_dword = {4'b0100, req_dword_addr[14:0]};
                    else begin
                        phys_dword = 19'd0;
                        unmapped   = 1'b1;
                    end
                end
                5'h0F: begin
                    phys_dword = {1'b0, ~req_dword_addr[17], req_dword_addr[16:0]};
                end
                5'h17: begin
                    if (!req_dword_addr[17]) begin
                        phys_dword = {2'b01, req_dword_addr[16:0]};
                    end else begin
                        phys_dword = {2'b10, req_dword_addr[16:0]}; // Bank 2 at 0x100000..0x17FFFF
                        unmapped   = !ram_1536k_en;
                    end
                end
                default: begin
                    phys_dword = {1'b0, req_dword_addr[17:0]};
                end
            endcase
        end
    end

    // -------------------------------------------------------------------------
    // Direct-Mapped Write-Through L1 Cache
    //   Default L1_ADDR_BITS=12 -> 16 KB (4096 x 32-bit, 8+2 RAMB16)
    //   G1      L1_ADDR_BITS=10 ->  4 KB (1024 x 32-bit, 2+1 RAMB16)
    // Index = phys_dword[L1_ADDR_BITS-1:0], Tag = phys_dword[18:L1_ADDR_BITS] + 1 valid bit
    // -------------------------------------------------------------------------
    localparam integer L1_DEPTH = (1 << L1_ADDR_BITS);
    localparam integer L1_TAG_W = 19 - L1_ADDR_BITS;

    (* ram_style = "block" *) reg [31:0]       cache_data [0:L1_DEPTH-1];
    (* ram_style = "block" *) reg [L1_TAG_W:0]   cache_tag  [0:L1_DEPTH-1];

    localparam [1:0]
        ST_IDLE      = 2'd0,
        ST_TAG_CHK   = 2'd1,
        ST_EXT_WAIT  = 2'd2,
        ST_RESP_DONE = 2'd3;

    reg [1:0]        st;
    reg [18:0]       lat_phys;
    reg              lat_wr;
    reg [31:0]       lat_wdata;
    reg [3:0]        lat_wmask;
    reg [31:0]       cache_dout;
    reg [L1_TAG_W:0] cache_tag_q;
    reg [31:0]       ext_rdata_lat;
    reg              rom_rd_d1;
    reg              unmap_rd_d1;
    reg              cache_hit_d1;

    // Cache clear counter on reset (L1_DEPTH cycles)
    reg [L1_ADDR_BITS:0] clr_idx;
    wire                 clearing = !clr_idx[L1_ADDR_BITS];

    wire [L1_ADDR_BITS-1:0] c_idx = clearing ? clr_idx[L1_ADDR_BITS-1:0] :
                                    host_inv_en ? host_inv_idx[L1_ADDR_BITS-1:0] :
                                    (st == ST_IDLE) ? phys_dword[L1_ADDR_BITS-1:0] :
                                                      lat_phys[L1_ADDR_BITS-1:0];

    wire cache_we_tag         = clearing || host_inv_en || (st == ST_EXT_WAIT && ext_done && !lat_wr);
    wire [L1_TAG_W:0] new_tag = (clearing || host_inv_en) ? {(L1_TAG_W+1){1'b0}} :
                                                            {1'b1, lat_phys[18:L1_ADDR_BITS]};

    wire cache_we_data = (st == ST_EXT_WAIT && ext_done && !lat_wr) ||
                         (st == ST_TAG_CHK && lat_wr && (cache_tag_q == {1'b1, lat_phys[18:L1_ADDR_BITS]}));

    wire [31:0] merged_wdata = {
        lat_wmask[3] ? lat_wdata[31:24] : cache_dout[31:24],
        lat_wmask[2] ? lat_wdata[23:16] : cache_dout[23:16],
        lat_wmask[1] ? lat_wdata[15:8]  : cache_dout[15:8],
        lat_wmask[0] ? lat_wdata[7:0]   : cache_dout[7:0]
    };
    wire [31:0] new_cdata = (st == ST_EXT_WAIT) ? ext_rdata : merged_wdata;

    always @(posedge clk) begin
        if (cache_we_tag)
            cache_tag[c_idx] <= new_tag;
        cache_tag_q <= cache_tag[c_idx];

        if (cache_we_data)
            cache_data[c_idx] <= new_cdata;
        cache_dout <= cache_data[c_idx];
    end

    assign req_stall = clearing || (st != ST_IDLE);

    assign req_rdata = rom_rd_d1   ? rom_dout_cpu :
                       unmap_rd_d1 ? 32'hFFFFFFFF :
                                     ext_rdata_lat;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            mcu80_rdata   <= 8'h07;
            clr_idx       <= {(L1_ADDR_BITS+1){1'b0}};
            st            <= ST_IDLE;
            lat_phys      <= 19'd0;
            lat_wr        <= 1'b0;
            lat_wdata     <= 32'd0;
            lat_wmask     <= 4'd0;
            ext_req       <= 1'b0;
            ext_we        <= 1'b0;
            ext_dword_addr<= 19'd0;
            ext_wdata     <= 32'd0;
            ext_wstrb     <= 4'd0;
            ext_rdata_lat <= 32'hFFFFFFFF;
            rom_rd_d1     <= 1'b0;
            unmap_rd_d1   <= 1'b0;
            cache_hit_d1  <= 1'b0;
        end else begin
            ext_req <= 1'b0;

            if (mcu80_wr)
                mcu80_rdata <= mcu80_wdata;

            if (clearing) begin
                clr_idx <= clr_idx + {{L1_ADDR_BITS{1'b0}}, 1'b1};
            end else begin
                case (st)
                    ST_IDLE: begin
                        if (req_en) begin
                            if (in_rom && (BIOS_IN_EXT == 0)) begin
                                rom_rd_d1    <= 1'b1;
                                unmap_rd_d1  <= 1'b0;
                                cache_hit_d1 <= 1'b0;
                            end else if (in_rom && (BIOS_IN_EXT != 0) && req_wr) begin
                                // Ignore CPU writes to read-only external BIOS ROM
                                rom_rd_d1    <= 1'b0;
                                unmap_rd_d1  <= 1'b0;
                                cache_hit_d1 <= 1'b0;
                            end else if (unmapped) begin
                                rom_rd_d1    <= 1'b0;
                                unmap_rd_d1  <= 1'b1;
                                cache_hit_d1 <= 1'b0;
                            end else begin
                                lat_phys     <= phys_dword;
                                lat_wr       <= req_wr;
                                lat_wdata    <= req_wdata;
                                lat_wmask    <= req_wmask;
                                rom_rd_d1    <= 1'b0;
                                unmap_rd_d1  <= 1'b0;
                                cache_hit_d1 <= 1'b0;
                                st           <= ST_TAG_CHK;
                            end
                        end
                    end

                    ST_TAG_CHK: begin
                        if (!lat_wr && (cache_tag_q == {1'b1, lat_phys[18:L1_ADDR_BITS]})) begin
                            // Cache read hit: latch into stable ext_rdata_lat!
                            ext_rdata_lat <= cache_dout;
                            cache_hit_d1  <= 1'b1;
                            st            <= ST_IDLE;
                        end else begin
                            // Read miss or write-through to external RAM/DDR2
                            ext_req        <= 1'b1;
                            ext_we         <= lat_wr;
                            ext_dword_addr <= lat_phys;
                            ext_wdata      <= lat_wdata;
                            ext_wstrb      <= lat_wmask;
                            st             <= ST_EXT_WAIT;
                        end
                    end

                    ST_EXT_WAIT: begin
                        if (ext_done) begin
                            if (!lat_wr)
                                ext_rdata_lat <= ext_rdata;
                            st <= ST_IDLE;
                        end
                    end

                    default: st <= ST_IDLE;
                endcase
            end
        end
    end
endmodule
