# Changelog

All notable changes for players. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions follow [Semantic Versioning](https://semver.org/).

## [Unreleased]

## [0.2.13] - 2027-01-01

### Changed
- **Much faster on modest PCs and handhelds.** The game now draws on two processor cores instead of one and does far less work for each frame: the opening's town, one of its heaviest places, takes about a third of the time it did. The picture is the same. This comes from a Steam Deck player's report; we have no Deck to test on, so please tell us how it runs.

### Fixed
- **Stuttering music when the game slows down.** When frames come late, the music now keeps its pace, with far fewer gaps.

## [0.2.12] - 2026-12-30

### Fixed
- **RecompLauncher and the AppImage.** RecompLauncher found no game in the AppImage and could not set it up: it now can, with the AppImage's own compiler, so nothing has to be installed on a Steam Deck.

## [0.2.11] - 2026-12-30

### Added
- **An AppImage for the Steam Deck** and other Linux systems, `Breath_Of_Fire_Dragon_Quarter_Recomp-<version>-x86_64.AppImage`: the Linux version with the compiler and everything else the build needs inside, so nothing has to be installed. It unpacks beside itself once, then opens the launcher; with `--play` it starts the game, for Steam's Gaming Mode (issue 12). After SylphiaWindy's AppImage of VP2S.

### Changed
- On SteamOS, the Linux download now points to the AppImage when the build's packages are missing.

## [0.2.10] - 2026-12-27

### Added
- **Enemies' names in the translations.** A translation can now name the enemies, and the French, Italian, Spanish and German ones do: in the battle's notices, the enemy panel and the enemies' count. A translation without names works as before (issue 16, [docs/TRANSLATIONS.md](docs/TRANSLATIONS.md)).
- **More from a European disc.** The launcher's **Official translations** now also brings the enemies' names and the ending movies' subtitles in French, German, Spanish and Italian. If you have already imported them, import them again to get these.

### Fixed
- **The endings' subtitles.** The two ending movies played without their subtitles: they are now shown (issue 15).

## [0.2.9] - 2026-12-22

### Added
- **Ultrawide.** Widescreen now goes past 16:9: 21:9, 32:9 and 48:9 (three screens), in the game's Options (L1/R1 to **Video**), the settings window (F2) and the launcher. On a 3440x1440 screen, 21:9 fills it exactly. The 3D sees more to the sides, and the menus and the HUD keep their shape at the screen's edges (issue 14).
- **HUD Position.** On an ultrawide screen the HUD and the menus can stay within a 16:9 area in the middle instead of going to the edges.

### Fixed
- **The interface in widescreen.** Speech balloons stay by the one who speaks instead of drifting to the screen's edge, in battle and in the camp menu the party's bars are at the left and the D-Counter at the right instead of bunched in the middle, enemies' HP bars and damage numbers stay on their mark, and the menus' Information line no longer moves with its text's length.
- **The map of the areas in widescreen.** The sectors' outlines no longer part from their rooms, and the map shows what the wider screen has room for.

## [0.2.8] - 2026-12-14

### Added
- **A settings window made for a controller.** The settings window (F2) can be driven with a controller, and its Controls tab is split by device.
- **VSync.** A VSync setting in the settings window's Video tab, kept in `video.ini`. It is on by default, except in a Wayland session on Linux.
- **Switch controllers.** A Switch Pro controller or a pair of Joy-Cons is recognised, and the Controls tab names its buttons as Nintendo prints them.

## [0.2.7] - 2026-12-11

### Changed
- **Smoother quick moves.** Tapping the stick or turning back quickly made Ryu flash into a full stride for a few frames and snap back, as it does on the PS2. The game fades one motion into the next, but a change made before the last one had faded in started from the previous motion's full pose instead of what was on screen. It now starts from what was on screen. Everyone in the game moves this way: Ryu, the party, people and enemies (issue 13).

## [0.2.6] - 2026-12-10

### Fixed
- **Quick load of an empty slot.** Loading a save state from a slot with nothing in it (F7) closed the game: it now says the slot is empty, and the game goes on (issue 8).
- **Specks on Ryu's glove.** The back of his left glove flickered with dark specks at some distances from the camera; Ryu's barcode tattoos in the first cutscene and an officer's hair clip at Zeno's briefing had the same dotted flicker. They are now steady (issue 8).
- **A crash when closing the game.** Closing the window could end in a crash, now and then, as the last frames were still being drawn: they now finish first.
- **Rumble that never stopped.** With Vibration on and a controller that rumbles, it started at a battle's first hit and went on until the game was closed: each pulse now stops as the game asks.

## [0.2.5] - 2026-12-09

### Fixed
- **Names in battle under a translation.** The battle's lists (Ryu's skills, Nina's magic, the items) and the names the game builds the same way showed English under every translation: they now show the translation's (issue 9).
- **Building on a Steam Deck.** On SteamOS the build asked for an Arch command that cannot work there (SteamOS's packages come without their development files): it now gives the steps for a distrobox container instead (issue 12).
- **The story's captions in the official translations.** The opening's narration, "I'll choose you!" and Chetyre's last words are pictures of text, and stayed English: the official translations now bring them in their language (issue 9). To get them, read the European disc again: the launcher's **Maintenance** tab, **Official translations**. The endings' subtitles and the enemies' names are still English.

## [0.2.4] - 2026-12-09

### Added
- **No Noise.** A cheat that leaves out the grainy noise the game lays over its areas (issue 10): in the game's Options, L1/R1 to **Cheats**, or the window's Cheats tab. It goes at once and comes back at the next area once turned off. Like the other cheats, it is not kept for the next start.

### Fixed
- **The map's IN.** The entrance's IN on the map and the minimap was thin and broken: its strokes now show whole, as on the console (issue 7).

## [0.2.3] - 2026-12-09

### Added
- **Official translations from a European disc.** With a copy of the European release (SLES-51496), the launcher's **Maintenance** tab, **Official translations**, adds Capcom's own French, German, Spanish and Italian text: they replace the port's translations, from the next start, in every menu and every scene. It works before or after the game is prepared, with nothing rebuilt. Without that disc, the port's own translations stay.
- **Accented letters.** The translations show é, à, ç, ñ, ä, ß, ¿, ¡ and the other accented letters, which used to be shown as plain ones (e, a, c, ae...). The game's font had them all along: the American release never used them.

## [0.2.2] - 2026-12-09

### Added
- **Sharp Pixels** (Options, **Video**, then **Apply**; issue 7). The HUD, the menus and their numbers were magnified unevenly at most window sizes: 960x720 stretches the console's picture 1.875 times across and 3.2 times down, so some of their pixels came out wider than others. With Sharp Pixels on, every pixel is the same size and its edges are blended over one screen pixel. It is off by default. Where two shapes of the same outline sit on each other (the HP and AP bars over their gauges), a faint dark line shows along their edges.

### Changed
- **BozoEngine 0.7.51** (from 0.7.32). Overlapping shapes drawn with the game's blends now blend one over the other, as on the console: the D-Counter's cube glows a little less.

### Fixed
- **Flickering models and shadows.** The characters' feet and shadows flickered every frame, and specks came and went on their bodies (a collar, an arm against the chest), even standing still. In some areas the whole picture and the minimap shook by half a line. The game moved some of its drawing half a line on every other frame for a TV's interlace, and the port gave its depth less precision than its 16-bit Z buffer has. Both are fixed.
- **Lines through the HUD's numbers.** A dotted line ran down the HP and AP numbers (between the 7 and the 1 of 171) and other digits: each digit took one column from the next character of the font. The digits now show only their own pixels, as on the console.
- **Camp menu words out of their panel.** In French, German and Spanish some of the Command list's words were too long for it (Compétence, Gegenstand, Ausrüsten, Habilidad): they ran out of the panel and their last letters were drawn twice. They are shortened now (Compét., Inventar, Anlegen, Habilid.).

## [0.2.1] - 2026-12-07

### Fixed
- **Questions in the translations.** In French, Italian, Spanish and German, a question's answers were not shown (the briefing's "Questions?", the shops, "Pick it up?", the ant colony), so the story could not go on. The answers are shown and translated now.

## [0.2.0] - 2026-12-07

### Added
- **French, Italian, Spanish and German.** The whole game's text (dialogue, menus, items, skills, battles), chosen in the Options: **Video**, **Language**, then **Apply**. The choice is kept for the next start. Accented letters show without their accents until the game's font has them (German writes ä ö ü as ae oe ue), and words the game draws as pictures (the title's menu, the battle panels) stay in English.

## [0.1.1] - 2026-12-07

### Fixed
- **Widescreen in the field and in battles.** With Video's widescreen on, only some cutscenes were shown 16:9: every frame that draws shadows (the field, the battles) stayed 4:3. They are now 16:9, the HUD at the screen's edges; the movies stay 4:3.

## [0.1.0] - 2026-12-07

The first release: *Breath of Fire: Dragon Quarter* (USA, SLUS-20499) as a native Windows and Linux program, built on your PC from your own disc by Dragon Quarter Launcher.

### Added
- **Dragon Quarter Launcher**: pick your disc image (checked against the USA dump), **Prepare the game** builds it once on your PC (the code, a C++ compiler and the tools come in the download's `kit\`; nothing of the game is in it), then **Play**. The launcher's Update button installs later releases. RecompLauncher can install and run it too (`recomplauncher.json`).
- **A Linux download**, `Breath_Of_Fire_Dragon_Quarter_Recomp-<version>-linux.tar.gz`: the same launcher for Linux (`dragon-quarter-launcher`), the code, the SDL3 and Dear ImGui sources and the same minimal FFmpeg as the Windows kit's, built for Linux. It builds the game with your system's compiler and Python; **Prepare the game** names the packages to install for your distribution when one is missing. Saves and settings are in `~/.local/share/bofdq-recomp`.
- The whole game, from the Capcom logo to the credits: the opening movie, the title and main menu, the field in 3D (the VU1 programs translated to C++, shadows, outlines), battles, the camp menu, the D-Counter, the story to the ending.
- **In the game's own Options** (on the title screen, or START then Options in the camp menu; L1 / R1 change the page):
  - **Video**: display mode, widescreen (the 3D widened to 16:9; the menus and the HUD stay 4:3), frame rate, render scale, anti-aliasing.
  - **Cheats**: infinite HP, infinite AP, one-hit kills, the D-Counter frozen, and a D-Counter reset.
  - **Warp**: any area by the game's own name, and the door to arrive by.
  - **Items**: any item, in the count you choose.
  - **Quit Game**.
- The memory cards kept in `%APPDATA%\Breath_Of_Fire_Dragon_Quarter_Recomp` (mc0, mc1), so a save outlives the session; saves are dated by your PC's clock.
- Save states (F5 / F7), full screen (F11, Alt+Enter), screenshots (F12), fast forward (` held), the controls' bindings (F2).

### Known limits
- The whole story was played through by a scripted test player (with pathfinding, and the battles fought turn by turn); a full human playthrough with a controller is still to come.
- Linux was checked in WSL (Ubuntu 26.04): the launcher's release, preparing the game from the disc, and headless runs byte-identical to Windows (a 6,000-frame boot, a story leg with three battles), the same pictures in a window (Mesa); a desktop session with a real GPU, Wayland and sound is still to try.
- Battles were compared against PCSX2 (the same seed gives the same turns, hits and damage), but not every area was.
