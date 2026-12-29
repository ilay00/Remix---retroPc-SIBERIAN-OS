/* Программы грузятся оболочкой в 0x40100000 (до 6 МБ); стек - у оболочки (0x40800000 вниз). */
OUTPUT_ARCH(riscv)
ENTRY(_start)
MEMORY { APP (rwx) : ORIGIN = 0x40100000, LENGTH = 6M }
SECTIONS {
  .text   : { KEEP(*(.text.init)) *(.text*) } > APP
  .rodata : { . = ALIGN(8); *(.rodata*) *(.srodata*) } > APP
  .data   : { . = ALIGN(8); *(.data*) *(.sdata*) } > APP
  .bss (NOLOAD) : { . = ALIGN(8); *(.sbss*) *(.bss*) *(COMMON) . = ALIGN(8); } > APP
  __image_end  = .;
  __image_size = __image_end - ORIGIN(APP);
}
