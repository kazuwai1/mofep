/* Linker script for MoFEP device driver (formerly myfep) (.sys, X format via elf2x68k).
   Device header (.header section) must be at the very start of the image.
   Base address 0, so the X-format relocation table makes it
   load-address independent.

   Layout (gas5, C docking):
     .text       header + resident asm/C code + .rodata   (resident)
     .data       .data initial values, then .bss folded in (resident)
     .init_text  init-only code; __resident_end points here and
                 cmd_init reports it as the resident end, so this
                 part is released after installation.

   Why .bss is folded into .data: elf2x68k.py classifies every section
   after the first writable one as X-format "data", and a PROGBITS
   section placed after a NOBITS (.bss) section would land at a file
   offset that does not match its VMA (bss bytes are not in the file),
   breaking relocations.  Folding .bss into .data makes it file-backed
   zeros instead: the file grows by the bss size (libanthy bss is only
   ~348 B; the 8 KB C stack dominates), but we never depend on the
   Human68k loader allocating/zeroing a separate bss area for a device
   driver.  cmd_init still zeroes __bss_start..__bss_end explicitly.
   .data needs no copy step: the X loader loads it in place.
   See GAS_README.md. */
OUTPUT_FORMAT("elf32-m68k")
OUTPUT_ARCH(m68k)
ENTRY(dev_header)
SECTIONS
{
  .text 0 : SUBALIGN(2)
  {
    KEEP(*(.header))
    *(.text .text.*)
    *(.rodata .rodata.*)
    . = ALIGN(4);
  }
  .data :
  {
    __data_start = .;
    *(.data .data.*)
    __bss_start = .;
    *(.bss .bss.*)
    *(COMMON)
    __bss_end = .;
    . = ALIGN(4);
    __data_end = .;
  }
  .init_text :
  {
    __resident_end = .;
    *(.init_text .init_text.*)
    . = ALIGN(2);
  }
  /DISCARD/ :
  {
    *(.eh_frame .eh_frame.*)
    *(.comment)
    *(.note .note.*)
  }
}
