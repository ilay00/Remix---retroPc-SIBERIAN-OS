CC      = riscv64-unknown-elf-gcc
OBJCOPY = riscv64-unknown-elf-objcopy
CFLAGS  = -march=rv64imac_zicsr_zifencei -mabi=lp64 -nostdlib -O2 -ffreestanding -mcmodel=medany

all: payload.bin

payload.elf: start.S main.c games.c files.c games.h files.h siberian_api.h link.ld
	$(CC) $(CFLAGS) -T link.ld -Wl,--gc-sections start.S main.c games.c files.c -o $@
payload.bin: payload.elf
	$(OBJCOPY) -O binary $< $@
	@ls -l $@

# make write DEV=/dev/sdX  -> записать payload на карту в сектор 256 (проверь lsblk!)
write: payload.bin
	@test -n "$(DEV)" || (echo "make write DEV=/dev/sdX"; exit 1)
	sudo dd if=payload.bin of=$(DEV) bs=512 seek=256 conv=fsync,notrunc
	sync

clean:
	rm -f payload.elf payload.bin
