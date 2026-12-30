<img src="docs/branding/bofdq_banner.png" alt="Breath of Fire: Dragon Quarter, native PC port by The Bozos" width="100%">

<div align="center">

# Breath_Of_Fire_Dragon_Quarter_Recomp

**A native PC port of *Breath of Fire: Dragon Quarter* (NTSC-U, `SLUS-20499`), made by statically recompiling the game's PlayStation 2 code to C++. Windows and Linux.**<br>
Built on [BozoEngine](https://github.com/TheBozos/BozoEngine), The Bozos' own toolchain: the game's EE code recompiled to C++, every library and kernel call it makes answered by native code. No PS2 hardware model at any level: no GS, VU, VIF/GIF, DMA, IOP or SPU2.

![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Linux-1b8cff)
![Compiler](https://img.shields.io/badge/compiler-GCC%20%7C%20Clang-1b8cff)
![Based on](https://img.shields.io/badge/based%20on-BozoEngine-17a35b)
![Status](https://img.shields.io/badge/status-new%20game-e0a100)

</div>

> [!IMPORTANT]
> No game files are included: no ELF, IRX modules, archives, audio streams, or code generated from them.
> You need **your own copy** of the North American release, PS2 ID **`SLUS-20499`**. The port is built against that
> disc's executable:
>
> | File | SHA-1 |
> |---|---|
> | `SLUS_204.99` | `9f50a4f7919a6baf981a196f66c17b4bb4d2cae3` |

## For players (Windows and Linux)

Download **`Breath_Of_Fire_Dragon_Quarter_Recomp-<version>-bozo.zip`** from
[Releases](https://github.com/TheBozos/Breath_Of_Fire_Dragon_Quarter_Recomp/releases/latest), check its `.sha256`, and
extract it to a writable folder such as `D:\Games\Breath_Of_Fire_Dragon_Quarter_Recomp_Bozo` (not Program Files).
Open **Dragon Quarter Launcher.exe**, select your own USA disc image (`.iso` or `.bin`/`.cue`), click **Prepare the
game**, then **Play**. Preparation runs locally with the bundled offline tools (a compiler, CMake, Python, FFmpeg); no
developer software is needed, and it can be cancelled and resumed. The launcher is in English and French.

You need Windows 10 version 1903 or newer (or Windows 11), an AVX2/FMA CPU, OpenGL 3.3 and about **10 GB free**.
Only the unmodified `SLUS-20499` disc is supported (its executable is verified). The unsigned launcher may trigger
Windows SmartScreen. Game files and generated game code are never distributed.

The game's own **Options** (on the title screen, or START then Options in the camp menu) turn with **L1 / R1** to the
port's pages, drawn like the game's and driven by the pad: **Video** (display mode, widescreen up to three screens, frame rate, render
scale, anti-aliasing, sharp pixels for the HUD and menus), **Cheats** (infinite HP / AP, one-hit kills, the D-Counter frozen or reset, no noise), **Warp** (any area
by the game's name), **Items** and **Quit Game**. With a European disc too, **Maintenance**, **Official translations** adds its French, German, Spanish and Italian text. On the keyboard: F5 / F7 save and load a save state, F11 full screen,
F12 a screenshot, ` (held) fast forward, F2 the controls' bindings. The memory cards, settings and save states are kept
in `%APPDATA%\Breath_Of_Fire_Dragon_Quarter_Recomp` and survive launcher updates. See [CHANGELOG.md](CHANGELOG.md)
for what each release changes.

**Languages.** The game's text comes in English, French, German, Spanish and Italian: Options, **Video**, **Language**.
Players' translations work too:

- **Brazilian Portuguese**, the whole game with its pictures and the ending's subtitles, by
  [DHverso](https://github.com/dhverso): [breath-of-fire-5-ps2-ptbr](https://github.com/dhverso/breath-of-fire-5-ps2-ptbr)
  (the `BOF5_PTBR_Recomp_PC` download, for 0.2.10 or newer; its page, in Portuguese, has the installation steps).

To make one, see [docs/TRANSLATIONS.md](docs/TRANSLATIONS.md).

**RecompLauncher.** Releases carry a [`recomplauncher.json`](recomplauncher.json), so
[RecompLauncher](https://recomplauncher.com) can install the port, check your disc, prepare the game with the same
build, show the video settings on the game's page and back up the memory cards. A game set up there keeps its saves,
settings and logs in its own `recompdata` folder: copy `mc0` across to bring saves from Dragon Quarter Launcher.

**Linux.** Download `Breath_Of_Fire_Dragon_Quarter_Recomp-<version>-linux.tar.gz` and check it (`sha256sum`). It
holds the same launcher (`dragon-quarter-launcher`), our code, the SDL3 and Dear ImGui sources and the same minimal
FFmpeg as the Windows download, but no compiler: the game is built with your system's. Install GCC, CMake, Ninja,
pkg-config, Python 3 and the X11 or Wayland, OpenGL and audio development files; on Debian or Ubuntu:

```bash
sudo apt install build-essential cmake ninja-build pkg-config python3 libx11-dev libxext-dev libxrandr-dev \
  libxcursor-dev libxi-dev libxss-dev libxtst-dev libxfixes-dev libxkbcommon-dev libwayland-dev libdecor-0-dev \
  libegl-dev libgl-dev libpipewire-0.3-dev libpulse-dev libasound2-dev libudev-dev
```

On Fedora, Arch or openSUSE, **Prepare the game** names the packages when one is missing. Then `tar xzf` it anywhere with
about 10 GB free, run `Breath_Of_Fire_Dragon_Quarter_Recomp_Bozo/dragon-quarter-launcher`, select your disc
image, **Prepare the game** and **Play**. Saves and settings are in `~/.local/share/bofdq-recomp`; the Update button
installs the next Linux release.

**Steam Deck, or Linux without installing packages.** Download
`Breath_Of_Fire_Dragon_Quarter_Recomp-<version>-x86_64.AppImage` instead: the same Linux version with the compiler and
everything else the build needs inside. Put it in a folder with about 10 GB free (on a Steam Deck, in Desktop Mode),
make it executable (`chmod +x`, or its Properties) and open it: it unpacks
`Breath_Of_Fire_Dragon_Quarter_Recomp_Bozo/` beside itself, once, and starts the launcher. For Gaming Mode, add the
AppImage to Steam as a non-Steam game with `--play` as its launch options. It has not been tried on a real Steam Deck
yet.

## Screenshots

| The Capcom logo | The main menu |
|---|---|
| <img src="docs/screenshots/capcom_logo.png" width="420"> | <img src="docs/screenshots/main_menu.png" width="420"> |

| New Game: code name registration | The opening |
|---|---|
| <img src="docs/screenshots/name_entry.png" width="420"> | <img src="docs/screenshots/opening_text.png" width="420"> |

| The opening scene in 3D (VU1 programs translated to C++) |
|---|
| <img src="docs/screenshots/opening_3d.png" width="420"> |

| Ranger HQ: Ryu under control | X030, reached with the warp cheat |
|---|---|
| <img src="docs/screenshots/ranger_hq.png" width="420"> | <img src="docs/screenshots/x030.png" width="420"> |

| The first battle (Old Waste Shaft 6F) |
|---|
| <img src="docs/screenshots/first_battle.png" width="420"> |

| The story bot out of the locker rooms (Ranger HQ, T008) | Captain Zeno's briefing |
|---|---|
| <img src="docs/screenshots/ranger_hq_t008.png" width="420"> | <img src="docs/screenshots/zeno_briefing.png" width="420"> |

| The lift port: Bosch joins | The tracks to the freight tunnel (X010), Bosch leading |
|---|---|
| <img src="docs/screenshots/bosch_joins.png" width="420"> | <img src="docs/screenshots/x010_tracks.png" width="420"> |

| A freight tunnel battle, played by the bot (Bosch's Thrust) | Lift to BioCorp 2 (X036) |
|---|---|
| <img src="docs/screenshots/tunnel_battle.png" width="420"> | <img src="docs/screenshots/x036_lift.png" width="420"> |

| A catwalk battle in X010, ended turn by turn by the bot | Down to −1019 m (X085) |
|---|---|
| <img src="docs/screenshots/catwalk_battle.png" width="420"> | <img src="docs/screenshots/x085_lift.png" width="420"> |

| BioCorp's Genic Processor (T002) | Bosch at the Genic Processor |
|---|---|
| <img src="docs/screenshots/genic_processor.png" width="420"> | <img src="docs/screenshots/genic_processor_bosch.png" width="420"> |

| The lift train's wreck: Ryu alone (T005) | The Cyclops, the first boss (beaten by the bot) |
|---|---|
| <img src="docs/screenshots/train_wreck.png" width="420"> | <img src="docs/screenshots/cyclops.png" width="420"> |

| Nina joins: her Magic Circle tutorial | Lin joins |
|---|---|
| <img src="docs/screenshots/nina_joins.png" width="420"> | <img src="docs/screenshots/lin_joins.png" width="420"> |

| The station: Bosch's betrayal | Ryu awakens as the dragon |
|---|---|
| <img src="docs/screenshots/bosch_stabs_ryu.png" width="420"> | <img src="docs/screenshots/dragon_awakening.png" width="420"> |

| The dragon's battle against Bosch's grunts | "You're no normal ranger!" |
|---|---|
| <img src="docs/screenshots/dragon_battle.png" width="420"> | <img src="docs/screenshots/no_normal_ranger.png" width="420"> |

| On toward LowSector: a Stinger (X00F) | The lift to LowSector, past X02D's Danger Room |
|---|---|
| <img src="docs/screenshots/stinger_battle.png" width="420"> | <img src="docs/screenshots/lift_lowsector.png" width="420"> |

| The Regents' meeting, on the way up | LowSector (T001) |
|---|---|
| <img src="docs/screenshots/regents_orders.png" width="420"> | <img src="docs/screenshots/lowsector_arrival.png" width="420"> |

| The gas trap: three Ranger lieutenants and their cylinder | Fought in the gas, by the bot |
|---|---|
| <img src="docs/screenshots/gas_trap_rangers.png" width="420"> | <img src="docs/screenshots/gas_trap_battle.png" width="420"> |

| Nina purifies the gas | BioCorp Labs, through the ID door |
|---|---|
| <img src="docs/screenshots/nina_purifies.png" width="420"> | <img src="docs/screenshots/biocorp_labs.png" width="420"> |

| BioCorp Labs: Patrollers and their Bouncers | The cold levels: a Howling in an icy Danger Room |
|---|---|
| <img src="docs/screenshots/labs_patrollers.png" width="420"> | <img src="docs/screenshots/howling_battle.png" width="420"> |

| Storage: the Rangers' ambush | Asimov |
|---|---|
| <img src="docs/screenshots/storage_ambush.png" width="420"> | <img src="docs/screenshots/asimov.png" width="420"> |

| Zeno, after Asimov | IndustTwo: Tantra |
|---|---|
| <img src="docs/screenshots/zeno.png" width="420"> | <img src="docs/screenshots/tantra.png" width="420"> |

| Tantra's ID card | On toward MidSector: a battle in X03B (-840 m) |
|---|---|
| <img src="docs/screenshots/tantra_card.png" width="420"> | <img src="docs/screenshots/dark_ranger.png" width="420"> |

| MidSector Mall (T00C) | The Old Trade Sector: a zombie's battle |
|---|---|
| <img src="docs/screenshots/midsector_mall.png" width="420"> | <img src="docs/screenshots/old_trade_zombie.png" width="420"> |

| Trinity HQ: Lin | Nina in the treatment room |
|---|---|
| <img src="docs/screenshots/trinity_lin.png" width="420"> | <img src="docs/screenshots/trinity_nina.png" width="420"> |

| Mebeth | Nina's ward: protect her |
|---|---|
| <img src="docs/screenshots/mebeth.png" width="420"> | <img src="docs/screenshots/ward_notice.png" width="420"> |

| The ward's battle | "You ordered this, Mebeth!?" |
|---|---|
| <img src="docs/screenshots/ward_battle.png" width="420"> | <img src="docs/screenshots/lin_mebeth.png" width="420"> |

| The first key (M-Key) | Lifeline LowSector (-800 m) |
|---|---|
| <img src="docs/screenshots/m_key.png" width="420"> | <img src="docs/screenshots/lifeline.png" width="420"> |

| Rebuilt Bosch | Bosch, after the battle |
|---|---|
| <img src="docs/screenshots/rebuilt_bosch.png" width="420"> | <img src="docs/screenshots/bosch_after.png" width="420"> |

| Power One (-660 m) | Deamoned, on its roof |
|---|---|
| <img src="docs/screenshots/power_one.png" width="420"> | <img src="docs/screenshots/deamoned.png" width="420"> |

| The battle with Deamoned | The second key (D-Key) |
|---|---|
| <img src="docs/screenshots/deamoned_battle.png" width="420"> | <img src="docs/screenshots/d_key.png" width="420"> |

| Centre (-500 m), by Power One's teleporter | The battle with Cupid |
|---|---|
| <img src="docs/screenshots/centre.png" width="420"> | <img src="docs/screenshots/cupid_battle.png" width="420"> |

| Cupid, beaten: the third key (C-Key) | Yezuit's battle, by the pool table (-400 m) |
|---|---|
| <img src="docs/screenshots/cupid.png" width="420"> | <img src="docs/screenshots/yezuit_battle.png" width="420"> |

| The fourth key (J-Key): "A key the regent was carrying.." | The Geovator: "Press the switch to activate it?" |
|---|---|
| <img src="docs/screenshots/j_key.png" width="420"> | <img src="docs/screenshots/geovator_switch.png" width="420"> |

| Elyon | The battle with Elyon: "World 1 Asiya Yuga" |
|---|---|
| <img src="docs/screenshots/elyon.png" width="420"> | <img src="docs/screenshots/elyon_battle.png" width="420"> |

| Bosch, at the last door | Bosch, bonded with a dragon |
|---|---|
| <img src="docs/screenshots/bosch_final.png" width="420"> | <img src="docs/screenshots/hybrid_bosch.png" width="420"> |

| The last battle: Chetyre | D-Breath, held while the D-Counter climbs |
|---|---|
| <img src="docs/screenshots/chetyre.png" width="420"> | <img src="docs/screenshots/d_breath.png" width="420"> |

| The beam clash | The ending |
|---|---|
| <img src="docs/screenshots/d_breath_clash.png" width="420"> | <img src="docs/screenshots/ending.png" width="420"> |

| The fairy door (optional): "Open door" | The fairy behind it |
|---|---|
| <img src="docs/screenshots/fairy_door.png" width="420"> | <img src="docs/screenshots/fairy.png" width="420"> |

| The Fairy Colony | Its rooms |
|---|---|
| <img src="docs/screenshots/fairy_colony.png" width="420"> | <img src="docs/screenshots/fairy_colony_rooms.png" width="420"> |

| "CONGRATULATIONS! THANK YOU FOR YOUR PLAYING": the game finished by the bot |
|---|
| <img src="docs/screenshots/congratulations.png" width="420"> |

All from the native window (`bofdq --hidden --capture-frame`): recompiled code, native drawing, no emulation. Re-taken
with the GS byte arithmetic (2026-12-06); on BozoEngine 0.7.32 the title, the first battle (a Kermit's, by the warp and the bot's
`clear`, no cheats) and the zombies' battle (the PCSX2 comparison's quick save, below).

## Compared with PCSX2

The opening on the same input in PCSX2 and in the port (`tools/pcsx2/`): the boot's movie, the name entry, the
scenes in Ranger HQ, Ryu's first control. Each of PCSX2's 497 pictures paired with the port's closest (a picture every
15 frames): a median difference of 1.7 / 255 (3.3 before the port's GS byte arithmetic, below), 400 pairs under 3, their
mean colour within 0.35 per channel, the port only sharper (960 x 720 against PCSX2's 1x). The title screen used to be
2 levels darker than in PCSX2 (its hardware and software renderers alike): the logo's alpha above 0x80 and the
copyright's font filtered at the port's size; BozoEngine 0.7.32 fixes both (the title's pairs 2.2 to 0.7,
`docs/RECOMP_NOTES.md`).

| PCSX2 / the port, side by side |
|---|
| <img src="docs/screenshots/pcsx2_vs_port.png" width="640"> |

Later in the story, MidSector Mall (chapter 25), from a quick save the port made and PCSX2 loaded from its memory card:
the load, a walk, the camp menu: a median 2.3 / 255 over 221 pairs (3.1 before the GS arithmetic), the HUD's slow pulse
and the minimap's flashes included.

| PCSX2 / the port: MidSector Mall |
|---|
| <img src="docs/screenshots/pcsx2_vs_port_midsector.png" width="640"> |

A battle, from a quick save in the Old Trade Sector beside a zombie hound, on the same inputs and no cheats: the same
battle plays out (Worm-Men, their extra turn, Nina's magic list), its 470 pictures matching to a median 2.1 / 255 (7.0
before the move range, shadow and colour fixes below).

| PCSX2 / the port: a battle in the Old Trade Sector |
|---|
| <img src="docs/screenshots/pcsx2_vs_port_battle.png" width="640"> |

The ending: from a quick save at the Geovator after Elyon, PCSX2 played by a bot reading its memory through PINE
(the port's own bot and cheats, `tools/pcsx2/pcsx2_bot.py`) through Bosch, Bosch bonded with a dragon and Chetyre
(D-Breath), to the ending, the credits and "CONGRATULATIONS!". The ending's scenes and credits match to a median 6.1 /
255 over 278 pairs (many at 0.3 - 2.3), the closing screen to 0.8 (2026-12-03; the port's half re-taken since).

| PCSX2 / the port: the ending |
|---|
| <img src="docs/screenshots/pcsx2_vs_port_ending.png" width="640"> |

Route legs replayed frame by frame in both (`pcsx2_seeded.py --replay --lockstep --game-pad`, pictures of the same
frames with `--shots`): LowSector and X010's two battles end in the same game state, every battle change identical.
Their pictures led to four fixes, each checked against PCSX2's picture of the same frame: the battles' move range
(faint, hidden where the floor is in front), the characters' shadows (round, under the feet), the minimap's tiles in
their box, and the battles' entry (the field zoomed, blurred and faded to red). For that entry, PCSX2's software
renderer was the reference: it computes in the GS's own bytes, while its hardware renderer fades to grey. The port now
computes colour in the GS's byte arithmetic too, truncated where the GS truncates. That brought every compared
picture of both legs as close to PCSX2 or closer.

## Status

| Milestone | |
|---|:---:|
| Disc layout, executable sections and IOP modules mapped | ✅ |
| Whole program recompiled by bozo-recomp: the resident code and the 302 overlay modules | ✅ |
| Library symbol map for the executable (the ELF kept its symbols) | ✅ |
| Port build (`bofdq-headless`, `bofdq`) linked against BozoEngine | ✅ |
| Boot, Capcom's sound driver, the Capcom logo, the opening movie | ✅ |
| Title screen and main menu (NEW GAME / CONTINUE / OPTIONS) | ✅ |
| New Game: code name registration screen | ✅ |
| The opening scene in 3D: rooms and characters (VU1 microprograms translated to C++) | ✅ |
| Shadows (render to texture), 60 fps in the opening | ✅ |
| Character outlines (destination alpha test, added to BozoEngine) | ✅ |
| Gameplay | ⏳ |
| Into gameplay: Ryu under control in Ranger HQ, the first areas (X000..X030) | ✅ |
| Battles (the first one in Old Waste Shaft 6F: moves, attacks, combos, enemy turns, the kill) | ✅ |
| Cheats (window Cheats tab): warp between and inside areas, infinite HP / AP, one-hit kills, D-Counter freeze, no noise, items | ✅ |
| In the game's own Options (title and camp menu, L1 / R1): Video settings, Cheats (and the D-Counter's reset), Warp (the game's area names), Items, Quit Game: no window needed | ✅ |
| The story, played by a scripted bot (pathfinding over the game's walls, doors, menus, battles): Ranger HQ, Zeno's briefing, the lift port, the freight tunnel, BioCorp's lifts and a Danger Room, BioCorp's Genic Processor, the lift train's fall, the Cyclops, Nina and Lin joining, EndSector, Bosch's betrayal and the dragon's awakening, a second Danger Room and the lift up to LowSector, the gas trap, BioCorp Labs, the cold levels, the Storage ambush, Asimov and Zeno, the Industrial Zone and Tantra, MidSector, the Old Trade Sector, Trinity HQ (Mebeth, Nina's ward, the first key), Lifeline and rebuilt Bosch, TopSector, Power One and Deamoned (the second key), Centre, Cupid and Yezuit (the four Regents' keys), the Cemetery's seal, the Geovator, Elyon, Bosch, Chetyre (D-Breath), the ending and the credits: the whole story, as 81 legs in `tools/bot/route/` | ✅ |
| Save states (engine sections + the port's audio, texture and VU1 state) | ✅ |
| Memory-card saves: the cards kept in the user folder (mc0, mc1), dated by the PC's clock; New Game's save and the camp menu's quick save written, then loaded by Continue in a new process (Ryu back where he saved, the save's picture on the LOAD screen) | ✅ |
| Linux: the Linux download builds from the disc with the system's compiler (Ubuntu 26.04 in WSL) and computes exactly what the Windows build does (a 6,000-frame boot, and route leg 08's 28,895 frames with three battles: the same RAM and save state, byte for byte); the window draws the same pictures (Mesa, llvmpipe); a desktop session with a real GPU and sound still to try | 🧪 |

## Building

You need your own disc image. On Windows, from an MSYS2 UCRT64 shell with GCC, CMake and Ninja:

```bash
git clone https://github.com/TheBozos/Breath_Of_Fire_Dragon_Quarter_Recomp.git
cd Breath_Of_Fire_Dragon_Quarter_Recomp
scripts/extract_iso.sh "/path/to/your/disc.iso"   # the disc's files into game/ (checks the executable's SHA-1)
scripts/build_runtime.sh                           # builds bofdq-headless and bofdq
scripts/run.sh --frames 600                        # the headless runner
```

The runners read the game's data through the disc image itself: by default
`Breath of Fire - Dragon Quarter (USA).iso` in the repository's root, else `-DBOFDQ_ISO=<image>` at the build or
`--iso <image>` at the run (they stop with an error when it is missing). A git worktree has none of the user-owned
files: point it at the main checkout's, `scripts/build_runtime.sh -DBOFDQ_GAME_DIR=<checkout>/game
-DBOFDQ_FFMPEG_ROOT=<checkout>/build/ffmpeg -DBOFDQ_ISO=<checkout>/<image>`.

The port builds on a [BozoEngine release](https://github.com/TheBozos/BozoEngine/releases), pinned by version and
SHA-256 in `cmake/bozo_engine.json` and fetched into `BozoEngine/` the first time (`cmake -P cmake/bozo_engine_fetch.cmake`
does it alone). To build on a BozoEngine checkout instead (engine work not released yet), set `BOZO_ENGINE_DIR` to it,
in the environment and as `scripts/build_runtime.sh -DBOZO_ENGINE_DIR=<tree>`.

On Linux, the same scripts in any shell (`scripts/build_ffmpeg.sh` builds the same FFmpeg as Windows', no assembly),
or `python3 tools/bofdq_build.py --disc <image> --out build/linux --game build/linux/game`, which checks the
prerequisites first and names the packages to install. Executables have no `.exe`; the user folder is
`~/.local/share/bofdq-recomp`.

See [docs/RECOMP_NOTES.md](docs/RECOMP_NOTES.md) for how the port is made and what each stage found.

## Credits

Made by The Bozos (boubou666, Arzaroth) on [BozoEngine](https://github.com/TheBozos/BozoEngine). *Breath of Fire: Dragon Quarter* belongs to its
publisher and developer; this project contains none of their files.

The AppImage follows SylphiaWindy's AppImage of VP2S_Recomp (MIT), through BozoEngine's `tools/appimage`.

## License

MIT, for the files in this repository (see [LICENSE](LICENSE)). The game is not included.
