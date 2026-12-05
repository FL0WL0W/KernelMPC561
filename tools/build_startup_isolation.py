#!/usr/bin/env python3
"""Build RAM-only startup probes; never uploads or executes them.

Uses an already configured MPC561-Release build and its actual constructors.
Probe context lives at 0x25B000, outside the linked image/BSS and test stack.
No probe writes the MSR, watchdogs, exception vectors, SPRGs, r2 or r13.
"""
from pathlib import Path
import json
import shlex
import subprocess

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / 'build/MPC561-Release'
OUT = ROOT / 'build/startup-isolation'
OUT.mkdir(parents=True, exist_ok=True)
COMMANDS = json.loads((BUILD / 'compile_commands.json').read_text())


def marker(code, wait=True):
    body = f'''    lis 3, 0x30
    ori 3, 3, 0x71d0
    li 4, 0x80
    sth 4, 0(3)
    li 4, -768
    sth 4, 2(3)
    li 4, 0
    sth 4, 4(3)
    li 4, {0x100 | code}
    sth 4, 6(3)
    lis 5, 0x30
    lhz 4, 0x70a4(5)
    andi. 4, 4, 0xdfff
    sth 4, 0x70a4(5)
    li 4, 0xc2
    sth 4, 0(3)
'''
    if wait:
        body += '''    li 6, 10000
1:
    lhz 4, 0x70a4(5)
    andi. 4, 4, 0x2000
    bne 2f
    addi 6, 6, -1
    cmpwi 6, 0
    bne 1b
2:
'''
    return body


def compile_as(source, template, output):
    command = next(c for c in COMMANDS if c['file'] == str(ROOT / template))
    args = shlex.split(command['command'])
    args[args.index('-o') + 1] = str(output)
    args[-1] = str(source)
    subprocess.run(args, cwd=command['directory'], check=True)


def cmarker(code):
    lines = '\n'.join('        "' + line.strip() + '\\n"' for line in marker(code).splitlines())
    return '    asm volatile(\n' + lines + '\n        : : : "r3", "r4", "r5", "r6", "cr0", "memory");\n'


# Build the small probes at exactly the production entry address.
# Obtain the BSS test range from the production link map, rather than guessing.
mapping = (BUILD / 'firmware.map').read_text()
def mapped(symbol):
    line = next(line for line in mapping.splitlines() if symbol + ' = ' in line)
    return int(line.split()[0], 16)
bss_start, bss_end = mapped('__BSS_START'), mapped('__BSS_END')
response = '.text\n.globl _start\n_start:\n' + marker(0x99, False) + '    blr\n'
stack = '''    mr 11, 1
    lis 3, 0x26
    addi 3, 3, -64
    li 0, 0
    stw 0, 0(3)
    li 0, -1
    stw 0, 4(3)
    mr 1, 3
'''
bss = f'''    lis 9, {(bss_end-bss_start) >> 16}
    ori 9, 9, {(bss_end-bss_start) & 65535}
    mtctr 9
    lis 5, {bss_start >> 16}
    ori 5, 5, {bss_start & 65535}
    subi 5, 5, 1
    li 4, 0
bss_loop:
    stbu 4, 1(5)
    bdnz bss_loop
'''
for name, body in [('00-response', response),
                   ('02a-call', response.replace('_start:\n', '_start:\n    mflr 10\n    bl Leaf\n    mtlr 10\n') + '\nLeaf:\n    blr\n'),
                   ('02b-indirect', response.replace('_start:\n', '_start:\n    mflr 10\n    lis 12, Leaf@h\n    ori 12, 12, Leaf@l\n    mtctr 12\n    bctrl\n    mtlr 10\n') + '\nLeaf:\n    blr\n'),
                   ('01-stack', response.replace('_start:\n', '_start:\n' + stack).replace('    blr', '    mr 1, 11\n    blr')),
                   ('02-bss', response.replace('_start:\n', '_start:\n' + stack + marker(0xe1) + bss).replace('    blr', '    mr 1, 11\n    blr'))]:
    source = OUT / (name + '.S')
    source.write_text(body)
    subprocess.run([str(ROOT / 'build/local-llvm-bin/clang'), '--target=powerpc-none-eabi',
        '-mcpu=rcpu', '-nostdlib', '-static', '--ld-path=' + str(ROOT / 'build/local-llvm-bin/ld.lld'),
        '-Wl,--image-base=0', '-Wl,-Ttext=0x00240000', '-Wl,-e,_start',
        str(source), '-o', str(OUT / (name + '.elf'))], check=True)
    subprocess.run([str(ROOT / 'build/local-llvm-bin/llvm-objcopy'), '-O', 'binary',
        str(OUT / (name + '.elf')), str(OUT / (name + '.bin'))], check=True)

startup = (ROOT / 'startup_mpc561.S').read_text()
a = startup.index('# Enable hardware floating point')
b = startup.index('# Preserve the loader', a)
startup = startup[:a] + startup[b:]  # No MSR changes, including FP.
context_save = '''    lis 3, 0x25
    ori 3, 3, 0xb000
    stw 1, 0(3)
    mflr 4
    stw 4, 4(3)
    stw 30, 8(3)
    stw 31, 12(3)
'''
context_restore = '''    lis 3, 0x25
    ori 3, 3, 0xb000
    lwz 1, 0(3)
    lwz 0, 4(3)
    lwz 30, 8(3)
    lwz 31, 12(3)
    mtlr 0
    blr
'''
startup = startup.replace('_start:\n', '_start:\n' + context_save + marker(0xe0), 1)
startup = startup.replace('bss_Init:\n', marker(0xe1) + 'bss_Init:\n', 1)
startup = startup.replace('bss_Init_end:\n', 'bss_Init_end:\n' + marker(0xe2), 1)
startup = startup.replace('preinit_done:\n', 'preinit_done:\n' + marker(0xe3), 1)
startup = startup.replace('init_done:\n', 'init_done:\n' + marker(0xe4), 1)
startup = startup.replace('KernelReturned:\n    b       KernelReturned', 'KernelReturned:\n' + context_restore)

for name in ['03-constructors', '04-can', '05-uds']:
    asm = startup
    if name == '03-constructors':
        main = '.text\n.globl main\nmain:\n' + marker(0x99) + '    blr\n'
        suffix = '.S'
        template = 'startup_mpc561.S'
    elif name == '04-can':
        main = '''#include "MPC56xCANService.h"
using namespace EmbeddedIOServices;
using namespace MPC56x;
extern "C" int main() {
'''
        main += cmarker(0xe5)
        main += '''    auto& can = MPC56xCANService::Instance();
    if (!can.Initialize(CANModule::A, MPC561_SYSTEM_CLOCK_HZ, CANBaudRate::Kbps500, true))
        for (;;) asm volatile("" ::: "memory");
'''
        main += cmarker(0x99)
        main += '    for (;;) can.Poll(CANModule::A);\n}\n'
        suffix = '.cpp'
        template = 'src/main.cpp'
    else:
        main = (ROOT / 'src/main.cpp').read_text()
        main = main.replace('    // Startup preserves', cmarker(0xe5) + '    // Startup preserves', 1)
        main = main.replace('    ICommunicationService* const isotp', cmarker(0xe6) + '    ICommunicationService* const isotp', 1)
        main = main.replace('    // Only RAM', cmarker(0xe7) + '    // Only RAM', 1)
        main = main.replace('    const std::uint8_t ready', cmarker(0xe8) + '    const std::uint8_t ready', 1)
        suffix = '.cpp'
        template = 'src/main.cpp'
    source = OUT / (name + '-startup.S')
    source.write_text(asm)
    main_source = OUT / (name + '-main' + suffix)
    main_source.write_text(main)
    start_obj = OUT / (name + '-startup.o')
    main_obj = OUT / (name + '-main.o')
    compile_as(source, 'startup_mpc561.S', start_obj)
    compile_as(main_source, template, main_obj)
    args = shlex.split((BUILD / 'CMakeFiles/firmware.elf.dir/link.txt').read_text())
    for i, arg in enumerate(args):
        if arg.endswith('startup_mpc561.S.obj'):
            args[i] = str(start_obj)
        elif arg.endswith('/src/main.cpp.obj'):
            args[i] = str(main_obj)
        elif arg == 'firmware.elf':
            args[i] = str(OUT / (name + '.elf'))
        elif 'Map,firmware.map' in arg:
            args[i] = arg.replace('Map,firmware.map', 'Map,' + str(OUT / (name + '.map')))
    subprocess.run(args, cwd=BUILD, check=True)
    subprocess.run([str(ROOT / 'build/local-llvm-bin/llvm-objcopy'), '-O', 'binary',
                    str(OUT / (name + '.elf')), str(OUT / (name + '.bin'))], check=True)
    print(name, (OUT / (name + '.bin')).stat().st_size, 'bytes', flush=True)
