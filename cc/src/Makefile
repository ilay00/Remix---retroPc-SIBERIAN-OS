CORE_SRC = rv64.c type.c lex.c expr.c stmt.c main.c
HOST_CC  = gcc
RV_CC    = riscv64-unknown-elf-gcc
RV_OBJ   = riscv64-unknown-elf-objcopy

HOST_FLAGS = -std=c99 -O2 -Wall -Wextra
SAN_FLAGS  = -std=c99 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-omit-frame-pointer
RV_FLAGS   = -march=rv64imac_zicsr_zifencei -mabi=lp64 -mcmodel=medany \
             -nostdlib -ffreestanding -O2 -Wall -I. -Ifreestanding \
             -T app.ld -Wl,--gc-sections

all: cc CC.BIN

cc: io_host.c $(CORE_SRC) sibc_cc.h
	$(HOST_CC) $(HOST_FLAGS) io_host.c $(CORE_SRC) -o cc

cc-san: io_host.c $(CORE_SRC) sibc_cc.h
	$(HOST_CC) $(SAN_FLAGS) io_host.c $(CORE_SRC) -o cc-san

CC.BIN: start.S io_sib.c $(CORE_SRC) sibc_cc.h siberian_api.h app.ld freestanding/string.h
	$(RV_CC) $(RV_FLAGS) start.S io_sib.c $(CORE_SRC) -o CC.ELF
	$(RV_OBJ) -O binary CC.ELF CC.BIN

test-emu: CC.BIN
	@for t in T01 T02 T03 T04 T05 T06 T07 T08 T09 STRUCTST; do \
		echo "=== $$t ==="; \
		python3 sibemu.py CC.BIN "$$t.C $$t.BIN"; \
		if [ -f "fs/$$t.BIN" ]; then \
			python3 sibemu.py "fs/$$t.BIN"; \
		fi; \
	done

test-san: cc-san
	@for f in fs/T01.C fs/T02.C fs/T03.C fs/T04.C fs/T05.C fs/T06.C fs/T07.C fs/T08.C fs/T09.C fs/STRUCTST.C; do \
		echo "=== $$f ==="; \
		./cc-san "$$f" || true; \
	done

clean:
	rm -f cc cc-san CC.ELF CC.BIN *.o *.bin fs/*.BIN

.PHONY: all test-emu test-san clean
