"""A replayed leg's two logs compared frame by frame: the port's (BOFDQ_BOT_RECORD, the bot's `sync` step) and PCSX2's
(pcsx2_seeded.py --replay). Each "watch N:" line (every frame: the area, the game's mode, Ryu's move state, place and
the camera's yaw, the story's chapter) and "state N:" line (every 30th: the save work's and main's globals' hashes,
the latter without the platform's own words, sv_dir, Particle_no, the people's kinds and places) of one side against
the other's. The floats agree within --tolerance (the PS2's FPU rounds its last bits otherwise than the PC's); the
rest exactly. Prints, per field, the frames that differ and the first one, with both lines. A battle's lines ("battle
N:", each change of its phase or unit with every unit's HP, and "rewards:") are compared in order, exactly.
  python tools/pcsx2/compare_replay.py PORT.log PCSX2.log [--tolerance 0.01]
"""
import argparse, re, struct, sys

LINE = re.compile(r'\b(watch|state) (\d+): (.*)$')
BATTLE = re.compile(r'\b(battle \d+: .*|rewards: .*)$')


def f32(hexword):
    return struct.unpack('<f', struct.pack('<I', int(hexword, 16)))[0]


def parse(path):
    lines, battle = {}, []
    with open(path, encoding='utf-8', errors='replace') as f:
        for line in f:
            m = LINE.search(line.rstrip())
            if m:
                lines[(m.group(1), int(m.group(2)))] = m.group(3)
            m = BATTLE.search(line.rstrip())
            if m:
                battle.append(re.sub(r', \d+ calls;', ';', m.group(1)))  # (the port's count of rolls: its own)
    return lines, battle


def fields(kind, text):
    """The line's fields, by name: (value, is_float)."""
    w = text.split()
    if kind == 'watch':  # area A mode M move V at X Z yaw Y chapter C
        return {'area': (w[1], False), 'mode': (w[3], False), 'move': (w[5], False), 'x': (f32(w[7]), True),
                'z': (f32(w[8]), True), 'yaw': (f32(w[10]), True), 'chapter': (w[12], False)}
    # save H globals H sv_dir F particles P people K:KIND:X:Z ...
    out = {'save': (w[1], False), 'globals': (w[3], False), 'sv_dir': (f32(w[5]), True), 'particles': (w[7], False)}
    people = [p.split(':') for p in w[9:]]
    out['people'] = (' '.join(f'{k}:{kind}' for k, kind, _, _ in people), False)
    for k, _, x, z in people:
        out[f'person {k}'] = ((f32(x), f32(z)), True)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('port'); ap.add_argument('pcsx2')
    ap.add_argument('--tolerance', type=float, default=0.01)
    a = ap.parse_args()
    (port, port_battle), (pcsx2, pcsx2_battle) = parse(a.port), parse(a.pcsx2)
    both = sorted(set(port) & set(pcsx2), key=lambda k: (k[1], k[0]))
    print(f'frames: port {sum(k[0] == "watch" for k in port)}, PCSX2 {sum(k[0] == "watch" for k in pcsx2)}, '
          f'compared {sum(k[0] == "watch" for k in both)}')
    differ, first = {}, {}
    for key in both:
        fa, fb = fields(key[0], port[key]), fields(key[0], pcsx2[key])
        for name in sorted(set(fa) | set(fb)):
            va, vb = fa.get(name), fb.get(name)
            if va is None or vb is None:
                same = False
            elif va[1]:
                ta = va[0] if isinstance(va[0], tuple) else (va[0],)
                tb = vb[0] if isinstance(vb[0], tuple) else (vb[0],)
                same = all(abs(x - y) <= a.tolerance for x, y in zip(ta, tb))
            else:
                same = va[0] == vb[0]
            if not same:
                differ[name] = differ.get(name, 0) + 1
                first.setdefault(name, key)
    n = min(len(port_battle), len(pcsx2_battle))
    print(f'battle lines: port {len(port_battle)}, PCSX2 {len(pcsx2_battle)}, compared {n}')
    bad = [k for k in range(n) if port_battle[k] != pcsx2_battle[k]]
    if bad:
        differ['battle lines'] = len(bad)
        print(f'battle lines: {len(bad)} differ, the first ({bad[0] + 1}):')
        print(f'  port : {port_battle[bad[0]]}')
        print(f'  PCSX2: {pcsx2_battle[bad[0]]}')
    if not differ:
        print('IDENTICAL (within the tolerance)')
        return 0
    for name, key in sorted(first.items(), key=lambda item: (item[1][1], item[0])):
        print(f'{name}: {differ[name]} {key[0]} lines differ, the first at {key[1]}')
        print(f'  port : {port[key]}')
        print(f'  PCSX2: {pcsx2[key]}')
    return 1


if __name__ == '__main__':
    sys.exit(main())
