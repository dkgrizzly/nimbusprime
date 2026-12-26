# SPDX-License-Identifier: GPL-3.0-or-later
# PanoNimbus — Top-Level Build & Verification Makefile (G2 Rev B default, G2 Rev C optional)

SHELL := /bin/bash

BOARD            ?= g2b
BIOS_VER         ?= v1.32f
DDR2_CLK_MHZ     ?= 100
TCM_KB           ?= 128
NIMBUS_MEDIA_DIR ?=

ifeq ($(TCM_KB),64)
  TCM_ADDR_BITS := 14
  TCM_WORDS     := 16384
  TCM_LD        := fw/ctrl/ctrl_64k.ld
else
  TCM_ADDR_BITS := 15
  TCM_WORDS     := 32768
  TCM_LD        := fw/ctrl/ctrl.ld
endif

ifeq ($(BOARD),g2c)
  FPGA_PART := xc6slx100-3-fgg484
else
  FPGA_PART := xc6slx150-2-fgg484
endif

BOARD_UCF      := constraints/pano_g2.ucf
SMOKE_UCF      := constraints/smoke_g2.ucf
ISE_SETTINGS   ?= /opt/Xilinx/14.7/ISE_DS/settings64.sh
YOSYS          ?= yosys
IVERILOG       ?= iverilog
VVP            ?= vvp
VERILATOR      ?= verilator
PYTHON         ?= python3
RV_PREFIX      ?= riscv64-unknown-elf-
RV_GCC         := $(RV_PREFIX)gcc
RV_OBJCOPY     := $(RV_PREFIX)objcopy
RV_SIZE        := $(RV_PREFIX)size
RV_ARCH        := -march=rv32ic_zicsr -mabi=ilp32
RV_ARCH_G1     := -march=rv32ic_zicsr_zifencei -mabi=ilp32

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
	rtl/nimbus/nimbus_ibm_util.v \
	rtl/nimbus/nimbus_machine.v

CTRL_FW_G1_SRCS := \
	fw/ctrl/start.S \
	fw/ctrl/board_init.c \
	fw/ctrl/spi_flash.c \
	fw/ctrl/blk_srv.c \
	fw/ctrl/fpu8087.c \
	fw/ctrl/usb_isp1760_g1.c \
	fw/ctrl/kvm_osd.c \
	fw/ctrl/net_eth.c \
	fw/ctrl/main.c

BOOT_G1_SRCS := \
	fw/boot_g1/start_g1.S \
	fw/boot_g1/boot_g1.c

CTRL_FW_SRCS := \
	fw/ctrl/start.S \
	fw/ctrl/board_init.c \
	fw/ctrl/spi_flash.c \
	fw/ctrl/blk_srv.c \
	fw/ctrl/fpu8087.c \
	fw/ctrl/usb_host.c \
	fw/ctrl/kvm_osd.c \
	fw/ctrl/net_eth.c \
	fw/ctrl/main.c

SOC_SRCS := \
	$(HAZARD3_SRCS) \
	$(NIMBUS_M3_SRCS) \
	rtl/mem/boot_sram.v \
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
	rtl/usb/ulpi_usb_host.v \
	rtl/soc/ddr2_arbiter.v \
	rtl/soc/nimbus_ahb_bridge.v \
	rtl/soc/panonimbus_soc.v

G1_SOC_SRCS := \
	$(HAZARD3_SRCS) \
	$(NIMBUS_M3_SRCS) \
	rtl/mem/boot_sram.v \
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
	rtl/usb/isp1760_bridge.v \
	rtl/boards/g1/icache_g1.v \
	rtl/boards/g1/lpddr_arbiter.v \
	rtl/soc/nimbus_ahb_bridge.v \
	rtl/soc/panonimbus_g1_soc.v

G1_TOP_SRCS := \
	$(G1_SOC_SRCS) \
	rtl/mem/lpddr_phy_s3e.v \
	rtl/mem/lpddr_ctrl.v \
	rtl/boards/g1/g1_clock_reset.v \
	rtl/boards/g1/panonimbus_g1_top.v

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

.PHONY: help check-licenses check-privacy check-media test-smoke-g2 test-cores-lint test-m0 test-m1-unit test-m1-bios-boot test-m1 test-m2-vga-unit test-m2-verilator test-m2 test-m3-unit test-m3-welcome-boot test-m3 ctrl-fw boot-g1-fw ctrl-fw-g1 test-m4-soc test-m4-g2-elab test-m4 test-m5-eth test-m5 test-m6-pack yosys-g2b yosys-g2c ise-g2b ise-g2c bit-g2b bit-g2c yosys-g1 ise-g1 bit-g1 spi-over-jtag-g1 pack-flash pack-flash-g1 test-m12-pack-g1 test-m6 test-m7-unit test-m7-soc test-m7 test-m8-g1-core test-m9-g1-elab test-m10-g1-soc clean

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

ctrl-fw: $(BUILD_DIR) $(CTRL_FW_SRCS) $(TCM_LD) fw/ctrl/regs.h
	$(RV_GCC) $(RV_ARCH) -Os -ffreestanding -nostdlib -Wall -Wextra -Werror \
		-Wl,--no-warn-rwx-segments \
		-Ifw/ctrl -T $(TCM_LD) $(CTRL_FW_SRCS) -lgcc -o $(BUILD_DIR)/ctrl_fw.elf
	$(RV_OBJCOPY) -O binary $(BUILD_DIR)/ctrl_fw.elf $(BUILD_DIR)/ctrl_fw.bin
	$(RV_SIZE) $(BUILD_DIR)/ctrl_fw.elf
	$(PYTHON) tools/bin2hex32.py -o $(BUILD_DIR)/ctrl_fw.hex --words $(TCM_WORDS) $(BUILD_DIR)/ctrl_fw.bin

boot-g1-fw: $(BUILD_DIR) $(BOOT_G1_SRCS) fw/boot_g1/boot_g1.ld
	$(RV_GCC) $(RV_ARCH_G1) -Os -ffreestanding -nostdlib -Wall -Wextra -Werror \
		-Wl,--no-warn-rwx-segments \
		-T fw/boot_g1/boot_g1.ld $(BOOT_G1_SRCS) -lgcc -o $(BUILD_DIR)/boot_g1.elf
	$(RV_OBJCOPY) -O binary $(BUILD_DIR)/boot_g1.elf $(BUILD_DIR)/boot_g1.bin
	$(RV_SIZE) $(BUILD_DIR)/boot_g1.elf
	$(PYTHON) tools/bin2hex32.py -o $(BUILD_DIR)/boot_g1.hex --words 2048 $(BUILD_DIR)/boot_g1.bin

ctrl-fw-g1: $(BUILD_DIR) $(CTRL_FW_G1_SRCS) fw/ctrl/ctrl_g1.ld fw/ctrl/regs.h
	$(RV_GCC) $(RV_ARCH_G1) -DTARGET_G1 -Os -ffreestanding -nostdlib -Wall -Wextra -Werror \
		-Wl,--no-warn-rwx-segments \
		-Ifw/ctrl -T fw/ctrl/ctrl_g1.ld $(CTRL_FW_G1_SRCS) -lgcc -o $(BUILD_DIR)/ctrl_fw_g1.elf
	$(RV_OBJCOPY) -O binary $(BUILD_DIR)/ctrl_fw_g1.elf $(BUILD_DIR)/ctrl_fw_g1.bin
	$(RV_SIZE) $(BUILD_DIR)/ctrl_fw_g1.elf

test-m4-soc: ctrl-fw
	$(PYTHON) tools/mk_sim_usb_fat.py $(BUILD_DIR)/m4_usb_fat.hex
	$(VERILATOR) --cc --exe --build -j 4 -O2 -CFLAGS "-O2 -std=c++17" -DSIMULATION \
		$(VERILATOR_WARNS) $(HAZARD3_INC) -GBOOT_ADDR_BITS=$(TCM_ADDR_BITS) \
		--Mdir $(BUILD_DIR)/obj_m4_soc --top-module panonimbus_m4_sim_top \
		$(SOC_SRCS) sim/models/ulpi_hs_hub_model.v \
		sim/tb/panonimbus_m4_sim_top.v sim/verilator/tb_panonimbus_m4_soc.cpp
	$(BUILD_DIR)/obj_m4_soc/Vpanonimbus_m4_sim_top

test-m4-g2-elab: ctrl-fw
	$(VERILATOR) --lint-only --no-timing -DSIMULATION $(VERILATOR_WARNS) -Wno-STMTDLY -Wno-MULTIDRIVEN \
		$(HAZARD3_INC) -GBOOT_ADDR_BITS=$(TCM_ADDR_BITS) --top-module panonimbus_g2_top \
		$(SOC_SRCS) rtl/mem/ddr2_phy_s6.v rtl/mem/ddr2_ctrl.v \
		rtl/boards/g2/g2_clock_reset.v rtl/boards/g2/g2_video_clkgen.v \
		rtl/boards/g2/g2_audio_clkgen.v rtl/boards/g2/dvi_ch7301_tx.v \
		rtl/boards/g2/panonimbus_g2_top.v
	@echo "PASS: panonimbus_g2_top (G2 Rev B / Rev C) elaborated cleanly!"

test-m4: check-licenses check-privacy test-m4-g2-elab test-m4-soc

test-m5-eth: ctrl-fw
	$(PYTHON) tools/mk_sim_usb_fat.py $(BUILD_DIR)/m4_usb_fat.hex
	$(VERILATOR) --cc --exe --build -j 4 -O2 -CFLAGS "-O2 -std=c++17" -DSIMULATION \
		$(VERILATOR_WARNS) $(HAZARD3_INC) -GBOOT_ADDR_BITS=$(TCM_ADDR_BITS) \
		--Mdir $(BUILD_DIR)/obj_m5_eth --top-module panonimbus_m4_sim_top \
		$(SOC_SRCS) sim/models/ulpi_hs_hub_model.v \
		sim/tb/panonimbus_m4_sim_top.v sim/verilator/tb_panonimbus_m5_eth.cpp
	$(BUILD_DIR)/obj_m5_eth/Vpanonimbus_m4_sim_top

test-m5: check-licenses check-privacy test-m5-eth

test-m7-unit: $(BUILD_DIR)
	$(IVERILOG) -DSIMULATION -g2005 -o $(BUILD_DIR)/tb_nimbus_m7_unit.vvp \
		rtl/nimbus/nimbus_ibm_util.v sim/tb/tb_nimbus_m7_unit.v
	$(VVP) $(BUILD_DIR)/tb_nimbus_m7_unit.vvp

test-m7-soc: ctrl-fw
	$(PYTHON) tools/mk_sim_usb_fat.py $(BUILD_DIR)/m4_usb_fat.hex
	$(VERILATOR) --cc --exe --build -j 4 -O2 -CFLAGS "-O2 -std=c++17" -DSIMULATION \
		$(VERILATOR_WARNS) $(HAZARD3_INC) -GBOOT_ADDR_BITS=$(TCM_ADDR_BITS) \
		--Mdir $(BUILD_DIR)/obj_m7_soc --top-module panonimbus_m4_sim_top \
		$(SOC_SRCS) sim/models/ulpi_hs_hub_model.v \
		sim/tb/panonimbus_m4_sim_top.v sim/verilator/tb_panonimbus_m7.cpp
	$(BUILD_DIR)/obj_m7_soc/Vpanonimbus_m4_sim_top

test-m7: check-licenses check-privacy test-m7-unit test-m7-soc

test-m8-g1-core: $(BUILD_DIR)
	$(IVERILOG) -DSIMULATION -g2005 -o $(BUILD_DIR)/tb_nimbus_m8_g1_core.vvp \
		rtl/nimbus/nimbus_mmu_mem.v \
		rtl/video/nimbus_osd_font.v \
		rtl/nimbus/nimbus_vga.v \
		rtl/nimbus/nimbus_ay8910.v \
		sim/tb/tb_nimbus_m8_g1_core.v
	$(VVP) $(BUILD_DIR)/tb_nimbus_m8_g1_core.vvp

test-m9-g1-elab:
	$(VERILATOR) --lint-only --no-timing -DSIMULATION $(VERILATOR_WARNS) -Wno-STMTDLY -Wno-MULTIDRIVEN \
		$(HAZARD3_INC) --top-module panonimbus_g1_top $(G1_TOP_SRCS)
	@echo "PASS: panonimbus_g1_top (G1 XC3S1600E-5FGG320C) elaborated cleanly!"

test-m10-g1-soc: boot-g1-fw ctrl-fw-g1
	$(VERILATOR) --cc --exe --build -j 4 -O2 -CFLAGS "-O2 -std=c++17" -DSIMULATION \
		$(VERILATOR_WARNS) $(HAZARD3_INC) --Mdir $(BUILD_DIR)/obj_m10_g1 --top-module panonimbus_g1_sim_top \
		$(G1_SOC_SRCS) sim/tb/panonimbus_g1_sim_top.v sim/verilator/tb_panonimbus_g1_soc.cpp
	$(BUILD_DIR)/obj_m10_g1/Vpanonimbus_g1_sim_top

G2_SYNTH_SRCS := \
	$(SOC_SRCS) \
	rtl/mem/ddr2_phy_s6.v \
	rtl/mem/ddr2_ctrl.v \
	rtl/boards/g2/g2_clock_reset.v \
	rtl/boards/g2/g2_video_clkgen.v \
	rtl/boards/g2/g2_audio_clkgen.v \
	rtl/boards/g2/dvi_ch7301_tx.v \
	rtl/boards/g2/panonimbus_g2_top.v

define YOSYS_SYNTH_G2
	@mkdir -p $(BUILD_DIR)/ise_$(1)
	$(YOSYS) -q -l $(BUILD_DIR)/ise_$(1)/yosys_$(1).log -p "\
		verilog_defines -DTARGET_XC6S -DHAZARD3_NO_ASSERTIONS -DHAZARD3_REGFILE_RAM_STYLE_DISTRIBUTED; \
		read_verilog -defer $(HAZARD3_INC) $(G2_SYNTH_SRCS); \
		chparam -set IS_G2C $(2) -set DDR2_CLK_MHZ $(DDR2_CLK_MHZ) -set BOOT_ADDR_BITS $(TCM_ADDR_BITS) -set CTRL_HEX \"$(CURDIR)/$(BUILD_DIR)/ctrl_fw.hex\" panonimbus_g2_top; \
		synth_xilinx -family xc6s -ise -flatten -nowidelut -top panonimbus_g2_top; \
		delete t:\$$scopeinfo; \
		stat; \
		setundef -zero t:RAMB16* t:RAMB8*; \
		write_edif -pvector ang $(BUILD_DIR)/ise_$(1)/panonimbus_$(1).edif"
	$(PYTHON) tools/fix_xilinx_edif.py $(BUILD_DIR)/ise_$(1)/panonimbus_$(1).edif
	@echo "=== PanoNimbus $(1) Synthesis Summary ==="
	@grep -E "Number of cells:|LUT|FD|RAMB16|RAMB8|DSP48|PLL_BASE|DCM_" $(BUILD_DIR)/ise_$(1)/yosys_$(1).log | tail -n 30
endef

define ISE_PAR_G2
	set -e; source "$(ISE_SETTINGS)" >/dev/null 2>&1; \
	cd $(BUILD_DIR)/ise_$(1) && \
	ngdbuild -aul -p $(2) -uc ../../$(BOARD_UCF) panonimbus_$(1).edif panonimbus_$(1).ngd && \
	map -p $(2) -pr b -ol high -xe n -register_duplication on -w -o panonimbus_$(1)_map.ncd panonimbus_$(1).ngd panonimbus_$(1).pcf && \
	par -ol high -xe n -w panonimbus_$(1)_map.ncd panonimbus_$(1).ncd panonimbus_$(1).pcf && \
	trce -v 3 -s $(3) -n 5 -fastpaths panonimbus_$(1).ncd panonimbus_$(1).pcf -o panonimbus_$(1).twr && \
	bitgen -w -g Binary:Yes -g StartupClk:Cclk -g ConfigRate:26 -g Compress panonimbus_$(1).ncd panonimbus_$(1).bit panonimbus_$(1).pcf && \
	$(PYTHON) ../../tools/bit2bin.py panonimbus_$(1).bit -o ../panonimbus_$(1).bin
	@grep -E "Timing errors:|0 errors|ERROR" $(BUILD_DIR)/ise_$(1)/panonimbus_$(1).twr | head -n 10 || true
endef

yosys-g2b: ctrl-fw
	$(call YOSYS_SYNTH_G2,g2b,0)

yosys-g2c: ctrl-fw
	$(call YOSYS_SYNTH_G2,g2c,1)

ise-g2b: $(BOARD_UCF)
	$(call ISE_PAR_G2,g2b,xc6slx150-2-fgg484,2)

ise-g2c: $(BOARD_UCF)
	$(call ISE_PAR_G2,g2c,xc6slx100-3-fgg484,3)

bit-g2b: yosys-g2b ise-g2b

bit-g2c: yosys-g2c ise-g2c

G1_PART := xc3s1600e-5-fg320

yosys-g1: boot-g1-fw
	@mkdir -p $(BUILD_DIR)/ise_g1
	$(YOSYS) -q -l $(BUILD_DIR)/ise_g1/yosys_g1.log -p "\
		verilog_defines -DHAZARD3_NO_ASSERTIONS -DHAZARD3_REGFILE_RAM_STYLE_DISTRIBUTED; \
		read_verilog -defer $(HAZARD3_INC) $(G1_TOP_SRCS); \
		chparam -set BOOT_HEX \"$(CURDIR)/$(BUILD_DIR)/boot_g1.hex\" panonimbus_g1_top; \
		synth_xilinx -family xc3se -ise -flatten -nowidelut -top panonimbus_g1_top; \
		delete t:\$$scopeinfo; \
		stat; \
		setundef -zero t:RAMB16*; \
		write_edif -pvector ang $(BUILD_DIR)/ise_g1/panonimbus_g1.edif"
	$(PYTHON) tools/fix_xilinx_edif.py $(BUILD_DIR)/ise_g1/panonimbus_g1.edif
	@echo "=== PanoNimbus g1 Synthesis Summary ==="
	@grep -E "Number of cells:|LUT|FD|RAMB16|MULT18X18|DCM_SP|RAM16X1D" $(BUILD_DIR)/ise_g1/yosys_g1.log | tail -n 30

ise-g1: constraints/pano_g1.ucf
	set -e; source "$(ISE_SETTINGS)" >/dev/null 2>&1; \
	cd $(BUILD_DIR)/ise_g1 && \
	ngdbuild -aul -p $(G1_PART) -uc ../../constraints/pano_g1.ucf panonimbus_g1.edif panonimbus_g1.ngd && \
	map -p $(G1_PART) -timing -ol high -xe n -register_duplication on -pr b -w -o panonimbus_g1_map.ncd panonimbus_g1.ngd panonimbus_g1.pcf && \
	par -ol high -xe n -w panonimbus_g1_map.ncd panonimbus_g1.ncd panonimbus_g1.pcf && \
	trce -v 3 -s 5 -n 5 -fastpaths panonimbus_g1.ncd panonimbus_g1.pcf -o panonimbus_g1.twr && \
	bitgen -w -g Binary:Yes -g StartupClk:Cclk -g Compress panonimbus_g1.ncd panonimbus_g1.bit panonimbus_g1.pcf && \
	$(PYTHON) ../../tools/bit2bin.py panonimbus_g1.bit -o ../panonimbus_g1.bin
	@grep -E "Timing errors:|0 errors|ERROR" $(BUILD_DIR)/ise_g1/panonimbus_g1.twr | head -n 10 || true

bit-g1: yosys-g1 ise-g1

spi-over-jtag-g1: $(BUILD_DIR) rtl/boards/g1/spi_over_jtag_g1.v constraints/spi_over_jtag_g1.ucf
	@mkdir -p $(BUILD_DIR)/spi_jtag_g1/xst/projnav.tmp
	@printf "verilog work \"../../rtl/boards/g1/spi_over_jtag_g1.v\"\n" > $(BUILD_DIR)/spi_jtag_g1/spi_over_jtag_g1.prj
	@printf "set -tmpdir \"xst/projnav.tmp\"\nset -xsthdpdir \"xst\"\nrun -ifn spi_over_jtag_g1.prj -ifmt mixed -ofn spi_over_jtag_g1 -ofmt NGC -p $(G1_PART) -top spi_over_jtag_g1 -opt_mode Speed -opt_level 1 -use_new_parser yes\n" > $(BUILD_DIR)/spi_jtag_g1/spi_over_jtag_g1.xst
	set -e; source "$(ISE_SETTINGS)" >/dev/null 2>&1; \
	cd $(BUILD_DIR)/spi_jtag_g1 && \
	xst -ifn spi_over_jtag_g1.xst -ofn spi_over_jtag_g1.syr && \
	ngdbuild -p $(G1_PART) -uc ../../constraints/spi_over_jtag_g1.ucf spi_over_jtag_g1.ngc spi_over_jtag_g1.ngd && \
	map -p $(G1_PART) -pr b -w -o spi_over_jtag_g1_map.ncd spi_over_jtag_g1.ngd spi_over_jtag_g1.pcf && \
	par -w spi_over_jtag_g1_map.ncd spi_over_jtag_g1.ncd spi_over_jtag_g1.pcf && \
	bitgen -w -g StartupClk:JtagClk spi_over_jtag_g1.ncd ../spi_over_jtag_g1.bit spi_over_jtag_g1.pcf
	@ls -lh $(BUILD_DIR)/spi_over_jtag_g1.bit

test-m6-pack:
	$(PYTHON) tools/test_m6_pack.py

test-m12-pack-g1: ctrl-fw-g1
	$(PYTHON) tools/test_m12_pack_g1.py

pack-flash-g1: ctrl-fw-g1
	$(PYTHON) tools/mk_flash_g1.py --flash-mb 1 \
		--fw $(BUILD_DIR)/ctrl_fw_g1.bin \
		--bios v1.32f=$(BUILD_DIR)/nimbus_v132f.rom \
		$(if $(wildcard $(BUILD_DIR)/panonimbus_g1.bin),--bit $(BUILD_DIR)/panonimbus_g1.bin,) \
		-o $(BUILD_DIR)/panonimbus_g1_1mb.bin
	$(PYTHON) tools/mk_flash_g1.py --flash-mb 4 \
		--fw $(BUILD_DIR)/ctrl_fw_g1.bin \
		--bios v1.32f=$(BUILD_DIR)/nimbus_v132f.rom \
		--bios v1.31a=$(BUILD_DIR)/nimbus_v131a.rom \
		--bios v1.40d=$(BUILD_DIR)/nimbus_v140d.rom \
		$(if $(wildcard $(BUILD_DIR)/panonimbus_g1.bin),--bit $(BUILD_DIR)/panonimbus_g1.bin,) \
		-o $(BUILD_DIR)/panonimbus_g1_4mb.bin

pack-flash:
	$(PYTHON) tools/mk_flash_g2.py --board g2b \
		--bios v1.32f=$(BUILD_DIR)/nimbus_v132f.rom \
		--bios v1.31a=$(BUILD_DIR)/nimbus_v131a.rom \
		--bios v1.40d=$(BUILD_DIR)/nimbus_v140d.rom \
		$(if $(wildcard $(BUILD_DIR)/panonimbus_g2b.bin),--bit $(BUILD_DIR)/panonimbus_g2b.bin,) \
		-o $(BUILD_DIR)/panonimbus_g2b_multiboot.bin
	$(PYTHON) tools/mk_flash_g2.py --board g2c \
		--bios v1.32f=$(BUILD_DIR)/nimbus_v132f.rom \
		--bios v1.31a=$(BUILD_DIR)/nimbus_v131a.rom \
		--bios v1.40d=$(BUILD_DIR)/nimbus_v140d.rom \
		$(if $(wildcard $(BUILD_DIR)/panonimbus_g2c.bin),--bit $(BUILD_DIR)/panonimbus_g2c.bin,) \
		-o $(BUILD_DIR)/panonimbus_g2c_multiboot.bin

test-m6: check-licenses check-privacy test-m6-pack

clean:
	rm -rf $(BUILD_DIR) obj_dir
