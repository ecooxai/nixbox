ENTRY(_start)
SECTIONS {
  . = 0x3000000000 + SIZEOF_HEADERS;
  .rodata : { *(.rodata*) }
  . = ALIGN(16384);
  text_start = .; .text : { *(.text*) } . = ALIGN(16384); text_end = .;
  .data : { *(.data*) *(.got*) }
  .bss : { *(.bss*) *(COMMON) }
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
