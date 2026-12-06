/* arch/riscv/link.ld : tinysoc-os image, runs from the 64 KiB SRAM at 0x20000000.
 * The boot ROM (or the simulator) starts it at _start. */
OUTPUT_ARCH(riscv)
ENTRY(_start)

MEMORY
{
  RAM (rwx) : ORIGIN = 0x20000000, LENGTH = 64K
}

IRQ_STACK_SIZE = 1024;      /* keep equal to CONFIG_IRQ_STACK */

SECTIONS
{
  .text : {
    KEEP(*(.text.init))
    *(.text .text.*)
    *(.rodata .rodata.*)
    *(.srodata .srodata.*)
    . = ALIGN(4);
  } > RAM

  .data : {
    . = ALIGN(4);
    _data_start = .;
    *(.data .data.*)
    *(.sdata .sdata.*)
    . = ALIGN(4);
    _data_end = .;
  } > RAM

  .bss (NOLOAD) : {
    . = ALIGN(16);
    _bss_start = .;
    *(.bss .bss.*)
    *(.sbss .sbss.*)
    *(COMMON)
    . = ALIGN(16);
    _bss_end = .;
  } > RAM

  .irqstack (NOLOAD) : {
    . = ALIGN(16);
    _irq_stack_bottom = .;
    . += IRQ_STACK_SIZE;
    _irq_stack_top = .;
  } > RAM

  /* page-table memory for the IOMMU driver: 4 KiB aligned, so it goes last */
  .pagepool (NOLOAD) : {
    . = ALIGN(4096);
    _pagepool_start = .;
    *(.pagepool)
    . = ALIGN(4096);
    _pagepool_end = .;
  } > RAM

  _image_end = .;
  ASSERT(_image_end <= ORIGIN(RAM) + LENGTH(RAM), "image does not fit in the 64 KiB SRAM")

  /DISCARD/ : { *(.comment) *(.eh_frame*) *(.riscv.attributes) }
}
