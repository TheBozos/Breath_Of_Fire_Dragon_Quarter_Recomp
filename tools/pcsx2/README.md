# PCSX2 references

The port compared with PCSX2 (`C:\Program Files\PCSX2`, the user's BIOS and settings) on the same input:

- `pcsx2_capture.py OUTDIR [--seconds S] [--every E] [--tap START --start-after IMAGE --script SCRIPT]`: boots the disc
  image in PCSX2 and captures its window every E seconds (PrintWindow: no focus taken), cropped to the game's picture.
  With `--tap`, a button is tapped (the boot's logos and movie skipped, the title's NEW GAME taken) until PCSX2's picture
  matches IMAGE (a capture of the port's); from then SCRIPT is pressed, in frames of 1/60 s from that moment. The
  presses go through a virtual DualShock 4 (`vpad.py`, from Shinobido_WOTN_Recomp: ViGEmBus, hidden by HidHide from
  every program but PCSX2; `VPAD_VIGEM_CLIENT` names ViGEmClient.dll), bound to PCSX2's Pad 1.
- `with_card.sh CARD -- COMMAND`: the run with PCSX2's slot 1 on CARD (a copy of a card made for it), PCSX2's settings
  put back after. New Game writes the game's save data, which changes the title's menu (LOAD first): each run starts
  from a fresh copy (`ps2mc.py list` shows a card's saves).
- `compare.py PCSX2_DIR NATIVE_DIR OUT.png`: pairs each PCSX2 capture with the port's nearest by picture, PCSX2 | port |
  difference, with the mean difference (0..255).
- `scripts/opening.pad`: the opening (the name entry, the scenes in Ranger HQ, Ryu's first control), as the route's
  first leg (`tools/bot/route/s0_intro.bot`) plays it, from the name entry's ID card.

- `scripts/midsector.pad`: MidSector Mall from a quick save, in frames from the LOAD screen: the Temp Data loaded, a
  walk on the left stick, the camp menu. The port reads it as `--pad-script` (`pad_script.native()`: shifted by its
  LOAD screen's frame, after the START presses that bring it there).

**A save from the port, in PCSX2**: the route's checkpoints keep their memory card inside the save state. At a
checkpoint the camp menu's Quit writes the quick save (it needs the game's base save, there since New Game); the bot's
`dumpcard DIR` writes card 1 out as files; `ps2mc.py add` puts that save on a copy of a formatted card for PCSX2, and
the same files under `<dir>/mc0/` are the port's `--card-dir`. A Temp Data is erased once loaded: each run starts from
fresh copies. PCSX2 walks only on the left stick, which its Pad 1 binds to the keyboard alone: the game's own settings
(`Documents/PCSX2/gamesettings/SLUS-20499_588CC41B.ini`, as Shinobido's) bind it to the virtual pad too.

- `scripts/battle.pad`: a battle in the Old Trade Sector (X008), from a quick save beside a zombie hound (the
  checkpoint r13_x008, Ryu walked to (1078, 876)): the load, CROSS (a field attack, which misses: the hound comes to
  Ryu itself), then CIRCLE every 40 frames and TRIANGLE every 300.

- `pcsx2_bot.py CARD OUTDIR --start-after LOAD.png`: the finale in PCSX2, from a quick save at the Geovator after Elyon
  (checkpoint r54_geovator, the last place the game lets one save before the end): PCSX2's PINE link (its memory, read
  and written) drives a bot as the port's (the same addresses: the field's waypoints, battles to the nearest enemy,
  D-Breath against Chetyre) with the port's cheats (party HP full, enemies at 1 HP, the 30 s rule, the D-Counter held
  until Chetyre). PCSX2 runs from its own data folder (`-datapath`, `BOFDQ_PCSX2_DATA`: a copy of the BIOS, PCSX2.ini
  with PINE on, this game's pad settings), so the shared Documents/PCSX2 settings are never changed; it refuses to
  start while another PCSX2 runs, and stops if one starts (one reading controllers gets the virtual pad's presses).
  An isolated PCSX2 is let be (`isolated()`): one started with a data folder of its own whose PCSX2.ini reads no
  controller (`[InputSources]` SDL, DInput and XInput false) and has PINE off or on another slot, as other sessions'
  instances with their pad from a cheat in the game.
- `pine.py`: PINE's requests (reads and writes, batched).
- `pcsx2_seeded.py CARD OUT.log --start-after LOAD.png (--to X Z | --touch K X Z [--fix K:X:Z ...]) [--stand]
  [--lockstep] [--game-pad]`: a
  battle without cheats, logged change by change as the port's `BOFDQ_BOT_SEED=1` logs it, for a diff of the two
  (docs/RECOMP_NOTES.md, "A battle without cheats"). From a quick save, Ryu walks to (X, Z) and talks (CROSS) until
  the battle, or (`--touch`) is put on an enemy with no input. In it, the game's two random
  generators are pinned at each frame's start to the port's seeds, and the turns follow the port's state-only policy.
  The pin is partly in the game: from the LOAD screen, a few words at 0xfff00 (free memory, checked empty) run from
  `vsync_wait`'s call of the vblank's wait (0x124940, the port's frame boundary); the words the script writes are in
  a page of their own (0xfef80.., as PCSX2 drops its compiled code of a page written to). They count the frames, and in the
  field set both generators to the field's seed (0) on every frame. The script steps on each new count, main then held
  in the wait (`--no-game-pin`: the frames found by the quiet after their draws instead, and the field pinned by the
  script alone, which misses some). `--lockstep`: the game waits there for each step (no frame missed, PCSX2 as fast
  as the script). `--game-pad`: the pad's report (the port's bot pad's: buttons, left stick, pressures) written over
  the game's buffer after its `scePad2Read` (0x12840c, a second cave at 0xffe00) instead of the virtual pad, so the
  stick comes on the port's frame: with both, walking battles match. The run stops 10 s into the battle's end, or if
  those words are overwritten. With `--game-pad` the run is isolated: the pad's cave goes in as soon as the game's
  code is loaded and the boot's START taps go through it, so there is no virtual pad, PCSX2 reads no controller
  (`[InputSources]` off for the run) and PINE is on a slot of its own (28499); it refuses to start, or stops, only for
  a PCSX2 without a data folder of its own or with PINE on that slot. Without it, like pcsx2_bot.py, for any PCSX2 but
  an isolated one. At the end it prints the frames it missed and the steps that ran past a wait.
- `pcsx2_seeded.py CARD OUT.log --start-after LOAD.png --replay RECORD --sync X Z --lockstep --game-pad [--dump DIR
  N...]`: a leg of the port's bot replayed frame by frame (docs/RECOMP_NOTES.md, "A route leg replayed"). Frame 0 is
  the first frame Ryu stands at (X, Z) in a loaded area; from it, RECORD's line K (the port's `BOFDQ_BOT_RECORD`) is
  the pad of frame K, held while PCSX2's area load runs longer than the port's. Each frame logs a "watch" line, every
  30th a "state" line, as the port's bot does from its `sync` step.
- `compare_replay.py PORT.log PCSX2.log [--tolerance 0.01]`: the two logs' watch and state lines, field by field, with
  the first differing frame of each field.

**A leg, both sides** (route leg 05: the quick save made from the checkpoint s3_ranger7 with START, the camp menu's
Quit and `dumpcard`, Ryu at (141.06, 316.15) in 0x1008):

```
BOFDQ_BOT_SEED=1 BOFDQ_BOT_RNG=1 BOFDQ_BOT_EXIT=1 BOFDQ_BOT_RECORD=port.rec BOFDQ_BOT=tools/bot/s4_replay.bot \
    scripts/run.sh --card-dir <a copy of the save under mc0/> --frames 40000 > port.log
ps2mc.py add base.ps2 s4.ps2 <dumpcard dir>/BASLUS-20499BOF5_00_
python tools/pcsx2/pcsx2_seeded.py s4.ps2 pcsx2.log --start-after <the port's LOAD capture> --replay port.rec \
    --sync 141.06 316.15 --lockstep --game-pad
python tools/pcsx2/compare_replay.py port.log pcsx2.log
```

`BOFDQ_BOT_RECORD_DUMP=DIR:N,...` (the port) and `--dump DIR N...` write the save work and main's globals at frames N.
`--shots DIR N...` saves PCSX2's picture of replay frames N (DIR/pcsx2_NNNNNN.png, 640 x 480, taken while the lockstep
holds the game in frame N's vblank wait); the port's `--capture-frame F` gives its own at F = the sync's frame + N.

**A leg with its battles** (route leg 08, X010 to the X036 lift, cheats off: `tools/bot/s5x_replay.bot` from the X010
quick save above): the same commands with `--sync 1174.8 451.25`, the record cut to its first 19000 frames (the third
battle is lost: `head -19000`). With the engine's timer, both battles' 329 changes and rewards identical, an enemy's
turn start 87 frames in PCSX2 and 102-135 in the port. With the port's route count (the default since, docs/
RECOMP_NOTES.md "Frame timing"), every turn start the same to the frame, the first battle and its rewards identical,
the second through change 243: an action's disc seek takes a few frames more in PCSX2, so the party's next walk is
cut short there. Replay the record of the same port build: another build's walk meets the second battle elsewhere.
`--watch A,A...` logs those words each frame they change ("words N:"), as the port's `BOFDQ_WATCH`; before the
replay's sync, from the LOAD screen, as "words -F:" (F: PCSX2's frames since then; without `--replay` too).
`--times` ends each of those lines with the host's ms, which PCSX2's emulated time keeps to: a load's length in ms,
whatever the frames' length. `--rng` logs each battle frame's draws since its pin ("rng N: +K, Rnd +J"), as the
port's `BOFDQ_BOT_RNG=1`. With the in-game pin, a run ends with "host ms:": the step's time and the frame's period
(10/50/90/99%). Under `--lockstep` most frames take two vblanks (33 ms); free, one (17 ms): docs/RECOMP_NOTES.md,
"The seeks in ms".

A record with a sixth column (the port's battle changes and ends after each frame, written since 2026-12-05) keeps
PCSX2's battle changes to the port's frames. PCSX2 ends some actions a frame early or late, differently each run
(the lockstep's wait changes how long a frame is in vblanks). Without the anchor, a walk replayed after such an
action started a frame off, left other AP, and every roll after it differed. Holds and jumps are logged as
"change:". With it, leg 08 gave 330/330 changes and both rewards identical in three runs out of three (docs/
RECOMP_NOTES.md, "PCSX2's hit variance"). The three legs were recorded again on BozoEngine 0.7.26 with the column
(2026-12-05):
- Leg 05: all 3,897 frames identical but the particle counts; it has no battle, so its column stays 0.
- Leg 08: as above.
- Tantra (cut at 13,500 frames): 216/216 changes identical in two runs, anchored at 10 and 11 changes by up to 4
  frames.

**Spells and items** (Tantra's battle with Heal Kits and Nina's G-Flare, cheats off: `tools/bot/tantra_replay.bot`
from the Tantra quick save below). In the port, add `BOFDQ_BOT_SPELLS=1`. In PCSX2, use `--sync 491.74 469.46`. Cut
the record after the party's loss (`head -13500`). All 216 changes are identical, through to the party's loss. Two
early runs hung at the end of one of Lin's actions (the sound clip's status: docs/RECOMP_NOTES.md), and 14 later runs
did not. `--sound` logs the clip's work and the sound driver's status words on each change ("sound N:"). `--stall MS
N...` holds the step of replay frames N for MS ms, with the game spinning in the lockstep's wait meanwhile.
`--jitter MS SEED` holds every step a random 0 to MS ms (seeded), so the game's frames take a varying number of
vblanks. Three replays with it (0-30 ms twice, 0-60 ms) and more held runs since: no hang in 54 more clips.

**Tantra, both sides** (the quick save: the route's checkpoint r6_x038, then in the port `talk 593 512`, `play`,
`go 495 470`, the camp menu's Quit (START, DOWN x6, CROSS, CROSS) and `dumpcard`):

```
ps2mc.py add base.ps2 tantra.ps2 <dumpcard dir>/BASLUS-20499BOF5_00_
python tools/pcsx2/pcsx2_seeded.py tantra.ps2 pcsx2.log --start-after <the port's LOAD capture> --to 481 460 --stand
BOFDQ_BOT_SEED=1 BOFDQ_BOT_STAND=1 BOFDQ_BOT_JITTER=60 BOFDQ_BOT_EXIT=1 BOFDQ_BOT=tools/bot/tantra_seeded.bot \
    scripts/run.sh --card-dir <a copy of the save under mc0/> --frames 60000 > port.log
diff <(grep -o 'battle [0-9]*: .*' port.log | sed 's/, [0-9]* calls//') <(grep -o 'battle [0-9]*: .*' pcsx2.log)
```

Standing (2026-12-04): 133 changes, identical (again with the in-game pin). Walking (without `--stand` and `BOFDQ_BOT_STAND`), through the
virtual pad the first 140 changes match, then its delay on a walk (a frame more of it in PCSX2, 1 AP more spent) ends
a turn differently (docs/RECOMP_NOTES.md); with `--lockstep --game-pad`, all 296 changes to the party's end are
identical, and the 43 turns' decisions (the nearest enemy's squared distance at most 1 apart: the field walks to
Tantra are not the same on the two sides).

**A won battle, both sides** (X010, the story's first dungeon: the quick save made from the checkpoint s5t_tutorial
with START, the camp menu's Quit and `dumpcard`, Ryu at (1174.8, 451.25)):

```
BOFDQ_BOT_SEED=1 BOFDQ_BOT_STAND=1 BOFDQ_BOT_JITTER=60 BOFDQ_BOT_EXIT=1 BOFDQ_BOT=tools/bot/x010_seeded.bot \
    scripts/run.sh --card-dir <a copy of the save under mc0/> --frames 30000 > port.log
ps2mc.py add base.ps2 x010.ps2 <dumpcard dir>/BASLUS-20499BOF5_00_
python tools/pcsx2/pcsx2_seeded.py x010.ps2 pcsx2.log --start-after <the port's LOAD capture> --stand \
    --touch 4 1174.8 451.25 --fix 2:1100.1:518.1 3:1119.4:517.8 4:1142.9:516.1
```

No input in the field: the first frame the load puts Ryu back at his place, the three wanderers are put at fixed
places and Ryu on one of them (`--touch`, `--fix`; the bot's `touch`), and its contact starts the battle 59 frames
later. The touch also sets main's frame counter (0x2bb1dc), which `battle_init` passes to `srand`: the enemies' speeds,
and so the turn order, come from it. The wanderers keep moving during those 59 frames, on the field's rolls: the
in-game pin keeps them the same on both sides (the script alone missed 4 of those frames, and the wanderers ended a
unit apart, the party's places with them, Ryu's attack going for another enemy). Each side's "rewards:" line (levels,
EXP, stats, items, on the first frame back in the field) is compared too. (2026-12-04, with the in-game pin, the same
script as Tantra's): all 141 changes identical, and the rewards (8 EXP each, Ryu's level 2, HP and stats, the items)
and the HP left at the end. With the party walking (the port without `BOFDQ_BOT_STAND`, the script without `--stand`,
with `--lockstep --game-pad`): 154 changes identical, the turns' decisions and the rewards too; standing with both
options, the 141 again. `BOFDQ_BOT_DUMP=<dir>:<n>,...` and `--dump DIR N...` write the same memory regions at changes N (0: the touch,
after its writes), and `BOFDQ_RAND_TRACE=1` logs each newlib `rand()` call in the port with its caller.

The ending, compared (2026-12-03): PCSX2 through Bosch (area 0x3e), Bosch bonded with a dragon (0x83), Chetyre (0x84,
D-Breath) to the ending (game mode 13) in about 30 minutes; its scenes and credits against the port's: 278 pairs,
median 6.1 / 255 (a quarter under 2.3: the differences are the 1.5 s captures falling on other frames of a movement),
the closing "CONGRATULATIONS!" screen 0.8.

A battle, compared (2026-12-03): the same battle on both (the hound's approach, the Worm-Men's extra turn, the same
menus), 197 battle pairs at a median 5.8 / 255. PCSX2 took about 1.5 times as long to get there (captures every 0.1 s
slow it), so the pairs are by picture, not by time; the battle being turn-based, its course is the same.

MidSector Mall, compared (2026-12-03): 221 pairs, median 3.1 / 255; the field 1.2 - 3.2; the HUD's brightness pulse
(74 - 81 / 255, about every 45 frames) and the minimap's flashes are on both.

The opening, compared (2026-12-03): 497 pairs, median difference 3.6 / 255 (the rest: the 1/60 s captures falling on
different frames of a movement); the 179 closest pairs differ in mean colour by under 0.1 per channel; the ID card
matches to 1.0. The pictures are the same but for the port's resolution (960 x 720 against PCSX2's 1x).

Re-checked (2026-12-06) with the port's GS byte arithmetic, against the same PCSX2 pictures (the port's side again:
boot, `s0_intro`'s input, a fresh card, a picture every 15 frames; MidSector and the battle from untouched copies of
their quick saves, a Temp Data being erased once loaded):
- The opening: median 1.8 / 255 (3.3 for the same run without GS arithmetic; 3.1 with a picture every 25 / 90 frames as
  before), 400 pairs under 3 (197 without), their mean colour within 0.35 per channel (R -0.3, G and B under 0.1). The
  ID card +0.1. The title screen is 2 levels darker than PCSX2's, against its hardware and software renderers alike
  (PCSX2 SW: `Renderer = 13`), with or without GS arithmetic (0.15 of it): the logo's alpha above 0x80 held to 1.0, the
  copyright's font filtered between texels. Fixed by BozoEngine PR #258 (0.7.32, pinned since): the title's pairs
  2.2 → 0.7, the opening 1.6 (40 pairs closer, 16 worse by 0.2 at most; 1.7 on the 0.7.32 release, 400 pairs under 3),
  MidSector 2.3 (22 closer), the battle 2.1 (125 closer).
- MidSector Mall: median 2.3 / 255 (3.1 before), 189 of 221 pairs closer.
- The battle: median 2.1 / 255 over 470 pairs (7.0 before: the move range, the shadows and the colour since), 435 closer.
- The ending: its PCSX2 pictures are no longer kept; only the side-by-side's port half was re-taken.

```
cp <a card without the game's save> card.ps2
VPAD_VIGEM_CLIENT=.../ViGEmClient.dll tools/pcsx2/with_card.sh card.ps2 -- python tools/pcsx2/pcsx2_capture.py out \
    --seconds 190 --every 0.25 --tap START --start-after <the port's ID card capture> --match 6 \
    --script tools/pcsx2/scripts/opening.pad
```
