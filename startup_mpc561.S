    .section .startup, "ax"
    .balign 4
    .globl _start
    .type _start, @function
_start:
    # Take over watchdog/QSPI ownership before any loader ISR can run.
    li      3, 0
    mtspr   81, 3                # EID: disable external/decrementer interrupts.
    isync

    # Normal execution with instruction show cycles disabled.
    li      3, 7
    mtspr   158, 3               # ICTRL
    isync

    # Disable USIU-initiated bursts: SIUMCR bit 28 is mask 0x00000008.
    lis     4, 0x30
    lwz     3, -0x4000(4)        # SIUMCR at 0x002fc000
    rlwinm  3, 3, 0, 29, 27     # Preserve all fields except BURST_EN.
    stw     3, -0x4000(4)
    sync
    isync

# Preserve the loader's r2/r13 small-data bases and SPRGs. The LLVM kernel
# uses absolute global addresses, not SDA addressing. Build a terminating
# 16-byte-aligned EABI frame before switching r1.
    lis     3, __SP_INIT@h
    ori     3, 3, __SP_INIT@l
    addi    3, 3, -64
    li      0, 0
    stw     0, 0(3)
    li      0, -1
    stw     0, 4(3)
    mr      1, 3

# The RAM image already contains .data at its execution address. Only the
# kernel's .bss needs clearing; loader memory and the kernel stack stay intact.
bss_Init:
    lis     9, __BSS_SIZE@h
    ori     9, 9, __BSS_SIZE@l
    cmpwi   9, 0
    beq     bss_Init_end
    mtctr   9
    lis     5, __BSS_START@h
    ori     5, 5, __BSS_START@l
    subi    5, 5, 1
    li      4, 0
bss_Init_loop:
    stbu    4, 1(5)
    bdnz    bss_Init_loop
bss_Init_end:

# Copy code/data linked for CALRAM from its external-RAM load image.
# The section is word aligned; SHA-256 working data uses the normal stack.
    lis     9, __CALRAM_SIZE@h
    ori     9, 9, __CALRAM_SIZE@l
    srwi    9, 9, 2
    cmpwi   9, 0
    beq     calram_Copy_end
    mtctr   9
    lis     5, __CALRAM_LOAD@h
    ori     5, 5, __CALRAM_LOAD@l
    lis     6, __CALRAM_START@h
    ori     6, 6, __CALRAM_START@l
    subi    5, 5, 4
    subi    6, 6, 4
calram_Copy_loop:
    lwzu    4, 4(5)
    stwu    4, 4(6)
    bdnz    calram_Copy_loop
calram_Copy_end:
    sync
    isync

# preinit
    lis 30, __preinit_array_start@h
    ori 30, 30, __preinit_array_start@l
    lis 31, __preinit_array_end@h
    ori 31, 31, __preinit_array_end@l
preinit_loop:
    cmplw 30, 31
    beq preinit_done
    lwz 12, 0(30)
    addi 30, 30, 4
    cmpwi 12, 0
    beq preinit_loop
    mtctr 12
    bctrl
    b preinit_loop
preinit_done:

# init
    lis 30, __init_array_start@h
    ori 30, 30, __init_array_start@l
    lis 31, __init_array_end@h
    ori 31, 31, __init_array_end@l
init_loop:
    cmplw 30, 31
    beq init_done
    lwz 12, 0(30)
    addi 30, 30, 4
    cmpwi 12, 0
    beq init_loop
    mtctr 12
    bctrl
    b init_loop
init_done:
    b       main
KernelReturned:
    b       KernelReturned
    .size _start, .-_start

    .balign 4
    .globl MPC561ReadTimebase
    .type MPC561ReadTimebase, @function
MPC561ReadTimebase:
    # RCPU uses the dedicated mftb opcode, as in E38 ROM 0x3594.
    # LLVM's assembler rewrites its mftb mnemonic to Book-E mfspr 268.
    .long   0x7c6c42e6           # mftb r3,268
    blr
    .size MPC561ReadTimebase, .-MPC561ReadTimebase

    .section .text, "ax"
    .balign 4
    .globl ExitToBootloaderUploadRoutine
    .type ExitToBootloaderUploadRoutine, @function
ExitToBootloaderUploadRoutine:
    # E38 and E67 export their programming entry at ROM 0x0000BFA0.
    # ROM initializes its working RAM and CAN state; discard kernel frames.
    li      3, 0
    mtspr   81, 3
    isync
    lis     1, 0x40
    addi    1, 1, -16
    li      2, 0
    lis     13, 0x3f
#if defined(ECU_E67)
    ori     13, 13, 0x7500       # E67 ROM initializes r13 at 0x350.
#else
    ori     13, 13, 0xe800
#endif
    lis     12, 1
    lwz     12, -0x4060(12)      # Application API pointer at ROM 0x0000BFA0.
    mtctr   12
    bctr
    .size ExitToBootloaderUploadRoutine, .-ExitToBootloaderUploadRoutine
