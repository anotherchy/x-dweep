#!/usr/bin/env python3
"""Lists `jmp [4*reg + table]` switches whose Ghidra jump table is missing
or incomplete, with the bound from the preceding `cmp reg, N; ja`, as
manifest `jumptable` lines.

Usage: find_jumptables.py <objdump -M intel listing> <jumptables.tsv>
"""
import re
import sys

asm = open(sys.argv[1]).read().splitlines()
known = {}
for line in open(sys.argv[2]).read().splitlines()[1:]:
  parts = line.split('\t')
  known[int(parts[0], 16)] = [t for t in (parts[1].split(',') if len(parts) > 1 else []) if t]
pat = re.compile(r'^\s*([0-9a-f]+):\s+jmp\s+dword ptr \[4\*(\w+) \+ 0x([0-9a-f]+)\]')
for i, line in enumerate(asm):
  m = pat.match(line)
  if not m:
    continue
  va, reg, table = int(m.group(1), 16), m.group(2), int(m.group(3), 16)
  bound = None
  for back in asm[max(0, i - 8):i][::-1]:
    c = re.search(r'cmp\s+' + reg + r', (0x[0-9a-f]+|\d+)$', back)
    if c:
      bound = int(c.group(1), 0) + 1
      break
  have = len(known.get(va, []))
  if bound and have < bound:
    print(f"jumptable {va:08X} {table:08X} {bound}  # Ghidra had {have} targets")
  elif not bound and not have:
    print(f"# {va:08X}: table {table:08X}, bound not found")
