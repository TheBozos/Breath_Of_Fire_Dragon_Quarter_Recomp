"""bofdq_text_pictures.py: the captions the game draws as pictures, in the European disc's languages, for
bofdq_text_import.py. Pure Python (the launcher's own Python has no imaging library).

Some story captions are not text but pictures of it, uploaded from RAM by Sce_pixel_trans (0x226200) as the scene
draws them:
  - the opening's narration ("This is a tiny tale of time.."), T007E000.EMI: a 256x256 8-bit picture at 0x1e2d400,
    ten rows of 24 pixels, drawn a row at a time by T007's telop_disp (0x1141e80) at fixed places and widths;
  - "I'll choose you!" (T005.EMI, T006.EMI) and Chetyre's last words (T022.EMI): 256x256 4-bit pictures at 0x1dad000.
The European disc has each in every language (TIM2 files, an EMI entry per language; the English byte for byte the
USA's, the palettes all the same). Its narration is laid out its own way (another row for a longer line, an eleventh
in a second picture), so each language's lines are laid again into the USA's rows, each line where the English draws
its own, made smaller where it is wider than the English is drawn (the program's widths); a caption's words where
the English's are, no wider.

The ending movies' subtitles are pictures too (SUBTITLE.EMI, an entry a language, its fourth word the language's
number: the text's flag's high byte): a 0x100-byte header, then four pages of 512x256 4-bit pixels (twelve lines, 20
rows each) and a palette. A page is stored as the game sends it, one video memory block (32x16 pixels, 256 bytes) after
another in the blocks' order; it is written in rows. The lines, their order and their times (the program's table) are
the USA's, so each language's pages are used whole.

Writes official_<language>.pictures: b"BOFDQPX1", the language (8 bytes, zero padded), a u32 count, then for each
picture the CRC-32 of the English pixels it replaces (u32), its size (u32) and the language's pixels in the USA's
layout. The port's Sce_pixel_trans override uploads those in place of the English (runtime/bofdq_text.cpp); the
subtitles' pages have SUBTITLE_KEY + the page in place of the CRC-32 (runtime/bofdq_movie.cpp). Never committed, never shipped: the game's pictures, read from the player's disc.
"""
import struct
import zlib

ENGLISH = 0x200
NARRATION = ('IMAGE/AREA/T/T007E000.EMI', 0x1e3d800, 0x1e4dc00)
CAPTIONS = (('IMAGE/AREA/T/T005.EMI', 0x1dad000), ('IMAGE/AREA/T/T006.EMI', 0x1dad000),
            ('IMAGE/AREA/T/T022.EMI', 0x1dad000))
ROW = 24
SUBTITLES = 'IMAGE/SYSTEM/SUBTITLE.EMI'
SUBTITLE_KEY, SUBTITLE_PAGES = 0x53554230, 4  # "SUB0"
PAGE_HEADER, PAGE_BYTES, PAGE_STEP = 0x100, 0x10000, 0x10400  # (a page's pixels, then its 0x400-byte palette)
# The 32 blocks of a 4-bit video memory page (128x128 pixels: 4 across, 8 down), by place.
BLOCKS = (0, 2, 8, 10, 1, 3, 9, 11, 4, 6, 12, 14, 5, 7, 13, 15,
          16, 18, 24, 26, 17, 19, 25, 27, 20, 22, 28, 30, 21, 23, 29, 31)

# The narration's seven lines as the USA's T007 telop_disp draws them: (row, x, width) on the 512-wide screen, a line
# of two rows side by side (its picture row ends at 256).
USA_LINES = (((0, 0x90, 0xd8),), ((1, 0x7c, 0xcc), (2, 0x14a, 0x3c)), ((3, 0x7c, 0xf0), (4, 0x16d, 0x18)),
             ((5, 0x6e, 0xf0), (6, 0x166, 0x30)), ((7, 0x80, 0x100),), ((8, 0x88, 0xf0),), ((9, 0xdd, 0x60),))
# Each language's rows for those seven lines: n the first picture's row n, 10 + n the second's.
LINES = {
    'de': ((0, 1), (2, 3), (4, 5), (6, 7), (8, 9), (10,), (11,)),
    'fr': ((0, 1), (2,), (3, 4), (5, 6), (7, 8), (9,), (10,)),
    'es': ((0, 1), (2, 3), (4,), (5, 6), (7, 8), (9,), (10,)),
    'it': ((0,), (1,), (2,), (3, 4), (5, 6), (7,), (8,)),
}
GAP = 5  # pixels between two rows of one line (a space)


class Picture:
    """A TIM2's first picture: its size, bits a pixel (4, 8), indices by row and palette colours by index."""

    def __init__(self, data):
        if data[:4] != b'TIM2':
            raise ValueError('not a TIM2 picture')
        total, clut, image, header = struct.unpack_from('<IIIH', data, 16)
        colours, _, _, clut_type, image_type = struct.unpack_from('<HBBBB', data, 30)
        self.w, self.h = struct.unpack_from('<HH', data, 36)
        if image_type not in (4, 5) or clut_type & 0x3f != 1:
            raise ValueError('a TIM2 of another kind (%d, %d)' % (image_type, clut_type))
        self.bits = 4 if image_type == 4 else 8
        pixels = data[16 + header:16 + header + image]
        stored = data[16 + header + image:16 + header + image + clut]
        palette = []
        for i in range(len(stored) // 2):
            v = stored[2 * i] | stored[2 * i + 1] << 8
            palette.append(((v & 31) << 3, (v >> 5 & 31) << 3, (v >> 10 & 31) << 3, 255 if v >> 15 else 0))
        if self.bits == 8:  # CSM1: the index's bits 3 and 4 swapped
            palette = [palette[(i & 0xe7) | (i & 8) << 1 | (i & 16) >> 1] for i in range(256)]
        self.palette = palette[:1 << self.bits]
        if self.bits == 8:
            self.rows = [list(pixels[y * self.w:(y + 1) * self.w]) for y in range(self.h)]
        else:
            half = self.w // 2
            self.rows = [[b >> s & 15 for b in pixels[y * half:(y + 1) * half] for s in (0, 4)] for y in range(self.h)]
        counts = {}
        for row in self.rows:
            for p in row:
                counts[p] = counts.get(p, 0) + 1
        self.bg = max(counts, key=counts.get)
        self.ink = [max(c[:3]) > 40 for c in self.palette]

    def bytes(self, rows):
        if self.bits == 8:
            return b''.join(bytes(r) for r in rows)
        return b''.join(bytes(r[x] | r[x + 1] << 4 for x in range(0, len(r), 2)) for r in rows)

    def nearest(self, colour, cache={}):
        key = (id(self), colour)
        if key not in cache:
            cache[key] = min(range(len(self.palette)),
                             key=lambda i: sum((a - b) ** 2 for a, b in zip(self.palette[i], colour)))
        return cache[key]


def columns(pic, rows):
    """The first and last columns (end excluded) with ink in the rows, or None."""
    used = [x for x in range(pic.w) if any(pic.ink[r[x]] for r in rows)]
    return (used[0], used[-1] + 1) if used else None


def smaller(pic, block, width):
    """The block (rows of indices) made `width` wide, its height in proportion, each pixel the mean of what it
    covers, as the nearest colour of the palette."""
    h0, w0 = len(block), len(block[0])
    s = width / w0
    h = max(1, round(h0 * s))
    out = []
    for ty in range(h):
        row = []
        for tx in range(width):
            acc, n = [0, 0, 0, 0], 0
            for sy in range(3):
                y = min(h0 - 1, int((ty + (sy + 0.5) / 3) / s))
                for sx in range(3):
                    x = min(w0 - 1, int((tx + (sx + 0.5) / 3) / s))
                    c = pic.palette[block[y][x]]
                    acc = [a + b for a, b in zip(acc, c)]
                    n += 1
            row.append(pic.nearest(tuple(round(a / n) for a in acc)))
        out.append(row)
    return out


def place(pic, out, block, x, y):
    for dy, row in enumerate(block):
        if 0 <= y + dy < len(out):
            for dx, p in enumerate(row):
                if 0 <= x + dx < len(out[0]):
                    out[y + dy][x + dx] = p


def fit(pic, block, width, height):
    """The block made to fit width x height (smaller only), and its size."""
    if len(block[0]) > width:
        block = smaller(pic, block, width)
    if len(block) > height:
        block = smaller(pic, block, max(1, len(block[0]) * height // len(block)))
    return block


def spaces(pic, line):
    """The spaces between a line's words: (first, end) of each run of 3 or more columns without ink."""
    ink = [any(pic.ink[r[x]] for r in line) for x in range(len(line[0]))]
    out, x = [], 0
    while x < len(ink):
        if ink[x]:
            x += 1
            continue
        start = x
        while x < len(ink) and not ink[x]:
            x += 1
        if start > 0 and x < len(ink) and x - start >= 3:
            out.append((start, x))
    return out


def layout(pic, line, spans):
    """Where a line goes in its rows: [(row, the line's columns from, to, their place in the row)], the line as made
    to fit (smaller when nothing fits). One row: centred on the screen's middle (256) as far as the row allows. Two
    rows (the program leaves a gap between them): the line split at a space, its first words ending the first row and
    the rest starting the second (the space kept, the gap counted in it), or the whole line in the first row; whichever
    is the nearer centred."""
    width = len(line[0])
    scale = 1.0
    while True:
        made = line if scale == 1.0 else smaller(pic, line, max(1, int(width * scale)))
        w = len(made[0])
        best = None
        (r1, x1, w1) = spans[0]
        if w <= w1:
            at = min(max(256 - w // 2, x1), x1 + w1 - w)
            best = (abs(at + w / 2 - 256), [(r1, 0, w, at - x1)])
        if len(spans) == 2:
            (r2, x2, w2) = spans[1]
            for a, b in spaces(pic, made):
                short = max(0, b - a - (x2 - x1 - w1))  # the space wider than the program's gap: the rest in row 1
                if a + short <= w1 and w - b <= w2:
                    off = abs((x1 + w1 - a - short + x2 + w - b) / 2 - 256)
                    if best is None or off < best[0]:
                        best = (off, [(r1, 0, a, w1 - a - short), (r2, b, w, 0)])
        if best is not None:
            return made, best[1]
        scale -= 0.02


def narration(english, pictures, key):
    """The language's narration in the USA's rows: each line where the English's is drawn (layout)."""
    rows = []
    for pic in pictures:
        rows += [pic.rows[ROW * k:ROW * (k + 1)] for k in range(pic.h // ROW)]
    out = [list(r) for r in english.rows]
    for y in range(10 * ROW):
        out[y] = [english.bg] * english.w
    for spans, mine in zip(USA_LINES, LINES[key]):
        parts = []
        for k in mine:
            band = rows[k]
            cols = columns(english, band)
            if cols:
                parts.append([r[cols[0]:cols[1]] for r in band])
        if not parts:
            continue
        line = [[] for _ in range(ROW)]
        for i, part in enumerate(parts):
            for y in range(ROW):
                line[y] += ([english.bg] * GAP if i else []) + part[y]
        made, pieces = layout(english, line, spans)
        top = (ROW - len(made)) // 2
        for row, a, b, at in pieces:
            place(english, out, [r[a:b] for r in made], at, ROW * row + top)
    return out


def block(pic):
    """The rows and columns (ends excluded) holding the picture's ink, or None."""
    inked = [y for y, row in enumerate(pic.rows) if any(pic.ink[p] for p in row)]
    if not inked:
        return None
    rows = pic.rows[inked[0]:inked[-1] + 1]
    return (inked[0], inked[-1] + 1) + columns(pic, rows)


def caption(english, mine):
    """The language's caption where the English's is: from its top, no wider than it, one line centred on it, more
    lines from its left (their rows a picture row's 24 pixels apart in every language)."""
    ours, theirs = block(english), block(mine)
    if not ours or not theirs:
        return None
    top, bottom, left, right = ours
    words = [r[theirs[2]:theirs[3]] for r in mine.rows[theirs[0]:theirs[1]]]
    words = fit(english, words, right - left, english.h - top)
    out = [list(r) for r in english.rows]
    for y in range(top, bottom):
        out[y] = [english.bg] * english.w
    x = left + (right - left - len(words[0])) // 2 if bottom - top <= ROW + 6 else left
    place(english, out, words, x, top)
    return out


def pictures(read, archive, languages):
    """{language key: [(CRC-32 of the English pixels, the language's pixels)]} from the disc (read(name): a file's
    bytes; archive(bytes): an EMI's (load, language flags, bytes)); languages: {flags: key}."""
    out = {key: [] for key in languages.values()}

    def entries(name):
        found = {}
        for load, flag, data in archive(read(name)):
            found[(load, flag)] = data
        return found

    name, first, second = NARRATION
    found = entries(name)
    english = Picture(found[(first, ENGLISH)])
    crc = zlib.crc32(english.bytes(english.rows))
    for flag, key in languages.items():
        if (first, flag) not in found or key not in LINES:
            continue
        mine = [Picture(found[(first, flag)])]
        if (second, flag) in found:
            mine.append(Picture(found[(second, flag)]))
        out[key].append((crc, english.bytes(narration(english, mine, key))))
    for name, load in CAPTIONS:
        found = entries(name)
        english = Picture(found[(load, ENGLISH)])
        crc = zlib.crc32(english.bytes(english.rows))
        for flag, key in languages.items():
            if (load, flag) not in found or any(c == crc for c, _ in out[key]):
                continue
            rows = caption(english, Picture(found[(load, flag)]))
            if rows is not None:
                out[key].append((crc, english.bytes(rows)))
    return out


def in_rows(page):
    """A 512x256 4-bit picture stored block after block (video memory's order), in rows."""
    if len(page) != PAGE_BYTES:
        raise ValueError('a subtitle page of %d bytes' % len(page))
    out = bytearray(PAGE_BYTES)
    for i in range(8):  # the video memory pages: 4 across, 2 down
        for k, b in enumerate(BLOCKS):
            x, y = (i % 4) * 64 + (k % 4) * 16, (i // 4) * 128 + (k // 4) * 16  # (x in bytes: 2 pixels each)
            at = (i * 32 + b) * 256
            for row in range(16):
                out[(y + row) * 256 + x:(y + row) * 256 + x + 16] = page[at + row * 16:at + row * 16 + 16]
    return bytes(out)


def subtitles(blob, languages):
    """{language key: [(SUBTITLE_KEY + page, its pixels)]} from SUBTITLE.EMI; languages: {flags: key}."""
    out = {}
    count, at = struct.unpack_from('<II', blob, 0)
    for k in range(count):
        size, sectors, _, number = struct.unpack_from('<IIII', blob, 16 + 16 * k)
        if key := languages.get(number << 8):
            pages = [blob[at:at + size][PAGE_HEADER + PAGE_STEP * p:][:PAGE_BYTES] for p in range(SUBTITLE_PAGES)]
            out[key] = [(SUBTITLE_KEY + p, in_rows(page)) for p, page in enumerate(pages)]
        at += (sectors & 0xffff) * 2048
    return out


def write(path, key, entries):
    with open(path, 'wb') as f:
        f.write(b'BOFDQPX1' + key.encode('ascii')[:8].ljust(8, b'\0') + struct.pack('<I', len(entries)))
        for crc, data in entries:
            f.write(struct.pack('<II', crc, len(data)) + data)
