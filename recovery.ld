SECTIONS {
  . = 0xa000;
  .text : { *(.entry) *(.text*) *(.rodata*) }
  /DISCARD/ : { *(.comment) *(.note*) }
}
