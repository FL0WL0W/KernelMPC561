# This repository has been archived! Kernels have all been moved to https://github.com/FL0WL0W/BootloaderMPC

# KernelMPC561

RAM kernel for E38 and E67 derived from KernelMPC5566, compiled for LLVM `-mcpu=rcpu`
(`powerpc-none-eabi`, big endian). The upload image and static BSS reside in
external **128 KB RAM**. The kernel owns all **32 KiB CALRAM** after startup:
SHA-256 code/constants are copied there from the upload, the heap reserves
13 KiB, and the stack reserves 16 KiB. Linker assertions prevent overlap.

The first build targets TouCAN A at 500 kbps, ISO-TP request ID `0x7E0`, response
ID `0x7E8`, and sends the inherited `0x99` ready response. The CAN service supports
all three modules; set `MPC561_CAN_MODULE` to `0`, `1`, or `2` for A, B, or C.
CAN C also requires board-specific pin multiplexing to be set by the loader.

The E38 and E67 read memory map includes 2 MiB of external flash at
`0x00000000`–`0x001FFFFF`, 128 KiB of external RAM at
`0x00240000`–`0x0025FFFF`, and internal RAM at `0x003F8000`–`0x003FFFFF`.
Flash programming is provided by `E38::MPC561FlashService` for AM29BDD160G devices.

## Build

Keep the updated `EmbeddedIOServices` checkout beside this repo. CMake selects
it automatically when `HardwareAbstractions/MPC56x` exists. For another location,
pass `-DFETCHCONTENT_SOURCE_DIR_EMBEDDEDIOSERVICES=/path/to/EmbeddedIOServices`.
The MPC56x files and shared `include/ISPIService.h` must be published in that
repository before a standalone fetch from GitHub can use them.

```sh
cmake --preset MPC561-Release
cmake --build --preset MPC561-Release --parallel 12
```

The inherited toolchain bootstrap builds the FL0WL0W LLVM fork and target
Picolibc/compiler-rt/libc++ runtimes. The fork must include the `rcpu` CPU.
The inherited `E200_LLVM_*` cache names identify the compiler infrastructure;
CPU flags and runtime build directories select `rcpu`.
To use existing tools and source instead of bootstrapping, configure with:

```sh
cmake --preset MPC561-Release \
  -DE200_LLVM_BOOTSTRAP=OFF \
  -DE200_LLVM_SOURCE_DIR=/path/to/llvm-project \
  -DE200_LLVM_BIN_DIR=/path/to/llvm-tools/bin
```

Outputs under `build/MPC561-Release/`:

- `firmware.elf` and `firmware.map`
- `Kernel-E38.bin` and `Kernel-E38.hex`
- `E67/Kernel-E67.bin`, `E67/Kernel-E67.hex`, `E67/firmware.elf`, and `E67/firmware.map`

The default builds both. Set `-DKERNEL_VARIANTS=E38` or `-DKERNEL_VARIANTS=E67`
to select one variant.

The supplied E67 bootloader maps CS2 at `0x00240000` with the same 128 KiB
window as E38. Its flash identification routine uses the same
`AA/55/90` sequence at `0x1554` and `0x0AA8`. Both kernels use the existing
flash service, which checks the device ID before accepting erase or program
commands.

## Board configuration still needed

The RAM origin is confirmed in the supplied E38 bootloader image; the clock
frequency still needs verification against the running board:

| CMake setting | Default | Meaning |
| --- | --- | --- |
| `MPC561_RAM_ORIGIN` | `0x00240000` | E38 CS2 external RAM base and entry address |
| `MPC561_SYSTEM_CLOCK_HZ` | `40000000` | Inherited IMB3 clock used by CAN and QSPI |
| `MPC561_TIMEBASE_HZ` | `1000000` | Inherited E38 time-base frequency used for the 3 ms watchdog period |
| `MPC561_CAN_MODULE` | `0` | TouCAN A; modules B and C are supported |

For example, override the RAM mapping with
`cmake --preset MPC561-Release -DMPC561_RAM_ORIGIN=0x<board-address>`.
The loader must configure the external memory controller, PLL, exception
handlers, and CAN pin multiplexing before entering the image. Startup disables
external and decrementer interrupts with EID before initializing the stack.
The kernel takes ownership of QSPI and services both watchdogs from the polling
loop; bootloader interrupts do not participate after entry.

`startup_mpc561.S` adapts the CodeWarrior PowerPC EABI startup flow to the RCPU
RAM image: disable interrupts, disable instruction show cycles and USIU bursts,
establish an EABI stack, clear kernel BSS, copy the CALRAM section, walk
preinit/init arrays, and call main.
It leaves the loader's FPU configuration, SPRGs, exception prefix, and r2/r13
small-data bases intact. The kernel uses absolute global addressing; final disassembly is
checked for SDA use; r2/r13 are explicitly reset only during bootloader re-entry.
It has no SPE setup. External initialized data already resides at its
execution address. `.calram` is linked for its internal execution address with
an external load address; startup copies it before constructors and executes
`sync`/`isync` before any CALRAM calls. External BSS begins beyond the copy source;
the CALRAM heap begins after the copied code/constants.

## Bootloader re-entry

Programming-session request `10 02` acknowledges with `50` and enters the same
bootloader upload API used by the E38 application at `0x00159260`:
the function pointer at ROM `0x0000BFA0` (`0x00007398` in the supplied image).
The assembly handoff disables interrupts, discards kernel frames, sets
`r1 = 0x003FFFF0`, `r2 = 0`, and `r13 = 0x003FE800`, then branches through that
pointer without returning. ROM stops/reconfigures peripherals, clears its
working state at `0x003FE904`–`0x003FEA05`, initializes CAN/programming state,
and starts its receiver. Those bootloader routines resume watchdog ownership.
E67 uses the same API slot, which points to `0x00007B98` in the supplied
image. Its handoff uses the stock E67 `r13 = 0x003F7500` and the same stack
top as E38. No saved kernel or bootloader call frame is required. Re-entry is rejected while
flash command mode or queued download writes remain active.

Startup references extracted from `CW_MCU_v11.1_b181224_PE_Offline.exe`:

- `com.freescale.mcu11_1.e200.updatesite.zip`
- `binary/com.freescale.e200.buildtools_root_1.0.3`
- `MCU/PA_Support/ewl/EWL_Runtime/Runtime_PA/Source/__start.c`
- `MCU/PA_Support/ewl/EWL_Runtime/Runtime_PA/Source/__ppc_eabi_init.c`

Extracted references are available locally in
`build/codewarrior-installer/reference/`. The accompanying `init_5xx_evb.asm`
targets an MPC505 evaluation board; its memory-controller, watchdog, and MSR
replacement settings are not used for this bootloader-loaded MPC561 image.

## Flash hash cache

SHA-256 reads flash directly through an array-memory pointer, without the
intermediate byte-copy buffer. Hashing remains limited to 256 bytes per main-loop
service call so CAN, QSPI, and watchdog polling continue between chunks.
Idle service calls build a RAM cache of the 46 sector digests. Inventory requests
reuse valid entries and calculate missing entries; repeated inventories do not
reread unchanged sectors. Accepted program and erase requests invalidate every
affected sector and cancel any partial hash of it. Queued or active writes take
priority over background hashing, and no hashes are read in flash command mode.
An erased or partially rewritten sector stays deferred between transfer chunks;
contiguous, physically completed writes must reach its end before it becomes
eligible for a background hash. Completed sectors are hashed during later block
transfers, including bounded hash steps before starting queued flash operations.
This pipelines hashing with CAN reception and gaps between program/erase
operations without reading status data from the busy flash array. Queued writes
to a sector prevent it from being hashed prematurely. An explicit inventory
also makes incomplete or erase-only sectors eligible for final verification.
The cache lasts for the current kernel execution only.

SHA-256 code and round constants execute from CALRAM. Its message schedule is
an ordinary automatic array and its context is an ordinary local in `main`;
both use the normal kernel stack, with no special working-data sections.
SHA-256 alone is compiled with `-O3 -fno-lto`, retaining the kernel's `-Oz`
policy for other sources. Complete 64-byte input blocks bypass the partial-block
buffer; aligned blocks use 32-bit big-endian reads, with byte reads for unaligned
input and buffering for partial blocks.

The complete heap and stack also reside in CALRAM. Current layout:

| Region | Address range | Size |
|---|---|---|
| SHA-256 code/constants | `0x003F8000`–`0x003F89DB` | 2,524 bytes |
| Heap | `0x003F89E0`–`0x003FBDDF` | 13 KiB |
| Stack | `0x003FC000`–`0x003FFFFF` | 16 KiB |

These addresses follow the linked SHA code size. Heap and stack bounds are
fixed by the linker symbols used by `sbrk` and startup. The kernel takes ownership
of the entire CALRAM array; bootloader globals and its former stack need not
survive takeover. SHA-256 workspace is no longer shared between contexts.

## Polled watchdog servicing

The entry point creates `MPC56xSPIService` and `ON20845_007Device`, then services
QSPI completion in the same loop as CAN and queued flash operations. Every
3 ms, `ServiceWatchdog` writes `556C` and `AA39` to the internal watchdog's
16-bit SWSR at `0x002FC00E` and queues the external ON-device watchdog payload.
The timer uses unsigned time-base differences so it also works across rollover.
RCPU time-base reads use the dedicated `mftb` opcode (`0x7C6C42E6` for r3);
LLVM currently assembles the mnemonic as `mfspr 268`, which fails on this ECU.
The shorter interval leaves more watchdog margin while CAN callbacks prepare
large upload responses.
The default 1 MHz time base follows the inherited E38 PLL x10/TBS=0 clock setup;
set `MPC561_TIMEBASE_HZ` if that setup changes. E67 uses the same kernel clock defaults.

E38 QSPI uses 16-bit words, MSB first, mode 0, 5 MHz at the default IMB3 clock,
300 ns select setup, and 800 ns transfer delay. Active-low PCS mask `0xE`
matches the inspected bootloader's `0001` select pattern. The kernel uses the
ON device's rolling profile: each watchdog transfer sends one phase word and
two zero tail words. Successive transfers alternate `6A00 0000 0000` and
`5400 0000 0000`, starting with `6A00`. QSPI commands `F1 F1 71` hold chip
select across the three words and release it at the end of each transfer.
E67 uses the same watchdog words and QSPI timing with PCS mask `0x1`
(ROM command bytes `DE` and `CE` at `0x37DC` and `0x37F4`).
The ON device implementation matches MPC5566, with an additional constructor
parameter for the previous watchdog word. Its default seed remains `6A2C`;
the E38 kernel supplies `5400`.
An already-running bootloader QSPI queue is allowed to finish within a bounded
initialization wait. Subsequent transfers complete through `Service()` polling,
not interrupts or a blocking completion wait.

## E38 external RAM evidence

The supplied `iot-bins/E38.bin` (SHA-256
`eeb5103aa186089f62dc92a42ec6838600cf8ae3bbb7fd099170525bc3ca6c80`)
programs CS2 during reset at ROM `0x354`–`0x3C4` using `BR2 = 0x00240823`
and `OR2 = 0xFFFE0000`. These enable a 16-bit RAM bank at
`0x00240000`–`0x0025FFFF` (128 KB). Its RAM test at `0x246D8` independently
selects this base and tests `0x10000` halfwords. The earlier provisional
`0x00800000` origin is outside the enabled chip-select windows.

## Read protocol

UDS `0x23` reads memory. `0x35`, `0x36`, and `0x37` support uploads, including the
inherited independent LZ4 blocks (`0x10` data format). Reads map the external
2 MiB flash at `0x00000000`, external 128 KiB RAM, and internal 32 KiB CALRAM.
Unmapped bytes return `0xFF`.

`0x34` downloads and `0x36` transfer blocks program the external flash range.
Addresses and decoded lengths must be four-byte aligned; data is assembled in
big-endian word order. Raw and independent LZ4 transfers are supported. Incoming writes are copied
into a static queue. The flash writer has 17 total slots of
4,096 bytes each in external RAM (69,632 bytes of payload capacity plus request
metadata). WiCAN's 4,000-byte chunks fit a full 64 KiB sector in 17 requests,
allowing the sector to be buffered during erase. The active program request
counts toward the 17 slots. When full, the queue returns busy for retry.
`0x37` remains busy until physical writes finish, and reports a programming
failure if any queued write failed.

Routine `0xFF00` (start, no options) streams 46 SHA-256 sector records in the
same format as the E78/E92 kernels. Routine `0xFF01` (start, one sector ID byte)
queues an erase and reports queued/running/success/failure status. The sector
map has eight 8 KiB sectors at each end and thirty 64 KiB sectors in between.
The service checks AMD manufacturer `01`, device `7E`, and extended ID `08`
with boot variant `00`/`01` before enabling this geometry. Other devices are
rejected without issuing erase/program commands.

The implementation uses x32 command addressing from the inspected PCMHammer
`Kernel-E38.bin`, with AM29BDD160G unlock-bypass programming: unlock addresses `0x1554`/`0xAA8`, unlock-bypass entry `AA/55/20` once per write chunk,
word program `A0/data`, bypass exit `90/00`,
and sector erase `AA/55/80/AA/55/30`. It controls `BR0[WP]` and SGPIOC4 during
operations, returns the flash to read mode with `F0`, and restores the saved
controller/GPIO state on success or failure. Programming verifies each word;
erase verifies every word in the sector. Polling is bounded and operations run
in small steps so CAN polling continues. Read/upload requests return busy while
the flash is in command mode. A hardware failure cancels queued destructive work
and stays latched until the kernel is restarted.

Watchdogs are serviced by the kernel's polling loop with bootloader interrupts
disabled, so those flash-resident handlers do not run during flash commands.
The WiCAN GUI enables E38 reads and flashing. Physical erase/program operations
are separate from the non-writing reload and read/hash regression checks.

Host tests use a simulated flash device and never access ECU hardware:

```sh
cmake -S tests -B build/flash-tests
cmake --build build/flash-tests --parallel
ctest --test-dir build/flash-tests --output-on-failure
```

## CAN A and recovery

CAN A is the selected initial module. Its use by the board's bootpin recovery
firmware is **unverified**. The MPC561 reference manual documents the reset
vectors in section 3.15.4.1 and TouCAN modules in chapter 16; it does not specify
a CAN recovery boot protocol or select a recovery CAN module. Identifying the
module used by an ECU-specific recovery loader requires its firmware or a bus
capture. Recovery implementation is deferred.

Register layouts follow [MPC561RM Rev. 1.2](https://www.nxp.com/docs/en/data-sheet/MPC561RM.pdf),
sections 15.6 (QSPI), 16.3 (TouCAN message formats), and 16.7 (TouCAN registers).

## Host checks

On Linux, run protocol tests with the host compiler:

```sh
cmake -S test -B build/host-tests
cmake --build build/host-tests --parallel 4
ctest --test-dir build/host-tests --output-on-failure
```

These exercise memory reads, unmapped padding, raw and compressed uploads,
sequence handling, repeat blocks, transfer exit, download/erase rejection, and
callback cleanup. They do not validate peripheral behavior on hardware.
