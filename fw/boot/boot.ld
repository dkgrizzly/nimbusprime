/* SPDX-License-Identifier: GPL-3.0-or-later */
/* NimbusPrime Stage-1 Bootloader Linker Script (2 KB code/rodata in 8 KB boot_sram) */

OUTPUT_ARCH(riscv)
ENTRY(_start)

MEMORY
{
    BOOT (rwx) : ORIGIN = 0x00000000, LENGTH = 2K
}

SECTIONS
{
    .text : {
        *(.text.start)
        *(.text*)
        *(.rodata*)
        . = ALIGN(4);
    } > BOOT

    .data : {
        . = ALIGN(4);
        *(.data*)
        . = ALIGN(4);
    } > BOOT

    .bss (NOLOAD) : {
        . = ALIGN(4);
        __bss_start = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > BOOT

    __stack_top = 0x00002000;
}
