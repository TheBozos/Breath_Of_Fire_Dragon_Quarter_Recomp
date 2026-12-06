"""A battle without cheats in PCSX2 under the port's comparison seeds (runtime/bofdq_bot.cpp, BOFDQ_BOT_SEED=1 and
BOFDQ_BOT_STAND=1), logged as the port logs it, for a turn-by-turn comparison of the two.

The battle's rolls come from two generators: newlib's rand (a 64-bit LCG at _impure_ptr (0x2ac220) + 0xa8 in the
game's memory; the port answers it natively, the same generator) and the game's own Rnd (x * 5 + 1 at 0x2bb1d4, which
the damage uses). Both are called every frame, so the number of frames a menu waits would change every roll after it:
both sides pin them, at each frame's start, to a seed that only changes when the battle's phase or acting unit does
(the n-th change: splitmix64(n)). Here a frame's start is main's wait for the vblank, which the in-game pin
(PIN_CODE) counts: the writes go in that wait, once the count changes. (With --no-game-pin, the wait after the frame's
draws: PCSX2 emulates a frame in a burst, then waits for the next vblank; once the generators have not changed for
QUIET ms (8) the burst is over.) The party's turns are decided from the battle's state alone (the port's
seededTurn): an attack when an enemy is within reach and 10 AP are left (out of reach, a walk toward it first, the
stick on 8 directions, unless --stand), else the turn's end (TRIANGLE, CIRCLE 20
frames later); presses at 0 and 20 frames of each second from SETTLE frames after the last change. For a walk to
match the port's, --lockstep (the game waits for each frame's step) and --game-pad (the pad's report written in the
game, not through the virtual pad, whose presses come a frame or so late).

From a quick save (the port's `dumpcard`, on a card with ps2mc.py add): the LOAD screen (START taps until PCSX2's
picture is the port's), the Temp Data loaded, Ryu walked to (TX, TZ) and CROSS pressed until the battle starts, its
turns, until it is over.
  python tools/pcsx2/pcsx2_seeded.py CARD.ps2 OUT.log --start-after LOAD.png --to 481 460 [--settle 60] [--minutes M]
"""
import argparse, contextlib, math, os, random, struct, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from PIL import Image
from pcsx2_capture import PCSX2, ISO, window_of, grab, picture, distance
from pine import Pine
from vpad import VirtualPad
from pcsx2_bot import (DATA, INI, ini_set, pcsx2_pids, set_full, f32, AREA, MODE, CHAPTER, PX, PZ, YAW, WORK, ACTING, MEMBER,
                       PARTY, PARTY_SIZE, ENEMIES, ENEMY_SIZE, ENEMY_COUNT, STATUS, STATUS_SIZE, STATUS_COUNT, SAVE,
                       SAVE_SIZE)

GAME_RANDOM, IMPURE = 0x2bb1d4, 0x2ac220
MASK = (1 << 64) - 1
T0 = time.perf_counter()
# --dump: the battle's memory at a change, as the port's BOFDQ_BOT_DUMP writes it (the same regions, one after the
# other): gp's globals, the enemies, the party and the battle work, the status records, the area's people.
# main's frame counter (gp - 0x6d94, +1 after each vsync_wait): battle_init seeds rand with it (srand), which draws the
# enemies' speeds and so the turn order. The touch sets it on both sides (the port's kTouchFrameCounter).
MAIN_FRAME_COUNTER, TOUCH_FRAME_COUNTER = 0x2bb1dc, 0x1000
# --sound: the sound clip's work (Ads_*: +0 its status, 0 idle, 2 asked, 3 playing; +1 ads_ctrl's step) and the IOP
# sound driver's status as the EE sees it (CpGetEEIOPStatus)
ADS_WORK, IOP_STATUS = 0x52babc, 0xd65380
DUMP_REGIONS = [(0x2bb000, 0x400), (0x54f000, 0x2400), (0x7cf9c0, 0x15e0), (0x7f6ba0, 0x5700)]
# The field's pin inside the game (--no-game-pin to leave it out): vsync_wait's call of the vblank's wait (0x124940,
# jal 0x1011b0), where the port's frame boundary is (its bot's pins), goes through a few words of free memory first.
# They count the frames (PIN_COUNT, +1 each), and outside a battle (the game's mode, 0x7fd76c, not 3) set both
# generators to the port's field seed (seed(0): rand's state at _impure_ptr + 0xa8, Rnd's word at 0x2bb1d4, all 0).
# The count is the script's frame boundary: once it changes, main is in the vblank's wait (PCSX2 holds a frame there
# until its time), where the steps write; a gap in it is a frame missed. (Found by the draws' bursts alone, a frame's
# end could be misread: the touch written in the middle of a frame did not take.)
# (The words the script and the caves share are in a page of their own, 0xfe000: PCSX2 drops its compiled code of a
# page written to, and a write in the caves' page while the game ran them crashed it.)
WAIT_CALL, WAIT_CALL_WORD, PIN_CAVE, PIN_COUNT = 0x124940, 0x0c04046c, 0x000fff00, 0x000fef80
# (--lockstep: PIN_LOCK set, the game waits there until the script writes the count to PIN_ACK, after its step: no
# frame missed, PCSX2 then as slow as the script)
PIN_LOCK, PIN_ACK = 0x000fef84, 0x000fef88
PIN_CODE = [
    0x3c080010,  # lui   t0, 0x10
    0x8d09ef80,  # lw    t1, -0x1080(t0)   the count (PIN_COUNT)
    0x25290001,  # addiu t1, t1, 1
    0xad09ef80,  # sw    t1, -0x1080(t0)
    0x8d0aef84,  # lw    t2, -0x107c(t0)   lockstep on (PIN_LOCK)
    0x11400004,  # beq   t2, zero, +4      (to the mode)
    0x00000000,  # nop
    0x8d0aef88,  # lw    t2, -0x1078(t0)   the script's answer (PIN_ACK)
    0x1549fffe,  # bne   t2, t1, -2        until it is this frame's count
    0x00000000,  # nop
    0x3c080080,  # lui   t0, 0x80
    0x9109d76c,  # lbu   t1, -0x2894(t0)   the game's mode (0x7fd76c)
    0x240a0003,  # addiu t2, zero, 3
    0x112a0007,  # beq   t1, t2, +7        a battle: the script's pins (the battle's state digested)
    0x00000000,  # nop
    0x3c08002b,  # lui   t0, 0x2b
    0x8d09c220,  # lw    t1, -0x3de0(t0)   _impure_ptr (0x2ac220)
    0xad2000a8,  # sw    zero, 0xa8(t1)    rand's state
    0xad2000ac,  # sw    zero, 0xac(t1)
    0x3c08002c,  # lui   t0, 0x2c
    0xad00b1d4,  # sw    zero, -0x4e2c(t0) Rnd's word (0x2bb1d4)
    0x0804046c,  # j     0x1011b0, the vblank's wait (its return vsync_wait's)
    0x00000000,  # nop
]
# --game-pad: the pad's report written in the game's memory, frame by frame, instead of the virtual pad's (whose
# presses reach PCSX2 a frame or so late: a walk's length is not the port's). pad_read_ctrl's call of scePad2Read
# (0x12840c) goes through these words: after the read, with PAD_ON set, the 18 bytes at PAD_DATA (the report the
# engine's scePad2Read makes of the port's bot's pad) over the game's buffer (0x2c4860). The one pad read, player 1's.
PAD_CALL, PAD_CALL_WORD, PAD_CAVE, PAD_ON, PAD_DATA = 0x12840c, 0x0c08c0c8, 0x000ffe00, 0x000fef90, 0x000fefa0
OWN_PINE_SLOT = 28499  # (an isolated run's PINE: not the default 28011 other PCSX2s use)
PAD_CODE = [
    0x27bdfff0,  # addiu sp, sp, -16
    0xffbf0000,  # sd    ra, 0(sp)
    0x0c08c0c8,  # jal   scePad2Read (a0 the socket, a1 0x2c4860: set by the caller)
    0x00000000,  # nop
    0xdfbf0000,  # ld    ra, 0(sp)
    0x3c080010,  # lui   t0, 0x10
    0x8d09ef90,  # lw    t1, -0x1070(t0)   the script's pad on (PAD_ON)
    0x1120000d,  # beq   t1, zero, +13     (to the return)
    0x00000000,  # nop
    0x3c0a002c,  # lui   t2, 0x2c
    0x8d0befa0,  # lw    t3, -0x1060(t0)   the report (PAD_DATA), 18 bytes
    0xad4b4860,  # sw    t3, 0x4860(t2)    over the game's (0x2c4860)
    0x8d0befa4,  # lw    t3, -0x105c(t0)
    0xad4b4864,  # sw    t3, 0x4864(t2)
    0x8d0befa8,  # lw    t3, -0x1058(t0)
    0xad4b4868,  # sw    t3, 0x4868(t2)
    0x8d0befac,  # lw    t3, -0x1054(t0)
    0xad4b486c,  # sw    t3, 0x486c(t2)
    0x950befb0,  # lhu   t3, -0x1050(t0)
    0xa54b4870,  # sh    t3, 0x4870(t2)
    0x24020012,  # addiu v0, zero, 18      its size
    0x03e00008,  # jr    ra
    0x27bd0010,  # addiu sp, sp, 16
]
PIN_CALL_WORD = 0x0c000000 | (PIN_CAVE >> 2)  # jal PIN_CAVE
PAD_CALL_WORD_CAVE = 0x0c000000 | (PAD_CAVE >> 2)  # jal PAD_CAVE


def install_game_pad(pine):
    """The pad's cave alone (an isolated run's boot, with no virtual pad): True once in place, False while the game's
    code is not loaded yet (or the cave's memory not free)."""
    have = pine.read([(PAD_CAVE + 4 * k, 4) for k in range(len(PAD_CODE))] + [(PAD_ON, 4)]
                     + [(PAD_DATA + 4 * k, 4) for k in range(5)] + [(PAD_CALL, 4)])
    if have[-1] != PAD_CALL_WORD or any(have[:-1]):
        return False
    pine.write([(PAD_CAVE + 4 * k, 4, c) for k, c in enumerate(PAD_CODE)])
    pine.write([(PAD_CALL, 4, PAD_CALL_WORD_CAVE)])
    return True


def install_game_pin(pine, lockstep=False, game_pad=False):
    """The field's pin put in the game's memory (with --lockstep and --game-pad, theirs too; the pad's cave may be in
    already: install_game_pad); False (and why, printed) when the caves, their words or the calls are not as expected
    (free memory: zeros)."""
    pad_in = pine.read([(PAD_CALL, 4)])[0] == PAD_CALL_WORD_CAVE
    words = [(PIN_CAVE + 4 * k, 4) for k in range(len(PIN_CODE))]
    data = [(a, 4) for a in (PIN_COUNT, PIN_LOCK, PIN_ACK)]
    if not pad_in:
        words += [(PAD_CAVE + 4 * k, 4) for k in range(len(PAD_CODE))]
        data += [(PAD_ON, 4)] + [(PAD_DATA + 4 * k, 4) for k in range(5)]
    have = pine.read(words + data + [(WAIT_CALL, 4)])
    if have[-1] != WAIT_CALL_WORD or any(have[:-1]):
        print(f'the in-game pin left out: the call {have[-1]:08x}, the caves and their words '
              f'{" ".join(f"{w:08x}" for w in have[:-1] if w)}', flush=True)
        return False
    pine.write([(PIN_CAVE + 4 * k, 4, c) for k, c in enumerate(PIN_CODE)]
               + ([] if pad_in else [(PAD_CAVE + 4 * k, 4, c) for k, c in enumerate(PAD_CODE)]))
    pine.write([(WAIT_CALL, 4, PIN_CALL_WORD)] + ([(PAD_CALL, 4, PAD_CALL_WORD_CAVE)] if game_pad and not pad_in else [])
               + ([(PIN_LOCK, 4, 1)] if lockstep else []))
    return True


def game_pin_intact(pine):
    have = pine.read([(PIN_CAVE + 4 * k, 4) for k in range(len(PIN_CODE))]
                     + [(PAD_CAVE + 4 * k, 4) for k in range(len(PAD_CODE))] + [(WAIT_CALL, 4)])
    return have == PIN_CODE + PAD_CODE + [PIN_CALL_WORD]


class GamePad:
    """The pad as --game-pad gives it: the report at PAD_DATA, as the engine's scePad2Read makes it of the port's bot's
    pad (runtime/bofdq_bot.cpp BotPad): the buttons active low, the right stick centred, the left stick, every pressed
    button's pressure 255. The d-pad's directions push the left stick to its end too (as the virtual pad's set)."""
    BITS = {'SELECT': 0, 'L3': 1, 'R3': 2, 'START': 3, 'UP': 4, 'RIGHT': 5, 'DOWN': 6, 'LEFT': 7, 'L2': 8, 'R2': 9,
            'L1': 10, 'R1': 11, 'TRIANGLE': 12, 'CIRCLE': 13, 'CROSS': 14, 'SQUARE': 15}
    PRESSURES = ['RIGHT', 'LEFT', 'UP', 'DOWN', 'TRIANGLE', 'CIRCLE', 'CROSS', 'SQUARE', 'L1', 'R1', 'L2', 'R2']

    def __init__(self, pine):
        self.p, self.last = pine, None

    def set_full(self, names, lx, ly):
        buttons = sum(1 << self.BITS[n] for n in names if n in self.BITS)
        d = struct.pack('<HBBBB', ~buttons & 0xffff, 0x80, 0x80, lx, ly) + bytes(
            255 if n in names else 0 for n in self.PRESSURES) + bytes(2)
        if d != self.last:
            self.p.write([(PAD_DATA + 4 * k, 4, struct.unpack_from('<I', d, 4 * k)[0]) for k in range(5)]
                         + [(PAD_ON, 4, 1)])
            self.last = d

    def set_raw(self, buttons, lx, ly):
        """The port's pad as its record has it: the buttons' bits (libpad's, as BITS), the left stick."""
        self.set_full({n for n, b in self.BITS.items() if buttons >> b & 1}, lx, ly)

    def set(self, names):
        names = set(names)
        lx = 0 if 'LEFT' in names else 255 if 'RIGHT' in names else 128
        ly = 0 if 'UP' in names else 255 if 'DOWN' in names else 128
        self.set_full(names, lx, ly)


HITO, HITO_SIZE = 0x7f6ba0, 0x1d0  # (the people of the area, Hito_w: byte 0 the kind, 3 an enemy; x +0x10, z +0x18)


def seed(n):
    """The port's pin(): (rand's 64-bit state, Rnd's word) for the n-th change."""
    z = (0x9e3779b97f4a7c15 * n) & MASK
    z = ((z ^ (z >> 30)) * 0xbf58476d1ce4e5b9) & MASK
    z = ((z ^ (z >> 27)) * 0x94d049bb133111eb) & MASK
    return z ^ (z >> 31), z & 0xffffffff


# The battle's state, read each frame for the seed: the party's HP, max HP and AP, every enemy's flag, HP and max HP
DIGEST_READS = ([(SAVE + m * SAVE_SIZE + o, n) for m in range(4) for o, n in ((0x18, 4), (0x64, 4), (0x1c, 2))]
                + [(STATUS + e * STATUS_SIZE + o, n) for e in range(STATUS_COUNT)
                   for o, n in ((0, 1), (0x18, 4), (0x64, 4))])


def digest(phase, acting, v):
    """The port's digest(): FNV-1a over the phase, the unit acting, the party's HP and AP, the enemies' HP."""
    h = 0xcbf29ce484222325
    def mix(x):
        nonlocal h
        h = ((h ^ x) * 0x100000001b3) & MASK
    mix(phase)
    mix(acting)
    for m in range(4):
        if v[3 * m + 1]:
            mix(v[3 * m])
            mix(v[3 * m + 2])
    for e in range(STATUS_COUNT):
        b = 12 + 3 * e
        if v[b] and v[b + 2]:
            mix(v[b + 1])
    return h


class Seeded:
    def __init__(self, pine, pad, to, settle, out, stand=False):
        self.p, self.pad, self.to, self.settle, self.out, self.stand = pine, pad, to, settle, out, stand
        self.count, self.key, self.since = 0, None, 0
        self.frame = 0
        self.random_at = (pine.read([(IMPURE, 4)])[0] & 0x1ffffff) + 0xa8
        self.done = False
        self.dump_dir, self.dump_at = None, set()
        self.sound, self.sound_was = False, None
        self.stall_ms, self.stall_at = 0, set()
        self.jitter, self.jitter_rng = 0.0, None
        self.watch, self.watch_was = [], None
        self.rng, self.pinned = False, None  # (--rng: each battle frame's draws since the last pin)
        self.times = False  # (--times: the host's time on the words lines)
        self.game_pin = False
        self.missed, self.late = 0, 0  # (with the in-game pin: frames the script did not see, steps that ran past a wait)

    def log(self, text):
        line = f'[pcsx2] frame {self.frame}, {text}'
        print(line, flush=True)
        self.out.write(line + '\n')
        self.out.flush()

    def pin(self, n):
        state, low = seed(n)
        self.p.write([(self.random_at, 8, state), (GAME_RANDOM, 4, low)])
        self.pinned = (state, low)

    def log_rng(self, n, work):
        """--rng: the draws the frame made since its pin, of rand (64-bit LCG) and of the game's Rnd (x * 5 + 1), as the
        port's BOFDQ_BOT_RNG=1 logs rand's ("rng: +K, work P C S"); up to 4096 each, more shown as 4097."""
        if not self.rng or self.pinned is None:
            return
        state, rnd = self.p.read([(self.random_at, 8), (GAME_RANDOM, 4)])
        def steps(v, want, step):
            k = 0
            while v != want and k <= 4096:
                v, k = step(v), k + 1
            return k
        calls = steps(self.pinned[0], state, lambda v: (v * 0x5851f42d4c957f2d + 1) & MASK)
        draws = steps(self.pinned[1], rnd, lambda v: (v * 5 + 1) & 0xffffffff)
        self.log(f'rng {n}: +{calls}, Rnd +{draws}, work {work & 0xff:02x} {(work >> 8) & 0xff:02x} {(work >> 16) & 0xff:02x}')

    def step(self):
        """Once a frame, in the wait after its vblank."""
        self.frame += 1
        v = self.p.read([(MODE, 1), (WORK, 4), (ACTING, 4)] + DIGEST_READS)
        mode, work, acting = v[:3]
        phase, command, step = work & 0xff, (work >> 8) & 0xff, (work >> 16) & 0xff
        acting &= 0x1ffffff
        if mode != 3:
            if self.key is not None and self.count:
                self.done = True  # (the battle is over: the field again)
                self.log_rewards()
            self.key = None
            if not self.game_pin:
                self.pin(0)
            self.field()
            return
        key = (phase << 24) | acting
        if key != self.key:
            self.key, self.since = key, 0
            self.count += 1
            self.log_change(phase, acting)
            self.dump(self.count)
        else:
            self.since += 1
            if phase >= 9 and self.since > 600:  # (the results or the party's end, 10 s on: over)
                self.done = True
        self.pin(digest(phase, acting, v[3:]))
        self.turn(phase, command, step, acting)

    def dump(self, n):
        """--dump: the memory at change N (0: the touch, after its writes)."""
        if self.dump_dir and n in self.dump_at:
            data = b''.join(self.p.read_bytes(a, k) for a, k in DUMP_REGIONS)
            with open(os.path.join(self.dump_dir, f'pcsx2_{n}.bin'), 'wb') as f:
                f.write(data)

    def log_sound(self, n):
        """--sound: the sound clip's work (ADS_WORK: its status, the step of ads_ctrl, ...) and the IOP sound driver's
        status words (IOP_STATUS + 0x20, + 0x30, + 0x40: its commands 3, 2 and 4 to the EE), logged when they change."""
        v = tuple(self.p.read([(ADS_WORK, 4), (ADS_WORK + 4, 4), (ADS_WORK + 8, 4), (IOP_STATUS + 0x20, 4),
                               (IOP_STATUS + 0x30, 4), (IOP_STATUS + 0x40, 4)]))
        if v != self.sound_was:
            self.sound_was = v
            self.log(f'sound {n}: ads {v[0]:08x} {v[1]:08x} {v[2]:08x} iop+20 {v[3]:08x} +30 {v[4]:08x} +40 {v[5]:08x}')

    def log_change(self, phase, acting):
        if PARTY <= acting < PARTY + 3 * PARTY_SIZE:
            unit = f'p{(acting - PARTY) // PARTY_SIZE}'
        elif ENEMIES <= acting < ENEMIES + ENEMY_COUNT * ENEMY_SIZE:
            unit = f'e{(acting - ENEMIES) // ENEMY_SIZE}'
        else:
            unit = '-'
        reads = [(SAVE + m * SAVE_SIZE + o, 4) for m in range(4) for o in (0x18, 0x64)]
        reads += [(STATUS + e * STATUS_SIZE + o, n) for e in range(STATUS_COUNT) for o, n in ((0, 1), (0x18, 4), (0x64, 4))]
        v = self.p.read(reads)
        party = [str(v[2 * m]) for m in range(4) if v[2 * m + 1]]
        enemies = [str(v[8 + 3 * e + 1]) for e in range(STATUS_COUNT) if v[8 + 3 * e] and v[8 + 3 * e + 2]]
        self.log(f'battle {self.count}: phase {phase}, unit {unit}; HP {" ".join(party)} | {" ".join(enemies)}'.rstrip())

    def log_rewards(self):
        """The port's "rewards:" line: each member's level, EXP, HP and stats, and the words a won battle changes."""
        reads = [(SAVE + m * SAVE_SIZE + o, n) for m in range(4)
                 for o, n in ((0x64, 4), (0x1e, 2), (0x20, 4), (0x18, 4), (0x68, 4), (0x6c, 4), (0x70, 4))]
        words = (0x7657b0, 0x765c48, 0x766570, 0x766940, 0x76699c, 0x7669a0, 0x766dfc)
        v = self.p.read(reads + [(a, 4) for a in words])
        text = 'rewards:'
        for m in range(4):
            hp_max, level, exp, hp, s1, s2, s3 = v[7 * m: 7 * m + 7]
            if hp_max:
                text += f' [L{level} EXP {exp} HP {hp}/{hp_max} {s1:08x} {s2:08x} {s3:08x}]'
        text += ''.join(f' {w:08x}' for w in v[28:])
        self.log(text)

    def log_words(self, n):
        """--watch: the words logged when they change, as the port's BOFDQ_WATCH ("words N:")."""
        if self.watch:
            v = self.p.read([(a, 4) for a in self.watch])
            if v != self.watch_was:
                self.watch_was = v
                self.log(f'words {n}: ' + ' '.join(f'{a:x}={w:08x}' for a, w in zip(self.watch, v))
                         + (f' at {(time.perf_counter() - T0) * 1000:.1f} ms' if self.times else ''))

    def try_touch(self):
        """The port's touch: on the first frame Ryu stands at (X, Z) (the load's), Ryu put on enemy K."""
        self.log_words(f'-{self.frame}')  # (--watch while loading: "words -F:")
        if self.touch is None or getattr(self, 'touched', False):
            return
        k, tx, tz = self.touch
        hito = HITO + HITO_SIZE * k
        kind, hx, hz, px, pz = self.p.read([(hito, 1), (hito + 0x10, 4), (hito + 0x18, 4), (PX, 4), (PZ, 4)])
        if kind == 3 and abs(f32(px) - tx) < 0.01 and abs(f32(pz) - tz) < 0.01:
            # (--fix K:X:Z: enemies put there first, as the port's touch arguments)
            writes = []
            for item in getattr(self, 'fix', None) or []:
                fk, fx, fz = item.split(':')
                b = HITO + HITO_SIZE * int(fk)
                fxw, fzw = struct.unpack('<I', struct.pack('<f', float(fx)))[0], struct.unpack('<I', struct.pack('<f', float(fz)))[0]
                writes += [(b + 0x10, 4, fxw), (b + 0x18, 4, fzw)]
                if int(fk) == k:
                    hx, hz = fxw, fzw
            # (and main's frame counter, battle_init's srand seed: the port's touch writes the same)
            self.p.write(writes + [(PX, 4, hx), (PZ, 4, hz), (MAIN_FRAME_COUNTER, 2, TOUCH_FRAME_COUNTER)])
            self.touched = True
            self.dump(0)
            self.log(f'Ryu put on enemy {k} at ({f32(hx):.1f}, {f32(hz):.1f})')

    def field(self):
        """As the port's talk: to (TX, TZ), CROSS every 20 frames within 6 units or once held short of it 20 frames
        (someone's body in the way); the scene's messages read on with the same presses, until the battle."""
        if self.touch is not None:  # (the port's `touch K X Z`: no input in the field)
            self.try_touch()
            self.pad.set_full(set(), 128, 128)
            return
        x, z, yaw = (f32(w) for w in self.p.read([(PX, 4), (PZ, 4), (YAW, 4)]))
        if self.to is None:  # (the port's `await`: no input until an enemy comes to Ryu)
            if self.frame % 120 == 0:
                print(f'[pcsx2] frame {self.frame}: field, at ({x:.1f}, {z:.1f}), waiting', flush=True)
            self.pad.set_full(set(), 128, 128)
            return
        dx, dz = self.to[0] - x, self.to[1] - z
        lx = ly = 128
        moved = (x - getattr(self, 'last_x', x)) ** 2 + (z - getattr(self, 'last_z', z)) ** 2
        self.last_x, self.last_z = x, z
        if dx * dx + dz * dz >= 25:
            a = yaw - math.atan2(dx, dz)
            lx, ly = int(round(128 + 127 * math.sin(a))), int(round(128 - 127 * math.cos(a)))
            self.stuck = getattr(self, 'stuck', 0) + 1 if moved < 0.6 else 0
        near = dx * dx + dz * dz < 36 or getattr(self, 'stuck', 0) > 20 or getattr(self, 'talked', False)
        self.talked = near
        if self.frame % 120 == 0:
            mode = self.p.read([(MODE, 1)])[0]
            print(f'[pcsx2] frame {self.frame}: field, at ({x:.1f}, {z:.1f}), mode {mode}, stick ({lx}, {ly}), '
                  f'{"CROSS" if near else "walking"}', flush=True)
        self.pad.set_full({'CROSS'} if near and self.frame % 20 < 4 else set(), lx, ly)

    def turn(self, phase, command, step, acting):
        """seededTurn's decisions; the results' screens (phase 9 on) read on with CROSS."""
        press = None
        if not (PARTY <= acting < PARTY + 3 * PARTY_SIZE):
            press = 'CROSS' if phase >= 9 else None
            self.pad.set_full({press} if press and self.frame % 30 < 6 else set(), 128, 128)
            return
        if phase == 4 and step == 2:
            ux, uz = (f32(w) for w in self.p.read([(acting + 0x10, 4), (acting + 0x18, 4)]))
            reads = []
            for k in range(ENEMY_COUNT):
                b = ENEMIES + k * ENEMY_SIZE
                reads += [(b, 1), (b + 0x10, 4), (b + 0x18, 4)]
            v = self.p.read(reads + [(MEMBER, 4)])
            member = v[-1] & 0x1ffffff
            best, nx, nz = 1e30, ux, uz
            for k in range(ENEMY_COUNT):
                if v[3 * k] & 1:
                    px, pz = f32(v[3 * k + 1]), f32(v[3 * k + 2])
                    d = (px - ux) ** 2 + (pz - uz) ** 2
                    if d < best:
                        best, nx, nz = d, px, pz
            ap = self.p.read([(member + 0x1c, 2)])[0] if member else 0
            gunner, caster = member == SAVE + 2 * SAVE_SIZE, member == SAVE + SAVE_SIZE
            able, reach = not caster and ap >= 10, best <= (1600 if gunner else 256)
            attack = able and reach
            # Out of reach: toward the nearest enemy, the stick on one of 8 directions, until within reach, under 10
            # AP or held 30 frames (the port's seededTurn).
            if self.since < getattr(self, 'walk_since', 0):
                self.held, self.walk_at = 0, (ux, uz)
            if self.since <= getattr(self, 'walk_since', -1):  # (a turn's first look: its decision logged)
                self.mode = -1
            self.walk_since = self.since
            # The decision's inputs, logged when it changes (as the port's "decide" lines)
            held = getattr(self, 'held', 0)
            mode = 0 if able and not reach and not self.stand and held <= 30 else 1 if attack else 2
            if self.since >= self.settle and mode != getattr(self, 'mode', -1):
                self.log(f'decide: at ({ux:.1f}, {uz:.1f}), nearest {best:.0f}, AP {ap}, held {held}: '
                         + ('walk', 'attack', 'end')[mode])
                self.mode = mode
            if able and not reach and not self.stand and getattr(self, 'held', 0) <= 30 and self.since >= self.settle:
                lx0, lz0 = getattr(self, 'walk_at', (ux, uz))
                self.held = self.held + 1 if (ux - lx0) ** 2 + (uz - lz0) ** 2 < 1e-4 else 0
                self.walk_at = (ux, uz)
                yaw = f32(self.p.read([(YAW, 4)])[0])
                quarter = math.pi / 4
                a = yaw - math.atan2(nx - ux, nz - uz)
                q = math.floor(a / quarter + 0.5) * quarter
                self.pad.set_full(set(), int(math.floor(128 + 127 * math.sin(q) + 0.5)),
                                  int(math.floor(128 - 127 * math.cos(q) + 0.5)))
                return
            # (Turn End's list opens over the move phase, the battle's work unchanged: End move, CIRCLE, 20 frames on)
            press = 'CIRCLE' if attack or self.since % 60 >= 20 else 'TRIANGLE'
        elif phase == 5 and step == 2 and (command <= 2 or command == 6):
            press = 'CIRCLE'
        elif phase == 6:
            press = 'CIRCLE'
        elif phase >= 9:  # (the results, a victory's: read on, as after an enemy's turn)
            press = 'CROSS'
        ok = press and self.since >= self.settle and (self.since % 60 < 6 or 20 <= self.since % 60 < 26)
        self.pad.set_full({press} if ok else set(), 128, 128)


SAVE_WORK, SAVE_WORK_SIZE, GLOBALS, GLOBALS_SIZE, PLAYER_MOVE = 0x765340, 0x1cc0, 0x2bb000, 0x400, 0x7fc2a4
# (main's globals the platform alone sets, left out of their hash as the port's bot does (kPlatformGlobals): the
# render's double buffer, the kernel's ids, the IOP's addresses and queues, the sound effects' index and channels in
# use, the disc's writes to VRAM and buffer, the loads' lengths, sv_joy_ang's last bits; sv_dir and Particle_no logged
# apart)
PLATFORM_GLOBALS = [(0x2bb104, 4), (0x2bb110, 4), (0x2bb120, 8), (0x2bb138, 2), (0x2bb17c, 5), (0x2bb1b0, 4),
                    (0x2bb1dc, 2), (0x2bb1e4, 12), (0x2bb1fc, 1), (0x2bb200, 1), (0x2bb224, 8), (0x2bb2c0, 4),
                    (0x2bb2c8, 4), (0x2bb2f0, 16), (0x2bb36c, 24)]
SV_DIR, PARTICLE_NO = 0x2bb224, 0x2bb138
HOLD_MAX = 30  # (--replay: the most frames a battle's change waits for, or skips to, the port's)


SHOT_HOLD = 0.1  # (--shots: seconds frame N is held before its picture: a few vblanks shown)


def fnv32(data):
    h = 0x811c9dc5
    for b in data:
        h = ((h ^ b) * 0x01000193) & 0xffffffff
    return h


class Replay(Seeded):
    """--replay RECORD --sync X Z: a leg as the port's bot played it (runtime/bofdq_bot.cpp, the `sync` step and
    BOFDQ_BOT_RECORD): frame 0 the first frame the load puts Ryu at (X, Z) in an area (main's frame counter set there,
    as the port's), then at each frame N the state logged as the port logs it ("watch N:", "state N:" every 30th) and
    the port's pad of frame N written in the game (the game reads it in frame N + 1). An area's load takes the disc's
    time, which is not the port's: while PCSX2 is still in the area the port has left, N waits (the pad as it was); in
    a new area before the port, N jumps to the port's frame of it; each load's difference is logged ("load:").
    A battle on the way: its changes logged ("battle N:") and its generators pinned as the port's are, and its rewards
    on the first frame back in the field. --dump DIR N ...: the hashed regions, then the battle's, at frame N
    (DIR/pcsx2_N.bin, as the port's BOFDQ_BOT_RECORD_DUMP). Needs --lockstep --game-pad.

    A battle's changes and its end keep to the port's frames too (the record's sixth column: the port's count of them
    after each frame). The frames an action takes here can be the port's plus or minus one or two, differently from
    run to run: a frame's length in vblanks depends on how long the lockstep held the game, and the drive and the
    sound go on meanwhile. A walk replayed after it would start a frame early or late, end elsewhere with other AP left,
    and every roll after it would differ. One change behind the port: N waits (the pad as it was, the generators still
    pinned); one ahead: N jumps to the port's frame of it; logged ("change:"), as loads are. The change lines keep
    PCSX2's own frames."""

    def __init__(self, pine, pad, out, record, sync):
        super().__init__(pine, pad, None, 0, out)
        with open(record) as f:
            rows = [line.split() for line in f if line.strip()]
        self.pads = [tuple(int(w) for w in r[1:4]) for r in rows]
        # (the port's area after each frame N: record line N - 1's; frame 0's the sync's)
        self.areas = [None] + [int(r[4], 16) for r in rows]
        # (the port's battle changes and ends so far after each frame N: line N - 1's sixth column, when there is one)
        self.marks = [None] + [int(r[5]) if len(r) > 5 else None for r in rows]
        self.sync, self.n, self.waited, self.loads = sync, None, 0, []
        self.shots_dir, self.shots_at, self.shoot = None, set(), None
        self.ends, self.held = 0, 0

    def try_touch(self):
        if self.n is not None:
            return
        self.log_words(f'-{self.frame}')  # (--watch before the sync: "words -F:", F PCSX2's frame since the LOAD screen)
        area, mode, px, pz = self.p.read([(AREA, 2), (MODE, 1), (PX, 4), (PZ, 4)])
        if (area not in (0, 0xffff) and mode != 3 and abs(f32(px) - self.sync[0]) < 0.01
                and abs(f32(pz) - self.sync[1]) < 0.01):
            self.p.write([(MAIN_FRAME_COUNTER, 2, TOUCH_FRAME_COUNTER)])
            self.n, self.loading, self.area = 0, False, area
            self.areas[0] = area
            self.log(f'synced: frame 0 of the replay ({len(self.pads)} frames of pad)')
            self.pad.set_raw(*self.pads[0])

    def step(self):
        self.frame += 1
        if self.n is None:
            self.try_touch()
            return
        area, mode, move, px, pz, yaw, chapter = self.p.read([(AREA, 2), (MODE, 1), (PLAYER_MOVE, 1), (PX, 4), (PZ, 4),
                                                             (YAW, 4), (CHAPTER, 1)])
        n = self.n + 1
        if n < len(self.areas) and area != self.areas[n]:
            if area == self.area:  # (still loading: the port's next frame is in the new area)
                self.waited += 1
                return
            later = [k for k in range(n, len(self.areas)) if self.areas[k] == area]
            if later:  # (a load shorter than the port's: on to the port's first frame in this area)
                self.loads.append((area, n, n - later[0]))
                self.log(f'load: area {area:04x} at the port frame {later[0]}, {later[0] - n} frames sooner')
                n = later[0]
        if area != self.area:
            if self.waited:
                self.loads.append((area, n, self.waited))
                self.log(f'load: area {area:04x} at the port frame {n}, {self.waited} frames later')
            self.area, self.waited = area, 0
        if n < len(self.marks) and self.marks[n] is not None:
            work, acting = self.p.read([(WORK, 4), (ACTING, 4)])
            key = ((work & 0xff) << 24) | (acting & 0x1ffffff)
            marks = self.count + self.ends + (key != self.key if mode == 3 else self.key is not None)
            # (main's frame counter kept to the port's frame N too: a battle's start seeds rand with it)
            if marks == self.marks[n] - 1 and self.held < HOLD_MAX:  # (behind the port: its frame N waits)
                self.held += 1
                self.shift_counter(-1)
                self.battle_frame(self.n, mode)
                return
            if marks == self.marks[n] + 1:  # (ahead: on to the port's frame of this change)
                later = next((k for k in range(n, min(n + HOLD_MAX, len(self.marks))) if self.marks[k] == marks), None)
                if later is not None:
                    self.log(f'change: {marks} at the port frame {later}, {later - n} frames sooner')
                    self.shift_counter(later - n)
                    n = later
            if self.held:
                self.log(f'change: {marks} at the port frame {n}, {self.held} frames later')
                self.held = 0
        self.n = n
        self.log(f'watch {n}: area {area:04x} mode {mode} move {move} at {px:08x} {pz:08x} yaw {yaw:08x} '
                 f'chapter {chapter}')
        if n % 30 == 0:
            reads = [(HITO + HITO_SIZE * k + o, w) for k in range(48) for o, w in ((0, 1), (0x10, 4), (0x18, 4))]
            v = self.p.read(reads)
            people = ''.join(f' {k}:{v[3 * k]}:{v[3 * k + 1]:08x}:{v[3 * k + 2]:08x}' for k in range(48) if v[3 * k])
            g = bytearray(self.p.read_bytes(GLOBALS, GLOBALS_SIZE))
            sv_dir, particles = struct.unpack_from('<I', g, SV_DIR - GLOBALS)[0], struct.unpack_from('<H', g, PARTICLE_NO - GLOBALS)[0]
            for a, size in PLATFORM_GLOBALS:
                g[a - GLOBALS: a - GLOBALS + size] = bytes(size)
            self.log(f'state {n}: save {fnv32(self.p.read_bytes(SAVE_WORK, SAVE_WORK_SIZE)):08x} '
                     f'globals {fnv32(g):08x} sv_dir {sv_dir:08x} particles {particles} people{people}')
        if self.shots_dir and n in self.shots_at:
            # --shots: PCSX2's picture of frame N, taken while the lockstep holds the game in frame N's vblank wait
            # (the vblanks go on meanwhile and show what frame N drew); the step held SHOT_HOLD s for it.
            time.sleep(SHOT_HOLD)
            im = self.shoot()
            if im is not None:
                im.save(os.path.join(self.shots_dir, f'pcsx2_{n:06d}.png'))
        if self.dump_dir and n in self.dump_at:
            with open(os.path.join(self.dump_dir, f'pcsx2_{n}.bin'), 'wb') as f:
                f.write(self.p.read_bytes(SAVE_WORK, SAVE_WORK_SIZE) + self.p.read_bytes(GLOBALS, GLOBALS_SIZE))
                for a, size in DUMP_REGIONS:  # (then the battle's, as BOFDQ_BOT_RECORD_DUMP writes them)
                    f.write(self.p.read_bytes(a, size))
        if self.sound:
            self.log_sound(n)
        self.log_words(n)
        if n in self.stall_at:  # (--stall: the step held, the game spinning in the lockstep's wait meanwhile)
            self.log(f'stall {n}: {self.stall_ms} ms')
            time.sleep(self.stall_ms / 1000)
        if self.jitter:  # (--jitter: every step held a random time, the game's frames as many vblanks as it falls)
            time.sleep(self.jitter_rng.uniform(0, self.jitter) / 1000)
        self.battle_frame(n, mode)
        if n < len(self.pads):
            self.pad.set_raw(*self.pads[n])
        else:
            self.done = True

    def shift_counter(self, d):
        """Main's frame counter moved by d frames (it counts on by itself after the vblank's wait)."""
        if d:
            v = self.p.read([(MAIN_FRAME_COUNTER, 2)])[0]
            self.p.write([(MAIN_FRAME_COUNTER, 2, (v + d) & 0xffff)])

    def battle_frame(self, n, mode):
        """A battle's frame: its change logged, its generators pinned as the port's are (by the state's digest); the
        first frame back in the field: the port's "rewards:" line."""
        if mode == 3:
            v = self.p.read([(WORK, 4), (ACTING, 4)] + DIGEST_READS)
            phase, acting = v[0] & 0xff, v[1] & 0x1ffffff
            self.log_rng(n, v[0])
            if (phase << 24) | acting != self.key:  # (each change logged as the port's "battle N:" lines)
                self.key = (phase << 24) | acting
                self.count += 1
                self.log_change(phase, acting)
            self.pin(digest(phase, acting, v[2:]))
        elif self.key is not None:
            self.key = None
            self.ends += 1
            self.log_rewards()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('card'); ap.add_argument('out')
    ap.add_argument('--start-after', required=True)
    ap.add_argument('--to', type=float, nargs=2, help='walk there and talk (CROSS); without it, no input until a battle')
    ap.add_argument('--settle', type=int, default=60)
    ap.add_argument('--minutes', type=float, default=30)
    ap.add_argument('--quiet', type=float, default=8.0)
    ap.add_argument('--calibrate', action='store_true', help='5 s after the load measuring the bursts (nothing written)')
    ap.add_argument('--touch', type=float, nargs=3, metavar=('K', 'X', 'Z'),
                    help="the port's touch: Ryu put on enemy K once the load puts him at (X, Z)")
    ap.add_argument('--fix', nargs='*', metavar='K:X:Z', help="with --touch: enemy K put at (X, Z) first")
    ap.add_argument('--stand', action='store_true', help='no walk in the battle (BOFDQ_BOT_STAND=1)')
    ap.add_argument('--no-game-pin', action='store_true', help="the field's pin by the script alone (PIN_CODE)")
    ap.add_argument('--lockstep', action='store_true', help="the game waits for each frame's step (PIN_LOCK)")
    ap.add_argument('--game-pad', action='store_true', help='the pad written in the game, frame by frame (PAD_CODE)')
    ap.add_argument('--replay', metavar='RECORD', help="the port's pad, frame by frame (BOFDQ_BOT_RECORD), from --sync")
    ap.add_argument('--sync', type=float, nargs=2, metavar=('X', 'Z'), help="with --replay: the bot's sync X Z")
    ap.add_argument('--sound', action='store_true', help="log the sound clip's work and the IOP's status on change")
    ap.add_argument('--rng', action='store_true', help="each battle frame's draws of rand and Rnd since its pin")
    ap.add_argument('--times', action='store_true', help="the host's time (ms) on each --watch line: PCSX2 keeps the "
                    "emulated time to it, so a load's frames can be read in ms")
    ap.add_argument('--watch', metavar='A,A...', help="words (hex addresses) logged when they change, as BOFDQ_WATCH")
    ap.add_argument('--jitter', nargs=2, type=float, metavar=('MS', 'SEED'),
                    help="each step after the sync held a random 0 to MS ms (seeded): the frames' vblanks shaken")
    ap.add_argument('--stall', nargs='+', metavar=('MS', 'N'),
                    help="MS N...: the step of frames N held MS ms (with --lockstep: the game spins in the pin's wait)")
    ap.add_argument('--shots', nargs='+', metavar=('DIR', 'N'),
                    help="DIR N...: with --replay, PCSX2's picture of replay frames N (DIR/pcsx2_NNNNNN.png, 640 x 480)")
    ap.add_argument('--dump', nargs='+', metavar=('DIR', 'N'), help='DIR N...: the battle memory at changes N (DUMP_REGIONS)')
    a = ap.parse_args()
    if a.replay and not (a.sync and a.lockstep and a.game_pad and not a.no_game_pin):
        sys.exit('--replay needs --sync X Z, --lockstep and --game-pad')
    # With --game-pad the pad is the game's from the boot (its cave put in as soon as the game's code is loaded, START
    # tapped through it): no virtual pad, no controller read, PINE on a slot of its own, so the run is isolated and
    # other isolated PCSX2s may run beside it.
    alone = a.game_pad and not a.no_game_pin
    pine_slot = OWN_PINE_SLOT if alone else 28011
    if pcsx2_pids(pads=not alone):  # (one that gets the virtual pad's presses or shares PINE's slot: isolated())
        sys.exit('another PCSX2 is running: not starting')
    if not os.path.exists(INI):
        sys.exit(f'no PCSX2 data folder at {DATA} (tools/pcsx2/README.md: make one)')
    card = os.path.abspath(a.card)
    old = ini_set({('EmuCore', 'EnablePINE'): 'true', ('Folders', 'MemoryCards'): os.path.dirname(card),
                   ('MemoryCards', 'Slot1_Filename'): os.path.basename(card), ('MemoryCards', 'Slot2_Enable'): 'false',
                   ('EmuCore', 'McdFolderAutoManage'): 'false', ('EmuCore', 'PINESlot'): str(pine_slot)}
                  | ({('InputSources', k): 'false' for k in ('SDL', 'DInput', 'XInput')} if alone else {}))
    target = Image.open(a.start_after).convert('RGB')
    proc = None
    try:
        with (contextlib.nullcontext() if alone else VirtualPad()) as pad, open(a.out, 'w') as out:
            if pad is not None:
                pad.set_full = lambda names, lx, ly: set_full(pad, names, lx, ly)
            boot_pad, next_pad_try = None, 0.0
            time.sleep(1)
            proc = subprocess.Popen([PCSX2, '-datapath', DATA, '-batch', '-nofullscreen', '-fastboot', '--',
                                     os.path.abspath(ISO)])
            t0 = time.perf_counter()
            h, loaded, bot, pine = None, None, None, None
            next_capture, next_tap, next_check = t0 + 1, t0 + 10, t0 + 5
            last_values, last_change, last_step, burst, quiet = None, 0.0, 0.0, False, a.quiet / 1000
            calibration, bot_at, last_count = None, 0.0, None
            timing = [[], [], 0.0]  # (the steps' host time, the frames' host period, the last count's time)
            while time.perf_counter() - t0 < a.minutes * 60:
                now = time.perf_counter()
                if now >= next_check:  # another PCSX2 started (one isolated() does not pass): this run stops
                    next_check = now + 5
                    if bot is not None and bot.game_pin and not game_pin_intact(pine):
                        print('the in-game pin was overwritten: stopping this run', flush=True)
                        break
                    others = pcsx2_pids(pads=not alone) - {proc.pid}
                    if others:
                        print(f'another PCSX2 started ({sorted(others)}): stopping this run', flush=True)
                        break
                if loaded is None:
                    if alone and boot_pad is None and now >= next_pad_try:
                        next_pad_try = now + 0.25
                        try:
                            pine = pine or Pine(pine_slot)
                            if install_game_pad(pine):
                                boot_pad = GamePad(pine)
                                print(f'the pad in the game from {(now - t0):.1f} s', flush=True)
                        except OSError:
                            pine = None
                    if now >= next_capture:
                        next_capture += 0.5
                        h = window_of(proc.pid) if h is None else h
                        im = grab(h) if h else None
                        if im is None or im.size[1] < 100:
                            h = window_of(proc.pid)
                            im = grab(h) if h else None
                        if im is not None and distance(picture(im), target) < 6:
                            loaded = now
                            print(f'the LOAD screen at {(now - t0):.1f} s', flush=True)
                    tapper = boot_pad if alone else pad
                    if loaded is None and now >= next_tap and tapper is not None:
                        tapper.set({'START'}); time.sleep(0.1); tapper.set(()); next_tap = now + 1.5
                    time.sleep(0.01)
                    continue
                since = int((now - loaded) * 60)
                if pine is None:
                    pine = Pine(pine_slot)
                if bot is None:
                    # From the LOAD screen on, every frame's generators pinned as the port's are from its boot (the
                    # field's rolls, the enemies' spawns and walks, the same on both sides once the area loads).
                    bot = (Replay(pine, pad, out, a.replay, a.sync) if a.replay
                           else Seeded(pine, pad, a.to, a.settle, out, a.stand))
                    bot.sound = a.sound
                    bot.watch = [int(w, 16) for w in a.watch.split(',')] if a.watch else []
                    bot.rng, bot.times = a.rng, a.times
                    if a.jitter:
                        bot.jitter, bot.jitter_rng = a.jitter[0], random.Random(int(a.jitter[1]))
                    if a.stall:
                        bot.stall_ms, bot.stall_at = int(a.stall[0]), {int(n) for n in a.stall[1:]}
                    if a.dump:
                        bot.dump_dir, bot.dump_at = a.dump[0], {int(n) for n in a.dump[1:]}
                    if a.shots and a.replay:
                        os.makedirs(a.shots[0], exist_ok=True)
                        bot.shots_dir, bot.shots_at = a.shots[0], {int(n) for n in a.shots[1:]}

                        def shoot():
                            h = window_of(proc.pid)
                            im = grab(h) if h else None
                            return picture(im) if im is not None and im.size[1] >= 100 else None
                        bot.shoot = shoot
                    bot.touch = (int(a.touch[0]), a.touch[1], a.touch[2]) if a.touch else None
                    bot.fix = a.fix
                    if not a.no_game_pin:
                        bot.game_pin = install_game_pin(pine, a.lockstep, a.game_pad)
                        print(f'the in-game pin {"in place" if bot.game_pin else "not used"}'
                              + (', lockstep' if bot.game_pin and a.lockstep else '')
                              + (', the pad in the game' if bot.game_pin and a.game_pad else ''), flush=True)
                        if bot.game_pin and a.game_pad:
                            bot.pad = GamePad(pine)
                        elif alone:
                            print('no pad without the in-game pin: stopping this run', flush=True)
                            break
                    bot.loading = True
                if bot.loading:
                    # The Temp Data's panel (DOWN), its question (CROSS), then LEFT (Yes) and CROSS every 1.5 s until the
                    # game is in an area (the question's cursor starts on No; a press may be missed).
                    if since < 200:
                        bot.pad.set({n for f, n in [(54, 'DOWN'), (109, 'CROSS')] if f <= since < f + 6})
                    else:
                        k = (since - 200) % 90
                        bot.pad.set({'LEFT'} if k < 6 else {'CROSS'} if 45 <= k < 51 else set())
                        if getattr(bot, 'touched', False) or (since % 60 == 0 and since != getattr(bot, 'checked', -1)):
                            bot.checked = since
                            # (in an area: the field, or already a battle, as a touch's begins at once)
                            if pine.read([(AREA, 2)])[0] not in (0, 0xffff) and pine.read([(MODE, 1)])[0] in (0, 3):
                                bot.pad.set(())
                                bot.loading = False
                                bot_at, calibration = now, ([] if a.calibrate else None)
                                print(f'loaded at {(now - t0):.1f} s', flush=True)
                if bot.game_pin:
                    # The frames: the in-game pin's count, +1 as main goes into the vblank's wait, where the step writes
                    # (PCSX2 holds the frame there until its time). A count that moved on during the step: its writes
                    # may have come after the wait (counted, `late`); one that moved by more than 1: frames missed.
                    count = pine.read([(PIN_COUNT, 4)])[0]
                    if count != last_count:
                        seen = time.perf_counter()
                        if last_count is not None and count - last_count > 1:
                            bot.missed += count - last_count - 1
                        if last_count is not None and not bot.loading:
                            timing[1].append((seen - timing[2]) / (count - last_count))
                        timing[2] = seen
                        last_count = count
                        if bot.loading:
                            bot.frame += 1
                            bot.try_touch()
                        else:
                            bot.step()
                        if pine.read([(PIN_COUNT, 4)])[0] != count:
                            bot.late += 1
                        if bot.game_pin and a.lockstep:
                            pine.write([(PIN_ACK, 4, count)])  # (the game goes on)
                        if not bot.loading:
                            timing[0].append(time.perf_counter() - seen)
                        if bot.done:
                            print('the replay is over' if a.replay else 'the battle is over', flush=True)
                            break
                    time.sleep(0.0003)
                    continue
                # (main's frame counter too: with the in-game pin a field frame can end with the generators as the last.)
                # The frames: each one's draws come in a burst (PCSX2 emulates a frame at once, then waits for the next
                # vblank); a burst over (QUIET with no change to either generator) is the frame's end, where the step
                # writes. A wait with no draws at all (25 ms) is a frame too.
                values = tuple(pine.read([(bot.random_at, 8), (GAME_RANDOM, 4), (MAIN_FRAME_COUNTER, 2)]))
                if calibration is not None:
                    # 5 s at first, nothing pressed or written: the gaps between changes, which show the bursts.
                    if values != last_values:
                        if last_values is not None:
                            calibration.append(now - last_change)
                        last_values, last_change = values, now
                    if now - bot_at > 5:
                        calibration.sort()
                        short = [g for g in calibration if g < 0.008]
                        print(f'calibrated: {len(calibration)} changes; gaps under 8 ms: {len(short)}, the longest '
                              f'{(short[-1] if short else 0) * 1000:.2f} ms; over: '
                              f'{" ".join(f"{g * 1000:.1f}" for g in calibration[len(short):len(short) + 12])} ...',
                              flush=True)
                        calibration = None
                    time.sleep(0.0002)
                    continue
                if values != last_values:
                    last_values, last_change, burst = values, now, True
                elif (burst and now - last_change >= quiet) or (not burst and now - last_step >= 0.025):
                    burst, last_step = False, now
                    if bot.loading:
                        if not bot.game_pin:
                            bot.pin(0)
                        bot.frame += 1
                        bot.try_touch()
                    else:
                        bot.step()
                    if bot.done:
                        print('the battle is over', flush=True)
                        break
                    last_values = tuple(pine.read([(bot.random_at, 8), (GAME_RANDOM, 4), (MAIN_FRAME_COUNTER, 2)]))
                time.sleep(0.0005)
    finally:
        if proc:
            proc.kill()
        ini_set(old)
    if bot is not None and bot.game_pin:
        print(f'frames missed: {bot.missed}, steps past a wait: {bot.late}', flush=True)
        def ms(v):
            v = sorted(v)
            return ' '.join(f'{k}% {v[min(len(v) - 1, len(v) * k // 100)] * 1000:.1f}' for k in (10, 50, 90, 99)) if v else '-'
        # (a frame of the game in host time; under --lockstep, as long in emulated time: the game waits in its step)
        print(f'host ms: the step {ms(timing[0])}; a frame {ms(timing[1])}', flush=True)
    print('done', a.out)


if __name__ == '__main__':
    main()
