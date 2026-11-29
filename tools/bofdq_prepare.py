"""Prepare Breath of Fire: Dragon Quarter's resident code image for BozoEngine's ELF-based recompiler.

SLUS_204.99 is a CodeWarrior link (.mwcats) that kept its symbol table (no DWARF): every function of the main program
is named, with its size. The 'main' section (0x100000, WAX) holds the EE code from crt0 up to the VU microcode
(.vutext at 0x26e700), then the microcode and the data. The overlays' sections (game00.bin and rtest00.bin at
0x1000000, commu00.bin and magic_*.bin at 0x10c0000, the areas' x/t/eNNN.bin at 0x1140000) are empty in the ELF:
their code is in the disc's EMI archives (IMAGE/SYSTEM/GAME00.EMI, ..., IMAGE/AREA/*/*.EMI). The menus run on the
resident program alone; the overlays come later.

No instruction or relocation is executed. Everything written is local game-derived data (never committed).

  python -I tools/bofdq_prepare.py <game dir> <out dir>

Writes <out>/bofdq.elf.
"""
from pathlib import Path
import hashlib
import struct
import sys

ELF_SHA1 = '9f50a4f7919a6baf981a196f66c17b4bb4d2cae3'  # SLUS_204.99, NTSC-U 1.00
MAIN_SECTION = 4
MAIN_CODE = (0x100000, 0x26e700)  # crt0 .. .vutext

SH = struct.Struct('<10I')


def headers(blob):
    off = struct.unpack_from('<I', blob, 0x20)[0]
    count = struct.unpack_from('<H', blob, 0x30)[0]
    return [list(SH.unpack_from(blob, off + i * 40)) for i in range(count)]


def main(game, out):
    game = Path(game)
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    elf = bytearray((game / 'SLUS_204.99').read_bytes())
    if hashlib.sha1(elf).hexdigest() != ELF_SHA1:
        raise ValueError('SLUS_204.99: not the NTSC-U Breath of Fire: Dragon Quarter executable this port is built against')
    sections = headers(elf)
    shoff = struct.unpack_from('<I', elf, 0x20)[0]
    # The resident program: describe only its EE code as executable (the load image is unchanged). The empty overlay
    # sections stay (their symbols name the overlays), with no executable flag: no code of theirs is in this file.
    for i, s in enumerate(sections):
        if i == MAIN_SECTION:
            s[5] = MAIN_CODE[1] - MAIN_CODE[0]
        elif s[1] == 1 and s[5] == 0:
            s[2] &= ~4
        SH.pack_into(elf, shoff + i * 40, *s)
    # The overlays' program headers (empty, at 0x1000000 and up) load nothing: dropped (PT_NULL), so the loader sees the
    # resident image alone.
    phoff = struct.unpack_from('<I', elf, 0x1c)[0]
    phnum = struct.unpack_from('<H', elf, 0x2c)[0]
    for i in range(1, phnum):
        kind, _off, _vaddr, _paddr, filesz = struct.unpack_from('<5I', elf, phoff + i * 32)
        if kind == 1 and filesz == 0:
            struct.pack_into('<I', elf, phoff + i * 32, 0)
    (out / 'bofdq.elf').write_bytes(elf)
    print(f'bofdq.elf: resident code {MAIN_CODE[0]:#x}..{MAIN_CODE[1]:#x} -> {out}')


if __name__ == '__main__':
    main(*sys.argv[1:])
