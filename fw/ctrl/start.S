/* SPDX-License-Identifier: GPL-3.0-or-later */
/* PanoNimbus Hazard3 RV32IMC Control Plane Startup */

    .section .text.start, "ax"
    .global _start
_start:
    la      sp, __stack_top
    /* Copy .data from LMA to VMA when running XIP (e.g. G1 LPDDR -> BRAM) */
    la      t0, __sidata
    la      t1, __sdata
    la      t2, __edata
    beq     t0, t1, 2f
1:
    bgeu    t1, t2, 2f
    lw      t3, 0(t0)
    sw      t3, 0(t1)
    addi    t0, t0, 4
    addi    t1, t1, 4
    j       1b
2:
    la      t0, __bss_start
    la      t1, __bss_end
3:
    bgeu    t0, t1, 4f
    sw      zero, 0(t0)
    addi    t0, t0, 4
    j       3b
4:
    call    main
5:
    j       5b
