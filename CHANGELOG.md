# Changelog

All notable changes for players. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions follow [Semantic Versioning](https://semver.org/).

## [Unreleased]

## [0.1.0] - 2026-12-06

The first release: *Breath of Fire: Dragon Quarter* (USA, SLUS-20499) as a native Windows program, built on your PC from your own disc by Dragon Quarter Launcher.

### Added
- **Dragon Quarter Launcher**: pick your disc image (checked against the USA dump), **Prepare the game** builds it once on your PC (the code, a C++ compiler and the tools come in the download's `kit\`; nothing of the game is in it), then **Play**. The launcher's Update button installs later releases. RecompLauncher can install and run it too (`recomplauncher.json`).
- The whole game, from the Capcom logo to the credits: the opening movie, the title and main menu, the field in 3D (the VU1 programs translated to C++, shadows, outlines), battles, the camp menu, the D-Counter, the story to the ending.
- **In the game's own Options** (on the title screen, or START then Options in the camp menu; L1 / R1 change the page):
  - **Video**: display mode, widescreen (the 3D widened to 16:9; the menus and the HUD stay 4:3), frame rate, render scale, anti-aliasing.
  - **Cheats**: infinite HP, infinite AP, one-hit kills, the D-Counter frozen, and a D-Counter reset.
  - **Warp**: any area by the game's own name, and the door to arrive by.
  - **Items**: any item, in the count you choose.
  - **Quit Game**.
- The memory cards kept in `%APPDATA%\Breath_Of_Fire_Dragon_Quarter_Recomp` (mc0, mc1), so a save outlives the session.
- Save states (F5 / F7), full screen (F11, Alt+Enter), screenshots (F12), fast forward (` held), the controls' bindings (F2).

### Known limits
- The whole story was played through by a scripted test player (with pathfinding, and the battles fought turn by turn); a full human playthrough with a controller is still to come.
- Windows only for now: the Linux download is built by the release workflow but the port has not been run on Linux yet.
- Battles were compared against PCSX2 (the same seed gives the same turns, hits and damage), but not every area was.
