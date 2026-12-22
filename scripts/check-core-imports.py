#!/usr/bin/env python3
"""Fails when the doorbell plugin has a strong import, or grows. SceShell starts plugins
before SceNet is loaded, and rejects the whole plugin without a word. SceShell also has
little memory to spare: over 1 MB of plugin kept a console from booting."""
import struct
import sys

data = open(sys.argv[1], "rb").read()
offset, base = struct.unpack("<II", data[52 + 4:52 + 12])
info = offset + (struct.unpack("<I", data[24:28])[0] & 0x3FFFFFFF)
start, end = struct.unpack("<II", data[info + 44:info + 52])
bad, names = [], []
while start < end:
    at = offset + start
    size, _, flags = struct.unpack("<3H", data[at:at + 6])
    pointer = struct.unpack("<I", data[at + (16 if size == 0x24 else 20):][:4])[0]
    name = data[offset + pointer - base:].split(b"\0", 1)[0].decode()
    names.append(name)
    if not flags & 0x8:
        bad.append(name)
    start += size
if not names or bad:
    sys.exit("strong imports in the core: " + (", ".join(bad) or "none found, layout changed"))
print("core imports, all weak: " + ", ".join(names))

LIMIT = 64 * 1024
count = struct.unpack("<H", data[44:46])[0]
size = sum(struct.unpack("<I", data[at + 20:at + 24])[0] for at in range(52, 52 + 32 * count, 32)
           if struct.unpack("<I", data[at:at + 4])[0] == 1)
if size > LIMIT:
    sys.exit(f"the plugin takes {size} bytes of the home screen, over the limit of {LIMIT}")
print(f"home screen memory: {size} bytes, plus a 32 KB stack")
