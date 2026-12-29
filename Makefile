# SPDX-License-Identifier: GPL-3.0-or-later
# NimbusPrime — Tang Primer 20K Dock Build & Verification Makefile

SHELL := /bin/bash

GOWIN_SH       ?= /opt/gowin/IDE/bin/gw_sh
GOWIN_ENV      ?= QT_QPA_PLATFORM=offscreen LD_PRELOAD=/lib/x86_64-linux-gnu/libfreetype.so.6
IVERILOG       ?= iverilog
VVP            ?= vvp
VERILATOR      ?= verilator
PYTHON         ?= python3
RV_PREFIX      ?= riscv64-unknown-elf-
RV_GCC         := $(RV_PREFIX)gcc
RV_OBJCOPY     := $(RV_PREFIX)objcopy
RV_SIZE        := $(RV_PREFIX)size
RV_ARCH        := -march=rv32ic_zicsr_zifencei -mabi=ilp32
NIMBUS_MEDIA_DIR ?=
VIDEO_MODE     ?= 2
ENABLE_FPU     ?= 0
OPENFPGALOADER ?= openFPGALoader

BUILD_DIR      := build
TP20K_FS       := $(BUILD_DIR)/gowin_tp20k/nimbusprime_tp20k/impl/pnr/nimbusprime_tp20k.fs
TP20K_BIN      := $(BUILD_DIR)/gowin_tp20k/nimbusprime_tp20k/impl/pnr/nimbusprime_tp20k.bin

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
	rtl/nimbus/nimbus_vga.v

NIMBUS_M3_SRCS := \
	$(NIMBUS_M2_SRCS) \
	rtl/mem/dp_bram_512x8.v \
	rtl/nimbus/nimbus_ay8910.v \
	rtl/nimbus/nimbus_mouse_js.v \
	rtl/nimbus/nimbus_via6522.v \
	rtl/nimbus/nimbus_fdc_if.v \
	rtl/nimbus/nimbus_sasi_if.v \
	rtl/nimbus/nimbus_ibm_util.v \
	rtl/nimbus/nimbus_machine.v

TP20K_SMOKE_SRCS := \
	rtl/boards/tp20k/tp20k_clock_reset.v \
	rtl/boards/tp20k/dvi_tx_gowin.v \
	rtl/boards/tp20k/smoke_tp20k_top.v

QUICKDDR3_SRCS := \
	rtl/third_party/quickddr3/ddr3_phy_gw2a.v \
	rtl/third_party/quickddr3/ddr3_pll_gw2a.v \
	rtl/third_party/quickddr3/ddr3_calib.v \
	rtl/third_party/quickddr3/ddr3_ctrl_core.v \
	rtl/third_party/quickddr3/ddr3_top.v \
	rtl/third_party/quickddr3/ddr3_async_adapter.v \
	rtl/third_party/quickddr3/quickddr3.v

NIMBUSPRIME_SOC_SRCS := \
	$(HAZARD3_SRCS) \
	$(NIMBUS_M3_SRCS) \
	rtl/mem/boot_sram.v \
	rtl/mem/icache_xip.v \
	rtl/mem/spi_master.v \
	rtl/net/dp_bram_8x32.v \
	rtl/net/eth_crc32.v \
	rtl/net/eth_crc32_2b.v \
	rtl/net/eth_crc32_8b.v \
	rtl/net/eth_mdio.v \
	rtl/net/eth_mac.v \
	rtl/periph/gpio_ctrl.v \
	rtl/periph/timer_irq.v \
	rtl/periph/uart_dbg.v \
	rtl/usb/dp_bram_256x32_cdc.v \
	rtl/usb/ulpi_usb_host.v \
	rtl/soc/ddr3_arbiter.v \
	rtl/soc/nimbus_ahb_bridge.v \
	rtl/soc/nimbusprime_soc.v

TP20K_SOC_SRCS := \
	$(NIMBUSPRIME_SOC_SRCS) \
	$(QUICKDDR3_SRCS) \
	rtl/soc/ddr3_toggle_cdc.v \
	rtl/boards/tp20k/tp20k_clock_reset.v \
	rtl/boards/tp20k/dvi_tx_gowin.v \
	rtl/boards/tp20k/nimbusprime_tp20k_top.v

BUDGET_PROBE_SRCS := \
	$(HAZARD3_SRCS) \
	$(NIMBUS_M3_SRCS) \
	$(QUICKDDR3_SRCS) \
	rtl/mem/boot_sram.v \
	rtl/mem/icache_xip.v \
	rtl/mem/spi_master.v \
	rtl/net/dp_bram_8x32.v \
	rtl/net/eth_crc32.v \
	rtl/net/eth_crc32_2b.v \
	rtl/net/eth_crc32_8b.v \
	rtl/net/eth_mdio.v \
	rtl/net/eth_mac.v \
	rtl/periph/gpio_ctrl.v \
	rtl/periph/timer_irq.v \
	rtl/periph/uart_dbg.v \
	rtl/usb/dp_bram_256x32_cdc.v \
	rtl/usb/ulpi_usb_host.v \
	rtl/soc/ddr3_arbiter.v \
	rtl/soc/nimbus_ahb_bridge.v \
	rtl/boards/tp20k/tp20k_clock_reset.v \
	rtl/boards/tp20k/dvi_tx_gowin.v \
	rtl/boards/tp20k/budget_probe_top.v

VERILATOR_WARNS := -Wno-WIDTH -Wno-WIDTHCONCAT -Wno-UNUSED -Wno-UNOPTFLAT -Wno-CASEINCOMPLETE \
	-Wno-PINMISSING -Wno-LITENDIAN -Wno-BLKSEQ -Wno-INITIALDLY \
	-Wno-SYNCASYNCNET -Wno-CMPCONST -Wno-TIMESCALEMOD

.PHONY: help check-licenses check-privacy check-media test-smoke-tp20k test-cores-lint test-m0 \
	test-m1-unit test-m2-vga-unit test-m2-ddr3 test-m3-eth test-m3-unit test-m4-usb test-m5-soc test-m6-pack test-m7-unit test-m8-fat \
	test-m1-bios-boot test-m2-verilator test-m3-welcome-boot \
	boot-fw ctrl-fw bit-smoke-tp20k bit-tp20k synth-budget-tp20k flash-prep-tp20k flash-sram-tp20k flash-tp20k clean

help:
	@echo "NimbusPrime targets (Tang Primer 20K Dock, GW2A-LV18PG256C8/I7):"
	@echo "  make check-licenses      - Verify GPL-3.0-or-later headers across first-party files"
	@echo "  make check-privacy       - Verify no private IPs, hardware MACs, or local home paths"
	@echo "  make check-media NIMBUS_MEDIA_DIR=/path/to/nimbus - Validate BIOS ROM pairs & disk"
	@echo "  make test-smoke-tp20k    - Run Tang Primer 20K smoke testbench in Icarus Verilog"
	@echo "  make test-cores-lint     - Lint Next186 + Hazard3 + TP20K smoke RTL in Verilator"
	@echo "  make test-m0             - Run full M0 hygiene + smoke + core lint verification"
	@echo "  make test-m5-soc         - Run full NimbusPrime SoC Verilator boot testbench"
	@echo "  make test-m6-pack        - Verify TP20K W25Q32 SPI flash partition packing"
	@echo "  make bit-smoke-tp20k     - Build Tang Primer 20K smoke bitstream with Gowin EDA (gw_sh)"
	@echo "  make bit-tp20k           - Build full NimbusPrime TP20K bitstream with Gowin EDA (gw_sh)"
	@echo "  make flash-prep-tp20k    - Build PNFW/PNCF (and PNRM if ROMs present) flash partitions"
	@echo "  make flash-sram-tp20k    - Load NimbusPrime bitstream into TP20K volatile SRAM via JTAG"
	@echo "  make flash-tp20k         - Program bitstream + PNFW + PNCF (+ PNRM) to TP20K SPI flash"
	@echo "  make synth-budget-tp20k  - Measure GW2A-18C LUT4/FF/BSRAM budget with GowinSynthesis"
	@echo "  make clean               - Remove build outputs"

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

check-licenses:
	$(PYTHON) tools/check_licenses.py

check-privacy:
	$(PYTHON) tools/check_privacy.py

check-media: $(BUILD_DIR)
	$(PYTHON) tools/check_nimbus_media.py --media-dir "$(NIMBUS_MEDIA_DIR)" --out-dir $(BUILD_DIR)

test-smoke-tp20k: $(BUILD_DIR)
	$(IVERILOG) -DSIMULATION -g2005 -o $(BUILD_DIR)/tb_smoke_tp20k.vvp \
		$(TP20K_SMOKE_SRCS) sim/tb/tb_smoke_tp20k.v
	$(VVP) $(BUILD_DIR)/tb_smoke_tp20k.vvp

test-cores-lint:
	$(VERILATOR) --lint-only -DSIMULATION $(VERILATOR_WARNS) --top-module Next186_CPU $(NEXT186_SRCS)
	$(VERILATOR) --lint-only -DSIMULATION $(VERILATOR_WARNS) $(HAZARD3_INC) --top-module hazard3_cpu_2port $(HAZARD3_SRCS)
	$(VERILATOR) --lint-only --no-timing -DSIMULATION $(VERILATOR_WARNS) --top-module smoke_tp20k_top $(TP20K_SMOKE_SRCS)

test-m0: check-licenses check-privacy test-smoke-tp20k test-cores-lint

test-m1-unit: $(BUILD_DIR)
	$(IVERILOG) -DSIMULATION -g2005 -o $(BUILD_DIR)/tb_nimbus_m1_unit.vvp \
		rtl/nimbus/nimbus_pcb186.v \
		rtl/nimbus/nimbus_irq_ctrl.v \
		rtl/nimbus/nimbus_ipc.v \
		rtl/nimbus/nimbus_sio.v \
		rtl/nimbus/nimbus_mmu_mem.v \
		sim/tb/tb_nimbus_m1_unit.v
	$(VVP) $(BUILD_DIR)/tb_nimbus_m1_unit.vvp

test-m2-vga-unit: $(BUILD_DIR)
	$(IVERILOG) -DSIMULATION -g2005 -o $(BUILD_DIR)/tb_nimbus_vga_unit.vvp \
		rtl/video/nimbus_osd_font.v rtl/nimbus/nimbus_vga.v sim/tb/tb_nimbus_vga_unit.v
	$(VVP) $(BUILD_DIR)/tb_nimbus_vga_unit.vvp

test-m2-ddr3: $(BUILD_DIR)
	$(IVERILOG) -DSIMULATION -g2005 -o $(BUILD_DIR)/tb_ddr3_arbiter.vvp \
		rtl/mem/icache_xip.v rtl/soc/ddr3_arbiter.v sim/models/quickddr3_sim.v sim/tb/tb_ddr3_arbiter.v
	$(VVP) $(BUILD_DIR)/tb_ddr3_arbiter.vvp
	$(IVERILOG) -DSIMULATION -g2005 -o $(BUILD_DIR)/tb_ddr3_toggle_cdc.vvp \
		rtl/soc/ddr3_toggle_cdc.v sim/models/quickddr3_sim.v sim/tb/tb_ddr3_toggle_cdc.v
	$(VVP) $(BUILD_DIR)/tb_ddr3_toggle_cdc.vvp

boot-fw: $(BUILD_DIR) fw/boot/start.S fw/boot/boot.c fw/boot/boot.ld
	$(RV_GCC) $(RV_ARCH) -Os -ffreestanding -nostdlib -Wall -Wextra -Werror \
		-Wl,--no-warn-rwx-segments \
		-T fw/boot/boot.ld fw/boot/start.S fw/boot/boot.c -lgcc -o $(BUILD_DIR)/boot.elf
	$(RV_OBJCOPY) -O binary $(BUILD_DIR)/boot.elf $(BUILD_DIR)/boot.bin
	$(RV_SIZE) $(BUILD_DIR)/boot.elf
	$(PYTHON) tools/bin2hex32.py -o $(BUILD_DIR)/boot.hex --words 512 $(BUILD_DIR)/boot.bin

CTRL_SRCS := \
	fw/ctrl/start.S \
	fw/ctrl/board_init.c \
	fw/ctrl/blk_srv.c \
	fw/ctrl/fat_fs.c \
	fw/ctrl/fpu8087.c \
	fw/ctrl/kvm_osd.c \
	fw/ctrl/main.c \
	fw/ctrl/net_eth.c \
	fw/ctrl/sd_spi.c \
	fw/ctrl/spi_flash.c \
	fw/ctrl/usb_host.c

ctrl-fw: $(BUILD_DIR) $(CTRL_SRCS) fw/ctrl/ctrl.ld fw/ctrl/regs.h
	$(RV_GCC) $(RV_ARCH) -Os -ffreestanding -nostdlib -Wall -Wextra -Werror \
		-Wl,--no-warn-rwx-segments \
		-T fw/ctrl/ctrl.ld $(CTRL_SRCS) -lgcc -o $(BUILD_DIR)/ctrl.elf
	$(RV_OBJCOPY) -O binary $(BUILD_DIR)/ctrl.elf $(BUILD_DIR)/ctrl.bin
	$(RV_SIZE) $(BUILD_DIR)/ctrl.elf

test-m3-eth: $(BUILD_DIR)
	$(IVERILOG) -DSIMULATION -g2005 -o $(BUILD_DIR)/tb_eth_rmii.vvp \
		rtl/net/dp_bram_8x32.v \
		rtl/net/eth_crc32.v \
		rtl/net/eth_crc32_2b.v \
		rtl/net/eth_crc32_8b.v \
		rtl/net/eth_mdio.v \
		rtl/net/eth_mac.v \
		sim/tb/tb_eth_rmii.v
	$(VVP) $(BUILD_DIR)/tb_eth_rmii.vvp

test-m3-unit: $(BUILD_DIR)
	$(IVERILOG) -DSIMULATION -g2005 -o $(BUILD_DIR)/tb_nimbus_m3_unit.vvp \
		rtl/mem/dp_bram_512x8.v \
		rtl/nimbus/nimbus_ay8910.v \
		rtl/nimbus/nimbus_mouse_js.v \
		rtl/nimbus/nimbus_via6522.v \
		rtl/nimbus/nimbus_fdc_if.v \
		rtl/nimbus/nimbus_sasi_if.v \
		sim/tb/tb_nimbus_m3_unit.v
	$(VVP) $(BUILD_DIR)/tb_nimbus_m3_unit.vvp

test-m4-usb: $(BUILD_DIR)
	$(IVERILOG) -DSIMULATION -g2005 -o $(BUILD_DIR)/tb_usb_unifying.vvp \
		rtl/usb/dp_bram_256x32_cdc.v \
		rtl/usb/ulpi_usb_host.v \
		sim/tb/tb_usb_unifying.v
	$(VVP) $(BUILD_DIR)/tb_usb_unifying.vvp

test-m5-soc: $(BUILD_DIR) boot-fw ctrl-fw
	$(VERILATOR) --cc --exe --build -j 4 -O3 -CFLAGS "-O3" -DSIMULATION $(VERILATOR_WARNS) $(HAZARD3_INC) \
		--Mdir $(BUILD_DIR)/obj_m5_soc --top-module nimbusprime_sim_top \
		$(NIMBUSPRIME_SOC_SRCS) sim/tb/nimbusprime_sim_top.v sim/verilator/tb_nimbusprime_soc.cpp
	$(BUILD_DIR)/obj_m5_soc/Vnimbusprime_sim_top

test-m7-unit: $(BUILD_DIR)
	$(IVERILOG) -DSIMULATION -g2005 -o $(BUILD_DIR)/tb_nimbus_m7_unit.vvp \
		rtl/nimbus/nimbus_ibm_util.v sim/tb/tb_nimbus_m7_unit.v
	$(VVP) $(BUILD_DIR)/tb_nimbus_m7_unit.vvp

test-m6-pack: ctrl-fw
	$(PYTHON) tools/test_m6_pack_tp20k.py

test-m8-fat: $(BUILD_DIR)
	gcc -O2 -Wall -Wextra -Werror -DFAT_FS_HOST_TEST -o $(BUILD_DIR)/test_fat_fs \
		fw/ctrl/fat_fs.c sim/tests/test_fat_fs.c
	$(BUILD_DIR)/test_fat_fs

test-m1-bios-boot: $(BUILD_DIR)
	$(VERILATOR) --cc --exe --build -j 4 -DSIMULATION $(VERILATOR_WARNS) \
		--Mdir $(BUILD_DIR)/obj_m1_boot --top-module nimbus_core \
		$(NIMBUS_M1_SRCS) sim/verilator/tb_nimbus_m1_boot.cpp
	$(BUILD_DIR)/obj_m1_boot/Vnimbus_core $(BUILD_DIR)/nimbus_v132f.rom 2500000
	$(BUILD_DIR)/obj_m1_boot/Vnimbus_core $(BUILD_DIR)/nimbus_v131a.rom 2500000
	$(BUILD_DIR)/obj_m1_boot/Vnimbus_core $(BUILD_DIR)/nimbus_v140d.rom 6000000

test-m2-verilator: $(BUILD_DIR)
	$(VERILATOR) --cc --exe --build -j 4 -DSIMULATION $(VERILATOR_WARNS) \
		--Mdir $(BUILD_DIR)/obj_m2_video --top-module nimbus_m2_sim_top \
		$(NIMBUS_M2_SRCS) sim/tb/nimbus_m2_sim_top.v sim/verilator/tb_nimbus_m2_video.cpp
	$(BUILD_DIR)/obj_m2_video/Vnimbus_m2_sim_top $(BUILD_DIR)/nimbus_v132f.rom $(BUILD_DIR)/m2_nimbus_1280x1024.ppm

test-m3-welcome-boot: $(BUILD_DIR)
	$(VERILATOR) --cc --exe --build -j 4 -O3 -CFLAGS "-O3" -DSIMULATION $(VERILATOR_WARNS) \
		--Mdir $(BUILD_DIR)/obj_m3_welcome --top-module nimbus_machine \
		$(NIMBUS_M3_SRCS) sim/verilator/tb_nimbus_m3_welcome.cpp
	$(BUILD_DIR)/obj_m3_welcome/Vnimbus_machine $(BUILD_DIR)/nimbus_v132f.rom $(BUILD_DIR)/nimbus_welcome_raw.img $(BUILD_DIR)/m3_welcome_v132f.ppm 85000000
	$(BUILD_DIR)/obj_m3_welcome/Vnimbus_machine $(BUILD_DIR)/nimbus_v131a.rom $(BUILD_DIR)/nimbus_welcome_raw.img $(BUILD_DIR)/m3_welcome_v131a.ppm 85000000
	$(BUILD_DIR)/obj_m3_welcome/Vnimbus_machine $(BUILD_DIR)/nimbus_v140d.rom $(BUILD_DIR)/nimbus_welcome_raw.img $(BUILD_DIR)/m3_welcome_v140d.ppm 85000000

bit-smoke-tp20k: $(BUILD_DIR) $(TP20K_SMOKE_SRCS) constraints/smoke_tp20k.cst constraints/smoke_tp20k.sdc tools/gowin_build.tcl
	GOWIN_TOP=smoke_tp20k_top \
	GOWIN_PROJ=smoke_tp20k \
	GOWIN_OUT_DIR=$(BUILD_DIR)/gowin_smoke \
	GOWIN_SRCS="$(TP20K_SMOKE_SRCS)" \
	GOWIN_CST=constraints/smoke_tp20k.cst \
	GOWIN_SDC=constraints/smoke_tp20k.sdc \
	GOWIN_DEFS="$(if $(filter 2,$(VIDEO_MODE)),VIDEO_MODE_640X512,$(if $(filter 1,$(VIDEO_MODE)),VIDEO_MODE_720P,))" \
	GOWIN_MODE=all \
	$(GOWIN_ENV) $(GOWIN_SH) tools/gowin_build.tcl

bit-tp20k: $(BUILD_DIR) boot-fw $(TP20K_SOC_SRCS) constraints/tang_primer_20k_dock.cst constraints/nimbusprime_tp20k.sdc tools/gowin_build.tcl
	GOWIN_TOP=nimbusprime_tp20k_top \
	GOWIN_PROJ=nimbusprime_tp20k \
	GOWIN_OUT_DIR=$(BUILD_DIR)/gowin_tp20k \
	GOWIN_SRCS="$(TP20K_SOC_SRCS)" \
	GOWIN_CST=constraints/tang_primer_20k_dock.cst \
	GOWIN_SDC=constraints/nimbusprime_tp20k.sdc \
	GOWIN_INC="rtl/third_party/hazard3;rtl/third_party/hazard3/arith" \
	GOWIN_DEFS="$(if $(filter 2,$(VIDEO_MODE)),VIDEO_MODE_640X512,$(if $(filter 1,$(VIDEO_MODE)),VIDEO_MODE_720P,)) $(if $(filter 0,$(ENABLE_FPU)),DISABLE_FPU,)" \
	GOWIN_MODE=all \
	$(GOWIN_ENV) $(GOWIN_SH) tools/gowin_build.tcl

synth-budget-tp20k: $(BUILD_DIR) $(BUDGET_PROBE_SRCS) tools/gowin_build.tcl
	GOWIN_TOP=budget_probe_top \
	GOWIN_PROJ=budget_probe \
	GOWIN_OUT_DIR=$(BUILD_DIR)/gowin_budget \
	GOWIN_SRCS="$(BUDGET_PROBE_SRCS)" \
	GOWIN_INC="rtl/third_party/hazard3;rtl/third_party/hazard3/arith" \
	GOWIN_DEFS="$(if $(filter 0,$(ENABLE_FPU)),DISABLE_FPU,)" \
	GOWIN_MODE=syn \
	$(GOWIN_ENV) $(GOWIN_SH) tools/gowin_build.tcl

flash-prep-tp20k: ctrl-fw
	@bios_args=""; \
	for pair in "v1.32f=$(BUILD_DIR)/nimbus_v132f.rom" "v1.31a=$(BUILD_DIR)/nimbus_v131a.rom" "v1.40d=$(BUILD_DIR)/nimbus_v140d.rom"; do \
		path="$${pair#*=}"; \
		if [ -f "$$path" ]; then bios_args="$$bios_args --bios $$pair"; fi; \
	done; \
	pnrm_opt=""; \
	if [ -n "$$bios_args" ]; then pnrm_opt="--pnrm-out $(BUILD_DIR)/pnrm.bin"; fi; \
	$(PYTHON) tools/mk_flash_tp20k.py \
		--ctrl $(BUILD_DIR)/ctrl.bin \
		--pnfw-out $(BUILD_DIR)/pnfw.bin \
		--pncf-out $(BUILD_DIR)/pncf.bin \
		$$bios_args $$pnrm_opt
	@if [ -f "$(TP20K_BIN)" ]; then \
		sz=$$(wc -c < "$(TP20K_BIN)"); \
		if [ "$$sz" -gt 1835008 ]; then \
			echo "ERROR: $(TP20K_BIN) ($$sz B) exceeds 0x1C0000"; exit 1; \
		fi; \
		echo "Verified $(TP20K_BIN): $$sz B <= 1835008 B (0x1C0000)"; \
	fi

flash-sram-tp20k:
	$(OPENFPGALOADER) -b tangprimer20k $(TP20K_FS)

flash-tp20k: flash-prep-tp20k
	@if [ ! -f "$(TP20K_FS)" ]; then echo "ERROR: Missing $(TP20K_FS); run 'make bit-tp20k' first"; exit 1; fi
	$(OPENFPGALOADER) -b tangprimer20k -f --skip-reset $(TP20K_FS)
	$(OPENFPGALOADER) -b tangprimer20k --external-flash -o 0x1C0000 --skip-reset $(BUILD_DIR)/pnfw.bin
	$(OPENFPGALOADER) -b tangprimer20k --external-flash -o 0x380000 --skip-reset $(BUILD_DIR)/pncf.bin
	@if [ -f "$(BUILD_DIR)/pnrm.bin" ]; then \
		$(OPENFPGALOADER) -b tangprimer20k --external-flash -o 0x300000 --skip-reset $(BUILD_DIR)/pnrm.bin; \
	else \
		echo "NOTE: $(BUILD_DIR)/pnrm.bin not present; supply ROMs via check-media or MicroSD BIOS.ROM"; \
	fi
	$(OPENFPGALOADER) -b tangprimer20k -r

clean:
	rm -rf $(BUILD_DIR) obj_dir
