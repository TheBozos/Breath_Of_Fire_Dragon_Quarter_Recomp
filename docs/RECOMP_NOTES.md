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
  archives: a count, the data's start (0x800), an 8-byte name (`GAME00.EMI`: `MATH_TBL`), then 16-byte entries (size,
  2 KB sectors, type, load address), the data following one another, sector-aligned. A code entry is a CodeWarrior
  **MWo3 module** (Onimusha's format: a 0x40-byte header with its load address, text, data and BSS sizes and its
  name, the code from +0x80), linked at its slot and loaded there with its header. The title, its menus and the name
  entry run on the resident program; `Scenario` then jumps into `game00.bin` (`0x1067e00`, `sce01`).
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
- **Overlays**: the same script finds every MWo3 module in the disc's EMI archives (302 distinct: `game00`, `rtest00`,
  `commu00`, 89 magic, 210 areas) and wraps each into its own ELF (`tools/wrap_elf.py`, Onimusha_Recomp's) with its ELF
  section's FUNC symbols (all kept: every one ends in a return or a jump in the disc's bytes). Each is recompiled under
  its own prefix (`game00` in 8 files), and `tools/bofdq_modules_gen.py` writes `bofdq::registerModules`: the runtime
  calls a module's code only while its 64-byte header is at its load address (`FunctionTable::addModule`), so the
  modules sharing a slot (0x1000000, 0x10c0000, 0x1140000) are told apart by what the game loaded there.
- `tools/bofdq_overrides_list.py` lists the port's `registerFunction(0x...)` overrides and `case 0x...u: // native
  site` lines of `runtime/`; `bozo-externals` adds the library and kernel stubs from the ELF's symbols; `bozo-recomp`
  translates `bofdq.elf` into 32 files (`build/bozo/bofdq_gen/`).
- `tools/bofdq_bozo_audio.py` relocates and translates the six sound modules (BozoEngine `tools/native_irx`), as
  Onimusha_Recomp does.
- FFmpeg (movies): `scripts/build_ffmpeg.sh` builds the minimal static FFmpeg into `build/ffmpeg`.
- `scripts/build_runtime.sh` (cmake + ninja), `scripts/run.sh --frames N [--profile-io]`, both under the shared bench
  lock (`scripts/bench_run.sh [--alone] <minutes> "<why>" <command>`: builds take the bench alone).
- `tools/bofdq_disasm.py <SLUS_204.99> <name | 0xADDR> [bytes]`: R5900 disassembly with the ELF's symbols.
- The disc image (`BOFDQ_ISO`, `--iso`): everything past the executable is read through it (the CD library). The
  runners stop at once without it: before, they started and ran on, every disc read left waiting (a battle's first
  action never ended, phase 7 forever: seen in a git worktree, whose root has no image). A worktree builds with
  `-DBOFDQ_GAME_DIR`, `-DBOFDQ_FFMPEG_ROOT` and `-DBOFDQ_ISO` pointing at the main checkout's.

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
5. Every engine frame end: the `sceGsSyncV` override publishes the frame and calls `port::frameEnd` (BozoEngine's own
   `sceGsSyncV` answers the field's parity but ends no frame).
6. Frame ~300, the boot movies (`Demo_task` → `Movie_play(0x10b, 1)`, then `0x107`): runtime/bofdq_movie.cpp (below).
7. Skipping a movie: `movie_term` repeats `TerminateThread` / `DeleteThread` until `DeleteThread` returns the thread's
   id (BozoEngine returns 0: a native site counts 0 as the id, as Onimusha's `termAll`), and clears `D_CTRL.RELE`
   itself (native sites).
   `movie_thread` itself ends every movie with `ExitDeleteThread` (`0x20b57c`). BozoEngine's kernel erased the calling
   thread at once, its frames with it, while `Dispatcher::runFrame` still wrote to the frame it had run (`f.status`,
   `f.ran`): a write to freed memory, which crashed only when the heap had given that page back. Seen in about 1 boot in
   70 (2 of 6 at first), right after "decode thread: aborted" as START skipped the first boot movie. The crash trace
   (headless: a crash's stack on stderr, `bofdq_main.cpp`) pointed at `runFrame`'s `f.ran = true` (`Frame` + 0xa84).
   The port first overrode `ExitDeleteThread` (`0x10c260`): the thread ended as `ExitThread` ends it (dormant, its
   frames kept) and was deleted at the frame's end, from the host's frame callback (180 boots under the same load: no
   crash). The fix is now BozoEngine's (TheBozos/BozoEngine#231, released in 0.7.23): the kernel keeps the threads and
   frames a call took away until the dispatcher's next dispatch (`Kernel::releaseRetired`), and the port's override is
   gone.
8. **Main menu** (frame ~1250 with START at 400, 600 and 1000): the title, "PRESS START BUTTON", then NEW GAME /
   CONTINUE / OPTIONS.
9. **New Game** (CROSS on NEW GAME): the code name registration screen (Ryu's ID card, the keyboard) on the resident
   program, no overlay yet. Its drawing needed the texture store, the CLUT grid, REGION_REPEAT and AFAIL (below).
10. **Into the game**: after the name, `Scenario` jumps into `game00.bin` (`0x1067e00`): the overlay modules (Build).
    The opening scene then starts the sound driver's streams: SNDDRV.IRX reads the disc itself through cdvdman
    (`sceCdRead`, its stream), which BozoEngine's native disc backend answers (`useNativeDiscFiles`), and imports
    sysclib's strstr, wmemcopy and wmemset, added to BozoEngine (TheBozos/BozoEngine#173, released in 0.7.1). The opening text ("This is a tiny tale of time") and the first dialogue box draw.
11. **The 3D** (below, VU1): the opening scene's room and characters.

## VU1 (tools/bofdq_vu1_gen.py, runtime/bofdq_vu1.cpp)

The 3D is VU1's: `Ot_draw`'s list carries, between its 2D packets, VIF codes that upload a microprogram (MPG), write
vertices, matrices and GIF tags into VU1's data memory (UNPACK) and start the program on them (MSCAL / MSCNT; about 1,400
a frame in the opening), the program building GIF packets and sending them (XGKICK).
- The programs are translated to C++ at build time (`tools/bofdq_vu1_gen.py`, Onimusha_Recomp's `oni_vu1_gen.py` and its
  pair model `tools/bofdq_vu0_pairs.py`): the 29 MPG uploads of `.vutext` are 27 programs (`Vu1_scr00` is three MPGs:
  670 pairs), each entered at 0, after every E bit and at every `_$` label the ELF names inside it. Added for BoF: MTIR,
  the EFU (ELENG, ERLENG, ... with P's latency, MFP, WAITP), a program whose padding runs past its last E bit.
- `runtime/bofdq_vu1.cpp` follows VIF1's commands natively: UNPACK in every format (USN, MASK, MODE, CYCLE's skipping
  and filling writes: the game fills its models' constant colour with CL 0, WL 48, every field masked to ROW), TOPS /
  ITOP double buffering, MPG into a micro memory (a program is known by its words' hash), MSCAL / MSCNT running the
  translation; XGKICK's packets go to the GS reader as PATH1. Nothing is interpreted: an unknown program is reported.
- The characters are drawn into the frame with their texture slot (block 0x24c0, the title logo's slot in the menus).
  Their outlines are an inflated dark mesh drawn with the destination alpha test (TEST DATE, DATM 1: only over pixels
  whose alpha is 0x80 and up, i.e. not over the character, written with alpha 0). BozoEngine's renderer now has it
  (`Material::destinationAlpha`, TheBozos/BozoEngine#174, released in 0.7.1), and draws
  that write the GS's alpha even when opaque (`Material::frameAlpha`); the frame's alpha starts each frame at 0x80 (on
  the PS2 the room's colour-only draws leave it as an earlier clear set it).
- **Shadows**: the characters are also drawn into an off-screen 16-bit buffer (FBP 0xc8, block 0x1900, 512 x 256 by
  its context's SCISSOR, its own XYOFFSET), which the floor's pass then reads as its texture (TEX0 at block 0x1900, set
  by A+D packets VU1 kicks, with projected STQ). Natively that buffer is the renderer's auxiliary image 1
  (`Material::target` / `source`, `fromFrame`): the draws into it put its pixels over the screen's space, the reads
  sample it. Draws into other buffers than the three shown (FBP 0x00, 0x38, 0x70) and that one are left out (drawn into
  the frame, the shadow buffer's clear and passes had darkened the whole scene).
- `BOFDQ_VU1_TRACE=1` (programs as they change, UNPACK forms), `BOFDQ_SKIP_DRAWS=a-b,...` (the frame's draws left out),
  the draw log's `fbp`.
- Speed (the opening at 60 frames a second; `PS2X_PROFILE=<from>:<to>:<file>` samples the window build): the programs
  compiled at -O2; in the five that read the MAC flags, only the pairs whose flags an FMAND / FMEQ can see (the 5 before
  it) keep the exact arithmetic, the rest use the host's SSE (with ITOF / FTOI); the common UNPACK forms copied
  straight; the texture store's same-format copies done 256-byte block by block; a texture decoded once per content
  (the characters' shared slot, 0x24c0, swapped several times a frame) and the recent ones kept while nothing
  changed.

## Drawing (runtime/bofdq_gs.cpp, runtime/bofdq_tex.cpp)

- The frame is **512 x 224** (field-height double/triple buffers, `set_dbuff_sub`, `Shift_triple_buff`; the scissor
  ends at x 511; the GS's XYOFFSET is (2048 - 256, 2048 - 112), set by the draw environment, never in the packets), which
  the display stretches to the screen with its lines doubled. The renderer's screen is that frame.
- `Ot_draw`'s list: a few `ref` tags to VIF1, each a `FLUSH` + `DIRECT`: the context's registers by A+D (FRAME, ZBUF,
  TEXA, PRMODECONT, TEST, ALPHA, CLAMP), then sprites as REGLIST packets (PRIM, TEX0 twice: the CLUT load, then the
  texture; RGBAQ, UV, XYZ2, UV, XYZ2).
- A GIF path keeps its packet across transfers: a texture's IMAGE tag comes in one `DIRECT`, its texels in the next
  ones.
- **The texture store**: the game puts its images anywhere: a texture a GS block at a time (T4 32 x 16, T8 16 x 16,
  CT16 16 x 8, CT32 8 x 8, each its own transfer), pictures in pieces at (x, y) offsets of a bigger one, palettes as
  windows of a long one. The port keeps them where the game put them: 4 MB laid out as the GS's local memory (its page,
  block and column arrangement per format; the tables are Amplitude_Recomp's), written by the IMAGE transfers,
  `sceGsExecLoadImage` and local-to-local copies. A TEX0 is decoded from there to RGBA, cached until a page it reads
  changes. Nothing is drawn into it. Alpha stays the GS's (0x80 opaque): the renderer scales a texel's by 255 / 128
  (doubled as well, every half-clear texel drew twice too strong: the title's flares were long bars).
- **The CLUT buffer**, a 16 x 16 grid of entries. A TEX0 whose CLD asks for it loads it: an 8-bit palette fills the
  grid from the 16 x 16 rectangle at CBP; a 4-bit one its CSA's 8 x 2 tile. A texture reads it by its own TEX0's CSM:
  CSM1 in CSM1 order (bits 3 and 4 swapped, CSA x 16 + the texel for 4-bit), CSM2 in a straight line. The game draws
  its 4-bit images with CLD 0 right after an 8-bit load: the name entry's ID card and keyboard (CSM1, the CSA's tile)
  and the main menu's font (CSM2, CSA 0: the grid's first row, a window of a long ramp uploaded 16 entries further for
  each item: gold for the menu, white for the copyright).
- REGION_CLAMP: the logo screens fill bands with one corner of their texture (u 0..512 held to texels 0..3): the
  renderer's UV bounds. REGION_REPEAT (u read as (u & MINU) | MAXU): the name entry's frames repeat a panel's middle
  columns across; the renderer does not sample that way, so the port makes the remapped texture.
- **Pixel corner, sprite edges** (the HUD's thin lines): the GS covers a pixel x of a primitive for x0 <= x < x1 and
  reads its texel at UV(x), the pixel's corner; the renderer at its centre (x + 0.5): each sprite's texture
  coordinates (UV, or S, T and Q) go back half a pixel each way along their screen gradients (`cornerTexels`), so the
  centre reads what the GS read at the corner. Sprites only (2026-12-06): on the models each triangle has its own
  gradients, so the shift differed on the two sides of a shared edge, and the edge read texels from outside its patch of
  the texture (seen in a play test as dark gaps in Nina's hair and Ryu's, close up; thin blue and purple lines along
  Ryu's neck and hair in the opening at 1080p). A model's texture half a frame pixel off does not show. (The vertices used to move half a frame pixel instead. Magnified, that
  left the picture's top rows and left columns to whatever reached past the screen's edge: at 1920 x 1080 a lit
  strip above a cutscene's black band and down its left side, the 3D scene under it; and a thin line under the main
  menu's items, the sprites' last half pixel.) The game's sprites give their UVs half a texel in (a portrait u 40.5..48.5 for texels
  40..47; mirrored ones from the right, the map frame's right half 207.5..167.5 for 207..168). Magnified (the 512 x
  224 frame shown at 960 x 720: x 1.9, y 3.2), the window reads between the frame's pixels, and a sprite's last rows
  and columns took the texel past it, its neighbour in the texture: dashed lines under the portraits and the HP boxes,
  lines between the Magic / Trap stars, a green dashed line by the map. Each sprite's reads are held to its own
  rectangle of texels (`holdToSprite`, the renderer's UV bounds; a batch per sprite): floor(u0) to ceil(u1 - 0.5) - 1,
  mirrored floor(u1 + 0.5) to floor(u0). Not to the texels the GS reads at the frame's pixels alone: the text, two
  texel rows to a frame line, would lose its last row (a "g"'s tail drawn as a block). The draw trace
  (`BOFDQ_DRAW_AT`) shows each draw's filter and clamp (`near`, `clamp`); `BOFDQ_GS_PIXEL_CORNER=0` leaves both out,
  for comparing; before / after: [hud_edges_before_after.png](screenshots/hud_edges_before_after.png). (The small plates and bars under the partners' portraits in X008 are the far zombies' markers, drawn
  at their depth in the corridor: the game's.)
- TEST's AFAIL FB_ONLY / RGB_ONLY: a pixel failing the alpha test still writes its colour, so the test only decides its
  depth (a colour pass without the test, then a depth-only pass with it).
- An IMAGE transfer may send fewer rows than its TRXREG asks (the save screen's pictures: 128 x 112 asked, 80 rows
  sent): the GS writes texels as they come, so the rows received are kept before anything reads them (a draw, the next
  TRXDIR, the frame's end).
- The shadows' page (block 0x1900) is the renderer's image 1 only while a draw into it wrote it last: the save and
  load screens upload the saves' pictures there (CT16S, 128 x 80 each, side by side) and draw them as a texture.
- **The memory card's picture** (runtime/bofdq_scshot.cpp): START in the field fades out (`black_fade_out16`, a tile
  subtracting up to 0xff), then the field is drawn one frame more, in whose list `Mc_scshot_buff_copy` puts a sprite
  drawing the frame (v 32..192 of the 512 x 224) into a CT16S 128 x 80 picture at the objects' texture page (block
  0x24c0 at X014), and `black_fade_in8` a black tile after it; `Mc_scshot_send_to_memory` stores that picture to
  0x1e30000 (`sceGsExecStoreImage`, 0x5000 bytes, A1B5G5R5), which the saves write. The presented picture is black
  there (Renderer::readPicture is no use): natively, at the sprite's place in the stream, the frame so far is copied
  into the renderer's image 2, read back at the frame's end (Renderer::readImage, BozoEngine 0.7.3), averaged to 128 x
  80 into the texture store at the sprite's place, then stored to 0x1e30000. Headless (nothing presents): an empty
  picture (0: no colour, alpha bit clear), not the characters' texels the store holds there. `BOFDQ_SCSHOT_DUMP=<ppm>`
  writes the image read back.
- **The drawing thread** (2026-12-06; the frame drops a play test heard as stuttering sound): in the opening's town
  (about 2,000 VU1 programs and 21,500 triangles a frame) reading the frame's packets took 14 ms of the game thread's
  16.7 (`PS2X_PROFILE`: the VU1 programs half of it, the GS reader, the uploads), and the window build at 1080p dipped to
  56-59 frames a second with frames of 20-25 ms. The game sends its whole list in one `sceDmaSend` near the frame's
  start and nothing in the packets comes back to it: with a window the chains are now copied out of EE memory at the
  send and read on a thread of their own ("drawing" in the profiler), the frame's publish queued behind them, while the
  game goes on into its next frame (at most one ahead). The game thread reads or changes the drawing's state only once
  that thread is done (`bofdq::gs::sync()`): the memory card's picture, the movies' draws, the save states (the texture
  store, VU1), the store's read-backs; `sceGsExecLoadImage`'s texels are copied at the call and written in turn.
  Headless keeps everything on the game thread (`BOFDQ_GS_THREAD=1` / `0` either way). Also: the uploads written row by
  row (two 64-bit divisions a texel before), the CLUT slots compared field by field (a memcmp also compared the padding),
  the VU1 program found from a cache of the last micro memories (each change hashed 5,000 bytes a byte at a time), the
  straight V4-32 UNPACKs and the MPG uploads copied in blocks. Measured on the opening (ng3.pad, frames 3000-5520):
  headless unpaced 66-71 frames a second before, 79-88 after; the window at 60 with at most two frames over 20 ms in
  2 s (58-60 and dips before); the game thread now about 12% busy, the drawing thread about 79%. The same draws (every
  vertex, `BOFDQ_DRAW_VERTS`) at frames 3300, 4400 and 5500 and the same RAM as the build before, threaded or not; a
  save from the camp menu (r54's state, its picture read back from the renderer) writes the same card threaded or not.
- **VU1's programs on a thread of their own, and both threads' work cut** (2027-01-01; a player on a Steam Deck, the
  Windows version through Proton: "stuttering music and frame drops"). The sound is pushed once a game frame, so late
  frames starve it. The drawing thread alone took 14.4 ms a frame of the opening's town on a Ryzen 7 7800X3D; a Deck's
  core is some two to three times slower (an estimate: no Deck here). Now:
  - VU1's programs keep the registers in locals (`Reg`, runtime/bofdq_vu1.h), held in the host's registers: in the
    context they were loaded and stored at every pair. The MAC flags are made only where a read can see them
    (`flag_writers`, tools/bofdq_vu1_gen.py: back from each FMAND / FMEQ, 4 pairs, then to the last operation that sets
    them, over every way there): 5 operations and 2 OPMSUB in all, where a branch near a read kept the whole of scr00
    and scr01, the town's two heaviest, on the exact arithmetic. MAX, MINI, CLIP, DIV, FTOI four fields at once, checked
    against BozoEngine's on 20 million random sets (exponent 255 and denormals among them).
  - The GS reader compares a batch's state only once a register of it was written, makes a strip's vertex once for its
    three triangles, reads PACKED packets in runs, and keeps the batches' buffers.
  - VU1's programs run on a thread before the drawing's ("VU1" in the profiler): every job goes through it in order, a
    chain's GIF streams handed on in parts of 64 KB. `BOFDQ_GS_THREAD=2` (the window's default), `1` one thread as
    before, `0` none (headless).
  - Measured (ng3.pad, the window uncapped, frames 3000-5500, `PS2X_PROFILE`): 14.4 ms a frame before, 5.0 after, the
    VU1 thread the longest, the drawing one about half idle. The same draws as the build before (`BOFDQ_DRAW_SUM=<file>`: a
    line a frame, a hash of every draw's registers, vertices and texels) and the same RAM: ng3.pad's 5,520 frames with
    and without the threads, and 2,500 frames from each of 11 states (battles, a D-Breath clash, Nina's spells, menus,
    the save card, towns, the fairy colony) under a random pad.
- **Late frames and the sound** (2027-01-01). The sound is made on the console's clock, which moved by a field a game frame
  however long the frame took: at 50 frames a second it made five sixths of the sound the speakers asked for. With a
  window the engine's `FreeOptions::hostTimeClock` is now on: a lag over two fields is charged to that clock. Measured
  with the frames held back (ng3.pad, 3,600 frames, a dummy sound device, times the queue ran dry): 20 ms a frame (48 a
  second) 320 -> 73, 45 ms every 30th frame 110 -> 36; BozoEngine 0.7.128 with it 54 and 31, without it 218 and 107. At
  full speed 5-7 either way, most while the game starts. A movie's frames end in the vblank handler, where nothing is
  charged: one shown late still starves the sound.
  - The disc runs on that clock too: with late frames a load ends in fewer frames (the same time, as on the console), and
    what follows comes as much earlier (`Random`, stepped every frame). A scripted run in a window that has late frames
    therefore is no longer the same frame by frame; the headless runs are not concerned.
  - The pose kept for an interrupted motion change (runtime/bofdq_motion.cpp) was called fresh for 8 vblanks: 8 game
    frames now, a late frame being several vblanks.
- **Battles' uploads a block at a time** (2026-12-06; a play test saw frame drops in battle): the battles send their
  textures again every frame, 16-24 uploads, 280,000-400,000 texels (PSMT8 256 x 256 and 64 x 64, PSMT4 64 x 64, the
  palettes in PSMCT32 / PSMCT16), and the drawing thread took 12-17.7 ms on 2,076 frames of route leg 08 (s5x from
  s5t_tutorial, three battles; a temporary timer per frame), at the window's 16.7 ms budget. Those four formats are now
  written a block at a time (the block's address once per run of texels across it, the column table inside, its page
  marked changed once): 329 frames over 12 ms, 2 over 16.7 (11 before); the window's pictures over 20 ms on the leg
  135 -> 37. The texture store, the RAM and every vertex at a battle frame (4693 after the load) are the same as before.
- **Dotted details: a flat pass and a textured pass a depth step apart** (2026-12-06; Ryu's barcode tattoos flickering
  in the first cutscene, an officer's accessories at Zeno's briefing): the game draws its small details in two passes over
  the same triangles, a flat one that writes only alpha and Z (FBMSK keeps RGB, Q 1), then the texture (STQ, GEQUAL,
  Cs x FIX + Cd). BozoEngine's shader gave a draw with Q a clip w of w / Q for the perspective, so its depth came out of
  (z x w / Q) / (w / Q) as the GPU rounds it, a step off the flat pass's: the GEQUAL failed in a dotted pattern that
  moved with the camera (ng4.pad frames 6660-6720: 9 of 21 dotted; `BOFDQ_SKIP_DRAWS` on the flat pass, draw 109 at 6678,
  removed the dots; TEX1 0x60, bilinear without levels as the PS2 samples, ruled out filtering). The fix is in the
  engine (BozoEngine PR #250: Q divides S and T per pixel, the clip w stays the matrix's): built on 0.7.26 with it, the
  21 frames are clean, the officer's hair clip is whole, and the opening's other pictures are the same to the pixel. The
  PR stayed open (in conflict with later changes) until 0.7.55 (2026-12-10), so the port's releases up to 0.2.5 still
  had the dots. Issue 8 found them again on the back of Ryu's left glove (draw 73, a flat alpha-only pass writing Z, then
  74, its texture, 480 vertices each at the same x, y, z): a walk through T008 from talk_route/s1_t008.state with a
  stop every 90 frames, 12 frames captured at each, counted 188 pixels going A-B-A on the glove at one stop and 162 at
  another; `BOFDQ_SKIP_DRAWS=73` took the first to 2, and on 0.7.55 they are 3 and 10, the rest of the picture the same.
  Then a man "transparent and flickering" at the first telecorder (LowSector Junction, T009, back from X010 with Bosch
  leading: the bald man with pink goggles, person 4 at (150, 218)). Examining the telecorder from (155, 207) brings the
  camera in behind him; the game draws him see-through there (he is solid with the camera farther back: the game's own
  fade for someone between the camera and the lead), and on 0.7.51 his coat and shirt went dotted frame to frame:
  3,809 to 4,772 pixels at each stop of talk_route/s4b_telecorder.state (saved with the message up), 1 to 13 on 0.7.56.
- **Widescreen** (2026-12-06; the Video tab's option, `BOFDQ_WIDESCREEN=1` for the hidden runs, whose video settings
  are a blank file): the 3D sees 4/3 wider and is shown 16:9, the 2D keeps its shape at the edges it is near. Three native
  sites change the constants PCSX2's widescreen patch (nemesis2000's SLUS-20499_588CC41B.pnach) changes, exactly x 3/4
  and x 4/3 instead of its rounded upper halves: Scr_view_cam_matrix's x scale for sceVu0ViewScreenMatrix (0x4333f700,
  179.97, at +0x1b0), its clip's horizontal extent for the culling (0x4036147b, 2.845, at +0x300; the vertical one is
  2.134, 4:3 of it), and Particle_trans's own copy of the x scale (+0x85c). The two effect setups that also call
  sceVu0ViewScreenMatrix (efc_f1c_init, efc_f23_init) have their own projection and are left alone. Scr_view_cam_matrix
  notes each view it builds as widened or not; the game keeps the view until the next build (a battle's entry freezes
  it for 76 frames). With the option on every frame is shown 16:9 (bozo::app::setPictureAspect) but a movie's (the
  port's own draws) and one whose VU1 draws (GIF path 1: the 3D) went out with a view not widened. Its 2D (path 2 VIF1
  DIRECT and path 3: the HUD, the menus, text, boxes) is adapted (a play test, 2026-12-06: "the UI in widescreen
  should adapt, not stay in 4:3"): the draws are put together into the pieces their extents make (touching within 10
  pixels across, 2 down: a panel and its text, a sentence), and each piece is narrowed 3/4, its 4:3 shape, about the
  edge it is near (its middle left of 0.4 of the width: the left edge, right of 0.6: the right edge, else the middle),
  so a panel keeps its distance from its edge. A draw over the whole width (a clear, the menus' gradient, a fade, the
  letterbox bars) stretches, but a picture over the whole width in a frame without 3D (the title's backdrop) keeps its
  shape about the middle; a draw reading the frame is left as it is. Checked in window captures: the opening's
  corridor (ng4.pad, 8800) shows more of the room with the title logo as in 4:3; in a battle (4693 after s5t_tutorial)
  the party panels are at the left edge, the commands at the right; in the field (98 after it) the map and the radar
  at the right; the title Options (opt: START x3, DOWN x2, CROSS; 1700) its panel in the middle, the gradient over the
  width, the Information line at the left; the title (1250) its backdrop round; Zeno's briefing the letterbox over the
  width, the speech box and the skip mark at the right. Over the opening (9,500 frames) only the two movies are 4:3;
  over route leg 08's three battles every frame is 16:9. With the option off the game's constants are written back
  unchanged and nothing moves.
- **Ultrawide** (2026-12-22, issue 14; engine 0.7.93, `video::offerWidescreenUltrawide`): the view's shape is a number
  (`bofdq::gs::widescreenAspect`, width / height: 16:9, the engine's 21:9 = 64:27, 32:9, 48:9), not on or off; the same
  native sites scale by it. The engine's 21:9 is 2.370 and a 3440x1440 screen 2.389: when the monitor's own shape is
  within 2.3 to 2.45, 21:9 takes it (runtime/bofdq_main.cpp), so no bars are left. `BOFDQ_WIDESCREEN=W:H` for hidden
  runs, `BOFDQ_WIDESCREEN_HUD=16:9` the HUD within 16:9.
  At 21:9 the pieces' shape alone put some 2D in the wrong place, so the game's drawing functions tell (`Place`,
  bofdq_gs.h): native sites at their start and end note the packet buffer's pointer (Prim_buff_get's, gp - 0x6d88), the
  chain's copy looks each qword's address up in those ranges, and adaptHud places the draw. The speech balloons
  (kaiwa_win_disp, kaiwa_win_disp2, select_win_disp) are placed over the scene by hand: about the middle, with what
  lies on them (their text is queued and drawn elsewhere). What the game projects itself (Em_hp_win_disp, Bkaiwa_disp2's
  damage numbers, sprite_disp's marks over heads, mono05_disp / Mono06 over things, pl_rin_target_disp) comes with
  its x already in the wide view: narrowed about that x. The party's bars (field_plate_disp, battle_plate_disp,
  win04_plate_trans) and Dcounter_disp touch in battle and made one piece: each is its own. The Information lines
  (win02 / win04 / win07) are at the left whatever their length. The map of the areas (Zen_map_disp) writes to both
  packet buffers (also gp - 0x6d8c) and its outlines come through VU1 with their own projection, not widened: the whole
  drawing is narrowed about the middle, and the areas the game sends past a 4:3 screen's edge show.
  The marks are kept per packet buffer, dropped when Ot_clear starts it again, and not made at 4:3.
  `BOFDQ_HUD_TRACE=1` prints each frame's pieces and their places.
- **The opening's light shafts tested against the room** (2026-12-06; a play test: "a glow" in the first cutscene
  after the name entry, compared with PCSX2's captures of the opening, tools/pcsx2/compare.py: the scene of the fallen
  soldier, "No regrets, right?", ng4.pad 7980 against PCSX2's 7649, the port's mean grey 182/177/158 against 136/126/114).
  The scene draws light shafts three times: the shadows' buffer (FBP 0xc8, CT16S) cleared, 13 white sprites added into
  it (VU1, TEST ZTE GEQUAL against ZBUF 0xa8, the frame's own Z buffer, ZMSK set), then the buffer added over the frame
  modulated by (16, 16, 12)/128. The port drew the sprites against the image's own empty depth, so they passed
  everywhere and the three passes added up to 96 over the whole picture. Such a draw (the shadows' buffer at the
  frame's size, its ZBP the frame draws') now takes the renderer's frameDepth: the soldier and the window frames hide
  them, mean grey 162/156/140. PCSX2's picture is closest to the port without the three passes at all (135/126/114):
  its shafts add nothing even over the far walls, where the registers say they pass (the walls' Z ~1900 under the
  sprites' 3281). For a while (asked for: "match PCSX2") such draws were not made at all: the buffer stayed clear and
  the frame was PCSX2's (135/126/114). The move range's fix below (ZBUF_2 the draw environment's, COLCLAMP 0's wrap)
  showed what was missing: the shafts' sprites are tested against the scene with the context's own ZBUF, and they add
  0x80 with the wrap. Drawn that way again (frameDepth), the frame is 140/132/119 against PCSX2's 136/126/114, the
  shafts as PCSX2 shows them.
- **The menus' panels: their rules drawn, their seams gone** (2026-12-06; a play test: "weird lines" in the title's
  Options; compared with PCSX2's LOAD screen, the same panels, pcsx2_mid/pcsx2_001155 against the port's
  midsector_native.pad 1000 from card_t00c_port). Two faults. The rule under a panel's heading and the divider between
  its columns are GS lines (PRIM 1): the port drew no lines, so both were missing. A line is now a quad one frame pixel
  thick across its longer axis (the heading's at y 2000, x 1948..2275; the divider at x 2114 and 2115, y 2000..2032;
  PCSX2 lights the heading's one row higher, its renderer's own offset). And each panel is sprites under REGION_REPEAT:
  a tile of the system texture repeated (the bottom edge: columns 40..47, rows 8..15; rows 8..12 brown, 13..14 dark,
  15 the grey highlight (72, 72, 64)), the 4-pixel strip reading the tile's 8 rows (v 0.5..8.5). The frame's pixels read
  rows 0, 2, 4, 6 (PCSX2 too: brown, brown, brown, dark); the window's finer rows at the strip's edges read rows -1 and
  7, the grey both times: one thin grey line at each strip's top and bottom, along every row of the Options and through
  the L1 / R1 tag. `holdToSprite` skipped REGION_REPEAT; it now holds those axes to the texels the frame's pixels read
  (floor(v0) to the last pixel's, v0 + (v1 - v0) x (pixels - 1) / pixels; the text keeps the looser rectangle). The draw
  trace now prints each draw's CLAMP (`region`) and held rectangle (`bounds`): `clamp 0` alone was REPEAT or
  REGION_REPEAT.
- **The minimap's tiles in their box** (2026-12-06; found by comparing leg 08 of the route with PCSX2, picture by
  picture). In the dungeons the port drew the minimap's tiles outside its box (up and to the left, at a place that
  moved with Ryu), and the box showed only Ryu's glow. Navi_trans (0x1f07f0) draws the tiles with XYOFFSET_1 moved, to
  (1808, 1856) at X010 instead of the draw environment's (1792, 1936). That puts them in the box under its SCISSOR
  (frame 372..491, 154..209). The port took the screen's origin from the current XYOFFSET_1, which toVertex had just
  subtracted, so the move cancelled out. The origin is now the draw environment's (`kFrameXyoffset`). The game's
  packets set XYOFFSET_1 back to it each frame before the 3D.
- **The battles' move range and the characters' shadows, as the GS draws them** (2026-12-06; same comparison). The
  port drew the move range as a solid, bright green ring over everything. Its shadows were a flattened half-disc about
  5 lines below the feet. PCSX2 draws the ring faint, hidden where the floor is in front, and draws the shadows as round
  blobs under the feet. Both are drawn the same way. Context 2 draws a closed volume into the shadows' buffer (FBP
  0xc8), tested GEQUAL against the scene's depth, adding 0x80 with **COLCLAMP 0**. A pass is then applied to the frame:
  the ring as a full-screen sprite modulated green and added, each shadow as a sprite subtracted with FIX 0x1f. Three
  things were wrong in the port:
  - ZBUF_2 was 0. The draw environment sets ZBUF_2 to the scene's Z (block 0xa8): Set_triple_buff calls
    sceGsSetDefDrawEnv and sceGsSetDefDrawEnv2 with the same arguments, and sceGsPutDrawEnv is native and not read.
    The game's packets never set ZBUF_2. `Gs::zbuf` now starts at the environment's value, so these passes are tested
    against the scene (`Material::frameDepth`).
  - The wrap was not emulated. 0x80 + 0x80 wraps to 0, so a pixel stays lit only where the volume's surfaces passed
    an odd number of times: where the volume meets the floor. This is a stencil shadow's parity. Clamped, every
    surface was lit. While COLCLAMP is 0 and the buffer only ever holds 0 or 0x80, the add is drawn as Cs − Cd, which
    gives the same sum. COLCLAMP is part of the batch key.
  - The buffer was read at the wrong scale. It is drawn at 512 × 224 (context 2's SCISSOR) but sampled with TEX0's
    512 × 256, so its UVs are scaled by the size it was drawn at (`Gs::shadowW/H`).

  Leg 08's ring frames went from a blurred difference of 7–11 to 2.3–4.6 against PCSX2. Every other frame improved a
  little too (the shadows). The shadows' colour now matches PCSX2's to 2–3 levels. The game state is byte-identical to
  before (all 633 state hashes).
- **The battles' entry: the field zoomed, blurred and faded to red** (2026-12-06; leg 08's second battle, replay
  frames 10236–10300). While the battle loads, the field blurs outward and fades to a dark red over 40 frames, then
  black. The port first showed black with only the effect's red lights. From the entry on, the game no longer draws
  the field. Each frame:
  - a sprite copies the last picture over the whole frame, unscaled: its texture is the frame buffer drawn the frame
    before (TEX0 at block 0x0000 / 0x0700 / 0x0e00, CT24, 512 × 256), read bilinear at the GS's pixel corner (each copy
    the mean of two texels across and down);
  - a local-to-local transfer copies the frame so far into block 0x1900 (FBP 0xc8, the shadows' buffer's place);
  - a flat sprite (0x80, 0, 0) blends at FIX 1, (Cs − Cd) × 1/128 + Cd: the fade;
  - a sprite reads 0x1900 back zoomed in about 2% (UV 4.5–506.5 of 512, 1.5–221.5 of 224) at FIX 0x70, 0.875 Cd +
    0.125 Cs: the radial blur.

  On the GS the fade is floor((Cs − Cd) / 128) + Cd: G and B lose a level a frame (floor(−Cd / 128) = −1), and R
  below 0x80 keeps its own, so the field turns red. R still dims, because the copies and the blur each drop their
  fraction (floor). PCSX2's software renderer (Renderer = 13, which computes in GS bytes from GS memory) shows exactly
  that: G and B at 0 by 20 frames in, R 20 → 8 by the 36th. PCSX2's hardware renderer shows a neutral grey fade
  and a heavier, blocky smear instead. Neither is the GS's: its values sit on steps 8 apart, as if it read block
  0x1900 through the field's CT16S shadows' buffer, where the game reads and writes 32-bit.

  The port's fixes:
  - The copy sprite's texture was never uploaded, so it was skipped. A texture at another display buffer's block now
    reads the renderer's previous picture, copied at the GS's 512 × 224 (`kShownImage`, `frameCopy`'s gsSize), V scaled
    from 256 lines to 224, the full-screen strip read at the GS's pixel corner as the sprites are.
  - The transfer only moved GS memory, which does not hold the renderer's frame. A copy of a display buffer into block
    0x1900 is now the renderer's own copy into the shadows' image, at 512 × 224: the frame so far when the source is
    the buffer being drawn, the previous picture otherwise.
  - The fade is drawn as the GS's step: Cd − (0, 1, 1), G and B a level a frame (`fadeStep`). The GPU's rounding to
    nearest had added a level of red a frame and kept the rest.
  - `Renderer::setGsArithmetic(true)` for the whole game. The copies and the blur then truncate as the GS does, and R
    dims as on the PS2. Exact (the default), every picture is about a level brighter than the GS's.

  Against PCSX2's software renderer, the same frames (mean R / G / B; blurred difference = mean difference after a
  2 px blur of both, at 640 × 480):

  | frame | software renderer | port | blurred difference |
  |---|---|---|---|
  | 10236 (field) | 20.6 / 22.2 / 23.6 | 21.4 / 22.9 / 24.4 | 1.8 (2.6 before GS arithmetic) |
  | 10248 | 18.3 / 15.9 / 17.3 | 18.4 / 15.9 / 17.5 | 1.7 |
  | 10256 | 14.9 / 6.1 / 7.4 | 14.8 / 5.7 / 7.1 | 1.5 |
  | 10264 | 11.4 / 0.6 / 1.1 | 11.5 / 0.5 / 1.0 | 0.7 |
  | 10280 | 7.9 / 0.0 / 0.0 | 8.2 / 0.0 / 0.0 | 0.4 |

  Sharpness (mean difference from a 2 px blur) follows it too: 0.66, 0.38, 0.20, 0.06 against the port's 0.68, 0.33,
  0.17, 0.08. GS arithmetic, against PCSX2's hardware pictures of legs 05 and 08: every picture as close or closer
  (blurred difference 2.14 → 1.24 over 25 shots, 3.15 → 2.39 over 75). Both legs' records and bot logs are
  byte-identical.

  Tried on the way, before the software renderer showed the GS's red: fades fitted to the hardware renderer's grey
  (Cd × (1 − 6/128) a frame, and with BozoEngine PR #255's `Material::blendDither`, a rounding threshold moving a
  frame). Not the GS's; dropped.
- **The title screen, 2 levels darker than PCSX2's** (2026-12-06; the opening's frame 1035 against PCSX2's hardware and
  software renderers, the same in both). The background matched; the logo (G 45.6 against 55.3) and the copyright
  (24.4 against 28.9, the same at 640 × 480 as at 960 × 720) did not. The title is 9 path-2 draws at the GS's 512 × 224:
  the background, the logo in two halves and its glow, the copyright in four strips, all ALPHA 0x44,
  (Cs − Cd) × As + Cd. Two causes, both in how the engine blends:
  - The logo's texture has alpha up to 0xC8. The GS reads As up to 0xFF (0xC8 is 1.56: the glow overshoots its texel);
    the GPU's blender holds alpha to 1.0. Blended in the shader, as BozoEngine's GS blend does, the logo reads 96.5 /
    55.1 / 42.2 against PCSX2's 96.1 / 55.3 / 42.9.
  - The copyright's font is a 4-bit CSM2 palette whose colour falls with its alpha (an anti-aliased edge: (0,0,0,0)
    up to white at 0x80). Its strips are 256 texels across 256 GS pixels and 16 rows onto 8 lines from V 79.5, so the
    GS reads every other row whole: each pixel gets a texel's own colour × alpha. The port, drawing larger, samples
    between texels and multiplies the filtered colour by the filtered alpha, which is darker wherever both fade
    together. Point-sampled it read 28.5; filtered as colour × alpha, divided by the filtered alpha, 28.85.

  The port sets `Material::alphaWeightedFilter` on path 2's draws (the 2D pictures: the title, the menus, the fonts),
  not path 1's 3D, whose textures the GS filters between texels itself: weighted there, a lit locker in Ranger HQ went
  15 levels over PCSX2's. The As above 0x80 blend comes with `setGsArithmetic`. Both are in BozoEngine PR #258,
  released in 0.7.32, the port's pin since. Against PCSX2, built against that branch: the title's pairs 2.2 → 0.7, the
  opening's median 1.8 → 1.6 (40 pairs closer, 16 worse by 0.2 at most), MidSector 22 closer and the battle 125 closer
  (2 each worse by 0.1); on the 0.7.32 release the title the same, the opening 1.7 (400 pairs under 3; a run's
  pairing moves pairs by up to 1.6 either way). The title is
  then about 2 levels over PCSX2's in the logo: the GS reads every other row of its texture, the port all of them.
  Only the title's 4 logo draws blend in the shader (none in the name entry or Ranger HQ's frames).
- **The map's IN** (2026-12-09; issue 7). The map's and minimap's IN (a 16 x 16 PSMT4 glyph, alpha 0x80 or 0, drawn
  16 x 8 into the 512 x 224 frame, MMAG/MMIN linear, alpha test EQUAL 0x80) lost a column of its 2-texel strokes and the
  rest of its edges: read at the GS's pixel corner, each pixel mixed two texels across and an edge's 0x40 failed the
  test (PCSX2 with bilinear the same, a thin broken IN). On the console (a recording) and with PCSX2's Nearest it is
  whole: a filtered 2D draw (path 2) whose alpha test is EQUAL now reads whole texels (Material::nearest). Only the
  minimap changed in the screens compared (the camp menu, five areas' HUD, to the pixel).
- **Accented letters, and the European disc's text** (2026-12-09). The USA font (a 256 x 256 PSMT4 in INIT.EMI's
  picture pack, 16 x 16 cells, a byte's cell `c - 0x20`) has Latin-1's letters too: 0xa1 `¡`, 0xbf `¿`, 0xc0-0xff
  `À` to `ÿ`, never printed by the USA game (no `œ`, no `°`: their cells are blank). Get_font_width (0x138f30) has
  widths for 0x20-0x7a only (one byte a character at 0x28bd90 + c; get_font_offset's table is all zero), a whole cell
  (16) for the rest: the port overrides it (bofdq_menu.cpp) to give each Latin-1 letter its plain letter's width, and
  `fromText` keeps those letters as their bytes. `obi_disp` reads 0x28bd90 too, but its own 8 four-byte records
  below the widths (`c << 2`, c < 8). English is the same to the pixel (the camp menu). The European disc (SLES-51496)
  keeps its text five times in the same archives, the language in an EMI entry's flags (0x200 English, 0x300 German,
  0x400 French, 0x600 Spanish, 0x700 Italian), the USA's ids in every table (its common block 1682 messages, the
  extra 599, the slots the USA has empty in every language; 136 scene archives, 74 scenes, two of them `Dummy` /
  `Maniquí`): `tools/bofdq_text_import.py` writes them from the player's disc. Its picture packs (0x401 entries, one
  a language, 8 images of 256 x 256 where the USA has one 512 x 256) are not used.
- **Names and captions under a translation** (2026-12-09; issue 9). Get_name_str2 (0x167850; a0 & 7 the kind 0-5,
  banks 2-7; a1 the number; a2 a level, Mess_adrs_get(0x8120 + a2) after the name) reads the common block's table
  itself (u16 at 0x1150008 + 4 * kind) and copies to the frame's strings (gp - 0x6e14, 0x550fc0 from Ot_clear): the
  override puts the translation's name in the copy and moves the strings' end. Get_name_str (0x167840) sets a2 = 0
  and jumps into it, and the battle's lists ask there: bozo-recomp emits a jump as a direct call to the generated
  function, past the override, unless `--overrides-take-jumps` (CMakeLists.txt, the program only: 10 sites change, two
  live, Get_name_str and pixcel_trans 0x11ba80 into Sce_pixel_trans; the rest follow a return). Story captions drawn as pictures, uploaded by
  Sce_pixel_trans (0x226200; a1 the pixels, a2 x a3, t0 0x13 PSMT8 / 0x14 PSMT4) from the overlays' telop_disp: the
  opening's narration (T007E000 entry 2 at 0x1e2d400, 256 x 256 PSMT8, a CT16 palette at 0x1e3d400; its 24-pixel rows
  drawn one a call at fixed x and widths), "I'll choose you!" (T005, T006) and Chetyre's words (T022), both 256 x 256
  PSMT4 at 0x1dad000, the palette at 0x1db5000. The European disc's English pixels and palettes are the USA's (CRC-32
  97d4039d, 66d75811, d4f2f26d), each language its own entry (its narration in two pictures, 11 rows); the import lays
  each language's lines into the USA's rows (`tools/bofdq_text_pictures.py`), and Sce_pixel_trans's override uploads
  the copy (after the messages in 0x20000-0xeffff) when the English pixels' CRC-32 matches. The endings' SUBTITLE.EMI
  goes to video memory through the loader (Movies, below), and the enemies' names are in their records (0x116a000 +
  n * 0xf8, 0x1fe1000 + n * 0xf8; `docs/TRANSLATIONS.md`, How it works): both in the language since issues 15 and 16.
- **BozoEngine 0.7.51 and Sharp Pixels** (2026-12-09; issue 7). The pin moved from 0.7.32 to 0.7.51, the release with
  the engine's Sharp pixels option (BozoEngine #291: `Material::nearest` draws sampled area-weighted, an alpha test
  applied texel by texel). Video's page has its row (Sharp Pixels, after Texture Filter); ten rows at the pitch of 0xf
  ran into the Information line, so a page of more than nine rows is drawn at 0xd. Against the 0.7.32 build (eight
  saves, two frames each, the camp menu in English, French and German): the same pixels but in three frames. r7_attack's
  D-Counter cube is darker (the hexagon's 30x30, mean 15.7 -> 9.8 at 345150; every frame from 345130 to 345210 too):
  draw 341, the previous picture blended at FIX 0x70 over the cube in six overlapping triangles, now blends each
  triangle over the ones before it (0.7.34, "over-one GS blends per primitive"), as the GS does. Without draw 341 the
  two are the same (54.5). The other two: 11 and 6 pixels.
- **Digits drawn as quads** (2026-12-09: lines through the HP box's 171). The HUD's and the camp
  menu's digits are each a quad of two triangles (path 2), not a sprite, so neither `holdToSprite` nor the pixel corner
  (`cornerTexels`) applied: the window's last column of a digit read the font's next column (the 7's cell, u 64.5..72.5,
  read texel 72, the 8's left edge: a dotted line by the 7), and its first column half the glyph's first. `triangle()`
  now takes a textured path-2 triangle that is half of an axis-aligned rectangle (`rectangleHalf`: U by X alone, V by Y
  alone, one Q) as a sprite: held to its texels and read at the corner. The Data panel's 0 fills its 8-texel cell, so
  two zeros touch, as PCSX2 shows them (pcsx2_btl/pcsx2_001032, the LOAD screen's 300); the port's gap between them was
  the next cell's empty column. Four scenes against before: only the digits change.
- **Models and shadows that flickered** (2026-12-09; issue 8: the soldier by the door at T008, Ryu at some distances).
  Twelve frames of that standing soldier: a line of pixels at both characters' feet changed every frame and back, and
  specks on their bodies (an arm against the chest, a collar) came and went. Two causes:
  - **The interlace's half line.** The main loop keeps sceGsSyncV's answer, the field's parity (gp - 0x6d74 =
    0x2bb1fc, from the call at 0x124940), and makes the next frame's half line from it: 0x96dde8 = parity ^ 1 ^
    0x96dde6. On an odd field the game moves some of its drawing half a line down, as a TV shows an odd field a line
    lower: the characters' shadows (0x13d39c: their pass's XYZ get + 8, its UVs not), the projection's centre
    (0x13f130: 2048.5 instead of 2048), the draw environment's XYOFFSET (0x1f0f10), a few 2D sprites (0x130e10,
    0x1315cc, 0x22ba78). The port shows whole frames, so that half line was a jitter: the shadows' edge moved a line
    and back at 60 Hz; in the theatre and at r7 the whole picture moved (26,000 pixels from one frame to the next,
    200 two frames apart), the minimap with it. `syncV` now answers that call (its return address 0x124948) with the
    field that has no half line (1 ^ 0x96dde6). The game's memory after 600 frames of r7 with its wanderers is the
    same as before but for that parity, the flag and a few bytes of the frame's packets.
  - **The depth's range.** ZBUF_1 is 0x3a0000a8: PSM 0xa, PSMZ16S. The game's Z stays within 0..65535 (the field,
    the towns, the dungeons, the ending: never more over twelve saves). Over the renderer's 24-bit default
    (`Screen::depthMax` 16777215) the whole scene took 1/256 of the depth's range, so one GS Z was one step of the
    GPU's depth and of its float's precision near window depth 1; where a model's parts come within a Z or two,
    which one was in front changed with the idle's movements of a fraction of a pixel. `screen()` sets `depthMax`
    65535. With the outlines left out the specks stayed; with Z × 256 they went (28 → 2 pixels on the soldier, 66 → 3
    on Ryu over 12 frames).

  Both: 61 → 2 flickering pixels on the soldier, 104 → 3 on Ryu.
- **The flicker check** (2026-12-10, `tools/bofdq_flicker.py`; after issue 8 came back with the glove). Each saved
  state is loaded hidden with the bot turning the noise off and nudging the stick four ways (12 frames each), stopping
  100 frames after each nudge; 12 frames late in each stop are captured and a pixel counts when it differs from the
  frame before by 40 or more and the frame after is back within 6 (A, B, A). Lamps (bright in any frame) are left out,
  a mostly black picture is a loading screen (its brackets blink), a camera pan is taken out first (`aligned`).
  - `BOFDQ_LOCKSTEP=1` (runtime/bofdq_main.cpp) makes it exact: the window presents each game frame once and the game
    waits at its frame's end until that frame is shown (`WindowOptions::lockstep` / `onPresented` against
    `Renderer::publishes()`). Without it a hidden run presents at its own pace: 9645 then 9647, the frame between never
    captured, and the 12 frames were not consecutive.
  - Against engine 0.7.51 over the 26 saved states, 0.7.55 rose nowhere and fell at 38 stops (the last boss's area
    1460 → 112, s3_briefed 485 → 9, s29_x02f 357 → 20, s4_t009 104 → 1; not all of it #250, 0.7.52-0.7.54 are in
    between). What is left over 20 is designed (battle magic, the D-Breath, the HUD's blinking hex, an item's glint,
    the roof's light strips, an "AP" picked up, the depth counter under an area's name) or parallax in a pan (Zeno's
    office: a cable and a pillar nearer than the wall, 7903 → 3923 once the pan is taken out).
  - So the numbers are read against a baseline: `--baseline` an earlier report.json lists the stops that rose and those
    that fell by more than the threshold (exit 1 on a rise). The baselines live outside the tree
    (D:/BozoScratch/bofdq/flicker_baselines/engine-0.7.55).
  - Two runs of 0.7.55 agree: 116 stops of 125 the same, the other 9 within 5 pixels.
  - In every sweep (four, on 0.7.51 and 0.7.55) r55_chetyre crashed (0xC0000005) after its last capture, at its end,
    and the short run that reads a state's frame hung at its end now and then (x010_post, nina_turn). Both were the
    drawing thread at exit (below).
- **The drawing thread at exit** (2026-12-10). The run's end (`host.run()` returning on the game thread) left the
  drawing thread's queue as it was: the window then stopped, released its GPU objects, destroyed the GL context and quit
  SDL while a job still drew the last frames into them, and the job read freed memory (`openBatch` reading
  0xffffffffffffffff, under `kickVertex` / `dmaSend`'s job / `workerLoop`), or sat in the atexit `sync()` with the
  process hung. Three runs at a time of r55_chetyre's capture: 5 crashes in 12. The run now waits for the queue
  (`bofdq::gs::sync()`) before it returns, while the window still stands; a job never waits on the window (the publish
  takes the renderer's mutex only), so the wait ends. Closing the window takes the same way out, so a player could hit
  it too, silently (the crash at exit came with no report).
  - The stack came from the port's crash trace (`bofdqInstallCrashTrace`), until then the headless build's only: both
    builds have it now. `addr2line` gives no lines (no debug info); the nearest symbol in `nm -C` sorted does.
  - stdout into a file is buffered, so a crash at exit lost the `end=` line printed before it: it is flushed now.
- `BOFDQ_GSMEM_AT=<frame>` (+ `BOFDQ_GSMEM_FILE`): the texture store written to a file, for offline decoding.
- `BOFDQ_RAM_AT=<frame>` (+ `BOFDQ_RAM_FILE`, default `bofdq_ram.bin`): the game's 32 MB of RAM written to a file at
  that frame's end (a screen's state to read offline: the Options' window and task below).
- `BOFDQ_GS_TRACE=1` (per 60 frames: sends, draws, triangles, missing textures, uploads, VU1 calls),
  `BOFDQ_DRAW_AT=<frame>` (+ `BOFDQ_DRAW_VERTS=1`; each draw's texture's mean and highest alpha), `BOFDQ_TEX_TRACE=1`,
  `BOFDQ_TEX_DUMP=<dir>` (alpha doubled, held to 255: the dump does not show alpha above 0x80).

## The port's pages in Options (runtime/bofdq_menu.cpp)

- **Video, Cheats and Quit Game in the game's own Options screen** (2026-12-06; a play test: "the video options, the
  cheats and a way to quit the game drawn directly in the game's options menus"). On the title's Options and the camp
  menu's, L1 / R1 turn the page: Options (the game's), Video, Cheats, Quit. The pages are drawn by the game's own window
  code, so they look like Options: its panels (`Window_disp`), its title sheet (`Window_title_sheet`), its font
  (`Winprint_str`), its row highlight (`Light_csr_disp`) and value frames (`Waku_csr_disp`), its Information line.
  The L1 / R1 icons by the title are the game's button glyphs, printed as Controls prints them (`03 02 11 66 00 04`
  L1, `.. 68 ..` R1: colour 2, glyph, attribute 0x23); the page's title is white (attribute 3, the Information
  line's). Video edits the Video tab's settings (`video::shared` / `video::post`: display, resolution, render scale,
  anti-aliasing, texture filter, frame rate, widescreen), applied and kept in video.ini by its Apply row; Cheats
  toggles infinite HP / AP, one-hit kills and the D-Counter lock (On / Off as Vibration's); Quit Game stops the
  host at the frame's end. TRIANGLE goes back to Options; the screen reopens on Options.
- **Warp and Items** (2026-12-06, the play test again: everything of the window's Cheats tab in the game, none left to
  F2). Two more pages, so the tabs are laid out by their words' widths (`Mess_str_width_get2`), the space left shared
  between them. Cheats gains a D-Counter row (its value, Reset to 0%). Warp: Area (LEFT / RIGHT through every area
  the warp table reaches, in id order, starting on the one the game is in), From (the area each of its entrances is
  entered from; "Inside" for a point of the area itself), Warp (`cheats::requestWarp`: made the next moment Ryu is
  under control, so once the menu is closed). The names are the game's own: `Area_name_msg_id_get` (0x147e50: the
  u16 at 0x28c598 + 2 x the area's kind, plus its index, | 0xa000) then the game's `Mess_adrs_get` ("Old Waste Shaft
  6F", from INIT.EMI's message block), the id ("X001") when the text is not a name. Items: Kind (items, weapons,
  armor, shields, key items), Item (the kind's names, "-" placeholders skipped), Count (1 to 99), Give
  (`cheats::giveItem`). Both need a game: on the title's Options (`win02_config_trans0` drawing the screen, not
  `win04`) their values are "-" and the Information line says to open them from the camp menu; the outcome of Warp /
  Give stays on the Information line until the next move. Tried from Ranger HQ's checkpoint: a warp to LowSector
  Junction (T009) entered from Ranger HQ 2F, Rotten Meat x2 given.
- The screen: Sub_config runs the config task (0x75d3f0: +8 the row, +0x14 the Information line's message id) from the
  title's `Config` and the camp's `cmmd_config`. Its input is `config_prm_select` (0x26b8f0): up / down on the
  repeating pad word 0x7fda20, decide / cancel (the masks at 0x7fd880 / 0x7fd882) on the pressed word 0x7fd9d0,
  nothing while a fade runs (0x7fd80e), the row's message id from the table at 0x2b5af0 at its end. Its drawing is
  `win02_config_trans0` (0x1b5900, the title's) or `win04_config_trans0` (0x1c7350, the camp's, the same code), each
  frame twice: the window's +0xe picks the half (0 the panels and the text into the window's text buffer, 1 the
  cursors); its +0x14 / +0x16 / +0x18 are x, y and width (0x5a, 7, 0x14c on both). The Information line prints
  `Mess_adrs_get(the task's +0x14)`.
- Overridden: `config_prm_select` (L1 / R1 turn the page; on Options the game's own input), the two drawings (on
  Options the game's own and the L1 / R1 icons; else the page) and `Mess_adrs_get` (ids 0xef00 + n: the pages' help
  lines; every other id the game's own). The strings live in RAM nothing uses, 0xf0000-0xfbfff (zero at the title and
  in the field: between the kernel's and the ELF's). The overrides call the game's functions with ra the override's
  own return address: should guest code leave in the middle (an event due), the call goes on from the dispatcher and
  returns where the override would have, that drawing's rest skipped for one frame.

## Cheats (runtime/bofdq_cheats.cpp; the window's Cheats tab)

- **Warp** between areas and inside one: every area's exits are the destinations (`tools/bofdq_warps_gen.py` reads each
  area module's `warp_tbl`, 16-byte entries: destination area, spawn x, y, facing; 281 destinations in 148 areas). Area
  ids: kind << 12 | index (0 X, 1 T, 2 E; T007 is Ranger HQ 1F). The warp is the game's own `Warp_set(area, x, y,
  facing)` (what `Pl_warp_set` calls at an exit, and `game_init` for a loaded game): `Pl_map_check`, which the player's
  control calls each frame, is answered natively and, when a warp is asked for, jumps into `Warp_set` instead, so a
  warp is made only while Ryu is under control. Without a window: `BOFDQ_WARP=<area hex>[:<n>][,...]`,
  `BOFDQ_WARP_AT=<frame>`, `BOFDQ_WARP_EVERY=<frames>` (a sweep).
- **Infinite HP / AP**: `Save_work` (0x765340; `Sv_pl_data` is only its starting copy), the party's records (0x118 bytes: HP +0x18 / max +0x64, AP +0x1c / max +0x6a).
  In a battle the acting member's AP is rewritten each frame of its move (game00's `btl_move_000_20`): the turn's AP
  (the battle work's +0x8a, 0x550f6a) less what the walk so far cost (+0x20, 0x550f00), into its record (the pointer at
  gp - 0x6e2c, 0x2bb144); an action's cost comes off the record (`ap_set`). So refilling the record alone shows the
  turn's AP less the walk: the cheat also keeps the turn's AP at the walk's cost plus the member's maximum.
  Not while Ryu is the dragon: his turns go straight to an action that spends all his AP and he acts again while any
  is left, so a refill had him act forever (a soft lock at the station). The game marks the dragon twice: the battle
  work's flags (+0xc, 0x550eec) get 0x4000, and his battle unit (0x5508e0, 0x1c0 bytes) the form 4 at +0x114 (u16) and
  +0x176; game00's `specal_dragon_dive` (D-Dive) and `Battle021_init` (the station's battle) set both,
  `specal_cool_down` clears them (with 0x4000 set, `btl_loop070_80` adds 2% to the D-Counter a turn, else 0.01%).
  While both say so (in a battle), the unit's `Save_work` record (+0x16c) and the turn's AP are left alone.
- **No noise** (issue 10; PCSX2's "Disable Noise Effect" patch: `jr ra` at 0x20d9f0): `Warp` calls
  `Noise_efct_set(area)` (0x20d9f0), which makes two pulse effects (`Pul_efc_w`: 256 slots of 0x230 bytes from 0x7d0fa0,
  the first byte nonzero while in use) coloured from the area's table (0x29b8e0), their slots kept at 0x7cdd80 and
  0x7cdd84 (`Noise_efct_init` sets both to 0; `Noise_efct_param_set` and `_dflt_set` do nothing then). With the cheat
  the override makes none and leaves both at 0, and each frame's end frees an area's existing two (first byte 0) and
  clears the pointers: gone at once, back with the next area's warp once off. A still frame's pixels then change by
  0.00 (mean, 0..255) from one frame to the next, against 1.0-1.2 with the noise.
- **One-hit kills**: `Em_status_w`, 20 enemy records of the same layout: a live one's HP kept at 1. One that no hit
  hurts (Asimov) is put to 0 after 30 s of the party's attacks playing (battle phase 7) with it still at 1: only
  attacks count, an enemy put to 0 that no hit reached is not killed by the game and its battle never ends (Nina's
  ward, when the 30 s were of any battle time: its notice, scenes, walks).
- **D-Counter freeze**: the D-Counter is `Save_work`'s int at 0x7657ac (hundredths of a percent; 10000 ends the game),
  changed only by `Dragon_counter_addition` (once the story sets flag 0x3a, or in the deep dungeon): its add (+0x3c) is
  a native site that adds nothing positive while the freeze is on (a decrease still applies). The tab shows the value
  and resets it to 0%. `BOFDQ_CHEAT_DCOUNTER=1` without a window. (Not exercised yet: the counter starts later in the
  story than the saves reached here.)
- **Items**: `Save_work`'s inventory, 4-byte slots at 0x76582a (the item's kind, its id, its count, a byte; id 0 an
  empty slot), as many as the u16 at 0x7657b8. `Item_pop(kind, id, mode)` finds an item's slot (a stack holds 10);
  `Item_data_get(kind, id)` reads its data by the kind's low 4 bits (0: 20-byte records at 0x2a73d0, 1: 28 at 0x2a7ae0,
  2: 12 at 0x2a8330, 3: 16 at 0x2a86b0). The key items (kind 4: the BioCorp ID, the IndZone IDs, the M/D/C/H/J/V keys)
  are not in the slots: their ids, a byte each, in a list of 48 at 0x7657fa (`Treasure_check`). The names are in the
  game's message block at 0x1150000 (the same in every area seen): per kind, a table of u16 offsets to the names (ASCII,
  0-terminated), the table's own offset at the block's +8 + 4 * kind (`Get_name_str2`): kind 0 the items (11 Heal Kit,
  23 Tonic, 37 Save Token), 1 the weapons, 2 the armor, 3 the shields, 4 the key items (1 the BioCorp ID). The cheat
  puts N of (kind, id) on its stack or into the first empty slot (a key item: into the key list) at a frame's end: the
  Cheats tab (a kind, the item by name, a count; the inventory listed by name with a +1 each),
  `BOFDQ_GIVE_ITEM=<kind>:<id>[:<n>][,...]`, the bot's `give` (and `items`, which logs the inventory by name).
- Checked in the first battle (X001, Old Waste Shaft 6F, reached with the warp): a hit of 47 put back to Ryu's 120 the
  next frame, each attack's 10 AP refilled, the enemy (110 HP) killed by Ryu's first Slice.
- Warping ahead of the story can leave its state inconsistent: X040 activates party slots for members who have not
  joined (character 0xff), whose model and sounds do not exist (the game reads address -1). `Obj_se_ctrl_tbl_ptr_get`
  is answered natively so such a slot's sound list reads as empty, but its drawing still fails: warps are safe among
  the areas the story has reached (X000..X030 swept from the first area).

## Motion changes (runtime/bofdq_motion.cpp; issue 13)

- **The game's fade.** `Obj_seq_set` (0x187770, a0 the object, a1 the sequence) changes an object's motion: the
  motion playing goes to the object's old frame (`Obj_frame_now_to_old`: the keyframe state, frame buffer
  0x551560 + 0x4980 * slot, +0x1000 into +0x10c0; old sequence and frame at +0xaa / +0xae), the new one to +0xa8 /
  +0xac, a count of 15 to +0xa6 and the flag 0x10 to +0xa3. Walk and run (sequences 1 and 2) keep their phase: the new
  frame is the old one scaled by the lengths, and the old one keeps playing in step during the fade. Each frame
  `obj_motion_matrix` (0x189460, a0 the object) poses the new motion into the scratchpad (0x70000180, 0x24 bytes a
  bone: rotation, translation, scale; 0x900 bytes, 64 bones) and, while the flag is set, the old one into 0x70000a80;
  `Obj_blend_matrix` (0x188ef0, a0 the model, a1 the count, its only caller) mixes them, the old weighted by the table
  at 0x29d080: 0.983, 0.967, 0.933, 0.9, 0.85, 0.8, 0.65, 0.5, 0.35, 0.2, 0.15, 0.1, 0.067, 0.033, 0.017 (count 15 to
  1, an ease in and out). The count stays while 0x71c300 bit 0 is set (paused).
- **The pop.** The old pose is the previous motion as keyed, not as shown. A stick tapped for 3 frames: standing to
  walking (the fade shows about 7% of the walk) then walking to standing, which fades from the walk's own pose at 98%,
  a full stride: Ryu flashed into mid-stride for 4-6 frames and back. A direction flipped (6 frames each way): a full
  running stride, legs wide, for 6 frames. The reporter saw the same in PCSX2.
- **The port's fade.** Overrides of the three: after each `Obj_blend_matrix` the blended pose (0x70000180) is kept for
  the object being posed, with its model and vblank; an `Obj_seq_set` while that object's fade is under way (flag 0x10,
  count not 0) holds the kept pose, and its fade puts it in 0x70000a80 in place of the old motion's, held still. A
  kept pose is used only for the same model and within 8 vblanks; the store is cleared when the vblank count goes back
  (a state loaded). A change that interrupts nothing is the game's own. Only the drawn bones change: positions, the
  camera and timing are the game's (the tap run's last frame is identical). `BOFDQ_RAW_MOTION=1` turns it off.
- **Checked** (s3_briefed, the bot in lockstep, every frame captured; original from the same build with
  BOFDQ_RAW_MOTION=1): the stick held 40 frames each way and a half tilt, identical; 8-frame taps and flips, the stride
  and its snap back gone. The flicker check over the 27 states: no stop rose or fell by more than 20, every run to its
  end.

## sqrt

The game's `sqrt` (0x207c80) is libm's double one with software doubles: the argument in a0, the result in v0.
BozoEngine binds `sqrt` by name to Twisted Metal: Black's float form (f12 -> f0) unless `softDouble` is set, which the
port does: unset, it handed back its argument, a distance squared. Found at X036's lift (Lift to BioCorp 2): the walk
off the lift (frames = sqrt(distance squared) / 0.2) ran 2000 frames instead of 100, past the map's edge, where the
scenery's visibility block (Player_init's, 300-unit blocks at 0x73b330) held nothing: an empty grey area.

## The story bot (runtime/bofdq_bot.cpp, BOFDQ_BOT=<script>)

The whole story as one route: `tools/bot/route/` (`route.txt`, 81 legs from the boot to the end, `run_route.sh` runs a
stretch of them headless, each to its script's end: `BOFDQ_BOT_EXIT=1`; relative `save` paths under
`BOFDQ_BOT_STATES`). The legs were played one at a time from checkpoints as the story bot was written. The whole route
has since been replayed end to end, each leg from the checkpoint the leg before it wrote in that replay, from the boot
to the credits (716000 frames). Four legs broke on the way, each on something the original checkpoints had hidden,
and the bot was fixed rather than the scripts:
- Leg 17: a door's way out overshot its waypoint and walked back to it in a loop. A waypoint the leader has passed
  (the next one no farther than it) is now skipped.
- Leg 22: a door found shut once was kept shut for the whole leg, and with it there was no path. Without a path, the
  doors marked shut are forgotten and the path is planned again.
- Leg 30: the Danger Room's `clear` passed over an enemy whose object kind is 3 with its second byte 0. Kind 3 is now
  an enemy unless both its second and fourth bytes are 0.
- Leg 71: `talk` pressed CROSS from 12 units. Beside a thing on the ground, which is only picked up from about
  5 units, that is a field attack in a dungeon, and the attack's loss of control was taken for the talk beginning: the
  C-Key was left on the floor and leg 73's door stayed locked. CROSS now waits until within 6 units, or until the
  leader is held short of the target (someone's body in the way), and a field attack does not end the step. The legs
  that talk before leg 71 (2, 4, 33, 34, 41, 50, 65) were run again with the new rule and end with the same items
  and people.

Plays through the story headless from a save state (`--load-state`), as player 1's pad, by a script of goals (the
steps are listed in `runtime/bofdq_bot.h`: go, exit, talk, play [UP], fight, npcs, save, cheat, ...). What it reads:
- **Steering**: the game turns the stick into the leader's heading through the camera's yaw (`Angle_conv`: heading =
  atan2(stick x, stick y) + pi + the float at 0x73b174). In the map's (x, z) the leader walks toward atan2(dx, dz) =
  yaw - the stick's angle (0 up, clockwise), read each frame, so the camera's cuts inside an area need nothing.
- **Walls**: the collision block at 0x7fcc10 (+0 vertices, x z floats; +4 their count; +8 segments, two u16 vertex
  indices and a word; +0xc their count). A segment's word: 0x1000 a wall, 0x26NN a door inside the area, 0x21NN an exit
  through the area's `warp_tbl` entry NN (the table at the area header's +0, header pointer at 0x76d390; an entry is the
  destination area and where one arrives there). Paths: A* on a 2-unit grid of the cells 3 units clear of the walls (towns have 8-unit walkways),
  around the people standing in the area; when the goal is in a wall (a door, someone behind a counter), to the nearest
  cell reached, then straight on.
- **Exits** that are no segment are door objects: where one arrives here from the other area (the warps' reverse entry)
  is at the door; the leader walks there, then on, outward, with CROSS (such a door opens on CROSS).
- **People**: `Hito_w`, 48 records of 0x1d0 bytes at 0x7f6ba0 (byte 0 the kind, 0 free; x +0x10, z +0x18).
  In the dungeons the enemies on the map are `Hito_w` records too (kind 3).
- **Segments, the rest of the kinds**: 0x1100 and 0x1200 are the dungeons' low walls and rails; 0x26NN is a door
  inside the area when its `warp_tbl` entry leads back into it (a town's rooms), else an exit; 0x4NNN and 0x5NNN are
  the dungeons' doors and shutters. A door opens on the game's "decide" (`Pl_decide_scr_check`: the pad's trigger
  word at 0x7fd9cc against the mask at 0x7fd880, 0x4000 = CROSS) at the nearest line in front of the leader (its kind
  byte, the word's second: 0x50/0x51 doors, with `Door_lock_check`; 0x40 another check). Away from a door, a
  dungeon's CROSS is the field attack (`plmove_attack`, move state 4 of `pl_move`'s table at 0x28c6a0, which does not
  call `Pl_map_check`): the bot presses CROSS only when held at a door. The door table: `door_work` bytes at 0x9765a0
  (0x20 an automatic door, opened by `Door_move` within 30 units; 0x80 locked).
- **Tutorial screens** ("TUTORIAL: Encounters", "Return to game") close on START, not CROSS: after 20 s without
  control the bot presses START. In the field START opens the camp menu (game mode 1): the bot closes it with
  TRIANGLE (CROSS picks in it). A door's message ("You need the "BioCorp ID" to unlock the door.") re-read with
  CROSS while facing the door reopens at once: control never comes back, so a script reads it once.
- **Battles** (game mode 3) are game00's (`Game_battle`, phases from the table at 0x10777f0: battle_init, put, turn,
  phase, move, comnd, select, action, loop, demo, end; its work at 0x550ee0, +0 the phase). The units (`Bpe_ptr_get`):
  the party's 0..2, 0x1c0-byte records at 0x5508e0; the enemies' 3..12, 0x220-byte records at 0x54f3a0
  (`btl_enemy_count`'s table). Byte 0 bit 0: alive; x +0x10, z +0x18. The unit acting: the pointer at gp - 0x6e1c
  (0x2bb154; `_gp` = 0x2c1f70). The bot moves the acting party unit toward the nearest live enemy until within 8
  units (held by the turn's move range, the ring drawn where it began), attacks within 12 (CIRCLE: LV1 attack, its
  skill list, its target), and ends the turn with under 10 AP left, held out of reach, or after 10 s. The battle work
  says when: +0 the phase (4 move, 5 a command, 6 a target, 8 loop, 9 demo, 10 end), +1 the command (`battle_comnd`'s
  table at 0x10778f0: 0..2 the attacks, 6 Turn End, 9 run away, 10 pass), +2 its step (2: waiting for the pad).
  From the move phase waiting, TRIANGLE opens Turn End's list (End move, Skip order, Reset All, Cancel) and CIRCLE
  picks End move (command 6); pressed blind, the TRIANGLE was lost in an attack's animation and the CIRCLE slashed
  the air. The enemies' turns are left alone; the results (phase 9 and on, the unit acting still an enemy when it ran
  away: "Duke Leader is all alone and feels scared") are read on with CROSS. Nina's attacks are Magic Circles, set on
  free ground ("Can't set Magic Circle. Space already occupied." over an enemy): she only ends her turns, and a
  target select (phase 6) that does not resolve in 2.5 s is cancelled with TRIANGLE. Lin shoots: her reach is 40.
  A turn's start (phase 3 and before) resets the bot's turn, the same member's next turn too.
- **The dragon** (Ryu's awakening at the station, T006): his turns go from phase 3 straight to an action (7) that
  spends all his AP, and he acts again while any is left. The infinite AP cheat leaves the dragon's AP alone (the
  battle work's +0xc bit 0x4000 and his unit's form 4 at +0x114, see the Cheats), so a script can keep it on: from
  `s22_t006.state` with `cheat ap on` the battle is won as without it.
- **Crates and barrels** are not in the walls: held a second in a dungeon, the bot attacks (CROSS) and they break.
- **Danger Rooms**: a room whose doors lock (`door_work` bit 0x80) with "! EMERGENCY" and a red light once its enemies
  are met; they open when every enemy of the room is beaten. The `clear R` step walks to the nearest map enemy
  (`Hito_w` kind 3) within R of where it began, field-attacks it (CROSS) and fights the battle, until none is left.
  X014's room by the way to X011's lower part (door 5006 at (305, 1150)) is one: its five enemies beaten (`clear
  220`), the door opened. X02D's, before the lift to LowSector, too (doors 5003, 4003, 5000).
- **Battles' scenes**: a scene inside a battle (Zeno's words after Asimov) waits on a message while an enemy is the
  unit acting: an enemy's turn over 10 s gets CROSS each second. START, which closes the early dungeons' tutorials,
  opens a scene's pause ("Skip scene") later: the bot presses it only before chapter 16. A battle held at a turn's
  start (phase 2) over 10 s is a notice over it ("Victory Conditions: Eliminate all enemies while protecting Nina.",
  "Return to game") or a scene's message on a party unit's turn ("That child is proof of the government's dark
  deeds!"): CROSS and START, one each 2 s.
- **Battles' walks**: a unit walks to its enemy along the field's planner (A* through the area's walls), replanned
  every 2 s: straight at it, Ryu stood behind Nina's bed. An enemy that still holds a unit back is left for the next
  nearest. Lin walks to 20 units (at 29.5 her shot did not go off), shoots within 40.
- **Objects in the way**: the planner keeps away from `Mono_w`'s objects (0x160 bytes at 0x7f3fa0, kind 3: crates)
  as from the people.
- **A turn that cannot end**: over 15 s in a turn's move phase ("Cannot end move. Space already occupied.": the unit
  stands on another's place, its attack refused too), a step away from the nearest enemy, half a second every 5 s.
- **Menus' answers**: a talk's menu opens only after CROSS on its question ("Want to use that bed there?": "I need
  rest!" / "Not now..", the cursor on the second): `play`'s UP comes too early for it; explicit `press` steps (CROSS,
  wait 70, UP, wait 20, CROSS) answer it.
- **Lifts and ladders** are lines too, not crossed: crossing one of kind byte 0x22..0x25, 0x28 or 0x29 only shows a
  caution (`plmove_main` calls `Pl_caution_req`; 0x26 is ignored, the other 0x2N warp at once through `Pl_warp_set`).
  The ride starts on the decide (CROSS) facing the line: `Pl_decide_scr_check` puts the leader in move state 0xe (the
  elevator, `plmove_elevator_w`: 0x24/0x25, 0x28/0x29) or 9 (a ladder: 0x22/0x23), whose end is the line's warp. The
  `exit` step presses CROSS across the exit's middle, so it rides them. X02D's lift (2801) walked onto from its side
  did nothing until Ryu stood short of the line, facing it.
- **A warp that is the story's choice**: a `warp_tbl` entry 0xF00N (`Pl_warp_set`) names list N (the area header's
  +0x44: list pointers), records of 0x14 bytes: a scenario flag, the area (+4), where one arrives (+8, +0xc, +0x10);
  the first whose flag is set (`Sce_flag_chk`) is taken, the flag -1 ending the list. X02D's lift: flag 0x48 to
  LowSector (T001) at (640, 320), else T008. The bot's `exit` takes any of a list's areas.
- **The story's flags** (`Sce_flag_chk` / `Sce_flag_on`): bits at 0x766ac0 (flag n: word n >> 5, bit n & 31). An area's
  `area_init2` reads them to pick its scenes. LowSector (T001) arrived at from the BioCorp Labs entrance (X02F):
  flag 0x5a set and 0x58 not, the gas trap (event00; its end sets 0x58); then 0x5b. 0x5a is set by X02F's `pjump0b`:
  the card reader by the ID door (a person record at (538, 578), talked to: "the ID voided"), not the door itself,
  whose CROSS gives only "You need the "BioCorp ID" to unlock the door.". The ID door is game00's `D_id_door_lock(0x303,
  ...)`: locked, its line made an event line (0x40), until flag 0x303; its event (`Scex06`) opens it when the key list
  holds the ID (`Treasure_check`). After the gas trap the ID is on a Ranger lying at (588, 210) in LowSector (a person
  record, talked to: T001's `pjump04` gives key item 1 with `Treasure_get`, sets flag 0x5d, and moves the story to the
  next chapter; `pjump21` then removes him). Given instead by the item cheat, the door opened but the story stayed in
  its chapter: the scenes after it (the operating theatre, the Storage ambush) never came, and the bot climbed on to
  doors that want IDs of later chapters (X038's, the IndZone2 ID).
- **The story's chapter**: a byte at 0x7669d8 (16 from LowSector's arrival). An event moves it on by writing 0x8000 |
  the next chapter into the u16 at 0x766a2c; `Scenario_init` (an area's load) takes it then. The towns' scene checks
  (`sce_checkNNN_tbl`, NNN the chapter) and `Sce_pos_check2` (scenes started by where the leader walks, through the
  table at 0x2aec50 by chapter) read it.
- **The fairy's door** (X02F's second small room, 4001 at (50, 600)): its line is an event line (0x40) until flag
  0x40a; its scene ("Why won't this open..?", "I'm pushing as hard as I can!", "You hear a voice from the other side.")
  is X02F's `pjump0c` (Scex event 7, then a warp back into X02F at (50, 588)), and ends on a choice, "Leave door" /
  "Open door", its cursor on Leave: CROSS alone left the door shut every time. "Open door" (DOWN, CROSS): the fairy
  behind it, her "No thanks!" / "What is it?" (asked again until the second), her Fairy Drops, and the Fairy Colony
  (area 0x2000, the room-building screen), whose first visit sets 0x40a (e000's `area_init2`): the door is open from
  then on. `tools/bot/fairy_door.bot`, from the route's checkpoint r1_x02f (chapter 17). The answers are explicit
  presses (CROSS, 1.5 s, DOWN, 0.5 s): `play`'s DOWN comes before these menus take input.

The opening, played this way from the first save (Ranger HQ 1F, T007): out of the locker rooms to T008; the guard
("Captain Zeno is waiting for you"); Bosch at Zeno's door, the briefing (the high-speed lift, BioCorp's cargo), "No
Questions"; the Ranger in the office (bait and bombs); the guarded door, now open, to T009; T00A; the lift port's
stairs, where Bosch joins and leads; X010's tracks (`tools/bot/opening.bot`). Then by hand-made steps: X010's shutter
(CROSS at it), the encounters tutorial (START), three battles (Dukes and Nuggets, won under the HP/AP/one-hit cheats),
out to X036. On (the steps' areas by the warps' hex ids): X036's lift to X011's upper part, X014 and its Danger Room
(`tools/bot/x014_danger_room.bot`), X011's lower part and its lift to X085 (-1019 m), BioCorp (T002: the Genic
Processor, twice), X086, the Genic Accumulator (X035, -1000 m), T01C, where the lift train leaves: its events run on
through T005 (Trinity's attack, the fall) to the wreck, Ryu alone; the waste shaft (X000), the Cyclops (the first
boss), Nina joining, X032, X033, X034 (Lin joining), X001, EndSector (T000; its 8-unit walkways need the 2-unit grid),
the station (T006: Bosch's betrayal, the dragon's awakening and battle), X00E, X00F (a Stinger), X02C, X02D (-1120 m:
its Danger Room, `clear 220`; the lift, "Lift: LowSector 4"), the Regents' meeting on the ride, LowSector (T001), the
BioCorp Labs entrance (X02F: the card reader), the gas trap back in LowSector (three Ranger lieutenants, Nina's
purification), the Ranger carrying the BioCorp ID, the ID door, BioCorp Labs (X016, its lift up to X017, X018,
X02A at -990 m, X013), X047 (Patrollers and their Bouncers), its ladder (0x22) up through the cold levels: X048, X049,
X04A (an icy Danger Room, a Howling), X04B, X01A, X002 (-890 m). Each leg is one `exit` to the next area's id: the lifts
and ladders are ridden the same way. That first climb ran with the story stuck in chapter 16 (the BioCorp ID given by
the cheat): replayed from the Ranger who carries it, the chapters move on (17 by X02F, 18 by X02A, 19 in the cold
levels), the Frozen Road 3F's Danger Room is cleared (`clear 150`), and leaving X01A toward X002 brings the Storage
arc (chapter 20): the Rangers' ambush, Asimov (its Annexes beaten, its hits for 0: the one-hit kills put it to 0 after
30 s at 1), Zeno and two Mage Captains, the scenes after ("I just want to help Nina!"). Then the Industrial Zone (chapter 20): X012's lift to X004 (by X003 round its locked door), X004's Danger
Room (`clear 200`), its lift up to IndustTwo (X038, -860 m): dead Rangers, the control room's two locked doors ("You
need the "IndZone2 ID""), and Tantra, at (481, 460) once story flag 0x89 is set: X038's `pjump00` sets it, and only it, called
by the Ranger's body at (593, 512) when examined (first found by setting the flag by hand, `flag 89 on`, with a lift
trip to reload the area; examined, no reload is needed). Tantra talked to: his battle, won (flags 0x8a, 0x8b); his card
where he fell, (465, 460) ("Pick it up?": key item 3, the IndZone2 ID; flag 0x8c; a body stands on the other spot,
(441, 460), whose talk leaves a message open), the north door open, X039 (-850 m, chapter 23):
`tools/bot/tantra.bot`, from X038's arrival. X039's lift up to X03B (-840 m), its east door (a battle on the way),
MidSector Mall (T00C, chapter 25). MidSector Borough (T013), the Old Trade Sector (X008: the east way blocked, its
optional sealed room; the west by 2302, a zombie's battle, "Zombie will only vanish when its host does."; X009, X00A's
north door 2101 to the story's choice 0x1017), Trinity HQ (T023, chapter 25): Lin's "we do have to maintain a certain
level of secrecy..", Nina in the treatment room. Mebeth's scene: `sce25_pos_check2` (game00 0x1015cf0) in T023, in
`Grid_id_get`'s cell 13 (300-unit cells, x / 300 + 6 * (z / 300)), x 537.6 .. 562.6, z >= 799.9 (south of the door
5106), flag 0xd1 clear: sets 0xd1 ("Would you risk her life.. Your choice, Ryu.."). The barracks (west room): the
operative at the desk (244, 746), "I need rest!": Lin's scene, chapter 26, Nina's ward (area 0x44): a battle with its
notice, Trinity operatives, two more from the hallway. After it Mebeth's key (key item 4, the M-Key; chapter 27, T014).
Lifeline: T014's east door to X005 ("Lifeline LowSector", -800 m; its D-Ratio doors 4000 / 4001 stay shut: the way to
X00C is the farther exit, by door 5008, `exit 000c 30000 far`), X00C, X006 (a lift, kind 0x28, to X007), X007,
X02E: rebuilt Bosch ("Rebuilt Bosch is gradually losing control..", won under the cheats) and the scenes after.
Its lift up (2400) to X046 (TopSector Junction), the door ahead to T00F (TopSector), its door 2600 to Power One
(X01B, -660 m). The south way (X01D) has a Danger Room ("! EMERGENCY", cleared) and then held Ryu by its crates on
the way to its lift; the north way: X01C's lift to X015, its lift to X045, its door to the roof (T016, area 0x1010,
chapter 29). The roof's scene: `sce29_pos_check2` (game00 0x1028b40) wants x 720..722, height (0x7fc2b4) -18..-14 (up
the stairs), z 786..795, flag 0xf3 clear: Lin ("I-I'm not doing it for you..!"), Deamoned and his battle (16002 XP),
chapter 30; his key where he stood, (770, 750): "Obtained D-Key." (key item 5).
- **Magic squares** (teleporters): floor triangles, not lines. The collision block (0x7fcc10: +0 vertices, +8 the
  segments, +0x10 / +0x14 the special triangles, 8 bytes: three u16 vertex indices, +7 an attribute); the decide (CROSS)
  standing on one of attribute 0x21..0x24 (`Pl_decide_scr_check`: `Nearest_poly_attr`, 0x1699d0) puts the leader in
  move state 18 (`plmove_msquare_warp`, 0x14f8e0), the warp. Power One's roof's at (820, 748) once Deamoned is beaten
  (t016's `area_init` lights it with flags 0xf3, 0xf4) to T017 (Centre's arrival, 0x1011); Centre's rooms are joined
  by them (one-way): X01E's at (1232, 50) / (1232, 250), X01F's (1232, 350), X021's (1232, 170) to X028, where Cupid's
  scene and battle play (chapter 32); his key at (165, 128): "C-Key" (key item 6). X028's two: (110, 30), (210, 30).
  X028's left (110, 30) to X023, its (1232, 350) to X029 (-400 m): Yezuit's scene and battle by the pool table
  (chapter 35); his key at (160, 120): "A key the regent was carrying..", "J-Key" (key item 8). The four keys held
  (M, D, C, J). The scratch `pads.py RAM` lists an area's.
- **To the surface**: X029's square (160, 32) to the Regents' conference room (T019, 0x1013), its (140, 90) to the
  Cemetery (T030, 0x101e): a monolith examined (733, 1033): the keys go in (chapter 35); the red monolith past the
  stone door (781, 858): the seal (chapter 36), Arma / Leo / Jaju there; its door to T020 (0x1014): the Geovator's
  controls at (505, 478), "Press the switch to activate it?" (the menu after CROSS on the question, its cursor on the
  second answer: UP, CROSS). Elyon (T011, 0x100b; his 20-turn battle won under the one-hit kills), 0x1016: Bosch,
  Bosch bonded with a dragon (both won), the last battle with Chetyre (area 0x84, chapter 37): she stays at 1 HP (of
  100000): only the dragon's D-Breath reaches her, as the D-Counter nears 100% (the scripted beam clash, then the
  ending, the credits, "CONGRATULATIONS!", chapter 38).
- **The battle menu's pages are held, not turned** (`btl_move_000_20`, game00 0x10198e0): R2 held (the pad's held
  word 0x7fd9cc, 0x200) shows the special page (D-Breath / D-Charge / Cooldown), L2 held the items'; the pick (CIRCLE,
  the triggered word 0x7fd9d0) is read while it is held. The commands: `battle_comnd`'s table at 0x10778f0 (5 the
  special). D-Breath then asks for a target (phase 6, "Select a target."): a fresh CIRCLE, held: "Increases damage for
  as long as the O button is held!", the D-Counter (0x7657ac) climbing 0.05% a frame. The bot's `dbreath N`: at the
  move phase, R2 held, CIRCLE half a second later; at the target, released 20 frames, CIRCLE held N frames
  (`tools/bot/chetyre.bot`: 3000, from the battle to the ending). Short taps of L2 / R2 did nothing (the first tries).

## A battle without cheats, turn by turn against PCSX2

The route's battles run under cheats; this compares one without any, number for number, with PCSX2: Tantra in
IndustTwo (X038), from a quick save beside him (`tools/bot/tantra_seeded.bot` in the port,
`tools/pcsx2/pcsx2_seeded.py` in PCSX2). Each side logs every change of the battle's phase or acting unit with every
unit's HP, and the two logs are diffed.

Making the same battle happen on both took three things:
- **The random numbers.** There are two generators. newlib's `rand` (0x201c50, a 64-bit LCG) is answered natively by
  the engine (`Libraries::rand`, the same generator), so its state is the engine's, not the game's `_impure_ptr + 0xa8`.
  The damage instead uses the game's own `Rnd` (0x156470: x * 5 + 1 at 0x2bb1d4; `Rnd2` takes its low 31 bits).
  Both are drawn on almost every frame, menus' waits included, so a press a frame later changes every roll after it.
  Both sides therefore pin both generators, at each frame's start, to splitmix64 of a digest of the battle's state:
  FNV-1a over the phase, the acting unit, every unit's HP and the party's AP (`BOFDQ_BOT_SEED=1`). A first version
  seeded with a count of the battle's changes instead, and one PCSX2 run then missed a state that lasted a single frame
  ("phase 3, unit p1" between Nina's turn and Tantra's). From there its count stayed one behind, and every roll after
  it differed. With the digest, the same state gives the same seed whichever frames a side saw.
- **The turns.** The party's choices are made from the battle's state alone, never from how long a menu has waited:
  an attack when an enemy is within reach and 10 AP are left, otherwise a walk toward the nearest enemy (the stick on
  8 directions, so C++ floats and Python doubles pick the same) or the turn's end. A press may come only 60 frames
  after a change and never during an attack. A press inside an attack chains the next one, and the hit then depends
  on the frame it came in. The port against itself, with presses 45 or 100 frames after each change, plays the same
  battle to the HP (212 changes, to the results); with the digest seed, Tantra standing at 45 and 60 frames: 133
  changes, the same.
- **PCSX2's frames.** PINE reads and writes memory while PCSX2 runs, with no frame sync. PCSX2 emulates a frame in a
  burst and then waits for the next vblank: each frame's draws come as one or two bursts (gaps up to 7 ms), then about
  13 ms of quiet. The script wrote the seeds and the pad once nothing had changed for 8 ms. (The counter its vblank
  handler keeps at 0x2bb2c8 does not tick there.) Now the frames come from the game itself: the in-game pin (below,
  X010) counts them as main goes into the vblank's wait, and the script steps on each new count, while PCSX2 holds
  main in that wait. The count also shows the frames the script missed (60 or so in a battle's run: their seeds not
  written, harmless so far) and the steps that ran past a wait (0 to 2).

Tantra, the party standing (`--stand`, `BOFDQ_BOT_STAND=1`): 133 changes, **identical on both sides**. Matching
were Tantra's moves and his hits (11, 6 and 10 HP on the three at a round's start, then 59 on Ryu, 100 on Lin, 75 on
Nina, ...). So were Lin's death at change 74, Ryu's at 100, Nina's at 132, and the party's end at change 133. (The
count-seeded version before it: 120 changes, identical too.)

With the party walking (out of reach: toward the nearest enemy on the stick; the count-seeded run), the two sides
match for 140 changes:
Lin walks into range and shoots Tantra from 1300 down to 1215, his hits on the party are the same, and so are his
heals. Then they part, and not because of the game. The virtual pad reaches PCSX2 with a delay of a frame or so, and
Lin's first walk lasted 9 frames there against the port's 8, plus a little more after the release. She stopped 0.8
units further on ((442.4, 465.3) against (441.6, 465.2)), having spent 1 AP more. Every shot costs 10 AP, so after 13
shots she has 9 AP left in PCSX2 against 10 in the port. The policy (an attack needs 10) then ends her turn in PCSX2
and shoots in the port, and the two battles differ from there. Each turn's decision, with the unit's position, the
nearest enemy's squared distance and the AP, is logged on both sides ("decide: ..."). The party's starting places
also follow where Ryu stopped on the field, which the stick's timing sets to within a unit: Nina at (427.4, 451.6) in
PCSX2 against (427.5, 451.7), and at (427.8, 451.7) with Ryu sent 2 units aside. This was harmless standing, but a
walk's distance cannot be made the same through a virtual pad. Exact walking would need the pad's input written in
PCSX2's memory, frame by frame, as the seeds are: it now is (X010 walking, below).

A battle the party wins, for the rewards: X010, Ryu and Bosch against three wanderers (`tools/bot/x010_seeded.bot`).
Its enemies roam and never come to a standing Ryu, and a walk to them reaches them on different frames on the two
sides, so the battle is started without input. The quick save puts Ryu back at his place. On that first frame, both
sides put the three wanderers at fixed places and Ryu on one of them (the bot's `touch`, `--touch`/`--fix` in
PCSX2), and the contact starts the battle 59-60 frames later on both. (Without the fixed places, the wanderers stood
differently in a PCSX2 run: its frames during the load are not all seen, so some of the field's rolls are not
pinned.) Each side also logs the outcome on the first frame back in the field ("rewards:": each member's level
(+0x1e), EXP (+0x20), HP and stats (+0x64..+0x70), and the words of the items and counts a won battle changed, found
by a diff of the memory before and after one).

The first run matched for 48 changes: the enemy's hit on Ryu (120 to 92), and Ryu's four hits killing an enemy (90
to 71, 51, 31, 11, 0). Then a different enemy acted first (e0 in PCSX2, e1 in the port). Two causes, both found by
dumping the same memory on both sides at chosen changes (the bot's `BOFDQ_BOT_DUMP`, `--dump` in PCSX2) and diffing:

- The turn order. The battle's turn list (battle work 0x550ee0: +0x68 the index, +0x69 the count, +0x6a.. the units,
  0x80|unit for an enemy) is sorted by speed in `mv_seq_set` (0x1026cf0), ties to the lower index. An enemy's speed
  is its stat (+0x70) times a percentage (+0x188) that `bem_set_comn` (0x1032aa0) draws as `rand() % 10 + 95`.
  `battle_init` (0x10174e0) seeds `rand` first: `srand` of main's frame counter (gp - 0x6d94, 0x2bb1dc, a u16 that
  `main` adds 1 to after each `vsync_wait`). The counter counts the frames since the boot, which the two sides do not
  share (PCSX2's presses go by time): 0x5b2 in the port at the battle's first change, 0x5b5 in PCSX2, and `srand`
  then took 0x5fd and 0x600. srand(0x5fd) gives the speeds 96, 101, 96, srand(0x600) 100, 101, 103, PCSX2's, which `BOFDQ_RAND_TRACE=1` confirmed call by call in the port. The touch
  now also sets the counter (0x1000) on both sides. The turn order then matched, and the rewards and the HP left at
  the end as well.
- The wanderers. From change 102 on, Ryu's attack hit e2 in the port and e1 in PCSX2: the game's attack goes for the
  nearest enemy, and Ryu stood at (1140.9, 520.4) in the port, (1140.4, 520.9) in PCSX2. At the touch, every dumped
  word matched (save a float's last bit). But during the 59 frames before the battle, the wanderers move, and PCSX2's
  script saw 55 of the frames: the rolls of the 4 it missed were not pinned. So by the battle's first change, the
  wanderers stood a unit apart, and the party's places with them. With the wanderers' records (Hito_w 2..4) copied
  from the port's dump at that change (an option of the script then), all 141 changes were identical.

The fix pins the field inside the game, as an outside script only writes in the waits it sees.
tools/pcsx2/pcsx2_seeded.py puts a few words in free memory (0xfff00, checked empty) and points `vsync_wait`'s call of
the vblank's wait (0x124940, `jal 0x1011b0`) at them. They add 1 to a count (0xfef80: the words the script writes are
in a page of their own, as PCSX2 drops its compiled code of a page written to, and a write in the code's page while
the game ran it crashed or hung PCSX2), and outside a battle (the mode,
0x7fd76c, not 3) set both generators to the field's seed, 0 (rand's state at `_impure_ptr` + 0xa8, Rnd's word at
0x2bb1d4), then jump to the wait. That call is the port's frame boundary: the pc at `host.onFrame`, where the bot pins,
is 0x1011b0 on every field frame but the boot's (frames 269-512, pc 0: no thread running; `BOFDQ_BOT_RNG=1` logs
them). Two tries before it failed, each on one battle:

- At main's call of `Rnd` (0x1248b0), after the vblank's wait and the top of main's loop: X010 matched, Tantra's
  battle differed from Tantra's third hit.
- At 0x124940 with the script still finding frames by their bursts: Tantra matched, but in X010 the battle began
  1387 frames after the touch instead of 59. With the generators zeroed at each frame's end, the script's quiet
  could fall in the middle of a frame, and a touch written there did not take: the wanderer roamed into Ryu much
  later. The count fixed it: the script steps when it changes, main then in the wait.

With it (2026-12-04), one script for both: X010's 141 changes identical, with no copy, the battle 59 frames after
the touch, the rewards and the HP left at the end the same; Tantra's 133 identical. At X010's battle's first change
the dumps differ, outside main's globals (buffers, counters), in three floats of hito 4 (+0x134 and +0x140: 2^-21
in the port, 0 in PCSX2; +0x148 by its last bit), the PS2 FPU's rounding against the PC's, which nothing after
depends on, and in 0x550fbc (the spell clips' cache, which the port forgets itself: PR #3).

The rewards: 8 EXP to Ryu and Bosch, Ryu's level 2 with its HP (120 to 126) and stats, and the items and counts.

**Walking, exact (2026-12-04).** The port's walk is decided frame by frame from the unit's place (the stick toward the
nearest enemy until within reach), so PCSX2 has to see every frame and get the stick on the same frame as the port.
Two options of the script do it:

- `--lockstep`: the pin's words wait, in the vblank's wait, until the script has written the count back (0xfef88)
  after its step. No frame is missed (60 or so before, in a battle's run), and PCSX2 runs as fast as the script.
- `--game-pad`: the pad's report is written in the game instead of going through the virtual pad. pad_read_ctrl's
  call of libpad2's `scePad2Read` (0x12840c, its one call: player 1) goes through a second cave (0xffe00): after the
  read, if the script has set 0xfef90, the 18 bytes at 0xfefa0 go over the game's buffer (0x2c4860). They are the
  report the engine's `scePad2Read` makes of the port's bot pad: the buttons (2 bytes, active low, libpad's bit
  order), the right stick centred (0x80, 0x80), the left stick, and the 12 pressures (255 for a held button). The read
  comes before main's `Rnd` and the vblank's wait, so a pad written in a step is read on the next frame, as the
  port's bot pad is.

X010 with the party walking (`x010_seeded.bot` without `BOFDQ_BOT_STAND`, the script without `--stand`, both
options): 154 changes, **identical**, the 25 turns' decisions (place, distance, AP) the same, and the rewards and HP
left at the end too. Standing with both options: the 141 changes, identical as before. Tantra with the party walking
(`tantra_seeded.bot` without `BOFDQ_BOT_STAND`, `--to 481 460` without `--stand`, both options): 296 changes to the
party's end, **identical** (140 before, through the virtual pad), and the 43 decisions (action and AP) the same. Only
the logged squared distances differ, by 1: the field's walk to Tantra is the port's `talk` on one side and the
script's `--to` on the other, which leave the party a fraction of a unit apart, never enough to change a turn.

## A route leg replayed in PCSX2, frame by frame (2026-12-05)

The port's bot plays a leg of the route; PCSX2 gets the same pad, frame for frame, and each side logs the game's state
on every frame. The leg: route leg 05 (tools/bot/route/s4.bot: Ranger HQ to T009, walks, a scene, three areas' loads),
from a quick save made at the checkpoint s3_ranger7 (the camp menu's Quit, `dumpcard`: Ryu at (141.06, 316.15) in area
0x1008). tools/bot/s4_replay.bot loads it from the boot (the Temp Data, as `tantra_seeded.bot`) and plays the leg.

- **Frame 0.** The bot's `sync X Z [N]` waits (at most N frames) for the first frame Ryu stands at (X, Z) in a loaded
  area (not 0 or 0xffff) out of mode 3; it sets main's frame counter (System_timer, 0x2bb1dc) to 0x1000, as `touch`
  does, and that frame is frame 0. PCSX2's `--sync X Z` does the same on its side.
- **The pad.** With `BOFDQ_BOT_RECORD=<file>`, the port writes from frame 0 a line per frame, `K buttons lx ly area`:
  the pad set at frame K (read by the game in frame K+1) and the area after frame K+1. PCSX2's `--replay <file>`
  (with `--lockstep --game-pad`) writes line K's pad into the game at its frame K.
- **The loads.** An area's load takes PCSX2 7-24 frames longer than the port, and not the same from run to run (the
  disc's timing). The script holds the record's frame while PCSX2 is still in the old area and the port is in the new
  one, and skips ahead if a load is shorter; it logs each one ("load: area 1009 at the port frame 758, 11 frames
  later"). The pad during a load is ignored by the game, so nothing is lost. The script's frame N is the port's N.
- **The state.** Both sides log, before the generators' pin: every frame, "watch N: area, mode, Ryu's move state, his
  place, the camera's yaw, the chapter"; every 30th, "state N:" with the save work's hash (0x765340, 0x1cc0 bytes),
  main's globals' hash (0x2bb000, 0x400 bytes) without the platform's own words, sv_dir, Particle_no and the people
  (kHito: each one's kind and place). tools/pcsx2/compare_replay.py compares the two logs (floats within 0.01, the
  rest exactly).

The platform's words in main's globals, named from the ELF's symbol table (24186 symbols): the pointers into the
drawing's double buffers and their indices (fade_buff_ptr 0x2bb104, Moji_pkt_ptr 0x2bb1b0, Trans/Prim/Dmatag_buff_ptr
0x2bb1e4-0x2bb1ec, Disp_idx 0x2bb1fc, Dbl_buff_idx 0x2bb200, navi_buff_ptr 0x2bb2c0, packet_ptr), counters the
platform drives (RotateSignal 0x2bb110, the sound effects' se_use_jlc_num and se_index_cnt 0x2bb120-0x2bb124, the
disc's Cd_vram_w_cnt 0x2bb17c and Cd_buff_index 0x2bb180, System_timer, vblankCount 0x2bb2c8, pbar_cnt), the
kernel's and IOP's handles (Intc_flag, Dmac_flag, video_dec_th, ret_th_id 0x2bb2f0-0x2bb2fc; gEEComRecieveTHSemaID and
THID, gAdrIOPStat, gTransDmaDataEEToIOPCueNo 0x2bb36c-0x2bb380), Particle_no (0x2bb138, logged apart), sv_dir
(0x2bb224, a float: logged apart) and sv_joy_ang (0x2bb228, a float: its last bit, the PS2's rounding). The
globals' hash leaves them out; `BOFDQ_BOT_RECORD_DUMP=DIR:N,...` and `--dump DIR N...` write the save work and the
globals at frames N for a diff.

Leg 05, 3891 frames (the port deterministic: three runs, the same record): before the loads were held, the frames
differed from the first load on (the port in 0x1009, PCSX2 still in 0x1008). With them held, every watch line and every
state line's save work, people and places matched; main's globals differed only in the words above.

The particles (Particle_no: Generator_move emits into Particle_w, Particle_move ages them) are the one thing that
differs, and on PCSX2's side alone: the port's counts are the same on every run, PCSX2's change from run to run. Over
five PCSX2 runs, area 0x1009's count matched the port's in three (15 or 18 particles; 10 in the others, over frames
990-1110), area 0x100a's in two (18 and 9; 13 and 6 in the others, over 1350-1590 and 2940-3120). main's globals
differ only on those frames (sort_no, the draws' sort count, follows them), and nothing else follows from them (the
save work, the people, Ryu the same). They likely start during an area's load, whose length in PCSX2 is the disc's
(not the same frame count for the same lengths, so the load's timing within a frame too).

The last run (2026-12-05), isolated (`--game-pad`: no virtual pad, beside two other sessions' PCSX2s): the 3891 frames'
watch lines identical, the 129 state lines' save work, people and places identical, main's globals identical but on 6
of the particles' 16 frames.

### A leg with its battles (2026-12-05)

Route leg 08 (tools/bot/route/s5x.bot: X010 to the X036 lift) with cheats off, from the quick save of x010_seeded.bot
(tools/bot/s5x_replay.bot): the bot's `exit` walk meets the wanderers, and each battle is fought as the seeded
comparisons fight theirs (BOFDQ_BOT_SEED=1: seededTurn's decisions from the battle's state alone, the generators
pinned by the state's digest on every battle frame, on both sides). Three battles on the way: two won (8 EXP, then 17),
the third lost (Ryu at 0 HP, the game over, nothing to compare). The leg compared: its first 19000 frames (the walk,
both won battles, the walk between). The port gives the same 19000 frames of pad on every run; PCSX2 logs each battle
change ("battle N:", every unit's HP) and the rewards as the port does, and compare_replay.py compares them in order.

All 329 battle changes and both rewards lines identical (each unit's HP after every action, the party's levels, EXP,
stats and items). What differs is when: an enemy's turn start (its phase 3, until phase 4) lasts 87 frames in PCSX2
and 102-135 in the port. The enemy's route search (Route_check, 0x1dcf80, and its route_ck* steps) is spread over
frames by the hardware's timer: each step reads Timer 0's count (0x10000000: scanlines since the frame's start) and,
once it is 193 (0xc1) or more, saves its state and goes on next frame. Dumped 40-85 frames into e2's first turn start,
the two sides differ in nothing but Route_Vcnt (0x2bb128, the count read: 193 in the port, 151 in PCSX2) and
Route_data_max (0x2bb12c, the search's progress); the save work, the disc's words, the rest of main's globals the same. The engine's Timer 0 counts from its cost model
(fixed costs at calls and branches), PCSX2's from its own EE cycles; in the route search the port's estimate runs
about 1.2-1.5 times PCSX2's, so it does less each frame. The search's result is the same (the enemies' actions and
every HP after them), only its frames differ. So the camera's cuts (yaw), the party's next turn and some sampled
frames' save work and globals come at other frames on the two sides; the party's presses being the port's, its menus
wait a little longer in PCSX2 (the port's press comes when the port's menu came), and the two meet again at the next
action. The attacks' animations differ by 1-5 frames, the victory's results by a few. Which of the two a real PS2 is
nearer is not known (PCSX2 does not time the EE's caches either). (Since then the route search's count is the port's
own, and the turn starts are PCSX2's to the frame: "Frame timing" below.)

### Frame timing (2026-12-05)

The battles' frames, after their turns: why an enemy's turn start lasted 100-180 frames in the port and 67-104 in
PCSX2, and what is left.

**The route search's count.** main (0x124820) restarts Timer 0 each frame (T0_MODE 0x8b: the hblank clock; T0_COUNT
0, before swap_dbl_buff), and the route search's steps (route_ck000..route_ck040, 0x1dd220..) read it at 13 places:
ten compare it with 193 (0xc1) and, at or past it, save their place (0x51e59c, 0x51e598, 0x51e5a0) and stop for the
frame; three (0x1ddd88, 0x1de524, 0x1def58) only store it in Route_Vcnt (0x2bb128) as a search starts. Nothing else
in the game reads Timer 0 or Route_Vcnt. With `BOFDQ_FRAME_PROBE=1` (the engine's cycles and checkpoints at the
restart, after Ot_draw and Pad_read, at each Route_check and each of the 13 reads): the search is entered about 34
lines into the frame and makes about 300 reads and 10-15k checkpoints before the engine's count reaches 193, a
third of PCSX2's work a frame. Two reasons, both the engine's time model (BozoEngine docs/specs/calllog.md): its
fixed costs (32 cycles a backward branch, 8 a call) are coarse, and a read of Timer 0 giving the count it gave last
time is charged a whole scanline at the next checkpoint (a polling loop's, made for `while (T0_COUNT < n)`), which
the search's 300 reads trip again and again.

The port answers the 13 reads natively (runtime/bofdq_port.cpp, `routeTimer`): 2.5 lines per 1000 checkpoints
since the restart, held at 0xffff. Calibrated on Tantra's battle (8 enemy turn starts, PCSX2's every run: 92 99 67
98 98 74 104 67): K = 2.50 gives 92 99 67 98 98 73 104 67, all 216 changes still identical; 2.52 gives the 74 but 105
for the 104; with B (lines added), (K, B) = (2.44, 4), (2.40, 8), (2.56, -4) and (2.60, -8) also give the 73. `BOFDQ_ROUTE_K` and
`BOFDQ_ROUTE_B` set them, `BOFDQ_ROUTE_TIMER=engine` reads the engine's timer as before. The words the search keeps
(Route_data_max, 0x51e59c..) do not match PCSX2's frame by frame (its count is its own EE's cycles); the frame the
search ends in does.

Route leg 08 with the model, its record replayed in PCSX2 (`s5x_k250.rec`, 19000 frames): the first battle's 164
changes and its rewards identical; every enemy turn start PCSX2 reached is the port's to the frame (87 87 87 87 87 82
82 87 87; engine timer: 123 135 135 134 133 102 against PCSX2's 87s). The first difference is change 244 (an enemy at
79 HP in the port, 78 in PCSX2): p1's hit came from another place, below. (The comparison needs PCSX2 to replay the
model's own record: the faster turn starts end the first battle 225 frames earlier, the walk after it meets the
second battle elsewhere, and its turn order is another. Against the engine timer's record it "diverged" at change 180
for that reason alone.) One PCSX2 run of the same record gave 80 for 78 at change 71 (p1's hit, same frames, same
state before it); the next two runs gave 78. (Explained later: a walk a frame short, "PCSX2's hit variance" below.)

**What is left: the disc's seeks.** Port and PCSX2 frames, replayed from the same record, drift only at the end of
an action (phase 8): PCSX2 later by 1-6 frames (changes 9, 21, 65, 95, 162, 175, 228, 233, 244), back in step at the
party's next press. e2's first action (battle work at 0x550ee0: phase 7, `battle_action`'s step +1 2, `bact_skill_020`
at +3 = 2) waits on `Cd_busy_check` (gp - 0x6dec bit 0) for its data: 6 frames in the port, 9 in PCSX2. The loader
(`Cd_work`, 0x75c580: +0 state, +0x10 the sector) goes from 2 (asked) to 6 (reading) in 1 frame in the port and 4 in
PCSX2: its first read is 0xa591e, 570000 sectors from the last (0x1a49f); the 64 KB reads after it take a frame each
on both sides. So PCSX2 charges the seek (about 3 frames for a long one), the engine's sceCdRead does not (its drive
time is charged to the caller as it returns; `CdState::timedCompletion` would finish the read later, but with it the
battle's start came 36 frames after PCSX2's, the action's wait still 6 frames). A seek model in BozoEngine's sceCdRead
(the distance from the last sector read) is the next step; until then the party's move phase can start a few frames
later in PCSX2 than in the port, so a replayed record's walk is cut short there and the two sides part.

**The seek model (BozoEngine PR #239, released in 0.7.26, on in the port).** The loader's state 2 to 6, in frames, against the distance
from the end of the drive's last read (PCSX2 with `--watch`, the port 1 frame each time):

| Distance (sectors) | PCSX2 | Port |
|---|---|---|
| 570,496 | 4 | 1 |
| 15,864 (3 loads), 15,728, 15,116 | 4 | 1 |
| 14,925, 12,618, 11,954, 3,159, 3,069 | 1 | 1 |

A long seek costs 3 frames (about 55 ms with the loader's once-a-frame `sceCdSync(1)`). A short seek costs nothing
visible, whatever its length. [TheBozos/BozoEngine#239](https://github.com/TheBozos/BozoEngine/pull/239) adds
`CdState::seekTime`, off by default. With it on, a read 15,000 sectors or more from the drive's head ends 55 ms
later: `sceCdSync(1)` is busy and the callback waits for the end, but the caller is not charged.

The 15,116 is the area's load after the save's (sector 0xb01ce from 0xac6c2, before the replay's sync; `--watch` logs
from the LOAD screen, "words -F:"): PCSX2 asked at its frame 538 and read at 542. The same run's other loads before
the sync do not all fit the rule. 778 and 7,873 away took 2 frames (+1), 702,827 away 6 (+5) and 681,380 away 5
(+4). PCSX2's own rule (pcsx2/CDVD: a 100 ms full seek from 14,764 sectors, a 30 ms fast seek from 16 sectors, plus
rotational latency and a spindle speed change that grows with the distance) does not show as such in these frames
either. 14,925 away cost nothing, and a full seek costs 3 frames, not 6. Its read-ahead may move its head; the
threshold is fitted to the frames. (Timed in ms, they all fit PCSX2's rule: the next section. The frames above are
the lockstep's, mostly two vblanks long.) Every read of leg 08's validated run seeks or not as it did there (that run's
build cut at 14,764; no read fell between).

Leg 08 run on a build with the model on (the engine worktree through `BOZO_ENGINE_DIR`, `host.libraries().cd.seekTime =
true`), and its record replayed in PCSX2:
- all 330 battle changes are identical in state;
- every change is on PCSX2's frame except three: +1 at 164 (the first battle's end), +1 at 175 (e1's action end) and
  -1 at 187, each back in step at the next press;
- the six action ends that were 3 frames early (changes 9, 65, 162, 175, 244, 329, from the record of the build without
  the model) are on PCSX2's frame.

Compare each side from its own "synced" frame: the seeks move the port's sync from 1644 to 1653. The port pins
BozoEngine 0.7.26 and turns the model on (`host.libraries().cd.seekTime = true` in runtime/bofdq_main.cpp). The
release build's leg 08 is the validated run's to the byte (the same record, the same battle lines); the engine-bump
checks pass: 180 boots with the movie skipped, X010's 141 changes as their reference, Chetyre's state to frame 669000.

**The seeks in ms: PCSX2's own rule after all (2026-12-05).** `pcsx2_seeded.py --times` puts the host's time on
each `--watch` line. PCSX2 keeps its emulated time to the host's (its frame limiter), also while the game waits in
the lockstep's step, so a load's lines give its length in ms. The loader's state 2 to 6, from the X010 save's LOAD
screen (`ldtime.sh` in the replay scratch, the record sr_55_19k):

| Distance (sectors) | Lockstep: frames, ms | No lockstep: frames, ms |
|---|---|---|
| 702,827 | 5, 132 | 7, 117 |
| 15,116 | 4, 116 | 7, 117 |
| 601,922 | 5, 115 | 7, 115 |
| 570,495 (after the sync) | 4, 117 | |
| 14,432 / 13,760 | 2, 49 | 3, 43 |
| 778 | 2, 51 | |
| 838, 709, 56 | 1, 33-34 | |

(The script polls once a frame: each figure is up to a frame long. Without lockstep it misses frames, so some short
loads have no line.) Every long seek is 115-117 ms whatever its distance, 14,432 away about 43 ms. That is PCSX2's
rule: a 100 ms seek from 14,764 sectors, 30 ms from 16, then the first read. The reads after it come at about
1 ms a sector in both modes (224 sectors in 217 ms from sector 0x4d4; 163 in 167 ms from 0xac05b), PCSX2's DVD
rate of 0.93 ms a sector plus the loader's poll. The engine charges 0.39 ms (`kSectorCycles`, 4x).

So nothing in PCSX2's loads is off its rule. What does not fit is the frame:
- Free (`pcsx2_free.sh`: the X010 save, the pin and pad, no lockstep), the game's frames are 17 ms (10%/50%/90%:
  16.0/17.0/17.0 ms), one vblank.
- Under the lockstep, its frames are 18/33/33 ms standing (step 0.2 ms) and 31/33/35 ms in a replay (step 0.7 ms).
  The game reaches the pin's wait with emulated time to spare, but PCSX2 emulates its spin up to the vblank faster
  than the script answers (the poll, the PINE reads, the step). The answer comes after the vblank, so
  `sceGsSyncV` waits for the next one. (Inferred from the periods; the spin's host time is not measured.)
- So under the lockstep the drive (and the sound) run twice as fast in the game's frames: a 100 ms seek is 3
  frames, a 32-sector read one. The 55 ms the model charges (3 of the port's frames) and the 4x rate match those
  frames, not PCSX2's ms: at the game's own pace PCSX2 takes about twice as many frames as the port over a load.
- A short seek's 30 ms mostly fits in a 33 ms frame (no frame more after the sync), sometimes not (778 and
  7,873 away, +1, before it).

The replays do not depend on it: they hold PCSX2 at each load and battle change until it reaches the port's.
Modelling PCSX2's ms in the port (100/30 ms seeks, ~0.93 ms a sector) would make the port's loads as long in frames
as PCSX2's at its own pace, and twice what the lockstep shows.

PCSX2 replayed that record twice more, and neither run matched all 330 changes. Each run differs in one hit, and
everything after it differs too:
- Run 1 (`v26_pcsx2`): an enemy at 80 HP where the port has 78, at change 71. The same 80-for-78 hit as the earlier
  run above.
- Run 2 (`v26_pcsx2b`): the first battle's 164 changes and its rewards are identical; then 64 HP for 63 at change 248.

The frames move too: -1 at 58 in run 1, and -1 at 21 and 226 and +1 at 164 in run 2, each back in step at the next
press. Three PCSX2 runs of one record: one matched every change, two each differed in one hit. The port plays the
record the same way every time, so the difference is on PCSX2's side.

### PCSX2's hit variance: a walk a frame short (2026-12-05)

The varying hit comes from a walk, not from the rolls. Each battle frame's draws, compared side by side
(`pcsx2_seeded.py --rng` beside the port's `BOFDQ_BOT_RNG=1`, and `Rnd` through `--watch`/`BOFDQ_WATCH`):
- In one run that matched (16,000 battle frames), `Rnd` ends every frame where both sides are in the same state with
  the same value. The 11 frames that differ are frames where PCSX2 is a sub-step ahead or behind.
- In runs that differ, the pins themselves differ from p1's action on. The pin is a digest of the phase, the unit
  acting, the HP and the party's AP, so the state differs somewhere the battle lines don't show.

Memory dumps at replay frames 2990-3048 (`--dump`, `BOFDQ_BOT_RECORD_DUMP`), in three PCSX2 runs:
- In every run, a few floats differ by one ULP: the PS2's FPU rounds toward zero.
- In the run that went on to differ, a member has 59 AP where the port has 58, stands one step back (478.75 against
  479.52), and the "walked" count at 0x550f00 is 1 against 2. Its walk was one frame shorter.
- That run's enemy action before the walk (change 58) ended a frame early, so the recorded stick reached the move phase
  a frame late.

Why PCSX2 ends an action a frame early or late, differently each run: the game's frames take two vblanks in PCSX2,
and some take one or three. `sceGsSyncV`'s field bit, which `vsync_wait` stores at 0x2bb1fc, flips each frame in the
port but holds over most frames in PCSX2. In two runs of one record, 356 and 254 flips in 2,500 frames, only 35 at
the same frames. A frame's length depends on how long the lockstep held the game in its wait (the script's time),
and the drive and the sound run on meanwhile.

The replay now keeps a battle's changes to the port's frames, as it keeps the loads:
- The record's sixth column is the port's count of the battle's changes and ends after each frame.
- `pcsx2_seeded.py --replay` holds frame N while PCSX2 is one change behind (the pad as it was, the generators still
  pinned), and jumps N to the port's frame of a change PCSX2 reached first.
- Each hold or jump is logged as "change: M at the port frame N, D frames sooner/later". The change lines keep
  PCSX2's own frames, so the frame differences still show.
- A hold or jump also moves main's frame counter (0x2bb1dc) by the same amount. A battle's start seeds rand with it
  (the turn order). Without that, a jump at the first battle's end gave the second battle another turn order, the
  same way in two runs.

Leg 08 replayed three times with this:
- All three runs have all 330 changes and both rewards identical.
- Their anchors were at changes 58, 95, 155, 162, 164, 320 and 329, one or two frames each.
- Another run, without the counter's shift, matched too: its anchors came after the second battle's start.

The other replayed legs were recorded again with the column, on the 0.7.26 build:
- Tantra's battle (`tantra_replay.bot`, 13,500 frames): all 216 changes identical in two PCSX2 runs out of two. They
  were anchored at 10 and 11 changes, by 1 to 4 frames, at partly different changes in each run.
- Route leg 05 (`s4_replay.bot`, no battle): every watch and state line identical over 3,897 frames, but the
  particle counts. PCSX2's three loads take 9 to 11 frames more, held as before.

### Spells and items (2026-12-05)

Tantra's battle replayed with cheats off (tools/bot/tantra_replay.bot: the quick save beside him, `sync 491.74
469.46`, `talk`, `play`), BOFDQ_BOT_SPELLS=1 beside BOFDQ_BOT_SEED=1: the seeded policy also heals and casts, once a
turn each. A Heal Kit when a member is under half its HP; Nina's G-Flare with 30 AP or more.

The menus, from the move phase (Ryu, Nina, Lin before the dragon):
- CIRCLE, CROSS and SQUARE open the LV1, LV2 and LV3 lists (Nina's: her magic, 10, 20 and 30 AP's worth).
- TRIANGLE opens Turn End.
- L2's page holds Pick up, Use (the items on the ground: "No target item") and Retreat.
- R2's page holds Item (CIRCLE), Equip and Erase Magic.

The battle work at 0x550ee0 (+0 the phase, +1 the command or its sub-state, +2 its step) through them:

| The menu | Work |
|---|---|
| The move phase, waiting for the pad | 04 00 02 |
| The item list, waiting | 05 03 01 |
| LV1 magic, waiting | 05 00 02 |
| A target or a placement, waiting | 06 01 00 |
| The placement taken | 06 02 00 |
| The action, then its loop (btl_loop_0N0, 0x10227c0 on) | 07 .., 08 .. |
| The same unit's move phase again (AP left) | 03 .., then 04 00 02 |

G-Flare's placement:
- G-Flare is a Fire Magic Circle set on the floor. Its cursor starts on Nina ("Can't set Magic Circle. Space already
  occupied."). It moves with the left stick only (the d-pad does nothing), and only from about 40 frames in.
- It cannot be set on anyone either, and Tantra's men stand next to her. Toward the nearest enemy it lands on them, so
  the policy moves it a quarter turn off that enemy's line for 20 frames. If that spot is taken, it moves it the other
  way.
- A cast takes a star off "Magic ★★★".

A Heal Kit (kind 0, id 11, the inventory's first slot at 0x76582a) gives 50 HP; its target is the user by default.
The bot's `stick LX LY [F]` and joined presses (`press R2+CIRCLE`) came with this.

The port's run:
- The party loses, as Tantra's battle without cheats goes: at the record's frame 13021 every member is at 0 HP.
- On the way: three Heal Kits (Nina twice, Lin once, each +50) and three G-Flares.
- The port gives the same pad (13500 frames, cut after the loss) and the same 216 changes on every run.

Two things had to change for PCSX2 to follow the port's pad. Both came from menus that start reading the pad a few
frames later in PCSX2 than in the port:
- **The magic list.** The policy pressed CIRCLE 2 frames after the list opened. The port took it as G-Flare; PCSX2
  lost it and went back to the move phase.
- **Lin's walk.** Her walk toward Tantra's men started on the move phase's first frame waiting for the pad. In PCSX2
  she ended 4.0 units short (one stride's worth, about 5 frames of stick lost at the start), and her shot did 0 damage
  where the port's did 1.

The fix: with spells on, every press, and the walk, comes 20 frames after the menu starts waiting for the pad
(seededTurn's `kMargin`). The move phase (4, step 2), a list (5, step 2; the items' step 1) and a target (6,
command 1) are timed that way, not from the phase's change. TRIANGLE (Turn End) then also always comes before
CIRCLE (End move).

With that, the comparison:
- **Identical:** all 163 battle changes PCSX2 logged. They cover two G-Flares, two Heal Kits, every attack and every
  enemy turn, with each unit's HP after each.
- **Not identical, as in leg 08's battles:** the camera's yaw and the sampled save work and globals, from the battle's
  start on (frame 431), when they come. Not traced further here.

PCSX2 then stops at change 163, the end of one of Lin's gunshots. It stays in the action's loop (08 02,
`btl_loop_020`, 0x1022a90) for the rest of the replay. That step waits for four things:
- every unit back in its idle stance (+4 1, +8 3: `Bpe_ptr_get`'s 13 records);
- the flag at gp - 0x6e18 (0x2bb158) clear;
- `Cd_busy_check` (0x2bb184) idle;
- `Ads_status_check` (0x12d260: the status byte at 0x52babc, & 0xf, of the sound clip played from EE memory) at 0.

A dump of PCSX2's stuck frames has the units idle, the flag clear and the CD idle. Lin's record still holds +0xaa 85
where the port's step copied +0xa8 (50) over it. So it never got past the clip's status, which PCSX2 keeps busy (by
elimination: 0x52babc is not in the dumps). Which shot it hangs on varies between runs: another PCSX2 run of the same
pad stopped after change 85, also at the end of one of Lin's shots. The port's clips always end.

The hang, followed (the same day). The clip's work at 0x52babc: +0 its status (0 idle, 2 asked, 3 playing; 0x80 a
flag), +1 the step of `ads_ctrl` (0x129fd0, once a frame), +4 where it plays from (2 EE memory), +5 and +6 the two
voices it reserves (0x12, 0x13), +8 its address. The steps:
- 0: with the status 2, bit 1 of the driver's status word +0x40 cleared, the play command (0x2b) sent; step 1.
- 1: once bit 1 of +0x40 is set (the stream started), command 0x2c, the status 3; step 2.
- 2: once +0x20 is 0 (the stream over), the status 0 and the voices freed.

The driver's status words are the EE's copy, `gEEStat` (`CpGetEEIOPStatus`: 0xd65380). SNDDRV writes them through
the EE service 0x77777779 (commands 2, 3 and 4: +0x30, +0x20, +0x40), served by `_CpEEComRecieveThread` (priority 10;
main runs at 1, set by crt0's `InitThread`). `CpCall_IOPSndDriver` waits for the last command's RPC before it sends,
so none is dropped. In the battle the clips are an enemy's, every 300 frames (`Ads_play_on_memory(0x1dad000)` from
0x104787c, action 0x4b), and a party action's (from 0x104901c, action 0x2e). Lin's shots play none. Each is
2 → 3 → 0 within 22 to 70 frames, the driver's words going +0x40 1 → 3 and +0x20 1 → 0.

Both hangs came at a phase-8 wait after one of the enemy's clips had started during Lin's action (n = 5478 and 9378).
In the runs that went through, that clip ended about 25 frames later. The likeliest reading: that clip never ended in
PCSX2 (status 2 or 3 held). It is not starvation of the service's thread by main's spin in the lockstep's wait: steps
held 3 s, three times in the middle of a clip (`--stall 3000 760 770 780`), let it end (sooner in frames: PCSX2's
time runs on during the spin). The hang has not come back. The same day:
- two full replays (`--sound`) went through all 216 changes, every one identical to the port's (the party's loss
  included);
- 12 replays to frame 9800 also went through: 5 with `--sound`, 3 without, and 4 with the port's replay running beside
  them for load, as on the night of the hangs.

That is 14 runs with no hang, against 2 hangs in 2 runs the night before. Its cause is still open. `--sound` logs the
clip's work and the three status words on each change ("sound N:"), so the next hang shows which step it stops at.

**The hang, looked at again (2026-12-05, the 0.7.26 record `tantra_13500.rec`).** The clips in question are Lin's:
with BOFDQ_EECOM_TRACE=1 the port logs `Ads_play_on_memory(0x1dad000)` from 0x104787c (action 0x4b) a few frames
before each of her actions' phase 7, 15 of them in a row from frame 6570 (n 4924), all from the archive file 0x168
read once before the first. No file is read between them, so no load lands on the clip's memory (the dragon dive's
fault, "A clip's header gone" below) and the port's silence guard never fires. In every PCSX2 run with `--sound`
each clip goes the same way: the frame after the ask, status 3 with +0x40 3 and +0x20 1; 20 to 75 frames later
+0x20 0 and status 0. Both hangs were at clip starts (replay frames 5478 and 9378 of their record).

Ruled out, from SNDDRV's compiled code (build/bozo/bofdq_audio_gen/snddrv_iop.cpp) and the game's `ads_ctrl`:
- A race on the game's side: `ads_ctrl`'s step 0 clears bit 1 of +0x40 before it sends 0x2b.
- A race on the driver's side: the 0x2b handler (0x6f578) sends +0x20 = 1, reads the clip's two headers from EE
  memory and only then sends +0x40 with bit 1. 0x2c can only come after the headers are in.
- A lost message: SNDDRV's EE call (0x6c0ec) waits for the last call to finish (`sceSifCheckStatRpc`, then
  `DelayThread(100)`) before it sends the next; +0x20 = 0 comes from 0x6cb8c at the stream's end.
- The lockstep's timing: steps held 200 ms on each of a clip's first six frames (745-750, the ask at 746); three
  full replays with `--jitter` (every step held 0-30 ms, twice, and 0-60 ms: frames of 2 to 5 vblanks, 50% 49 and
  65 ms). All 216 changes each, all 54 clips ended.

What is left is the stream's end itself: SNDDRV sends +0x20 = 0 when its voice is done, which in PCSX2 is its
emulated SPU2. Not reproduced in 17 runs and 54 jittered clips since the two hangs, which came one after the other
that night. The port runs SNDDRV natively and its clips always end; nothing in the port depends on it.

## A clip's header gone: the dragon dive's clip (runtime/bofdq_port.cpp, runtime/bofdq_audio.cpp)

SNDDRV streams the items' and spells' sound clips from EE memory (an "SShd" header of 32 bytes, an "SSbd" one of 16,
then the data, 4 KB at a time, through the EE service 0x77777779's command 1). The game starts them with
`Ads_play_on_memory(address, 0)` (0x12d0e0), always at 0x1dad000: the `specal_*` moves of game00 (the dragon dive's at
0x104a8b4) and the spells' effect modules (`magic_m01` and others, at 0x10c0000). A spell's archive (IMAGE/MAGIC/*.EMI,
read by `Battle_magic_load`, game00 0x104cc90) puts its clip there; the dragon dive's is MAGIC135.EMI (file 0x1e1).

0x1dad000 is also where the loader stages a file's compressed (lz77) entries before expanding them (`cd_move_emi`): a
player model (OBJ/PLY0x.EMI, `Pl_file_load_req` 0x163280: PLY00 0x233, PLY01 0x23a, PLY02 0x259) lands over the clip.
`Battle_magic_load` keeps the last archive it read in the battle work (+0xdc, 0x550fbc) and skips reading it again;
only a unit's turn start (`btl_phase_000`) and the battle's start forget it. The dragon dive (`specal_dragon_dive`,
action 0x87) reads MAGIC135, plays its clip, then loads the dragon's model (PLY02, step 0x1f). A second dive in the
same turn found MAGIC135 "loaded" and played the model's bytes: SNDDRV took them as the headers and asked for a 3.5 GB
piece (BozoEngine: "native library buffer outside RAM", sifcmd:16). A dive spends all of Ryu's AP, so the same turn
has a second one only with AP left: the infinite AP cheat (before it left the dragon's AP alone), or a state saved
under it (s22_t006).

The port: a player model's load forgets the spell archive (native site at `Pl_file_load_req` + 0x18: 0x550fbc =
0xffff), so the next spell reads its archive again. A clip whose header is still not "SShd" plays a moment of silence
(runtime/bofdq_audio.cpp: a 4 KB clip of zeros, ITEM001.EMI's headers). `BOFDQ_EECOM_TRACE=1` logs SNDDRV's commands
and reads, each `Ads_play_on_memory` (caller, the acting record's action and type) and each `Cd_read_emi` (file,
caller); `BOFDQ_WATCH=75c580,75c590` the loader's state and sector (`Cd_work`: +0 state, +0x10 the sector).

Clips lost, before / after, from the checkpoints: s21_t000 with `cheat hp on`, `exit 1006`, `play 15000`,
`fight 60000`, `play 20000`: 0 / 0; s21_t000 with the s22 leg's cheats (HP, one-hit kills, AP, D-Counter): 11 / 0
(12 dives, each reading MAGIC135); s22_t006 with `cheat hp on`, `fight`: 1 / 0; with `cheat ap on`: 5 / 0.

Not the disc's timing: the loader reads a file 64 KB at a time into `Cd_buff` (0x73c500) and polls `sceCdSync(1)` once
a frame, so files land over frames whatever the drive's pace, and the lost clip started 270 frames after the model's
load was asked for. With BozoEngine's timed reads (`CdState::timedCompletion`) and a seek model (a short seek of 30 ms,
a long one of 100 ms; a local engine branch, not released) the same runs lost the same clips.

## Movies (runtime/bofdq_movie.cpp)

Sony's libmpeg sample player, as Twisted Metal: Black's (`read_mpeg`, `video_decode_*`, `audio_decode_*`,
`video_output_buffer_*`, `vblankHandler`, `handler_endimage`). `Movie_play` starts `movie_thread` and sleeps until it
ends; the frames go on only in `vblankHandler` (INTC vblank). Natively, as Onimusha_Recomp's player:
- libmpeg without TMB's layout (`referenceLayout = false`), paced; its picture hook keeps the last picture.
- `vblankHandler` (`0x20abc0`): the output buffer (`0xca0880`: +4 tags, +8 next, +0xc count, +0x10 size; a tag is
  `0x4d040` bytes, its state then the even (+0x40) and odd (+0x26840) chains) followed as the game's handler does (even
  field: state 2 → 1; odd: 1 → 0, the buffer freed, which `handler_endimage` did at the DMA's end), the picture drawn
  over the frame, the frame published and ended.
- `start_display` on at once (its `sceGsSyncV` spin would never see the field change), `end_display`, `videoCallback`
  returns 1 (the decoder takes the video from the demux).
- The endings' subtitles (issue 15): `vblankHandler` ends with `subtitle_disp` (`0x20b790`), which the native one had left
  out. `ending_00` (`0x123b80`) plays 0x109 (ENDING01.PSS) when the hero is still named Ryu, 0x10a (ENDING00.PSS) when renamed; for both, `Movie_play`
  loads SUBTITLE.EMI: four pages of twelve lines (512x256 PSMT4, 20 rows a line), sent as single 256-byte blocks, so the
  file is in the blocks' order; `gp - 0x6c94` = the pages (0: no subtitles), `gp - 0x6c98` = the first's Vram_info. The
  times: `0x2ac6d0`, s16 first and length in pictures, 41 lines then -1, one table for both movies, 12 pictures early.
  `drawSubtitle` draws the line of the picture count (`0xca0908`) from the video memory, at the game's place and
  blend. BOFDQ_MOVIE_TRACE=1 prints each change of line.
- Per movie, `Movie_play`'s mode picks a skip mask and a pause mask (table `0x2ac6c0`): the boot movies skip with START
  (`gp - 0x6c84`), no pause.
