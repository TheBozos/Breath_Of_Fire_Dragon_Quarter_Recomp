"""The text tools (tools/bofdq_text_*.py) and the translations' enemy names, without the game's files."""
import json
import struct
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import bofdq_text_export as export  # noqa: E402
import bofdq_text_import as importer  # noqa: E402
import bofdq_text_pictures as pictures  # noqa: E402


class SubtitlePages(unittest.TestCase):
    def test_blocks_go_to_their_place(self):
        # Each 256-byte block filled with its number: in rows, block 1 is under block 0 and block 2 beside it, and the
        # second video memory page (block 32) starts 128 pixels (64 bytes) to the right.
        page = b''.join(bytes([b]) * 256 for b in range(256))
        rows = pictures.in_rows(page)
        at = lambda x, y: rows[y * 256 + x // 2]  # noqa: E731
        self.assertEqual([at(0, 0), at(0, 16), at(32, 0), at(128, 0), at(0, 128)], [0, 1, 2, 32, 128])
        self.assertEqual(sorted(rows), sorted(page))

    def test_a_language_is_its_entry_number(self):
        size = pictures.PAGE_HEADER + pictures.PAGE_STEP * pictures.SUBTITLE_PAGES
        sectors = (size + 2047) // 2048
        head = struct.pack('<IIII', 2, 2048, 0, 0)
        head += b''.join(struct.pack('<IIII', size, 0x1901 << 16 | sectors, 0xffffffff, n) for n in (2, 4))
        blob = head.ljust(2048, b'\0') + b''.join(bytes([n]) * (sectors * 2048) for n in (2, 4))
        found = pictures.subtitles(blob, {0x300: 'de', 0x400: 'fr'})
        self.assertEqual(list(found), ['fr'])
        self.assertEqual([k - pictures.SUBTITLE_KEY for k, _ in found['fr']], [0, 1, 2, 3])
        self.assertTrue(all(data == b'\4' * pictures.PAGE_BYTES for _, data in found['fr']))


class EnemyNames(unittest.TestCase):
    def test_names_by_record(self):
        table = b''.join(n.ljust(export.RECORD, b'\0') for n in (b'Goo', b'\xc9l\xe9ment'))
        self.assertEqual(importer.text.names(table, importer.as_text), {'0000': 'Goo', '0001': 'Élément'})

    def test_the_translations_names(self):
        for path in sorted((ROOT / 'translations').glob('*.json')):
            files = json.loads(path.read_text(encoding='utf-8'))['files']
            for file, count in (('enemies', 97), ('bosses', 40)):
                for key, name in files[file].items():
                    with self.subTest(language=path.stem, file=file, key=key):
                        self.assertRegex(key, '^[0-9A-F]{4}$')
                        self.assertLess(int(key, 16), count)
                        self.assertTrue(0 < len(name) <= 14, name)


if __name__ == '__main__':
    unittest.main()
