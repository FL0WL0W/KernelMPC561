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

FeedWatchdog:
    lis     31, 0x30

    # Internal watchdog service.
    li      10, 0x556c
    sth     10, -0x3ff2(31)
    li      12, 0
    ori     12, 12, 0xaa39
    sth     12, -0x3ff2(31)

    # QSPI transmit data.
    li      10, 0x6a00
    sth     10, 0x5180(31)
    li      4, 0
    sth     4, 0x5182(31)
    li      10, 0x5400
    sth     10, 0x5184(31)
    sth     4, 0x5186(31)
    sth     4, 0x5188(31)
    sth     4, 0x518a(31)
    sth     4, 0x518c(31)

    # QSPI command RAM.
    li      4, 0xd1
    stb     4, 0x51c0(31)
    li      5, 0xff
    stb     5, 0x51c1(31)
    li      12, 0xc1
    stb     12, 0x51c2(31)
    stb     5, 0x51c3(31)
    stb     4, 0x51c4(31)
    stb     4, 0x51c5(31)
    stb     4, 0x51c6(31)

    # Configure and start QSPI.
    lhz     0, 0x501a(31)
    li      4, 0
    rlwimi  0, 4, 15, 16, 16
    sth     0, 0x501a(31)
    lbz     5, 0x5015(31)
    li      11, 0x7b
    rlwinm  5, 5, 0, 24, 24
    ori     5, 5, 0x78
    stb     5, 0x5015(31)
    stb     11, 0x5016(31)
    li      9, 0xfe
    stb     9, 0x5017(31)
    lis     11, 0
    ori     11, 11, 0x8004
    sth     11, 0x5018(31)
    li      9, 0
    stb     9, 0x501e(31)
    li      11, 0x600
    sth     11, 0x501c(31)
    lbz     0, 0x501f(31)
    rlwimi  0, 4, 7, 24, 24
    stb     0, 0x501f(31)
    li      12, 0
    ori     12, 12, 0x8c01
    sth     12, 0x501a(31)

.LFeedWatchdogWait:
    lbz     11, 0x501f(31)
    rlwinm. 11, 11, 25, 31, 31
    beq     .LFeedWatchdogWait

    # Stop QSPI and clear completion.
    lhz     0, 0x501a(31)
    rlwimi  0, 9, 15, 16, 16
    sth     0, 0x501a(31)
    lbz     0, 0x501f(31)
    rlwimi  0, 9, 7, 24, 24
    stb     0, 0x501f(31)
    blr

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
    # Same exported programming entry used by E38 application 0x00159260.
    # ROM initializes its working RAM and CAN state; discard kernel frames.
    li      3, 0
    mtspr   81, 3
    isync
    lis     1, 0x40
    addi    1, 1, -16
    li      2, 0
    lis     13, 0x3f
    ori     13, 13, 0xe800
    lis     12, 1
    lwz     12, -0x4060(12)      # Application API pointer at ROM 0x0000BFA0.
    mtctr   12
    bctr
    .size ExitToBootloaderUploadRoutine, .-ExitToBootloaderUploadRoutine
