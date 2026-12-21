#!/usr/bin/env python3
"""Patch QNX socketcan mods-can.so (commit 14933748, sha256 f6fa7c03...5257d6).

Fixes in sockcan_input():
 1. the loopback copy handed to sockcan_deliver() is never freed (one mbuf + tag
    leaked per transmitted frame); after the patch it is m_freem()'d after delivery.
 2. the "Unable to copy loopback frame" log + OERRORS increment fire on every
    successful copy (inverted test); the patch skips them.
"""
import hashlib, struct, sys

SRC_SHA = "f6fa7c035fa38a0678d51e6d3335e765ae88dbeb9795db17e058e46e0d5257d6"

def b(pc, tgt):  return 0x14000000 | (((tgt - pc) >> 2) & 0x3ffffff)
def bl(pc, tgt): return 0x94000000 | (((tgt - pc) >> 2) & 0x3ffffff)

DELIVER, MFREEM = 0x20e0, 0x1a70
# (address, expected original word, new word)
EDITS = [
    (0x28c8, None, b(0x28c8, 0x28f4)),     # skip bogus ERR log + OERRORS counter
    (0x28cc, None, bl(0x28cc, DELIVER)),   # cave: sockcan_deliver(dev, copy, pcb)
    (0x28d0, None, 0xAA1803E0),            #       mov x0, x24   (the loopback copy)
    (0x28d4, None, bl(0x28d4, MFREEM)),    #       m_freem(copy)
    (0x28d8, None, b(0x28d8, 0x296c)),     #       back to the original path
    (0x2968, bl(0x2968, DELIVER), b(0x2968, 0x28cc)),  # was: bl sockcan_deliver
]

src, dst = sys.argv[1], sys.argv[2]
data = bytearray(open(src, "rb").read())
if hashlib.sha256(data).hexdigest() != SRC_SHA:
    sys.exit("input is not the 14933748 prebuilt mods-can.so; not patching")
for addr, old, new in EDITS:
    cur = struct.unpack_from("<I", data, addr)[0]
    if old is not None and cur != old:
        sys.exit(f"unexpected word at {addr:#x}: {cur:#010x}")
    struct.pack_into("<I", data, addr, new)
open(dst, "wb").write(data)
print(hashlib.sha256(data).hexdigest(), dst)
