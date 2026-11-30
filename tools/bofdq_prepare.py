"""Prepare Breath of Fire: Dragon Quarter's resident and overlay code images for BozoEngine's ELF-based recompiler.

SLUS_204.99 is a CodeWarrior link (.mwcats) that kept its symbol table (no DWARF): every function of the main program
and of the overlays is named, with its size. The 'main' section (0x100000, WAX) holds the EE code from crt0 up to the
VU microcode (.vutext at 0x26e700), then the microcode and the data.

The overlays' sections are empty in the ELF. Their code is in MWo3 modules (Onimusha's CodeWarrior format) inside the
disc's EMI archives, already linked at their slot address, each named in its header like its ELF section:

  0x1000000  game00.bin (IMAGE/SYSTEM/GAME00.EMI), rtest00.bin
  0x10c0000  commu00.bin (COMMU00.EMI), magic_*.bin (IMAGE/MAGIC)
  0x1140000  the areas' xNNN.bin, tNNN.bin, eNNN.bin (IMAGE/AREA/X, T, E)

An EMI archive: a count, the data's start (0x800), an 8-byte name, then 16-byte entries (size, 2-KB sectors, type,
load address); the entries' data follow one another from the start, each sector-aligned. A module is the data of an
entry that begins with 'MWo3'.

Each distinct module (by content) becomes its own ELF (tools/wrap_elf.py) with its ELF section's FUNC symbols, and its
64-byte header (load, sizes, name) the identity the runtime selects it by. No instruction or relocation is executed.
Everything written is local game-derived data (never committed).

  python -I tools/bofdq_prepare.py <game dir> <out dir>

Writes <out>/bofdq.elf, <out>/<module>.elf, <out>/<module>.identity, <out>/bofdq_modules.txt (one line per module:
name load end) and <out>/bofdq_modules.cmake (the modules and the number of files each is generated into).
"""
from pathlib import Path
import hashlib
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from wrap_elf import wrap  # noqa: E402

ELF_SHA1 = '9f50a4f7919a6baf981a196f66c17b4bb4d2cae3'  # SLUS_204.99, NTSC-U 1.00
MAIN_SECTION = 4
MAIN_CODE = (0x100000, 0x26e700)  # crt0 .. .vutext
IDENTITY_BYTES = 64
CHUNK_BYTES = 0x10000  # a module's code per generated file (game00.bin: 8 files)

SH = struct.Struct('<10I')


def headers(blob):
    off = struct.unpack_from('<I', blob, 0x20)[0]
    count = struct.unpack_from('<H', blob, 0x30)[0]
    return [list(SH.unpack_from(blob, off + i * 40)) for i in range(count)]


def section_names(blob, sections):
    si = struct.unpack_from('<H', blob, 0x32)[0]
    base = sections[si][4]
    return [blob[base + s[0]:blob.index(b'\0', base + s[0])].decode('latin-1') for s in sections]


def finish(blob, sections, names):
    out = bytearray(blob)
    si = struct.unpack_from('<H', blob, 0x32)[0]
    sections[si][4] = len(out)
    sections[si][5] = len(names)
    out += names
    out += bytes((-len(out)) % 4)
    struct.pack_into('<I', out, 0x20, len(out))
    struct.pack_into('<H', out, 0x30, len(sections))
    out += b''.join(SH.pack(*s) for s in sections)
    return out


def elf_symbols(elf, sections):
    symtab = next(s for s in sections if s[1] == 2)
    strtab = sections[symtab[6]]
    for off in range(symtab[4], symtab[4] + symtab[5], 16):
        name, value, size, info, _other, shndx = struct.unpack_from('<IIIBBH', elf, off)
        end = elf.index(b'\0', strtab[4] + name)
        yield elf[strtab[4] + name:end].decode('latin-1'), value, size, info & 15, shndx


def resident(elf, sections, out):
    elf = bytearray(elf)
    shoff = struct.unpack_from('<I', elf, 0x20)[0]
    # The resident program: describe only its EE code as executable (the load image is unchanged). The empty overlay
    # sections stay (their symbols name the overlays), with no executable flag: no code of theirs is in this file.
    for i, s in enumerate([list(s) for s in sections]):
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


def find_modules(game):
    """Every MWo3 module in the EMI archives: {sha1: [name, raw bytes, [source files]]}."""
    found = {}
    for path in sorted(game.glob('IMAGE/**/*.EMI')):
        blob = path.read_bytes()
        count, start = struct.unpack_from('<2I', blob, 0)
        at = start
        for i in range(count):
            size, sectors, _kind, _addr = struct.unpack_from('<IHHI', blob, 0x10 + i * 16)
            if blob[at:at + 4] == b'MWo3':
                load, text, data, _bss, end = struct.unpack_from('<5I', blob, at + 8)
                name = blob[at + 0x20:at + 0x40].split(b'\0')[0].decode('latin-1')
                if end != load + 0x40 + text + data:
                    raise ValueError(f'{path.name}: MWo3 module {name} with an unexpected end address')
                raw = blob[at:at + 0x40 + text + data]
                entry = found.setdefault(hashlib.sha1(raw).hexdigest(), [name, raw, []])
                entry[2].append(str(path.relative_to(game)))
            at += sectors * 0x800
    return found


def main(game, out):
    game = Path(game)
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    elf = (game / 'SLUS_204.99').read_bytes()
    if hashlib.sha1(elf).hexdigest() != ELF_SHA1:
        raise ValueError('SLUS_204.99: not the NTSC-U Breath of Fire: Dragon Quarter executable this port is built against')
    sections = headers(elf)
    names = section_names(elf, sections)
    flags = struct.unpack_from('<I', elf, 0x24)[0]
    resident(elf, sections, out)

    # Overlay FUNC symbols by ELF section name (game00, x000, magic_000, ...), relative to the section's address.
    by_section = {}
    for name, value, size, kind, shndx in elf_symbols(elf, sections):
        if kind == 2 and size and 0 < shndx < len(names) and shndx != MAIN_SECTION and names[shndx].endswith('.bin'):
            stem = names[shndx][:-4]
            value -= sections[shndx][3]
            by_section.setdefault(stem, {})
            if value not in by_section[stem] or size > by_section[stem][value][1]:
                by_section[stem][value] = (name, size)

    used = {}
    identities = {}
    listing = []
    for digest, (modname, raw, sources) in sorted(find_modules(game).items(), key=lambda kv: (kv[1][0], kv[0])):
        stem = modname.split('.')[0]
        image_name = stem if stem not in used else f'{stem}_{len(used[stem])}'
        used.setdefault(stem, []).append(digest)
        identity = raw[:IDENTITY_BYTES]
        if identity in identities:
            raise ValueError(f'{image_name}: same {IDENTITY_BYTES}-byte header as {identities[identity]} with different code')
        identities[identity] = image_name
        load, text, _data, bss = struct.unpack_from('<4I', raw, 8)

        image = bytearray(wrap(raw, flags))
        sh = headers(image)
        isi = struct.unpack_from('<H', image, 0x32)[0]
        inames = bytearray(image[sh[isi][4]:sh[isi][4] + sh[isi][5]])
        strings = bytearray(b'\0')
        symbols = bytearray(16)
        symbols_from = by_section.get(stem, {})
        word = lambda a: struct.unpack_from('<I', raw, a - load)[0] if 0 <= a - load <= len(raw) - 4 else None
        kept = 0
        for offset, (fname, size) in sorted(symbols_from.items()):
            addr = load + offset
            index = next((i for i, s in enumerate(sh) if s[2] & 4 and s[3] <= addr < s[3] + s[5]), None)
            if index is None:
                continue
            # The ELF is the developers' link: keep a symbol only where the disc's module agrees (its last
            # instructions are the return and its delay slot, or a jump).
            last = word(addr + size - 8)
            if last is None or not (last == 0x03E00008 or last >> 26 in (2, 3) or last & 0xFC00003F == 0x00000008):
                continue
            kept += 1
            symname = len(strings)
            strings += fname.encode('latin-1') + b'\0'
            symbols += struct.pack('<IIIBBH', symname, addr, size, 0x12, 0, index)
        strname = len(inames)
        inames += b'.strtab\0'
        strindex = len(sh)
        sh.append([strname, 3, 0, 0, len(image), len(strings), 0, 0, 1, 0])
        image += strings
        image += bytes((-len(image)) % 4)
        symname = len(inames)
        inames += b'.symtab\0'
        sh.append([symname, 2, 0, 0, len(image), len(symbols), strindex, 1, 4, 16])
        image += symbols
        (out / f'{image_name}.elf').write_bytes(finish(image, sh, inames))
        (out / f'{image_name}.identity').write_bytes(identity)
        end = load + len(raw) + bss
        chunks = max(1, (text + CHUNK_BYTES - 1) // CHUNK_BYTES)
        listing.append((image_name, load, end, chunks))
        print(f'{image_name:12s} load {load:#x} end {end:#x} symbols {kept}/{len(symbols_from)} files {chunks} '
              f'from {", ".join(sorted(set(sources))[:2])}{" ..." if len(set(sources)) > 2 else ""}')

    (out / 'bofdq_modules.txt').write_text(''.join(f'{n} {l:#x} {e:#x}\n' for n, l, e, _ in listing))
    (out / 'bofdq_modules.cmake').write_text('set(bofdq_modules ' + ' '.join(f'{n}:{c}' for n, _, _, c in listing) + ')\n')
    print(f'bofdq.elf (resident code {MAIN_CODE[0]:#x}..{MAIN_CODE[1]:#x}) + {len(listing)} overlay modules -> {out}')


if __name__ == '__main__':
    main(*sys.argv[1:])
