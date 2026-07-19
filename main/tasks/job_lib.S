#include <xtensa/coreasm.h>

    .section .iram1.text
    .align  16
    .global job_run_loop
    .type   job_run_loop, @function

job_run_loop:
    entry   a1, 48          
    l32i    a4, a2, 84
    l32i    a7, a2, 64

    j       loop_entry_point
    .align  16
loop_entry_point:
loop_start_safe:
    bgeu    a7, a3, exit_safe
    l32i    a6, a2, 0      
    s32i    a6, a4, 0 
    l32i    a6, a2, 4      
    s32i    a6, a4, 4
    l32i    a6, a2, 8
    s32i    a6, a4, 8
    l32i    a6, a2, 12
    s32i    a6, a4, 12
    l32i    a6, a2, 16
    s32i    a6, a4, 16
    l32i    a6, a2, 20
    s32i    a6, a4, 20
    l32i    a6, a2, 24
    s32i    a6, a4, 24
    l32i    a6, a2, 28
    s32i    a6, a4, 28
    memw
    l32i    a5, a2, 88
    movi    a6, 1
    s32i    a6, a5, 0
    memw
    nop
    l32i    a5, a2, 72
    l32i    a6, a2, 76
    s32i    a5, a4, 0
    s32i    a6, a4, 4 
    l32i    a5, a2, 80
    s32i    a5, a4, 8
    addi    a7, a7, 1
    s32i    a7, a4, 12
    movi    a5, 0x80
    slli    a5, a5, 24      
    s32i    a5, a4, 16
    movi    a5, 0 
    s32i    a5, a4, 20
    s32i    a5, a4, 24
    s32i    a5, a4, 28
    s32i    a5, a4, 32
    s32i    a5, a4, 36
    s32i    a5, a4, 40
    s32i    a5, a4, 44
    s32i    a5, a4, 48
    s32i    a5, a4, 52
    s32i    a5, a4, 56
    movi    a5, 0x280
    s32i    a5, a4, 60      
    l32i    a5, a2, 100
11: nop
    l32i    a6, a5, 0      
    bnez    a6, 11b
    l32i    a5, a2, 92
    movi    a6, 1
    s32i    a6, a5, 0
    memw
    nop; nop;
    nop; nop;
    movi    a5, 0x80
    slli    a5, a5, 24
    s32i    a5, a4, 32
    movi    a5, 0x100
    s32i    a5, a4, 60
    l32i    a5, a2, 100
12: l32i    a6, a5, 0       
    bnez    a6, 12b
    l32i    a5, a2, 96
    s32i    a6, a5, 0 
    memw
    nop;
    l32i    a5, a2, 100
13: l32i    a6, a5, 0       
    bnez    a6, 13b
    l32i    a5, a2, 88
    movi    a6, 1
    s32i    a6, a5, 0
    memw
    nop
    l32i    a6, a2, 32
    s32i    a6, a4, 32
    l32i    a6, a2, 36
    s32i    a6, a4, 36
    l32i    a6, a2, 40
    s32i    a6, a4, 40 
    l32i    a6, a2, 44
    s32i    a6, a4, 44
    l32i    a6, a2, 48
    s32i    a6, a4, 48
    l32i    a6, a2, 52
    s32i    a6, a4, 52
    l32i    a6, a2, 56
    s32i    a6, a4, 56 
    l32i    a6, a2, 60
    s32i    a6, a4, 60
    l32i    a5, a2, 100
14: l32i    a6, a5, 0       
    bnez    a6, 14b
    l32i    a5, a2, 96
    s32i    a6, a5, 0 
    memw
    nop;
    l32i    a5, a2, 100
15: l32i    a6, a5, 0       
    bnez    a6, 15b
    l32i    a5, a4, 28
    extui   a6, a5, 0, 16
    bnez    a6, loop_start_safe
    extui   a6, a5, 20, 4
    bnez    a6, loop_start_safe
exit_safe:
    s32i    a7, a2, 64
    memw
    retw