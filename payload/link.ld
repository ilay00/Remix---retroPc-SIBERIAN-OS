OUTPUT_ARCH(riscv)
ENTRY(_start)
MEMORY { DRAM (rwx) : ORIGIN = 0x40000000, LENGTH = 1M }
SECTIONS {
  .text : { KEEP(*(.text.init)) *(.text*) } > DRAM
  .rodata : { *(.rodata*) *(.srodata*) } > DRAM
  .data : { *(.data*) *(.sdata*) } > DRAM
  .bss : { __bss_start = .; *(.sbss*) *(.bss*) *(COMMON) . = ALIGN(8); __bss_end = .; } > DRAM
}
