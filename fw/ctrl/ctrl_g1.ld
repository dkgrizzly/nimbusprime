/* SPDX-License-Identifier: GPL-3.0-or-later */
/* PanoNimbus G1 Stage-2 Control Plane Linker Script (LPDDR XIP + 6 KB BRAM Data/Stack) */

OUTPUT_ARCH(riscv)
ENTRY(_start)

MEMORY
{
    LPDDR_TEXT (rx)  : ORIGIN = 0x80190000, LENGTH = 448K
    BRAM_DATA  (rwx) : ORIGIN = 0x00000800, LENGTH = 6K
}

SECTIONS
{
    .text : {
        KEEP(*(.text.start))
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
    } > LPDDR_TEXT

    __sidata = LOADADDR(.data);

    .data : ALIGN(4) {
        __sdata = .;
        *(.data .data.*)
        *(.sdata .sdata.*)
        . = ALIGN(4);
        __edata = .;
    } > BRAM_DATA AT > LPDDR_TEXT

    .bss (NOLOAD) : ALIGN(4) {
        __bss_start = .;
        *(.bss .bss.*)
        *(.sbss .sbss.*)
        *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > BRAM_DATA

    __stack_top = ORIGIN(BRAM_DATA) + LENGTH(BRAM_DATA);
}
