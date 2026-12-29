# Siberian OS: заголовок и вход программы, запускаемой командой RUN.
#   +0  j real_start      (4 байта, без сжатия)
#   +4  "SIB0"            магия (0x30424953)
#   +8  размер образа     вместе с .bss (оболочка обнулит хвост после файла)
#   +12 зарезервировано
# Вызов: int app_main(const siberian_api_t *api, const char *args)
# Стек программа берёт у вызывающей оболочки (отдельный стек не нужен).
    .section .text.init,"ax"
    .global _start
_start:
    .option push
    .option norvc
    j real_start
    .option pop
    .word 0x30424953
    .word __image_size
    .word 0
real_start:
    addi sp, sp, -16
    sd   ra, 0(sp)
    call app_main              # a0 = api, a1 = args не тронуты
    ld   ra, 0(sp)
    addi sp, sp, 16
    ret                        # a0 = код возврата (0 = ничего, 1 = оболочке перерисовать экран)
