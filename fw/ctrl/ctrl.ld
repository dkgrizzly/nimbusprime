/* SPDX-License-Identifier: GPL-3.0-or-later */
/* PanoNimbus Hazard3 RV32IC Control Plane Linker Script (128 KB Dual-Port BRAM TCM) */

ENTRY(_start)

MEMORY {
    TCM (rwx) : ORIGIN = 0x00000000, LENGTH = 128K
}

SECTIONS {
    .text : {
        KEEP(*(.text.start))
        *(.text .text.*)
        *(.rodata .rodata.*)
    } > TCM

    .data : ALIGN(4) {
        *(.data .data.*)
        *(.sdata .sdata.*)
    } > TCM

    .bss (NOLOAD) : ALIGN(4) {
        __bss_start = .;
        *(.bss .bss.*)
        *(.sbss .sbss.*)
        *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > TCM

    __stack_top = ORIGIN(TCM) + LENGTH(TCM);
}
