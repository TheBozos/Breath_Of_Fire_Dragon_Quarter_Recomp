// The story bot (BOFDQ_BOT=<script>): plays the game by a script of goals, steering Ryu with the stick against his
// position each frame, for headless runs through the story (from a save state: --load-state). Script lines (# comments):
//   go X Z [R] [N]     walk to (X, Z) of the area (the warp's units) along a path through its walls, until within R (8),
//                      N frames at most (1800)
//   exit AREA [N]      leave by the exit to AREA (hex, as the warp's): along a path through the area's walls to the exit
//                      segment of its warp_tbl entry to AREA, then across it until the game is in AREA (N frames, 3600);
//                      a lift's or a ladder's line is ridden (CROSS facing it), an entry that is the story's choice
//                      (0xF00N) matches any of its areas
//   exit AREA N far    the same, by the way out to AREA farthest from where the step began (two ways to one area)
//   talk X Z [N]       walk up to (X, Z) (someone, a panel), toward it with CROSS until a talk takes control (N, 1800)
//   play [N] [BTN]     let an event play: CROSS every 30 frames until Ryu is under control again (N, 12000; then on),
//                      BTN (UP, DOWN) pressed between: a menu answered with other than its first choice
//   fight [N]          a battle: attack (CIRCLE), end the turn when nothing more is done (TRIANGLE) until it is over
//                      (N, 6000); the cheats make it short
//   await [N]          nothing pressed until a battle begins (an enemy coming to Ryu), then as fight (N, 6000)
//   touch K X Z [N] [J:X:Z ...]  Ryu put on enemy K (Hito_w) on the first frame he stands at (X, Z) (where a quick
//                      save's load puts him), enemies J put at (X, Z) first: its battle by contact, no input in the field;
//                      then as await
//   sync X Z [N]       frame 0 of a leg replayed in PCSX2: the first frame Ryu stands at (X, Z) (a quick save's load);
//                      from it each frame's state is logged ("watch N:", "state N:") and, with BOFDQ_BOT_RECORD=FILE,
//                      each frame's pad written to FILE for tools/pcsx2/pcsx2_seeded.py --replay (N, 6000)
//   clear R [N]        beat the area's enemies (Hito_w kind 3) within R of where the step began: to the nearest one, the
//                      field attack (CROSS) on it, its battle fought, until none is left (N, 12000): a Danger Room's
//                      "! EMERGENCY" doors open once its enemies are beaten
//   press BTN [F]      hold a button (CROSS, CIRCLE, ..., UP; several joined by +, L2+CIRCLE) F frames (6), then
//                      release it as long
//   stick LX LY [F]    the left stick held at (LX, LY) (0..255, 128 the centre) F frames (20), then centred as long
//   npcs               log the people of the area (Hito_w) and where they stand
//   items              log the inventory (kind:id xcount)
//   give KIND ID [N]   the item cheat: N (1) of the item (kind, id) put into the inventory
//   flag N [on|off]    a story flag (hex) set or cleared: debugging, it skips the event that sets it
//   wait N             nothing for N frames
//   control [N]        wait until Ryu is under control (N, 6000)
//   area AREA [N]      wait until the game is in AREA (N, 6000)
//   warp AREA[:n]      the warp cheat to AREA's n-th destination, made at the next moment under control
//   playto NAME [N]    as play (scenes, battles), until a battle with an enemy named NAME starts (N, 60000)
//   dbreath [N]        the dragon's D-Breath in a battle: R2 held (the special page), CIRCLE, the target, CIRCLE held
//                      N frames (1800): the last battle (Chetyre)
//   cheat NAME on|off  hp, ap, kills, dcounter or noise
//   save PATH          a save state at the next safe point
//   dumpcard DIR       memory card 1's files written under DIR (relative: under BOFDQ_BOT_STATES)
//   end                the run stops here
// BOFDQ_BOT_EXIT=1 ends the run 2 s after the script ends or stops; BOFDQ_BOT_STATES=<dir>: a relative `save` path is
// under it (tools/bot/route/: the story's legs).
// BOFDQ_BOT_TRACE=1 logs the walk each frame and a battle's state each second (BOFDQ_BOT_TRACE_BATTLE=1: every 5 frames).
// The comparison of a battle with PCSX2 (tools/pcsx2/pcsx2_seeded.py): BOFDQ_BOT_SEED=1 logs each change of a battle's
// phase or acting unit with every unit's HP ("battle N: ..."), pins the game's two random generators (the engine's
// rand, the game's Rnd at 0x2bb1d4) at every frame's start to splitmix64 of a digest of the battle's state (the phase,
// the unit acting, every unit's HP, the party's AP), and plays the party's turns by the battle's state alone (an attack
// within reach, a walk toward the nearest enemy on 8 directions, the turn's end), pressing from BOFDQ_BOT_JITTER frames
// after each change (0; the comparisons use 60); BOFDQ_BOT_STAND=1: no walk. Each turn's decision is logged ("decide:
// ...": where the unit stands, the nearest enemy's squared distance, its AP), and a battle's outcome on the first frame
// back in the field ("rewards: ...": each member's level, EXP, HP and stats, the words the battle changed besides).
// BOFDQ_BOT_SPELLS=1 with it: once a turn, a Heal Kit (the Item page, R2) for a member under half its HP, and Nina's
// G-Flare (LV1 magic) with 30 AP or more, its Magic Circle set beside her with the stick ("decide: HP h/m, AP a, ...").
// BOFDQ_BOT_RNG=1 logs the draws per frame.
// Each step logs "[bofdq:bot]"; a step that times out logs why and the bot stops (the run goes on idle), unless it is
// written with a "?" (go?, exit?, ...): then the script goes on.
#pragma once

#include <cstddef>
#include <cstdint>
#include "bozo/port.h"

namespace bozo::host
{
    class FreeHost;
}

namespace bofdq::bot
{
    // Installs the bot as player 1's controller when BOFDQ_BOT is set; false otherwise.
    bool start(bozo::host::FreeHost &host);
    // BOFDQ_RAND_TRACE=1: rand() (0x201c50) overridden to log each call (before the host's setUp).
    void installTraces(bozo::port::Registry &registry);
    // Once a frame on the game thread (the frame boundary, pc where the frame stopped): the bot's decisions for the next
    // frame.
    void frame(uint8_t *ram, uint64_t frameNumber, uint32_t pc = 0);
    // The player's control: Pl_map_check was called this frame (runtime/bofdq_cheats.cpp tells it).
    void noteControl();
    bool finished();
} // namespace bofdq::bot
