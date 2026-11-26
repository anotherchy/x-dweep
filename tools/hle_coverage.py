#!/usr/bin/env python3
"""Compare a PE's imports.tsv with the HLE handlers x86recomp registers.

Usage: hle_coverage.py <x86recomp src dir> <imports.tsv>
"""
import pathlib
import re
import sys

src, imports = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
have = set()
pat = re.compile(r'\b(HLE|HLE64|HLE_NAMED|HLE_NAMED_X)\(\s*"([^"]+)"\s*,\s*("?)([^,"\s]+)')
reg = re.compile(r'Registrar\s+\w+\s*\{\s*"([^"]+)"\s*,\s*"([^"]+)"')
for f in src.rglob("*.cpp"):
  text = f.read_text(errors="ignore")
  for m in pat.finditer(text):
    have.add((m.group(2).lower(), m.group(4)))
  for m in reg.finditer(text):
    have.add((m.group(1).lower(), m.group(2)))
missing = {}
total = 0
for line in imports.read_text().splitlines()[1:]:
  _, dll, sym = line.split("\t")
  total += 1
  if (dll.lower(), sym) not in have:
    missing.setdefault(dll, []).append(sym)
n = sum(len(v) for v in missing.values())
print(f"imports {total}, implemented {total - n}, missing {n}")
for dll, syms in missing.items():
  print(f"  {dll}: {' '.join(syms)}")
