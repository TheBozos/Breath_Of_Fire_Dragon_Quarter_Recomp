"""bofdq_text_import.py <European disc> <out dir>: the official French, German, Spanish and Italian text, from the
player's own European disc (SLES-51496), as translation files for the USA game the port runs.

The European disc holds every block of text five times, one per language, in the same archives as the USA disc
(tools/bofdq_text_export.py describes them); an EMI entry's flags (its sector count's high half) tell the language:
0x200 English, 0x300 German, 0x400 French, 0x600 Spanish, 0x700 Italian. Their tables have the USA's ids (the same
banks, the same messages in the same slots), so each language's messages go under the port's names as they are:
"system" (INIT.EMI's block at 0x1150000), "extra" (0x1160000) and each scene (0x1ead000) under the name the USA disc
gives it (tools/bofdq_text_scenes.json: the CRC-32 of its English block, by area archive). The enemies' names (INIT.EMI's
records at 0x116a000 and 0x1fe1000, in the USA's order) go under "enemies" and "bosses".

The characters are Latin-1 (0xe9 e acute, 0xdf sharp s, 0xa1 and 0xbf Spanish's opening marks, 0xb0 degree), but for
0xb1, the French oe. The codes are the USA's.

Also the captions the game draws as pictures (the opening's narration, two scenes' words) and the ending movies'
subtitles: bofdq_text_pictures.py.

Writes official_<language>.json and official_<language>.pictures in the out dir. The port reads the user folder's
translations after its own, so these replace the port's own translations message by message (docs/TRANSLATIONS.md). Everything written is the game's text:
never committed, never shipped; the launcher writes it from the player's disc (Maintenance, Official translations).

    python tools/bofdq_text_import.py <image (.iso, .bin, .cue) or extracted folder> <out dir>
Prints "OK <languages>" or "ERROR import <why>".
"""
from pathlib import Path
import json
import os
import struct
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import bofdq_text_export as text  # noqa: E402  (the block layout and the message reader)
import bofdq_text_pictures as pictures  # noqa: E402  (the captions drawn as pictures)

SERIAL = 'SLES_514.96'
LANGUAGES = {0x300: ('de', 'Deutsch'), 0x400: ('fr', 'Français'), 0x600: ('es', 'Español'),
             0x700: ('it', 'Italiano')}
SPECIAL = {0xb1: 'œ'}


class ImportError_(Exception):
    pass


def archive(blob):
    """Each entry's (load address, language flags, bytes) of an EMI archive."""
    count, at = struct.unpack_from('<II', blob, 0)
    for k in range(count):
        size, sectors, load, _ = struct.unpack_from('<IIII', blob, 16 + 16 * k)
        yield load, sectors >> 16, blob[at:at + size]
        at += (sectors & 0xffff) * 2048


def as_text(m):
    """A message's bytes as a translation file writes them: characters (Latin-1), \\n, {..} for a code."""
    out, i = [], 0
    while i < len(m):
        x = m[i]
        if x == 1:
            out.append('\n')
            i += 1
        elif x < 0x20:
            n = 1 + text.PARAMETERS.get(x, 0)
            out.append('{' + ' '.join('%02X' % y for y in m[i:i + n]) + '}')
            i += n
        elif x in (0x7b, 0x7d):
            out.append('{%02X}' % x)
            i += 1
        else:
            out.append(SPECIAL.get(x) or bytes([x]).decode('latin-1'))
            i += 1
    return ''.join(out)


def table(b, t, bank):
    out = {}
    for i in range(text.u16(b, t) // 2):
        o = text.u16(b, t + 2 * i)
        if t + o < len(b):
            out['%04X' % (bank << 12 | i)] = as_text(text.message(b, t + o))
    return out


class Source:
    """The disc's files, from an image or an extracted folder."""

    def __init__(self, path):
        self.path, self.disc = path, None
        if not os.path.isdir(path):
            import bofdq_build  # noqa: E402  (BozoEngine's disc reader)
            bofdq_build.load_engine()
            try:
                self.disc = bofdq_build.ps2_disc.Disc(path)
            except Exception as e:  # noqa: BLE001
                raise ImportError_('%s: %s' % (os.path.basename(path), e))

    def names(self):
        if self.disc:
            return [e.path.replace('\\', '/') for e in self.disc.entries() if not e.is_dir]
        root = Path(self.path)
        return [p.relative_to(root).as_posix() for p in root.rglob('*') if p.is_file()]

    def read(self, name):
        if self.disc:
            return self.disc.read(name)
        return (Path(self.path) / name).read_bytes()

    def close(self):
        if self.disc:
            self.disc.close()


def translations(source):
    """{language key: translation document} from the European disc."""
    names = source.names()
    upper = {n.upper(): n for n in names}
    if SERIAL not in upper:
        raise ImportError_('this is not the European disc (SLES-51496): it has no %s' % SERIAL)
    scenes = json.loads((HERE / 'bofdq_text_scenes.json').read_text(encoding='utf-8'))['scenes']
    docs = {flag: {} for flag in LANGUAGES}
    for load, flag, b in archive(source.read(upper['IMAGE/SYSTEM/INIT.EMI'])):
        if flag not in LANGUAGES:
            continue
        if load == text.COMMON:
            system = {}
            for bank in range(1, 0xb):
                system.update(table(b, text.u32(b, 4 * bank), bank))
            docs[flag]['system'] = system
        elif load == text.EXTRA:
            more = table(b, 0, 0xd)
            for k, bank in ((1, 0xb), (2, 0xc)):
                if t := text.u16(b, 4 * k) & ~1:
                    more.update(table(b, t, bank))
            docs[flag]['extra'] = more
        elif load in text.ENEMIES:
            docs[flag][text.ENEMIES[load]] = text.names(b, as_text)
    for area, name in sorted(scenes.items()):
        if 'IMAGE/' + area.upper() not in upper:
            raise ImportError_('the disc has no IMAGE/%s' % area)
        for load, flag, b in archive(source.read(upper['IMAGE/' + area.upper()])):
            if load == text.SCENE and flag in LANGUAGES:
                docs[flag].setdefault('scene/' + name.split('/')[1], table(b, 0, 0))
    out = {}
    for flag, (key, title) in LANGUAGES.items():
        files = docs[flag]
        if 'system' not in files or 'extra' not in files:
            raise ImportError_('INIT.EMI has no %s text' % title)
        out[key] = {'format': 'bozo-translation-1', 'game': 'SLUS-20499', 'language': key, 'name': title,
                    'base': 'en', 'author': 'Capcom (the European release, SLES-51496)',
                    'notes': "The official translation, read from the player's European disc.",
                    'files': dict(sorted(files.items()))}
    return out


def captions(source):
    """{language key: [(CRC-32, pixels)]}: the captions drawn as pictures and the endings' subtitles
    (bofdq_text_pictures.py)."""
    upper = {n.upper(): n for n in source.names()}
    languages = {flag: key for flag, (key, _) in LANGUAGES.items()}
    out = {key: [] for key in languages.values()}
    for what, found in (('pictures', lambda: pictures.pictures(lambda name: source.read(upper[name]), archive, languages)),
                        ('subtitles', lambda: pictures.subtitles(source.read(upper[pictures.SUBTITLES]), languages))):
        try:
            for key, entries in found().items():
                out[key] += entries
        except (KeyError, ValueError, IndexError, struct.error) as e:  # the text still comes
            print('the %s left out: %r' % (what, e), file=sys.stderr)
    return out


def main(disc, out):
    out = Path(out)
    try:
        source = Source(disc)
        try:
            docs = translations(source)
            shown = captions(source)
        finally:
            source.close()
    except ImportError_ as e:
        print('ERROR import %s' % e)
        return 1
    out.mkdir(parents=True, exist_ok=True)
    for key, doc in docs.items():
        tmp = out / ('official_%s.json.part' % key)
        with open(tmp, 'w', encoding='utf-8', newline='\n') as f:
            json.dump(doc, f, ensure_ascii=False, indent=1)
            f.write('\n')
        os.replace(tmp, out / ('official_%s.json' % key))
        tmp = out / ('official_%s.pictures.part' % key)
        pictures.write(tmp, key, shown.get(key, []))
        os.replace(tmp, out / ('official_%s.pictures' % key))
    print('OK ' + ' '.join('%s %d' % (k, sum(len(m) for m in d['files'].values())) for k, d in docs.items()) +
          ', pictures ' + ' '.join('%s %d' % (k, len(shown.get(k, []))) for k in docs))
    return 0


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    sys.exit(main(sys.argv[1], sys.argv[2]))
