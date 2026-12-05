ENTRY(_start)

__HEAP_SIZE = 13K;
__STACK_SIZE = 16K;

/* E38 CS2 RAM mapping, overridden by CMake's MPC561_RAM_ORIGIN.
 * External bus/chip select setup belongs to the loader, before _start. */
MEMORY
{
    EXTERNAL_RAM (rwx) : ORIGIN = MPC561_RAM_ORIGIN, LENGTH = 128K
    /* The kernel owns CALRAM after takeover; no bootloader state is retained. */
    CALRAM (rwx) : ORIGIN = 0x003F8000, LENGTH = 32K
}

SECTIONS
{
    __RAM_START = ORIGIN(EXTERNAL_RAM);
    __RAM_END = ORIGIN(EXTERNAL_RAM) + LENGTH(EXTERNAL_RAM);
    .startup : ALIGN(4)
    {
        KEEP(*(.startup))
    } > EXTERNAL_RAM

    .text : ALIGN(4)
    {
        *(.text .text.* .text_booke)
    } > EXTERNAL_RAM

    .preinit_array : ALIGN(4)
    {
        __preinit_array_start = .;
        KEEP(*(.preinit_array .preinit_array.*))
        __preinit_array_end = .;
    } > EXTERNAL_RAM

    .init_array : ALIGN(4)
    {
        __init_array_start = .;
        KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*)))
        KEEP(*(.init_array))
        __init_array_end = .;
    } > EXTERNAL_RAM

    .rodata : ALIGN(4)
    {
        *(.rodata .rodata.* .sdata2 .sdata2.*)
    } > EXTERNAL_RAM

    .data : ALIGN(4)
    {
        *(.data .data.* .sdata .sdata.*)
    } > EXTERNAL_RAM

    /* Uploaded with the external image, then copied to its execution VMA. */
    .calram : ALIGN(4)
    {
        __CALRAM_START = .;
        *(.calram.text .calram.text.*)
        *(.calram.rodata .calram.rodata.*)
        . = ALIGN(4);
        __CALRAM_END = .;
    } > CALRAM AT> EXTERNAL_RAM
    __CALRAM_LOAD = LOADADDR(.calram);
    __CALRAM_SIZE = SIZEOF(.calram);

    /* Keep external BSS beyond the uploaded CALRAM code payload. */
    .bss ALIGN(LOADADDR(.calram) + SIZEOF(.calram), 16) (NOLOAD) :
    {
        __BSS_START = .;
        *(.bss .bss.* .sbss .sbss.* .sbss2 .sbss2.*)
        *(COMMON)
        __BSS_END = .;
    } > EXTERNAL_RAM
    __BSS_SIZE = __BSS_END - __BSS_START;

    .heap (NOLOAD) : ALIGN(16)
    {
        __HEAP = .;
        . += __HEAP_SIZE;
        __HEAP_END = .;
    } > CALRAM

    .stack ORIGIN(CALRAM) + LENGTH(CALRAM) - __STACK_SIZE (NOLOAD) :
    {
        _stack_end = .;
        . += __STACK_SIZE;
        __SP_INIT = .;
    } > CALRAM

    /* Startup runs constructors explicitly; the kernel never tears down. */
    /DISCARD/ :
    {
        *(.init .init.* .fini .fini.* .fini_array .fini_array.*)
        *(.eh_frame .eh_frame.* .eh_frame_hdr)
        *(.comment .note.GNU-stack)
    }
}

ASSERT(__HEAP_END <= _stack_end, "Heap overlaps stack")
ASSERT(__CALRAM_END <= __HEAP, "SHA-256 code overlaps heap")
ASSERT(__SP_INIT == ORIGIN(CALRAM) + LENGTH(CALRAM), "Stack must end at top of CALRAM")
ASSERT(_start == ORIGIN(EXTERNAL_RAM), "Entry point must match the external RAM load address")
ASSERT(__CALRAM_END <= ORIGIN(CALRAM) + LENGTH(CALRAM), "SHA-256 exceeds kernel CALRAM")

ASSERT(__BSS_END <= __RAM_END, "Static kernel data exceeds external RAM")
