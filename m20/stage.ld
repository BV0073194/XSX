SECTIONS {
  . = 0x100000;
  .image : {
    KEEP(*(.start))
    *(.text*) *(.rodata*)
  }
  .data : { *(.data*) *(.bss*) }
  ASSERT(SIZEOF(.data) == 0, "Stage two must be immutable")
  ASSERT(. <= 0x100ff0, "Stage two overflow")
  . = 0x100ff0;
  .manifest : { LONG(0x32585358) LONG(20) LONG(0x100000) LONG(4096) }
  /DISCARD/ : { *(.comment*) *(.note*) *(.eh_frame*) }
}
