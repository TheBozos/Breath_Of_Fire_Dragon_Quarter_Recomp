#!/usr/bin/env python3
"""Flicker check: pixels that change for one frame and come back, over saved states.

For each save state: the game is loaded hidden (no window shown, no sound; BOFDQ_LOCKSTEP=1, so every frame is presented
and can be captured), the story bot (runtime/bofdq_bot.h) turns the noise
off, stops as loaded, then pushes the stick right, up, left and down for a moment, stopping 100 frames after each. Twelve
consecutive frames are captured late in each stop, when Ryu and the camera have settled. A pixel flickers in a frame
when it differs from the frame before by `jump` or more and the frame after it is back within `back` of the frame
before (A, B, A). Pixels bright in any of the twelve frames (the areas' lamps, which flicker on purpose) are left out.

When the camera pans, the frames are first moved onto the first one's place (a thin line crossing a wall would
otherwise count); what is nearer or farther than the rest still moves, so such a stop is marked (pan) in the report.
Designed effects (a battle's magic, a blinking icon, an item's glint, the depth counter under an area's name) count
too: the check is read against a baseline, where they come out the same from run to run.

What it found so far (docs/RECOMP_NOTES.md): the interlace's half line, the depth's range, and a textured pass's depth
a step off its flat pass (Ryu's glove, issue 8). A stop under about 10 pixels is the idle animation's shimmer along an
outline.

    python tools/bofdq_flicker.py --iso GAME.iso --out DIR STATE [STATE ...]
        [--exe build/bozo/bofdq.exe] [--threshold 20] [--baseline OLD/report.json]

Writes DIR/report.json, DIR/report.md and, for each stop over the threshold, DIR/marks/<state>_<stop>.png (the first
frame with the flickering pixels in magenta). With --baseline, a stop that rose by more than the threshold is reported
as a regression and the exit code is 1. Needs numpy and Pillow (run without -I when they are in the user's site).
"""
import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

STOPS = ['as loaded', 'right', 'up', 'left', 'down']
WAIT = 100       # each stop's frames
STICK = 12       # the stick held this long, then centred as long (a short walk: an exit is rarely reached)
CAPTURE_AT = 50  # the first captured frame, from the stop's start
CAPTURED = 12


def bot_script():
    lines = ['cheat noise on', 'wait %d' % WAIT]
    for lx, ly in ((255, 128), (128, 0), (0, 128), (128, 255)):
        lines += ['stick %d %d %d' % (lx, ly, STICK), 'wait %d' % WAIT]
    return '\n'.join(lines + ['end']) + '\n'


def schedule(first):
    """Each stop's expected first frame, from the state's first frame (the bot's step timing: a step that ends at once
    hands over the next frame; wait N and stick F take N + 2 and 2F + 1 frames)."""
    starts, at = [], first + 1
    for k in range(len(STOPS)):
        if k:
            at += 2 * STICK + 1
        starts.append(at)
        at += WAIT + 2
    return starts, at + 8


def flicker_mask(frames, back=6, jump=40, bright=200):
    """frames: a list of HxWx3 int arrays. Returns (count per pixel of A-B-A events, the bright pixels' mask)."""
    import numpy as np
    count = np.zeros(frames[0].shape[:2], dtype=np.int32)
    for a, b, c in zip(frames, frames[1:], frames[2:]):
        count += (np.abs(a - c).max(axis=2) <= back) & (np.abs(a - b).max(axis=2) >= jump)
    lit = np.max([f.max(axis=2) for f in frames], axis=0) >= bright
    return count, lit


def pan(a, b, reach=16, step=2):
    """The whole picture's move from frame a to frame b, (dx, dy) in pixels with b[p + d] matching a[p] ((0, 0) when it
    holds still): a cutscene's camera panning. Searched on a picture shrunk by `step`, kept only when it fits clearly
    better than no move."""
    import numpy as np
    ga, gb = a.mean(axis=2)[::step, ::step], b.mean(axis=2)[::step, ::step]
    r = reach // step
    h, w = ga.shape
    inner = (slice(r, h - r), slice(r, w - r))
    still = np.abs(ga[inner] - gb[inner]).mean()
    best = (still, 0, 0)
    for dy in range(-r, r + 1):
        for dx in range(-r, r + 1):
            moved = gb[r + dy:h - r + dy, r + dx:w - r + dx]
            e = np.abs(ga[inner] - moved).mean()
            if e < best[0]:
                best = (e, dx * step, dy * step)
    return (best[1], best[2]) if best[0] < 0.7 * still else (0, 0)


def aligned(frames):
    """The frames moved onto the first one's place when the camera pans (each by the sum of the moves before it), and
    the pixels every moved frame covers. A thin dark line (a cable, a pillar's edge) crossing a smooth wall during a pan
    covers a pixel for one frame: without this it counts as a flicker (Zeno's office, talk_route/s2_zeno)."""
    import numpy as np
    h, w = frames[0].shape[:2]
    out, valid, x, y = [frames[0]], np.ones((h, w), dtype=bool), 0, 0
    for a, b in zip(frames, frames[1:]):
        dx, dy = pan(a, b)
        x, y = x + dx, y + dy
        out.append(np.roll(b, (-y, -x), axis=(0, 1)) if (x or y) else b)
        if x > 0:
            valid[:, w - x:] = False
        elif x < 0:
            valid[:, :-x] = False
        if y > 0:
            valid[h - y:, :] = False
        elif y < 0:
            valid[:-y, :] = False
    return out, valid, (x, y)


def dark(frame, level=24, share=0.8):
    """Most of the picture black: a loading screen (an area's name and its blinking brackets)."""
    return (frame.max(axis=2) < level).mean() > share


def clusters(mask, cell=20, limit=8):
    import numpy as np
    ys, xs = np.nonzero(mask)
    cells = {}
    for x, y in zip(xs.tolist(), ys.tolist()):
        key = (x // cell * cell, y // cell * cell)
        cells[key] = cells.get(key, 0) + 1
    return [[x, y, n] for (x, y), n in sorted(cells.items(), key=lambda kv: -kv[1])[:limit]]


def first_frame(exe, iso, state, user, env):
    """The frame the state was saved at: a run asked to end at frame 1 ends at once, at the state's next frame. Tried
    twice: one such run hung once in a sweep (talk_route/s4_t009) and went through when run again."""
    for attempt in range(2):
        try:
            out = subprocess.run([str(exe), '--iso', str(iso), '--hidden', '--mute', '--load-state', str(state),
                                  '--frames', '1'], env=env, capture_output=True, text=True, errors='replace', timeout=90)
        except subprocess.TimeoutExpired:
            if attempt:
                raise RuntimeError('%s: the run to read its frame hung twice' % state)
            continue
        m = re.search(r'\[bofdq\] frames=(\d+)', out.stdout + out.stderr)
        if not m:
            raise RuntimeError('%s: no frame count in the run\'s output' % state)
        return int(m.group(1)) - 1


def check_state(exe, iso, state, out, user, base_env, threshold):
    import numpy as np
    from PIL import Image
    name = Path(state).parent.name + '_' + Path(state).stem
    work = out / 'runs' / name
    work.mkdir(parents=True, exist_ok=True)
    script = work / 'tour.bot'
    script.write_text(bot_script())
    env = dict(base_env, PS2X_USER_DIR=str(user), BOFDQ_BOT=str(script), BOFDQ_LOCKSTEP='1')  # every frame captured
    first = first_frame(exe, iso, state, user, dict(base_env, PS2X_USER_DIR=str(user)))
    starts, end = schedule(first)
    frames = [s + CAPTURE_AT + i for s in starts for i in range(CAPTURED)]
    cmd = [str(exe), '--iso', str(iso), '--hidden', '--mute', '--load-state', str(state), '--frames', str(end),
           '--capture-dir', str(work)]
    for f in frames:
        cmd += ['--capture-frame', str(f)]
    run = subprocess.run(cmd, env=env, capture_output=True, text=True, errors='replace', timeout=900)
    log = run.stdout + run.stderr
    (work / 'run.log').write_text(log, encoding='utf-8')
    # The stops as the bot made them: each capture window must lie inside its stop.
    waits = [int(m.group(1)) for m in re.finditer(r'frame (\d+), step \d+ \(line \d+, wait\): begins', log)]
    result = {'state': str(state), 'first_frame': first, 'exit': run.returncode, 'stops': []}
    if run.returncode != 0 or 'end=frame limit' not in log:
        result['error'] = 'the run did not reach its frame limit (exit %d)' % run.returncode
    for k, start in enumerate(starts):
        stop = {'stop': STOPS[k], 'start': start}
        if k < len(waits) and not (waits[k] <= start + CAPTURE_AT and start + CAPTURE_AT + CAPTURED <= waits[k] + WAIT):
            stop['warning'] = 'the bot began this stop at frame %d, not %d' % (waits[k], start)
        if k >= len(waits):
            stop['warning'] = 'the bot did not reach this stop'
        paths = [work / ('frame_%06d.png' % (start + CAPTURE_AT + i)) for i in range(CAPTURED)]
        if not all(p.exists() for p in paths):
            stop['error'] = 'frames missing'
            result['stops'].append(stop)
            continue
        pics = [np.asarray(Image.open(p).convert('RGB')).astype(np.int32) for p in paths]
        if dark(pics[0]):
            # A nudge that took Ryu through a door: the next area's loading screen, whose brackets blink on purpose.
            stop['skipped'] = 'a loading screen'
            result['stops'].append(stop)
            for p in paths[1:]:
                p.unlink()
            continue
        pics, valid, moved = aligned(pics)
        if moved != (0, 0):
            stop['pan'] = list(moved)  # the camera's move over the twelve frames, taken out before the measure
        count, lit = flicker_mask(pics)
        mask = (count > 0) & ~lit & valid
        stop['pixels'] = int(mask.sum())
        stop['events'] = int(count[mask].sum())
        stop['cells'] = clusters(mask)
        if stop['pixels'] > threshold:
            marked = pics[0].astype(np.uint8).copy()
            marked[mask] = (255, 0, 255)
            (out / 'marks').mkdir(exist_ok=True)
            mark = out / 'marks' / ('%s_%d_%s.png' % (name, k, STOPS[k].replace(' ', '_')))
            Image.fromarray(marked).save(mark)
            stop['marked'] = str(mark)
        result['stops'].append(stop)
        for p in paths:
            if stop['pixels'] <= threshold and p != paths[0]:
                p.unlink()
    return result


def changes(results, baseline, threshold):
    """The stops that rose and those that fell by more than `threshold` pixels against `baseline` (an earlier report)."""
    old = {r['state']: {s['stop']: s.get('pixels') for s in r['stops']} for r in baseline}
    rose, fell = [], []
    for r in results:
        for s in r['stops']:
            before = old.get(r['state'], {}).get(s['stop'])
            if before is None or s.get('pixels') is None:
                continue
            line = '%s, %s: %d -> %d pixels' % (r['state'], s['stop'], before, s['pixels'])
            if s['pixels'] - before > threshold:
                rose.append(line)
            elif before - s['pixels'] > threshold:
                fell.append(line)
    return rose, fell


def regressions(results, baseline, threshold):
    return changes(results, baseline, threshold)[0]


def write_report(out, results, threshold, compared):
    (out / 'report.json').write_text(json.dumps(results, indent=1))
    lines = ['# Flicker check', '', 'Pixels that change for one frame and come back over 12 frames, lamps left out; '
             'over %d marked. (pan): the camera moved, taken out; what is nearer or farther than the rest still moves, '
             'so such a stop counts some motion.' % threshold, '', '| State | ' + ' | '.join(STOPS) + ' |', '|---' * (len(STOPS) + 1) + '|']
    for r in results:
        cells = []
        for s in r['stops']:
            v = s.get('error') or ('loading' if s.get('skipped') else str(s.get('pixels', '?')))
            if s.get('pixels', 0) > threshold:
                v = '**%s**' % v
            if s.get('pan'):
                v += ' (pan)'
            if s.get('warning'):
                v += ' (!)'
            cells.append(v)
        lines.append('| %s | %s |' % (Path(r['state']).parent.name + '/' + Path(r['state']).stem,
                                      ' | '.join(cells) if cells else r.get('error', '')))
    notes = [r['state'] + ': ' + r['error'] for r in results if r.get('error')]
    notes += ['%s, %s: %s' % (r['state'], s['stop'], s['warning']) for r in results for s in r['stops'] if s.get('warning')]
    if notes:
        lines += ['', '## Notes', ''] + ['- ' + n for n in notes]
    if compared is not None:
        rose, fell = compared
        lines += ['', '## Against the baseline', '', 'Rose (regressions):', '']
        lines += ['- ' + x for x in rose] or ['- none by more than %d' % threshold]
        lines += ['', 'Fell:', ''] + (['- ' + x for x in fell] or ['- none by more than %d' % threshold])
    (out / 'report.md').write_text('\n'.join(lines) + '\n', encoding='utf-8')


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('states', nargs='+')
    ap.add_argument('--iso', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--exe', default=str(ROOT / 'build' / 'bozo' / 'bofdq.exe'))
    ap.add_argument('--threshold', type=int, default=20)
    ap.add_argument('--baseline')
    args = ap.parse_args(argv)
    out = Path(args.out)
    user = out / 'user'  # a user folder of its own: the player's settings and save states untouched
    user.mkdir(parents=True, exist_ok=True)
    base_env = {k: v for k, v in os.environ.items() if not k.startswith(('BOFDQ_', 'PS2X_'))}
    results = []
    for state in args.states:
        print('[flicker] %s' % state, flush=True)
        try:
            r = check_state(Path(args.exe), Path(args.iso), Path(state), out, user, base_env, args.threshold)
        except (RuntimeError, subprocess.TimeoutExpired) as e:
            r = {'state': state, 'error': str(e), 'stops': []}
        print('[flicker]   ' + ', '.join('%s %s' % (s['stop'], s.get('pixels', s.get('skipped', s.get('error')))) for s in r['stops'])
              + (('  ' + r['error']) if r.get('error') else ''), flush=True)
        results.append(r)
    compared = None
    if args.baseline:
        compared = changes(results, json.loads(Path(args.baseline).read_text()), args.threshold)
        for line in compared[0]:
            print('[flicker] rose: ' + line)
    write_report(out, results, args.threshold, compared)
    print('[flicker] report: %s' % (out / 'report.md'))
    return 1 if compared and compared[0] else 0


if __name__ == '__main__':
    sys.exit(main())
