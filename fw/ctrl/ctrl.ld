/* SPDX-License-Identifier: GPL-3.0-or-later */
/* NimbusPrime Hazard3 RV32IC Control Plane Linker Script (444 KB DDR3 XIP Window) */

ENTRY(_start)

MEMORY {
    RAM (rwx) : ORIGIN = 0x80190000, LENGTH = 444K
}

SECTIONS {
    .text : {
        KEEP(*(.text.start))
        *(.text .text.*)
        *(.rodata .rodata.*)
    } > RAM

    __sidata = LOADADDR(.data);

    .data : ALIGN(4) {
        __sdata = .;
        *(.data .data.*)
        *(.sdata .sdata.*)
        . = ALIGN(4);
        __edata = .;
    } > RAM

    .bss (NOLOAD) : ALIGN(4) {
        __bss_start = .;
        *(.bss .bss.*)
        *(.sbss .sbss.*)
        *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > RAM

    __stack_top = 0x801FF000;
}
