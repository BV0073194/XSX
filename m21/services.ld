SECTIONS {
  . = 0x130000;
  .image : {
    KEEP(*(.start))
    *(.text*) *(.rodata*)
  }
  .data : { *(.data*) *(.bss*) }
  ASSERT(SIZEOF(.data) == 0, "Services must be immutable")
  ASSERT(. <= 0x130ff0, "Services overflow")
  . = 0x130ff0;
  .manifest : { LONG(0x33585358) LONG(21) LONG(0x130000) LONG(4096) }
  /DISCARD/ : { *(.comment*) *(.note*) *(.eh_frame*) }
}
