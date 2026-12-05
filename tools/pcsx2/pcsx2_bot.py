"""The story bot's finale in PCSX2: from a quick save (Temp Data) at the Geovator after Elyon (T011), through Bosch,
Bosch bonded with a dragon and Chetyre to the ending and its credits, captured every E seconds for the comparison
with the port.

PCSX2 runs from its own data folder (-datapath, DATA: the shared Documents/PCSX2 settings untouched) with its PINE
link on, the bot reading its memory there (the port's
addresses: the same game) and applying the port's cheats (runtime/bofdq_cheats.cpp: the party's HP kept full,
enemies held at 1 HP, one held at 1 through 30 s of the party's attacks put to 0; the D-Counter held until Chetyre);
the pad is the hidden virtual DualShock 4 (vpad.py). The bot as the port's (runtime/bofdq_bot.cpp), simplified:
  - before the game: START tapped until PCSX2's picture is the port's LOAD screen, then the Temp Data loaded;
  - in the field: toward the area's target (T011: its door 2600 to 0x1016), CROSS every half second (scenes);
  - in a battle: the acting member to the nearest enemy, CIRCLE when within reach (the attack, its skill, its target),
    the turn ended (TRIANGLE) after 10 s or without AP; a battle held at a turn's start (a notice): START and CROSS;
  - against Chetyre: D-Breath (R2 held for the special page, CIRCLE; at the target released, CIRCLE held).
  python tools/pcsx2/pcsx2_bot.py CARD.ps2 OUTDIR --start-after LOAD.png [--minutes M] [--every E]
"""
import argparse, math, os, re, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from PIL import Image
from pcsx2_capture import PCSX2, ISO, window_of, grab, picture, distance
from pine import Pine
from vpad import VirtualPad

# PCSX2's own data folder for these runs (its -datapath: a copy of the user's BIOS, settings and this game's pad
# settings; tools/pcsx2/README.md), so the shared Documents/PCSX2 settings other sessions use are never changed.
DATA = os.environ.get('BOFDQ_PCSX2_DATA', 'D:/BozoScratch/bofdq/pcsx2_data')
INI = os.path.join(DATA, 'PCSX2', 'inis', 'PCSX2.ini')
FRAME = 1 / 60

# The port's addresses (runtime/bofdq_bot.cpp, bofdq_cheats.cpp).
AREA, MODE, CHAPTER = 0x76d380, 0x7fd76c, 0x7669d8
PX, PZ, YAW = 0x7fc2b0, 0x7fc2b8, 0x73b174
WORK, ACTING, MEMBER = 0x550ee0, 0x2bb154, 0x2bb144
PARTY, PARTY_SIZE = 0x5508e0, 0x1c0
ENEMIES, ENEMY_SIZE, ENEMY_COUNT = 0x54f3a0, 0x220, 10
STATUS, STATUS_SIZE, STATUS_COUNT = 0x7cf9c0, 0x118, 20
SAVE, SAVE_SIZE = 0x765340, 0x118
DCOUNTER = 0x7657ac
# The field's way on, as waypoints (the port's bot's path through the walls, tools/bot/route/finale.bot's `exit 1016`):
# T011's stairs and landing to its door 2600 (515..525, 598), walked across.
TARGETS = {0x100b: [(422.3, 439.1),(430.1, 444.4),(441.8, 444.3),(453.7, 443.5),(465.7, 442.6),(475.6, 447.4),(477.6, 458.8),(479.5, 470.6),(481.9, 482.4),(478.7, 492.1),(484.8, 495.6),(496.7, 495.5),(508.7, 495.5),(520.7, 495.5),(532.7, 495.6),(538.8, 503.7),(530.8, 509.5),(518.9, 509.5),(506.9, 509.4),(494.9, 509.5),(483.0, 509.3),(471.5, 509.4),(464.5, 513.6),(467.4, 524.2),(475.3, 533.1),(483.1, 542.3),(490.9, 551.3),(499.5, 559.7),(507.9, 567.3),(511.5, 578.5),(516.9, 589.1),(517.6, 590.5), (519, 615)]}


def f32(v):
    import struct
    return struct.unpack('<f', struct.pack('<I', v))[0]


def ini_set(values):
    """[section] key = value set in PCSX2.ini; returns the old values (None: absent), for ini_set again."""
    text = open(INI, encoding='utf-8', newline='').read()
    nl = '\r\n' if '\r\n' in text else '\n'
    lines, section, old = text.split(nl), '', {}
    for i, l in enumerate(lines):
        if l.startswith('['):
            section = l.strip()[1:-1]
            continue
        key = l.split('=', 1)[0].strip()
        if (section, key) in values and (section, key) not in old:
            old[(section, key)] = l.split('=', 1)[1].strip()
            lines[i] = None if values[(section, key)] is None else f'{key} = {values[(section, key)]}'
    for (sec, key), v in values.items():
        if (sec, key) not in old and v is not None:
            at = lines.index('[' + sec + ']')
            lines.insert(at + 1, f'{key} = {v}')
            old[(sec, key)] = None
    open(INI, 'w', encoding='utf-8', newline='').write(nl.join(l for l in lines if l is not None))
    return old


class Bot:
    def __init__(self, pine, pad):
        self.p, self.pad = pine, pad
        self.frame = 0
        self.at_one = [0] * STATUS_COUNT
        self.acting_since, self.acting = 0, 0
        self.held = 0
        self.last = (0.0, 0.0)
        self.phase2_since = None
        self.dbreath = None  # the D-Breath's start frame
        self.dcounter = None
        self.waypoint = {}
        self.log = []

    def note(self, text):
        line = f'{self.frame:7d} {text}'
        self.log.append(line)
        print(line, flush=True)

    def stick(self, world, yaw):
        a = yaw - world
        return int(round(128 + 127 * math.sin(a))), int(round(128 - 127 * math.cos(a)))

    def cheats(self, mode, phase, acting_party):
        reads = [(SAVE + m * SAVE_SIZE + o, 4) for m in range(4) for o in (0x18, 0x64)]
        reads += [(STATUS + e * STATUS_SIZE + o, 4) for e in range(STATUS_COUNT) for o in (0x18, 0x64)]
        v = self.p.read(reads)
        writes = []
        for m in range(4):
            hp, mx = v[2 * m], v[2 * m + 1]
            if 0 < mx < 100000 and hp < mx:
                writes.append((SAVE + m * SAVE_SIZE + 0x18, 4, mx))
        base = 8
        for e in range(STATUS_COUNT):
            hp, mx = v[base + 2 * e], v[base + 2 * e + 1]
            if not (0 < mx < 10000000):
                self.at_one[e] = 0
                continue
            if hp > 1 and hp < 0x80000000:
                writes.append((STATUS + e * STATUS_SIZE + 0x18, 4, 1))
            at_one = mode == 3 and hp == 1
            self.at_one[e] = 0 if not at_one else self.at_one[e] + (1 if phase == 7 and acting_party else 0)
            if self.at_one[e] > 1800 / 4:  # (polled about every 4 frames)
                writes.append((STATUS + e * STATUS_SIZE + 0x18, 4, 0))
                self.at_one[e] = 0
                self.note(f'one-hit kills: enemy {e} held at 1 HP through 30 s of attacks: 0')
        self.p.write(writes)

    def chetyre(self):
        name = self.p.read_bytes(STATUS, 8)
        return name.startswith(b'Chetyre')

    def step(self):
        area, mode, phase_w, acting = self.p.read([(AREA, 2), (MODE, 1), (WORK, 4), (ACTING, 4)])
        phase, step = phase_w & 0xff, (phase_w >> 16) & 0xff
        acting &= 0x1ffffff
        acting_party = PARTY <= acting < PARTY + 3 * PARTY_SIZE
        fight_cheats = not (mode == 3 and self.chetyre())
        if fight_cheats:
            self.cheats(mode, phase, acting_party)
            dc = self.p.read([(DCOUNTER, 4)])[0]
            if self.dcounter is None or mode != 3:
                self.dcounter = dc
            elif dc > self.dcounter:
                self.p.write([(DCOUNTER, 4, self.dcounter)])
        buttons, lx, ly = set(), 128, 128
        t = self.frame
        if mode == 3:
            if not fight_cheats:
                buttons = self.dbreath_input(phase, step)
            else:
                buttons, lx, ly = self.battle(phase, step, acting, acting_party)
        else:
            self.dbreath = None
            x, z, yaw = (f32(w) for w in self.p.read([(PX, 4), (PZ, 4), (YAW, 4)]))
            path = TARGETS.get(area, [])
            k = self.waypoint.get(area, 0)
            while k < len(path) and (path[k][0] - x) ** 2 + (path[k][1] - z) ** 2 <= 16:
                k += 1
            self.waypoint[area] = k
            if k < len(path):
                lx, ly = self.stick(math.atan2(path[k][0] - x, path[k][1] - z), yaw)
            if t % 30 < 6:
                buttons.add('CROSS')
        if t - getattr(self, 'last_status', -1000) >= 300:
            self.last_status = t
            x, z = (f32(w) for w in self.p.read([(PX, 4), (PZ, 4)]))
            self.note(f'area {area:04x} mode {mode} phase {phase} at ({x:.0f}, {z:.0f}) waypoint {self.waypoint.get(area, 0)} stick ({lx}, {ly}) {sorted(buttons)}')
        self.pad.set_full(buttons, lx, ly)

    def battle(self, phase, step, acting, acting_party):
        t = self.frame
        if not acting_party:
            self.acting = 0
            # the enemy's turn: its scenes' messages, the results (phase 9, 10): CROSS
            waited = t - self.acting_since if self.acting == 0 else 0
            if self.acting != 0 or self.acting_since == 0:
                self.acting_since = t
            press = (phase >= 9 and t % 30 < 6) or (t - self.acting_since > 600 and t % 60 < 6)
            return ({'CROSS'} if press else set()), 128, 128
        self.acting_since = 0
        if phase <= 3:
            self.phase2_since = self.phase2_since or t
            if t - self.phase2_since > 600:  # a notice over the battle, a message
                return ({'START'} if t % 120 < 6 else {'CROSS'} if 60 <= t % 120 < 66 else set()), 128, 128
        else:
            self.phase2_since = None
        if acting != self.acting:
            self.acting, self.turn_start, self.held = acting, t, 0
        age = t - self.turn_start
        ux, uz = (f32(w) for w in self.p.read([(acting + 0x10, 4), (acting + 0x18, 4)]))
        reads = []
        for k in range(ENEMY_COUNT):
            b = ENEMIES + k * ENEMY_SIZE
            reads += [(b, 1), (b + 0x10, 4), (b + 0x18, 4)]
        v = self.p.read(reads + [(YAW, 4), (MEMBER, 4)])
        yaw, member = f32(v[-2]), v[-1] & 0x1ffffff
        best, ex, ez = 1e30, ux, uz
        for k in range(ENEMY_COUNT):
            if v[3 * k] & 1:
                px, pz = f32(v[3 * k + 1]), f32(v[3 * k + 2])
                d = (px - ux) ** 2 + (pz - uz) ** 2
                if d < best:
                    best, ex, ez = d, px, pz
        gunner = member == SAVE + 2 * SAVE_SIZE
        caster = member == SAVE + SAVE_SIZE
        ap = self.p.read([(member + 0x1c, 2)])[0] if member else 0
        moved = (ux - self.last[0]) ** 2 + (uz - self.last[1]) ** 2
        self.last = (ux, uz)
        self.held = self.held + 1 if age > 30 and moved < 1e-4 else 0
        ending = (age >= 60 and (ap < 10 or caster)) or age >= 600 or (self.held > 60 and best > (1600 if gunner else 256))
        if not ending and best > (400 if gunner else 64) and self.held <= 60:
            lx, ly = self.stick(math.atan2(ex - ux, ez - uz), yaw)
            return set(), lx, ly
        idle = phase == 4 and step == 2
        if not ending:
            return ({'TRIANGLE' if phase == 6 and age % 300 > 150 else 'CIRCLE'} if age % 30 < 6 else set()), 128, 128
        if phase != 4:
            return ({'TRIANGLE' if phase in (5, 6) else 'CIRCLE'} if age % 30 < 6 else set()), 128, 128
        e = age % 60
        return ({'TRIANGLE'} if e < 6 and idle else {'CIRCLE'} if 20 <= e < 26 else set()), 128, 128

    def dbreath_input(self, phase, step):
        t = self.frame
        if self.dbreath is None:
            if phase == 4 and step == 2:
                self.dbreath = t
                self.select_at = None
                self.note('Chetyre: D-Breath')
            return set()
        if self.select_at is None and phase == 6:
            self.select_at = t
        if self.select_at is not None:
            return set() if t - self.select_at < 20 else {'CIRCLE'}
        return {'R2'} | ({'CIRCLE'} if t - self.dbreath > 30 else set())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('card'); ap.add_argument('outdir')
    ap.add_argument('--start-after', required=True)
    ap.add_argument('--minutes', type=float, default=45)
    ap.add_argument('--every', type=float, default=1.0)
    a = ap.parse_args()
    os.makedirs(a.outdir, exist_ok=True)
    if pcsx2_pids():  # (one that gets the virtual pad's presses or shares PINE's slot: isolated())
        sys.exit('another PCSX2 is running: not starting')
    if not os.path.exists(INI):
        sys.exit(f'no PCSX2 data folder at {DATA} (tools/pcsx2/README.md: make one)')
    card = os.path.abspath(a.card)
    old = ini_set({('EmuCore', 'EnablePINE'): 'true', ('Folders', 'MemoryCards'): os.path.dirname(card),
                   ('MemoryCards', 'Slot1_Filename'): os.path.basename(card), ('MemoryCards', 'Slot2_Enable'): 'false',
                   ('EmuCore', 'McdFolderAutoManage'): 'false'})
    target = Image.open(a.start_after).convert('RGB')
    proc = None
    try:
        with VirtualPad() as pad:
            pad.set_full = lambda names, lx, ly: set_full(pad, names, lx, ly)
            time.sleep(1)
            proc = subprocess.Popen([PCSX2, '-datapath', DATA, '-batch', '-nofullscreen', '-fastboot', '--',
                                     os.path.abspath(ISO)])
            t0 = time.perf_counter()
            h, loaded, bot, pine = None, None, None, None
            next_capture, next_tap = t0 + 1, t0 + 10
            load_steps = [(54, 'DOWN'), (109, 'CROSS'), (244, 'LEFT'), (289, 'CROSS')]
            next_check = t0 + 5
            while time.perf_counter() - t0 < a.minutes * 60:
                now = time.perf_counter()
                if now >= next_check:  # another PCSX2 started (one isolated() does not pass): this run stops
                    next_check = now + 5
                    others = pcsx2_pids() - {proc.pid}
                    if others:
                        print(f'another PCSX2 started ({sorted(others)}): stopping this run', flush=True)
                        break
                frame = int((now - t0) / FRAME)
                if now >= next_capture:
                    next_capture += a.every
                    h = window_of(proc.pid) if h is None else h
                    im = grab(h) if h else None
                    if im is None or im.size[1] < 100:
                        h = window_of(proc.pid)
                        im = grab(h) if h else None
                    if im is not None:
                        pic = picture(im)
                        pic.save(os.path.join(a.outdir, f'pcsx2_{frame:06d}.png'))
                        if loaded is None and distance(pic, target) < 6:
                            loaded = now
                            print(f'the LOAD screen at {frame}', flush=True)
                if loaded is None:
                    if now >= next_tap:
                        pad.set({'START'}); time.sleep(0.1); pad.set(()); next_tap = now + 1.5
                    time.sleep(0.01)
                    continue
                since = int((now - loaded) / FRAME)
                if pine is None:
                    pine = Pine()
                if bot is None:
                    # The Temp Data's panel (DOWN), its question (CROSS), then LEFT (Yes) and CROSS again every 1.5 s
                    # until the game is in an area (the question's cursor starts on No; a press may be missed).
                    if since < 200:
                        pad.set({n for f, n in load_steps[:2] if f <= since < f + 6})
                    else:
                        k = (since - 200) % 90
                        pad.set({'LEFT'} if k < 6 else {'CROSS'} if 45 <= k < 51 else set())
                        if since % 60 == 0 and pine.read([(AREA, 2)])[0] != 0:
                            pad.set(())
                            bot = Bot(pine, pad)
                            print(f'loaded at {frame}', flush=True)
                    time.sleep(0.005)
                    continue
                bot.frame = frame
                bot.step()
                time.sleep(0.004)
    finally:
        if proc:
            proc.kill()
        ini_set(old)
    print('done', a.outdir)


def ini_values(path):
    """A PCSX2.ini's (section, key): value."""
    values, section = {}, ''
    for l in open(path, encoding='utf-8', errors='replace'):
        l = l.strip()
        if l.startswith('['):
            section = l[1:-1]
        elif '=' in l:
            key, v = l.split('=', 1)
            values.setdefault((section, key.strip()), v.strip())
    return values


def isolated(command_line, pads=True):
    """Whether a PCSX2 started with this command line can run beside ours: its own data folder (-datapath, not ours)
    with no PINE on our slot, and (pads: ours drives the virtual pad) whose PCSX2.ini reads no controller (SDL, DInput,
    XInput off: the virtual pad's presses never reach it). memory/pcsx2-shared.md: other sessions' instances, their pad
    from a cheat in the game; pcsx2_seeded.py's --game-pad runs are such a one (pads=False)."""
    m = re.search(r'-datapath\s+(?:"([^"]+)"|(\S+))', command_line or '')
    if not m:
        return False
    data = os.path.normcase(os.path.abspath(m.group(1) or m.group(2)))
    if data == os.path.normcase(os.path.abspath(DATA)):
        return False
    try:
        theirs, ours = ini_values(os.path.join(data, 'PCSX2', 'inis', 'PCSX2.ini')), ini_values(INI)
    except OSError:
        return False
    if pads and any(theirs.get(('InputSources', k), 'false').lower() != 'false' for k in ('SDL', 'DInput', 'XInput')):
        return False
    return (theirs.get(('EmuCore', 'EnablePINE'), 'false').lower() == 'false'
            or theirs.get(('EmuCore', 'PINESlot'), '28011') != ours.get(('EmuCore', 'PINESlot'), '28011'))


def pcsx2_pids(pads=True):
    """The PCSX2s running that ours would disturb or be disturbed by: every one but the isolated ones."""
    out = subprocess.run(['powershell', '-NoProfile', '-Command',
                          "Get-CimInstance Win32_Process -Filter \"Name='pcsx2-qt.exe'\" | "
                          "ForEach-Object { \"$($_.ProcessId)`t$($_.CommandLine)\" }"],
                         capture_output=True, text=True).stdout
    pids = set()
    for line in out.splitlines():
        pid, _, command_line = line.partition('\t')
        if pid.strip().isdigit() and not isolated(command_line, pads):
            pids.add(int(pid))
    return pids


def set_full(pad, names, lx, ly):
    """The pad's buttons and its left stick (lx, ly: 0..255)."""
    from vpad import DS4_REPORT, BUTTONS, DPAD
    r = DS4_REPORT(lx, ly, 0x80, 0x80, 8, 0, 0, 0)
    for n in names:
        if n in BUTTONS:
            r.wButtons |= BUTTONS[n]
        if n == 'R2':
            r.bTriggerR = 255
        if n == 'L2':
            r.bTriggerL = 255
    if pad.lib.vigem_target_ds4_update(pad.client, pad.target, r) != 0x20000000:
        raise RuntimeError('virtual pad update failed')


if __name__ == '__main__':
    main()
