"""bofdq_text_export.py <game dir> <out dir>: the game's whole English text, from the player's disc, as translation files.

The text is in the disc's EMI archives (IMAGE/**/*.EMI: a count and the data's start, then 16 bytes an entry: size,
sectors | flags << 16, load address, ?), each block stored as the game loads it:

- the common block (loaded at 0x1150000, INIT.EMI): tables of banks 1-A (phrases, items, weapons, armor, shields, key
  items, skills, abilities, battle words, area names), bank n's table at the u32 at +4n;
- the extra block (0x1160000): bank D's table at its start, banks B and C's at the u16 at +4 and +8 (low bit off);
- the scene blocks (0x1ead000, one an area event, the same block in several areas): one table, bank 0.

A table is u16 offsets (the first: the table's size) to messages, each up to its 0 (a code's parameters included,
runtime/bofdq_text.cpp). Its spare slots all point at the block's end. A scene is named, as the port names it, by
the CRC-32 of its block up to its table's highest offset.

The enemies' names are not messages: each is the first 24 bytes of its enemy's record (0xf8 bytes; INIT.EMI's entries
at 0x116a000, the enemies, and 0x1fe1000, the bosses), named by the record's number.

Writes en_system.json, en_extra.json, en_enemies.json, en_bosses.json and en_scene_XXXXXXXX.json, in the form docs/TRANSLATIONS.md describes: ready
to copy and translate. Everything written is the game's text (never committed).
"""
from pathlib import Path
import json
import struct
import sys
import zlib

PARAMETERS = {0x03: 1, 0x05: 1, 0x06: 1, 0x0a: 1, 0x0f: 1, 0x16: 1, 0x0d: 2, 0x10: 2, 0x11: 2, 0x14: 2, 0x15: 2, 0x17: 2,
              0x07: 3}
LONGEST = 0x2000
SCENE, COMMON, EXTRA = 0x1ead000, 0x1150000, 0x1160000
ENEMIES = {0x116a000: 'enemies', 0x1fe1000: 'bosses'}
RECORD, NAME = 0xf8, 24


def u16(b, at):
    return struct.unpack_from('<H', b, at)[0] if at + 2 <= len(b) else 0


def u32(b, at):
    return struct.unpack_from('<I', b, at)[0] if at + 4 <= len(b) else 0


def emi(blob):
    """Each entry's (load address, bytes) of an EMI archive."""
    count, at = struct.unpack_from('<II', blob, 0)
    for k in range(count):
        size, sectors, load, _ = struct.unpack_from('<IIII', blob, 16 + 16 * k)
        yield load, blob[at:at + size]
        at += (sectors & 0xffff) * 2048


def message(b, at):
    out = bytearray()
    while at < len(b) and len(out) < LONGEST:
        x = b[at]
        at += 1
        if x == 0:
            break
        out.append(x)
        for _ in range(PARAMETERS.get(x, 0)):
            out.append(b[at] if at < len(b) else 0)
            at += 1
    return bytes(out)


def text(m):
    """A message as a translation file has it: characters, \\n for 0x01, {..} for a code with its parameters."""
    out, i = [], 0
    while i < len(m):
        x = m[i]
        if 0x20 <= x <= 0x7a and x not in (0x7b, 0x7d):
            out.append(chr(x))
            i += 1
        elif x == 1:
            out.append('\n')
            i += 1
        else:
            n = 1 + PARAMETERS.get(x, 0)
            out.append('{' + ' '.join('%02X' % y for y in m[i:i + n]) + '}')
            i += n
    return ''.join(out)


def table(b, t, bank):
    out = {}
    for i in range(u16(b, t) // 2):
        o = u16(b, t + 2 * i)
        if t + o < len(b):
            out['%04X' % (bank << 12 | i)] = text(message(b, t + o))
    return out


def names(b, convert=text):
    """{record number: name} of a table of enemies' records (convert: a name's bytes as a file writes them)."""
    return {'%04X' % i: convert(b[i * RECORD:i * RECORD + NAME].split(b'\0')[0]) for i in range(len(b) // RECORD)}


def scene_name(b):
    end = max(u16(b, 2 * i) for i in range(u16(b, 0) // 2))
    return 'scene/%08X' % (zlib.crc32(b[:end]) & 0xffffffff)


def write(path, file, messages, notes=None):
    doc = {'format': 'bozo-translation-1', 'game': 'SLUS-20499', 'language': 'en', 'name': 'English'}
    if notes:
        doc['notes'] = notes
    doc['files'] = {file: messages}
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(doc, f, ensure_ascii=False, indent=2)
        f.write('\n')


def main(game, out):
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    scenes, common, extra, enemies = {}, None, None, {}
    for path in sorted(Path(game).rglob('*')):
        if path.suffix.upper() != '.EMI':
            continue
        for load, b in emi(path.read_bytes()):
            if load == SCENE:
                scenes.setdefault(b, []).append(path.stem.upper())
            elif load == COMMON:
                common = b
            elif load == EXTRA:
                extra = b
            elif load in ENEMIES and path.stem.upper() == 'INIT':
                enemies[ENEMIES[load]] = names(b)
    if common is None or extra is None:
        sys.exit('no text blocks under %s: the extracted disc (scripts/extract_iso.sh)?' % game)

    system = {}
    for bank in range(1, 0xb):
        system.update(table(common, u32(common, 4 * bank), bank))
    write(out / 'en_system.json', 'system', system)

    more = table(extra, 0, 0xd)
    for k, bank in ((1, 0xb), (2, 0xc)):
        if t := u16(extra, 4 * k) & ~1:
            more.update(table(extra, t, bank))
    write(out / 'en_extra.json', 'extra', more)
    for file, found in enemies.items():
        write(out / ('en_%s.json' % file), file, found)

    total = len(system) + len(more)
    for b, areas in sorted(scenes.items(), key=lambda kv: kv[1][0]):
        name = scene_name(b)
        messages = table(b, 0, 0)
        write(out / ('en_' + name.replace('/', '_') + '.json'), name, messages, 'in ' + ', '.join(areas))
        total += len(messages)
    print('%d system, %d extra, %d scenes: %d messages; %d names' %
          (len(system), len(more), len(scenes), total, sum(len(n) for n in enemies.values())))


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2])
