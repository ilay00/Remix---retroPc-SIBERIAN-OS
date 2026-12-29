# Сборка программ Siberian OS:  make            -> *.bin
#                               make install DIR=/media/user/SIBERIAN   -> копирует *.bin на карту
# Запуск на плате:  RUN HELLO   (или просто HELLO)
CC      = riscv64-unknown-elf-gcc
OBJCOPY = riscv64-unknown-elf-objcopy
CFLAGS  = -march=rv64imac_zicsr_zifencei -mabi=lp64 -mcmodel=medany -nostdlib -ffreestanding -O2 -Wall

PROGS = edit.bin
# hello.bin stars.bin tiles.bin rx.bin edit.bin tview.bin sprdemo.bin sprview.bin parallax.bin # #bgview.bin lvldemo.bin parlvl.bin animdemo.bin
all: $(PROGS)

%.elf: %.c start.S app.ld siberian_api.h sibgfx8.h
	$(CC) $(CFLAGS) -T app.ld -Wl,--gc-sections start.S $< -o $@
%.bin: %.elf
	$(OBJCOPY) -O binary $< $@
	@ls -l $@

install: all
	@test -n "$(DIR)" || (echo "make install DIR=/путь/к/карте"; exit 1)
	cp $(PROGS) $(DIR)/ && sync

clean:
	rm -f *.elf *.bin
