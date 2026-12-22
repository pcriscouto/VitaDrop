#!/usr/bin/env python3
"""Fails when the background core has a strong import. SceShell starts plugins
before SceNet is loaded, and rejects the whole plugin without a word."""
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
