# SPDX-License-Identifier: GPL-3.0-or-later
# PanoNimbus — Top-Level Build & Verification Makefile (G2 Rev B default, G2 Rev C optional)

SHELL := /bin/bash

BOARD            ?= g2b
BIOS_VER         ?= v1.32f
DDR2_CLK_MHZ     ?= 100
NIMBUS_MEDIA_DIR ?=

ifeq ($(BOARD),g2c)
  FPGA_PART := xc6slx100-3-fgg484
else
  FPGA_PART := xc6slx150-2-fgg484
endif

BOARD_UCF      := constraints/pano_g2.ucf
SMOKE_UCF      := constraints/smoke_g2.ucf
ISE_SETTINGS   ?= /opt/Xilinx/14.7/ISE_DS/settings64.sh
IVERILOG       ?= iverilog
VVP            ?= vvp
VERILATOR      ?= verilator
PYTHON         ?= python3
RV_PREFIX      ?= riscv64-unknown-elf-
RV_GCC         := $(RV_PREFIX)gcc
RV_OBJCOPY     := $(RV_PREFIX)objcopy
RV_SIZE        := $(RV_PREFIX)size
RV_ARCH        := -march=rv32imc_zicsr -mabi=ilp32

BUILD_DIR      := build

HAZARD3_INC    := -Irtl/third_party/hazard3 -Irtl/third_party/hazard3/arith
HAZARD3_SRCS   := \
	rtl/third_party/hazard3/hazard3_cpu_2port.v \
	rtl/third_party/hazard3/hazard3_core.v \
	rtl/third_party/hazard3/hazard3_frontend.v \
	rtl/third_party/hazard3/hazard3_decode.v \
	rtl/third_party/hazard3/hazard3_instr_decompress.v \
	rtl/third_party/hazard3/hazard3_csr.v \
	rtl/third_party/hazard3/hazard3_irq_ctrl.v \
	rtl/third_party/hazard3/hazard3_pmp.v \
	rtl/third_party/hazard3/hazard3_power_ctrl.v \
	rtl/third_party/hazard3/hazard3_regfile_1w2r.v \
	rtl/third_party/hazard3/hazard3_triggers.v \
	rtl/third_party/hazard3/arith/hazard3_alu.v \
	rtl/third_party/hazard3/arith/hazard3_branchcmp.v \
	rtl/third_party/hazard3/arith/hazard3_mul_fast.v \
	rtl/third_party/hazard3/arith/hazard3_muldiv_seq.v \
	rtl/third_party/hazard3/arith/hazard3_onehot_encode.v \
	rtl/third_party/hazard3/arith/hazard3_onehot_priority.v \
	rtl/third_party/hazard3/arith/hazard3_onehot_priority_dynamic.v \
	rtl/third_party/hazard3/arith/hazard3_priority_encode.v \
	rtl/third_party/hazard3/arith/hazard3_shift_barrel.v

NEXT186_SRCS   := \
	rtl/third_party/next186/Next186_ALU.v \
	rtl/third_party/next186/Next186_Regs.v \
	rtl/third_party/next186/Next186_CPU.v \
	rtl/third_party/next186/Next186_BIU_2T_delayread.v

NIMBUS_M1_SRCS := \
	$(NEXT186_SRCS) \
	rtl/nimbus/nimbus_pcb186.v \
	rtl/nimbus/nimbus_irq_ctrl.v \
	rtl/nimbus/nimbus_ipc.v \
	rtl/nimbus/nimbus_sio.v \
	rtl/nimbus/nimbus_mmu_mem.v \
	rtl/nimbus/nimbus_core.v

NIMBUS_M2_SRCS := \
	$(NIMBUS_M1_SRCS) \
	rtl/video/nimbus_osd_font.v \
	rtl/nimbus/nimbus_vga.v \
	rtl/boards/g2/dvi_ch7301_tx.v

NIMBUS_M3_SRCS := \
	$(NIMBUS_M1_SRCS) \
	rtl/video/nimbus_osd_font.v \
	rtl/nimbus/nimbus_vga.v \
	rtl/nimbus/nimbus_ay8910.v \
	rtl/nimbus/nimbus_mouse_js.v \
	rtl/nimbus/nimbus_via6522.v \
	rtl/nimbus/nimbus_fdc_if.v \
	rtl/nimbus/nimbus_sasi_if.v \
	rtl/nimbus/nimbus_machine.v

G2_BOARD_SRCS  := \
	rtl/boards/g2/g2_clock_reset.v \
	rtl/boards/g2/g2_video_clkgen.v \
	rtl/boards/g2/g2_audio_clkgen.v \
	rtl/boards/g2/dvi_ch7301_tx.v \
	rtl/mem/boot_sram.v \
	rtl/mem/ddr2_ctrl.v \
	rtl/mem/ddr2_phy_s6.v \
	rtl/mem/spi_master.v \
	rtl/net/dp_bram_8x32.v \
	rtl/net/eth_crc32.v \
	rtl/net/eth_crc32_8b.v \
	rtl/net/eth_mdio.v \
	rtl/net/eth_mac.v \
	rtl/periph/gpio_ctrl.v \
	rtl/periph/idt_i2c_ctrl.v \
	rtl/periph/timer_irq.v \
	rtl/periph/uart_dbg.v \
	rtl/usb/dp_bram_256x32_cdc.v \
	rtl/usb/ulpi_usb_host.v

VERILATOR_WARNS := -Wno-WIDTH -Wno-WIDTHCONCAT -Wno-UNUSED -Wno-UNOPTFLAT -Wno-CASEINCOMPLETE \
	-Wno-PINMISSING -Wno-LITENDIAN -Wno-BLKSEQ -Wno-INITIALDLY \
	-Wno-SYNCASYNCNET -Wno-CMPCONST -Wno-TIMESCALEMOD

.PHONY: help check-licenses check-privacy check-media test-smoke-g2 test-cores-lint test-m0 test-m1-unit test-m1-bios-boot test-m1 test-m2-vga-unit test-m2-verilator test-m2 test-m3-unit test-m3-welcome-boot test-m3 clean

help:
	@echo "PanoNimbus targets (BOARD=$(BOARD), FPGA_PART=$(FPGA_PART), BIOS_VER=$(BIOS_VER)):"
	@echo "  make check-licenses     - Verify GPL-3.0-or-later headers across first-party files"
	@echo "  make check-privacy      - Verify no private IPs, hardware MACs, or local home paths"
	@echo "  make check-media NIMBUS_MEDIA_DIR=/path/to/nimbus - Validate BIOS ROM pairs & welcome disk"
	@echo "  make test-smoke-g2      - Run G2 RevB/RevC smoke testbench in Icarus Verilog"
	@echo "  make test-cores-lint    - Lint Next186 + Hazard3 + G2 board RTL in Verilator"
	@echo "  make test-m0            - Run full M0 hygiene + smoke + core lint verification"
	@echo "  make clean              - Remove build outputs"

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

check-licenses:
	$(PYTHON) tools/check_licenses.py

check-privacy:
	$(PYTHON) tools/check_privacy.py

check-media: $(BUILD_DIR)
	$(PYTHON) tools/check_nimbus_media.py --media-dir "$(NIMBUS_MEDIA_DIR)" --out-dir $(BUILD_DIR)

test-smoke-g2: $(BUILD_DIR)
	$(IVERILOG) -DSIMULATION -g2005 -o $(BUILD_DIR)/tb_smoke_g2.vvp \
		rtl/boards/g2/smoke_g2_top.v sim/tb/tb_smoke_g2.v
	$(VVP) $(BUILD_DIR)/tb_smoke_g2.vvp

test-cores-lint:
	$(VERILATOR) --lint-only -DSIMULATION $(VERILATOR_WARNS) --top-module Next186_CPU $(NEXT186_SRCS)
	$(VERILATOR) --lint-only -DSIMULATION $(VERILATOR_WARNS) $(HAZARD3_INC) --top-module hazard3_cpu_2port $(HAZARD3_SRCS)
	$(VERILATOR) --lint-only -DSIMULATION $(VERILATOR_WARNS) --top-module g2_video_clkgen rtl/boards/g2/g2_video_clkgen.v

test-m0: check-licenses check-privacy test-smoke-g2 test-cores-lint

test-m1-unit: $(BUILD_DIR)
	$(IVERILOG) -DSIMULATION -g2005 -o $(BUILD_DIR)/tb_nimbus_m1_unit.vvp \
		rtl/nimbus/nimbus_pcb186.v \
		rtl/nimbus/nimbus_irq_ctrl.v \
		rtl/nimbus/nimbus_ipc.v \
		rtl/nimbus/nimbus_sio.v \
		rtl/nimbus/nimbus_mmu_mem.v \
		sim/tb/tb_nimbus_m1_unit.v
	$(VVP) $(BUILD_DIR)/tb_nimbus_m1_unit.vvp

test-m1-bios-boot: $(BUILD_DIR)
	$(VERILATOR) --cc --exe --build -j 4 -DSIMULATION $(VERILATOR_WARNS) \
		--Mdir $(BUILD_DIR)/obj_m1_boot --top-module nimbus_core \
		$(NIMBUS_M1_SRCS) sim/verilator/tb_nimbus_m1_boot.cpp
	$(BUILD_DIR)/obj_m1_boot/Vnimbus_core $(BUILD_DIR)/nimbus_v132f.rom 2500000
	$(BUILD_DIR)/obj_m1_boot/Vnimbus_core $(BUILD_DIR)/nimbus_v131a.rom 2500000
	$(BUILD_DIR)/obj_m1_boot/Vnimbus_core $(BUILD_DIR)/nimbus_v140d.rom 6000000

test-m1: check-licenses check-privacy test-m1-unit test-m1-bios-boot

test-m2-vga-unit: $(BUILD_DIR)
	$(IVERILOG) -DSIMULATION -g2005 -o $(BUILD_DIR)/tb_nimbus_vga_unit.vvp \
		rtl/video/nimbus_osd_font.v rtl/nimbus/nimbus_vga.v sim/tb/tb_nimbus_vga_unit.v
	$(VVP) $(BUILD_DIR)/tb_nimbus_vga_unit.vvp

test-m2-verilator: $(BUILD_DIR)
	$(VERILATOR) --cc --exe --build -j 4 -DSIMULATION $(VERILATOR_WARNS) \
		--Mdir $(BUILD_DIR)/obj_m2_video --top-module nimbus_m2_sim_top \
		$(NIMBUS_M2_SRCS) sim/tb/nimbus_m2_sim_top.v sim/verilator/tb_nimbus_m2_video.cpp
	$(BUILD_DIR)/obj_m2_video/Vnimbus_m2_sim_top $(BUILD_DIR)/nimbus_v132f.rom $(BUILD_DIR)/m2_nimbus_1280x1024.ppm

test-m2: check-licenses check-privacy test-m2-vga-unit test-m2-verilator

test-m3-unit: $(BUILD_DIR)
	$(IVERILOG) -DSIMULATION -g2005 -o $(BUILD_DIR)/tb_nimbus_m3_unit.vvp \
		rtl/nimbus/nimbus_ay8910.v \
		rtl/nimbus/nimbus_mouse_js.v \
		rtl/nimbus/nimbus_via6522.v \
		rtl/nimbus/nimbus_fdc_if.v \
		rtl/nimbus/nimbus_sasi_if.v \
		sim/tb/tb_nimbus_m3_unit.v
	$(VVP) $(BUILD_DIR)/tb_nimbus_m3_unit.vvp

test-m3-welcome-boot: $(BUILD_DIR)
	$(VERILATOR) --cc --exe --build -j 4 -O3 -CFLAGS "-O3" -DSIMULATION $(VERILATOR_WARNS) \
		--Mdir $(BUILD_DIR)/obj_m3_welcome --top-module nimbus_machine \
		$(NIMBUS_M3_SRCS) sim/verilator/tb_nimbus_m3_welcome.cpp
	$(BUILD_DIR)/obj_m3_welcome/Vnimbus_machine $(BUILD_DIR)/nimbus_v132f.rom $(BUILD_DIR)/nimbus_welcome_raw.img $(BUILD_DIR)/m3_welcome_v132f.ppm 85000000
	$(BUILD_DIR)/obj_m3_welcome/Vnimbus_machine $(BUILD_DIR)/nimbus_v131a.rom $(BUILD_DIR)/nimbus_welcome_raw.img $(BUILD_DIR)/m3_welcome_v131a.ppm 85000000
	$(BUILD_DIR)/obj_m3_welcome/Vnimbus_machine $(BUILD_DIR)/nimbus_v140d.rom $(BUILD_DIR)/nimbus_welcome_raw.img $(BUILD_DIR)/m3_welcome_v140d.ppm 85000000

test-m3: check-licenses check-privacy test-m3-unit test-m3-welcome-boot

clean:
	rm -rf $(BUILD_DIR) obj_dir
