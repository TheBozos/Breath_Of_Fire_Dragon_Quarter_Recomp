# Breath_Of_Fire_Dragon_Quarter_Recomp: notes

How the port of *Breath of Fire: Dragon Quarter* (NTSC-U, `SLUS-20499`) is made, stage by stage, and what each stage
found. Written as the work goes.

## The disc (SLUS-20499, version 1.00)

- Serial `SLUS-20499`, executable `SLUS_204.99` (3,556,988 bytes), SHA-1 `9f50a4f7919a6baf981a196f66c17b4bb4d2cae3`.
  `SYSTEM.CNF`: `BOOT2=cdrom0:\SLUS_204.99;1`, `VMODE=NTSC`.
- Everything else is under `IMAGE/`: `AREA/{E,T,X}` (the areas, `.EMI` archives), `BGM` (music banks), `EFFECT`,
  `MAGIC`, `MODULES` (IOP modules), `MOVIE` (`OPENING`, `TITLE`, `DEMO`, `ENDING00/01.PSS`), `OBJ`, `STREAM` (`.ADS`
  voice and music streams), `SYSTEM` (`TITLE.EMI`, `INIT.EMI`, `CAPLOGO.EMI`, `GAME00.EMI`, `COMMU00.EMI`, ...).
- The executable is a **CodeWarrior link that kept its symbol table** (`.mwcats`; 24,000 symbols, no DWARF): every
  function of the resident program is named with its size (4,097 functions). The `main` section (0x100000, 1.8 MB on
  disc, 12.4 MB with its BSS) holds the EE code from crt0 to `.vutext` at `0x26e700` (VU1 microcode: `Vif00_*`,
  `Vu1mp_obj*_tag`), then data; `_gp` = `0x2c1f70`.
- **Overlays**: 210 empty ELF sections name the code the game loads at run time, with their symbols (and relocation
  sections): `game00.bin` and `rtest00.bin` at `0x1000000`, `commu00.bin` and 84 `magic_*.bin` at `0x10c0000`, and the
  areas' 150 `xNNN.bin`, 40 `tNNN.bin` and 20 `eNNN.bin` at `0x1140000`. Their code is inside the disc's `.EMI`
  archives (a header of 16-byte entries after a count and a 0x800 data start, e.g. `GAME00.EMI` begins with
  `MATH_TBL`). The title and its menus run on the resident program: no overlay is needed to reach them.
- Same Capcom libraries as Onimusha: Warlords (721 function names shared): the task system (`Task_*`), the ordering
  table (`Ot_clear`, `Ot_draw`), `Moji_*` text, `Cd_*` reading, `Pad_*`, `Movie_play` (Sony's ezmpeg sample player),
  and the Capcom sound driver's EE client (`CpEEInit_RpcClient`, `CpCall_IOPSndDriver`).
- IOP modules (`IMAGE/MODULES`): Sony's `LIBSD`, `SDRDRV` (4.0.1), `MODHSYN`, `MODMIDI`, `MODMSIN`, Capcom's
  `SNDDRV.IRX` ("Capcom Sound Driver for PS2(CD/DVD) by T,Masuda", **ver227W**, Oct 19 2002; Onimusha's SNDDRVCD is
  1.75), plus `CDVDMAN`/`CDVDFSV`, `MCMAN`/`MCSERV`, `SIO2MAN`/`SIO2D`/`DBCMAN`/`DS2O`, the HDD and USB mouse modules and
  `IOPRP255.IMG`.

## Build

- `tools/bofdq_prepare.py` (CMake, at configure time) writes `build/bozo/bofdq_prep/bofdq.elf`: the SHA-1 checked, the
  `main` section described as its EE code only (`0x100000`..`0x26e700`), the empty overlay sections not executable and
  their program headers dropped.
- `tools/bofdq_overrides_list.py` lists the port's `registerFunction(0x...)` overrides and `case 0x...u: // native
  site` lines of `runtime/`; `bozo-externals` adds the library and kernel stubs from the ELF's symbols; `bozo-recomp`
  translates `bofdq.elf` into 32 files (`build/bozo/bofdq_gen/`).
- `tools/bofdq_bozo_audio.py` relocates and translates the six sound modules (BozoEngine `tools/native_irx`), as
  Onimusha_Recomp does.
- FFmpeg (movies): `scripts/build_ffmpeg.sh` builds the minimal static FFmpeg into `build/ffmpeg`.
- `scripts/build_runtime.sh` (cmake + ninja), `scripts/run.sh --frames N [--profile-io]`, both under the shared bench
  lock (`scripts/bench_run.sh [--alone] <minutes> "<why>" <command>`: builds take the bench alone).
- `tools/bofdq_disasm.py <SLUS_204.99> <name | 0xADDR> [bytes]`: R5900 disassembly with the ELF's symbols.

## Boot, step by step

Each was a stop of the headless runner.

1. `_sceCd_scmd_prechk` spins: `Cd_init` calls `sceCdTrayReq`, which BozoEngine's CD library does not answer (nor
   `sceCdStop` / `sceCdPause`, from `cd_move_stop` / `cd_move_pause`). Port overrides: the tray never moved (count 0),
   each accepted (1).
2. `sceVpu0Reset` (`dma_init`) writes VIF0's registers: an override that does nothing (VU0's programs are native).
   `Effect_init` clears `EXTWRITE` (`0x120000d0`) and the movie player's `vblankHandler` reads `CSR.FIELD`: native sites.
3. The frame: `main` `0x124820` loops `Ot_draw` (sends the last frame's list), `Pad_read`, `Moji_init`, `Ot_clear`,
   `Sound_move_init`, `Scheduler` (the tasks), `Sound_move`, `Cd_move`, `Ot_end` (closes the list: `Trans_set` layers,
   `Navi_trans`, `Fade_trans`, `Moji_finish`), then `vsync_wait` (`sceGsSyncV`). `Ot_draw` sends the list with
   `sceDmaSend` to **VIF1** (the channel table at `0x96da80`, entry 1); `gif_dma_reset` sends a GIF chain first.
   Natively (runtime/bofdq_gs.cpp): `sceDmaSend` reads the chain (VIF codes in the tags' upper words, `DIRECT` GIF
   packets, UNPACK and MPG stepped over), the GIF register writes become renderer draws, IMAGE transfers and
   `sceGsSetDefLoadImage` / `sceGsExecLoadImage` are kept as uploads (runtime/bofdq_tex.cpp, from Onimusha's
   oni_tex.cpp), and `sceGsSyncV` publishes the frame before the engine's frame end.
4. The sound driver: `Sound_init` starts `CpCreateEEComRecieveThread` (the EE service `0x77777779`), loads
   `SNDDRV.IRX` with the string `CpMakeSnddrvInitStr` builds and binds `0x77777777` / `0x77777778`
   (`CpEEInit_RpcClient`). The modules are compiled from the disc (tools/bofdq_bozo_audio.py) and run by BozoEngine's
   IRX host; runtime/bofdq_audio.cpp answers `0x77777779` natively as `_CpDivideEECom` does: command 1 replies with the
   EE memory the request's word 2 points to; 2, 3 and 4 keep that word in `gEEStat` (`CpGetEEIOPStatus` =
   `0xd65380`, at +0x30, +0x20, +0x40).
