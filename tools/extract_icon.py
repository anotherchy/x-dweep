#!/usr/bin/env python3
"""Writes the largest icon of a PE's first icon group as a .ico file.

Usage: extract_icon.py <exe> <out.ico>
(sips can then convert it: sips -s format png out.ico --out icon.png)
"""
import struct
import sys

data = open(sys.argv[1], 'rb').read()
pe = struct.unpack_from('<I', data, 0x3C)[0]
nsec = struct.unpack_from('<H', data, pe + 6)[0]
opt = pe + 24
opt_size = struct.unpack_from('<H', data, pe + 20)[0]
rsrc_rva = struct.unpack_from('<I', data, opt + 96 + 2 * 8)[0]
sections = []
for i in range(nsec):
  s = pe + 24 + opt_size + 40 * i
  vsize, va, rawsize, raw = struct.unpack_from('<IIII', data, s + 8)
  sections.append((va, max(vsize, rawsize), raw))


def off(rva):
  for va, size, raw in sections:
    if va <= rva < va + size:
      return raw + rva - va
  raise ValueError(hex(rva))


base = off(rsrc_rva)


def entries(dir_off):
  named, ids = struct.unpack_from('<HH', data, dir_off + 12)
  for i in range(named + ids):
    name, target = struct.unpack_from('<II', data, dir_off + 16 + 8 * i)
    yield name, target


def leaf(target):
  # Descends through the first entry of each level to the data entry.
  while target & 0x80000000:
    target = next(entries(base + (target & 0x7FFFFFFF)))[1]
  rva, size = struct.unpack_from('<II', data, base + target)
  return data[off(rva):off(rva) + size]


types = dict(entries(base))
icons = {name: target for name, target in entries(base + (types[3] & 0x7FFFFFFF))}
group = leaf(next(entries(base + (types[14] & 0x7FFFFFFF)))[1])
count = struct.unpack_from('<H', group, 4)[0]
best = None
for i in range(count):
  w, h, colors, _, planes, bits, size, icon_id = struct.unpack_from('<BBBBHHIH', group, 6 + 14 * i)
  key = ((w or 256) * (h or 256), bits)
  if best is None or key > best[0]:
    best = (key, group[6 + 14 * i:6 + 14 * i + 12], icon_id)
image = leaf(icons[best[2]])
with open(sys.argv[2], 'wb') as f:
  f.write(struct.pack('<HHH', 0, 1, 1))
  f.write(best[1][:8] + struct.pack('<I', len(image)) + struct.pack('<I', 22))
  f.write(image)
