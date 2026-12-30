#!/usr/bin/env python3
"""Verify GCC .map files against Board::Bbb::MemMap (BeagleBone Black Rev. C).

Checks:
  1. Entry symbol is located at 0x80000000 (MLO APP.BIN contract).
  2. All non-empty DDR output sections stay inside [0x80000000, 0x88000000)
     (or a stricter --ddr-limit such as 0x86000000 for BoobOS kernel image).
  3. .rtt stays inside [0x40300000, 0x40310000) (64 KiB OCMC).
  4. No two allocated output sections overlap in memory.

Run with --self-test to verify overlap and out-of-bounds detection.
"""

from __future__ import annotations

import argparse
import re
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import List, Optional, Tuple

DDR_BASE = 0x80000000
DDR_MAPPED_END = 0x88000000  # 128 MiB (matches Board::Bbb::MemMap::kDdrMappedEnd)
RTT_BASE = 0x40300000
RTT_END = 0x40310000         # 64 KiB OCMC

# Matches top-level output section lines in GNU ld .map files:
#   .text           0x80000000     0x1234
#   .text.startup\n                0x80000000       0x40
SECTION_RE = re.compile(r"^(\.[A-Za-z0-9_.-]+)\s+(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)")
SECTION_NAME_ONLY_RE = re.compile(r"^(\.[A-Za-z0-9_.-]+)\s*$")
CONT_ADDR_SIZE_RE = re.compile(r"^\s+(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)")
ENTRY_RE = re.compile(r"^\s+(0x[0-9a-fA-F]+)\s+Entry\s*$")


@dataclass(frozen=True)
class SectionSpan:
    name: str
    start: int
    size: int

    @property
    def end(self) -> int:
        return self.start + self.size


def parse_map_file(text: str) -> Tuple[List[SectionSpan], List[int]]:
    sections: List[SectionSpan] = []
    entry_addrs: List[int] = []
    lines = text.splitlines()
    in_mem_map = False
    pending_name: Optional[str] = None

    for line in lines:
        if line.startswith("Linker script and memory map"):
            in_mem_map = True
            continue
        if not in_mem_map:
            continue

        m_entry = ENTRY_RE.match(line)
        if m_entry:
            entry_addrs.append(int(m_entry.group(1), 16))

        if pending_name is not None:
            m_cont = CONT_ADDR_SIZE_RE.match(line)
            if m_cont:
                addr = int(m_cont.group(1), 16)
                size = int(m_cont.group(2), 16)
                if size > 0 and addr != 0:
                    sections.append(SectionSpan(pending_name, addr, size))
                pending_name = None
                continue
            pending_name = None

        m_sec = SECTION_RE.match(line)
        if m_sec:
            name = m_sec.group(1)
            addr = int(m_sec.group(2), 16)
            size = int(m_sec.group(3), 16)
            if size > 0 and addr != 0 and not name.startswith(".debug"):
                sections.append(SectionSpan(name, addr, size))
            continue

        m_name = SECTION_NAME_ONLY_RE.match(line)
        if m_name and not m_name.group(1).startswith(".debug"):
            pending_name = m_name.group(1)

    return sections, entry_addrs


def validate_sections(
    sections: List[SectionSpan],
    entry_addrs: List[int],
    *,
    ddr_limit: int = DDR_MAPPED_END,
    require_entry: bool = True,
) -> List[str]:
    errors: List[str] = []

    if require_entry:
        if not entry_addrs:
            errors.append("Missing Entry symbol in map file")
        elif len(set(entry_addrs)) > 1:
            addrs = ", ".join(f"0x{a:08X}" for a in sorted(set(entry_addrs)))
            errors.append(f"Multiple Entry definitions found: {addrs}")
        elif entry_addrs[0] != DDR_BASE:
            errors.append(f"Entry is at 0x{entry_addrs[0]:08X}, expected 0x{DDR_BASE:08X}")

    # Check bounds
    for s in sections:
        if s.name == ".rtt":
            if s.start < RTT_BASE or s.end > RTT_END:
                errors.append(
                    f"Section {s.name} [0x{s.start:08X}, 0x{s.end:08X}) "
                    f"outside RTT_RAM [0x{RTT_BASE:08X}, 0x{RTT_END:08X})"
                )
        elif s.start >= DDR_BASE:
            if s.end > ddr_limit:
                errors.append(
                    f"Section {s.name} [0x{s.start:08X}, 0x{s.end:08X}) "
                    f"exceeds mapped DDR limit 0x{ddr_limit:08X}"
                )

    # Check pairwise overlaps
    ordered = sorted(sections, key=lambda x: (x.start, x.end))
    for i in range(len(ordered) - 1):
        a, b = ordered[i], ordered[i + 1]
        if a.end > b.start:
            errors.append(
                f"Overlap: {a.name} [0x{a.start:08X}, 0x{a.end:08X}) "
                f"and {b.name} [0x{b.start:08X}, 0x{b.end:08X})"
            )

    return errors


def run_self_test() -> int:
    # 1. Valid layout
    ok_secs = [
        SectionSpan(".text.startup", 0x80000000, 0x200),
        SectionSpan(".text",         0x80000200, 0x4000),
        SectionSpan(".bss",          0x80004200, 0x1000),
        SectionSpan(".rtt",          0x40300000, 0x1900),
    ]
    errs = validate_sections(ok_secs, [0x80000000])
    assert not errs, f"Valid layout failed: {errs}"

    # 2. Overlapping sections must be caught
    ov_secs = [
        SectionSpan(".text", 0x80000000, 0x2000),
        SectionSpan(".data", 0x80001800, 0x1000),
    ]
    errs = validate_sections(ov_secs, [0x80000000])
    assert any("Overlap" in e for e in errs), f"Overlap was not detected: {errs}"

    # 3. Out-of-bounds DDR (> 128 MiB) must be caught
    oob_secs = [
        SectionSpan(".bss", 0x87FF0000, 0x20000),
    ]
    errs = validate_sections(oob_secs, [0x80000000])
    assert any("exceeds mapped DDR limit" in e for e in errs), f"DDR OOB not detected: {errs}"

    # 4. Out-of-bounds RTT (> 64 KiB OCMC) must be caught
    rtt_oob = [
        SectionSpan(".rtt", 0x4030F000, 0x2000),
    ]
    errs = validate_sections(rtt_oob, [0x80000000])
    assert any("outside RTT_RAM" in e for e in errs), f"RTT OOB not detected: {errs}"

    # 5. Wrong Entry address must be caught
    errs = validate_sections(ok_secs, [0x80000040])
    assert any("Entry is at" in e for e in errs), f"Wrong Entry not detected: {errs}"

    print("check_memory_map.py self-test: PASS (5/5 checks)")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="Verify GCC .map files against BBB memory map.")
    parser.add_argument("maps", nargs="*", type=Path, help="Path(s) to .map files")
    parser.add_argument("--ddr-limit", type=lambda s: int(s, 0), default=DDR_MAPPED_END,
                        help="Upper DDR bound (default: 0x88000000 = 128 MiB)")
    parser.add_argument("--no-entry-check", action="store_true",
                        help="Skip Entry == 0x80000000 check (e.g. SRAM bootloader)")
    parser.add_argument("--self-test", action="store_true",
                        help="Run built-in overlap/OOB self-tests")
    args = parser.parse_args()

    if args.self_test:
        return run_self_test()

    if not args.maps:
        parser.print_help()
        return 2

    failed = 0
    for map_path in args.maps:
        text = map_path.read_text(encoding="utf-8", errors="replace")
        sections, entries = parse_map_file(text)
        errs = validate_sections(
            sections,
            entries,
            ddr_limit=args.ddr_limit,
            require_entry=not args.no_entry_check,
        )
        ddr_end = max((s.end for s in sections if s.start >= DDR_BASE), default=DDR_BASE)
        ddr_used = ddr_end - DDR_BASE
        rtt_used = sum(s.size for s in sections if s.name == ".rtt")
        if errs:
            failed += 1
            print(f"[FAIL] {map_path}:")
            for e in errs:
                print(f"  - {e}")
        else:
            print(
                f"[OK]   {map_path}  "
                f"DDR_top=0x{ddr_end:08X} ({ddr_used / 1024:.1f} KiB)  "
                f"RTT={rtt_used} B"
            )

    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
