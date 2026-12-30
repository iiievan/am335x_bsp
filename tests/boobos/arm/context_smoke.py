"""Optional CPU test: python context_smoke.py firmware.elf (unicorn 2, pyelftools).

Executes the linked ARM instructions including Entry, SVC and IRQ return.
The harness injects architectural exception entry and mocks board peripherals.
It does not verify DDR initialization, VBAR routing, MMIO or timer frequency.
"""
import sys
from pathlib import Path

from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_INTR, UC_HOOK_CODE
from unicorn.arm_const import (
    UC_CPU_ARM_CORTEX_A8, UC_ARM_REG_CPSR, UC_ARM_REG_SPSR, UC_ARM_REG_PC,
    UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_R0, UC_ARM_REG_D0,
    UC_ARM_REG_FPSCR, UC_ARM_REG_FPEXC,
)


def run(path):
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A8)
    cpu.mem_map(0x80000000, 0x200000)
    with path.open('rb') as stream:
        elf = ELFFile(stream)
        for segment in elf.iter_segments():
            if segment['p_type'] == 'PT_LOAD':
                cpu.mem_write(segment['p_vaddr'], segment.data())
        sym = {s.name: s['st_value'] for s in elf.get_section_by_name('.symtab').iter_symbols()}
    assert sym['Entry'] == 0x80000000 and sym['boob_vectors'] % 32 == 0
    read, write = cpu.reg_read, cpu.reg_write
    output = []

    def word(name):
        return int.from_bytes(cpu.mem_read(sym[name], 4), 'little')

    def enter(mode, link, offset):
        psr = read(UC_ARM_REG_CPSR)
        assert psr & 0x9f == 0x1f, hex(psr)
        write(UC_ARM_REG_CPSR, 0xc0 | mode)
        write(UC_ARM_REG_SPSR, psr)
        write(UC_ARM_REG_LR, link)
        write(UC_ARM_REG_PC, sym['boob_vectors'] + offset)

    def svc(_cpu, number, _data):
        assert number == 2, (number, hex(read(UC_ARM_REG_PC)))
        enter(0x13, read(UC_ARM_REG_PC), 8)

    def mock(_cpu, pc, _size, name):
        if name == 'boob_print':
            data = bytes(cpu.mem_read(read(UC_ARM_REG_R0), 128))
            output.append(data.split(b'\0')[0].decode('ascii'))
        elif name == 'boob_ack_irq':
            write(UC_ARM_REG_R0, 1)
        elif name == 'boob_panic':
            raise RuntimeError(f'panic {read(UC_ARM_REG_R0)} at {pc:x}')
        write(UC_ARM_REG_PC, read(UC_ARM_REG_LR))

    cpu.hook_add(UC_HOOK_INTR, svc)
    for name in ('boob_board_init', 'boob_print', 'boob_timer_start', 'boob_led',
                 'boob_ack_irq', 'boob_panic'):
        cpu.hook_add(UC_HOOK_CODE, mock, name, sym[name], sym[name])

    regs = ([UC_ARM_REG_R0 + i for i in range(13)] +
            [UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_CPSR, UC_ARM_REG_FPSCR, UC_ARM_REG_FPEXC] +
            [UC_ARM_REG_D0 + i for i in range(32)])

    target = None

    def breakpoint_hook(_cpu, pc, _size, _data):
        if pc == target:
            cpu.emu_stop()

    for point in ('boob_rfe', 'boob_worker_checkpoint'):
        cpu.hook_add(UC_HOOK_CODE, breakpoint_hook, None, sym[point], sym[point])

    def until(start, end):
        nonlocal target
        target = end
        cpu.emu_start(start, 0, count=500000)
        target = None
        assert read(UC_ARM_REG_PC) == end, f'stalled at {read(UC_ARM_REG_PC):08x}'

    write(UC_ARM_REG_CPSR, 0xd3)
    checkpoint = sym['boob_worker_checkpoint']
    until(sym['Entry'], checkpoint)
    for tick in range(1000):
        # Vary the instruction boundary, including the gap between CMP and BNE.
        cpu.emu_start(checkpoint, 0, count=1 + tick % 11)
        resume = read(UC_ARM_REG_PC)
        before = [read(reg) for reg in regs]
        enter(0x12, resume + 4, 24)
        # Stop at the last RFE back to the worker. A woken server may run first.
        for _ in range(4):
            until(read(UC_ARM_REG_PC), sym['boob_rfe'])
            cpu.emu_start(sym['boob_rfe'], 0, count=1)
            if read(UC_ARM_REG_PC) == resume:
                break
        assert read(UC_ARM_REG_PC) == resume, (tick, hex(resume), hex(read(UC_ARM_REG_PC)))
        for reg, expected in zip(regs, before):
            assert read(reg) == expected, (tick, reg, hex(expected), hex(read(reg)))
        until(resume, checkpoint)
    log = ''.join(output)
    print(log)
    assert 'SVC FIFO PASS' in log and 'IPC PING/PONG PASS' in log
    assert log.count('IRQ PASS') == 2 and word('boob_preemptions') == 2
    assert word('boob_ticks') == 1000 and word('boob_work') >= 1000
    print(f'{path.name}: PASS, 1000 simulated interrupts')


if __name__ == '__main__':
    if not __debug__ or len(sys.argv) != 2:
        sys.exit('Usage: python context_smoke.py path/to/firmware.elf (without -O)')
    run(Path(sys.argv[1]))
