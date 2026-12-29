    .section .text.init,"ax"
    .global _start
# Заголовок payload: +0 прыжок на код, +4 магия "SIB0" (0x30424953)
_start:
    .option push
    .option norvc
    j real_start
    .option pop
    .word 0x30424953
real_start:
    # Вызвали нас из загрузчика как обычную C-функцию: a0 = указатель на API.
    # Сохраняем ra, s1, s2 на стеке загрузчика, переходим на свой стек в DRAM,
    # а после payload_main возвращаемся в загрузчик.
    addi sp, sp, -32
    sd   ra, 0(sp)
    sd   s1, 8(sp)
    sd   s2, 16(sp)
    mv   s1, sp                # s1 = стек загрузчика (сохраняется вызываемыми функциями)
    la   sp, 0x40800000        # свой стек в DRAM (8 МБ от начала)

    la t0, __bss_start
    la t1, __bss_end
1:  bgeu t0, t1, 2f
    sb zero, 0(t0)
    addi t0, t0, 1
    j 1b
2:  call payload_main          # a0 не тронут: это api

    mv   sp, s1
    ld   ra, 0(sp)
    ld   s1, 8(sp)
    ld   s2, 16(sp)
    addi sp, sp, 32
    ret
