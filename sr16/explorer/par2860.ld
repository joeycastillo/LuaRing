/* sr16/explorer/par2860.ld — standalone appended blob at image end. */
ENTRY(our_handler)
MEMORY { BLOB (rx) : ORIGIN = 0x1002D7F0, LENGTH = 0x800 }
SECTIONS {
  .text 0x1002D7F0 : {
    KEEP(*(.text.our_handler))
    *(.text*)
    *(.rodata*)
  } > BLOB
  /DISCARD/ : { *(.ARM.exidx*) *(.comment) *(.note*) }
}
