# ggswan: Game Gear on the WonderSwan Color

The SwanShellDX plugins are built from these sources: ggswan (Game Gear),
smsswan (Master System), sgswan (SG-1000), sfswan (SC-3000 with the SF-7000, alpha),
cvswan (ColecoVision), msxswan (MSX1) and zxswan (ZX Spectrum 48K, still
experimental) share the Z80 recompiler; gbswan (Game Boy) has its own. Each
has a section below.

ggswan is SwanShellDX's Game Gear plugin. It runs Sega Game Gear games
(`.gg` files) on a WonderSwan Color with a nileswan cartridge. The Z80 is
emulated by a dynamic recompiler (Z80 to V30MZ code), with the original
interpreter kept for the parts that need it. The Game Gear video memory is
mapped onto the WonderSwan's own tile and screen hardware.

Status: stable (patch 373). Tested in the nileswan-medem emulator,
with the host test tools and, since 2026-11-16, on a WonderSwan (a
SwanCrystal with a nileswan): see "On the console" below.

## Installation and use

1. Copy `PLUG_GG.BIN` to the `NILESWAN` folder of the microSD card
   (`/NILESWAN/PLUG_GG.BIN`). The SwanShellDX build puts it in
   `dist/NILESWAN/`.
2. Put the `.gg` files anywhere on the card.
3. Choose a `.gg` file in the SwanShellDX menu: the menu loads the
   plugin, which loads the game (up to 1 MiB) and starts it.

The start screen shows a few lines: the game's name and size, the card,
the ROM's banks, the CPU mode, and the start-up times in milliseconds
(`SD` the card's mount, `ROM` the ROM's read, `INIT` the rest). It stays
while a key is held (hold one at the launch to read it); otherwise the
game starts at once. `PATCH` and a number at the top right is the
plugin's patch number.

## Controls

| Game Gear | WonderSwan |
|---|---|
| D-pad up | X1 (X up) |
| D-pad right | X2 (X right) |
| D-pad down | X3 (X down) |
| D-pad left | X4 (X left) |
| Button 1 | B |
| Button 2 | A |
| Start | START |

The Y buttons are not Game Gear buttons; the plugin uses some of them
(see below).

## Keys held when the game starts

Hold the key while the plugin starts (from choosing the `.gg` file until
the game appears). They can be combined, except Y3, Y2, X1 and X2: of
these only one counts (in that order).

| Key | Function |
|---|---|
| Y1 (Y up) | **Background priority**: background tiles marked as in front of the sprites hide them (Sonic Spinball's tubes, for example). The WonderSwan has no priority per tile; its second screen layer is used for these tiles, so the side borders show the level instead of black and the diagnostics are not shown. |
| X3 (X down) | **IRAM/PSRAM benchmark**: before the game, the same code is timed from internal RAM and from the PSRAM code cache. Six values in WS lines (hexadecimal) are shown; press A to go on. They are also kept in IRAM at E7E0h after the marker `BENC`, for a debugger. Meaningful only on real hardware. |
| Y4 (Y left) | Diagnostics column on the right instead of the profile (see below). |
| X4 (X left) | Recompiler without fast paths (everything through the C helpers): for comparing when a game misbehaves. |
| Y3 (Y down) | Recompiler with self-check (slow): each block is checked against the interpreter. |
| Y2 (Y right) | Recompiler without links between blocks. |
| X1 (X up) | Recompiler without inline CALLs. |
| X2 (X right) | Recompiler test option (JP/JR followed). |

X4, Y3, Y2, X1 and X2 are test modes: slower, for finding out which part
of the recompiler is behind a problem.

## Keys during the game

| Keys | Function |
|---|---|
| Y2 (Y right) + Y4 (Y left) together | **Pause** (sound off) and resume: frame by frame, like Mednafen's Alt+A. |
| Y3 (Y down), while paused | Runs **one frame**, then pauses again. While paused, `F` in the left border shows the Game Gear frame number (last 3 digits). |
| START + A, held half a second | **The state kept** (patch 187): the game as it is at that moment, in memory and in a file next to the ROM (`.st0`); the sound stops for the second or two the file takes. `SAVE` in the left border when the numbers are shown |
| START + B, held half a second | **The state brought back** (`LOAD`; `NONE` when none has been kept), also after the console has been off. What was translated is translated again: a pause of a moment |
| START + Y1 (Y up), held for a second | **Back to the menu** (the cartridge RAM is then saved: see below). |
| START + Y3 (Y down) | **The on-screen menu** (see below): the game stops while it is open. |
| Y4 (Y left) held, then START | **The numbers in the borders**, off and on (patch 151). (Y4 first: START alone is the game's Start button.) |

## The on-screen menu (START + Y3 (Y down))

In ggswan, smsswan, sgswan and sfswan (gbswan has its own, below). X1 (X
up) and X3 (X down) choose a line, A opens a page, A, X2 (X right) or X4
(X left) change a value, B goes back and closes the menu (START + Y3
closes it too). The game stops while the menu is open.

| Page | Lines |
|---|---|
| VIDEO | FRAMESKIP (OFF, AUTO, 1, 2, 3, 5); REFRESH (60 HZ, the default, 75 HZ, 50 HZ: the screen's lines a frame, 201, 159 as the WonderSwan, 239; patch 346); STRETCH (smsswan, sgswan, sfswan: the whole picture squeezed into the 144 lines); PROFILER (OFF, FPS, ON: the numbers); SPRITE LIMIT (sgswan, sfswan: four sprites to a line, as the chip); GAME FPS, the game's frames in the last second before the menu opened (patch 254) |
| AUDIO | VOLUME (0-8), SOUND (on, off) |
| STATES | SAVE, LOAD (not in sfswan) |
| OPTIONS | SETTINGS FOR: ALL GAMES or THIS GAME; RESET TO DEFAULTS |
| ABOUT | The plugin and its patch number |

The settings are saved when the menu closes, if something changed: for
all games in `/NILESWAN/PLUG_GG.CFG` (`PLUG_SMS.CFG`, `PLUG_SG.CFG`,
`PLUG_SF.CFG`), or for one game in a `.cfg` file next to its ROM. At the
start a game's own file is used if there is one, else the plugin's.

## Saves

Games that save to their cartridge RAM (battery saves) are saved as
`.sav` files next to the `.gg` file, as SwanShellDX does for WonderSwan
games. When a `.gg` file is launched, the menu loads its `.sav` (32 KiB,
created empty the first time) into the cartridge's SRAM, where the
plugin keeps the Game Gear cartridge RAM. When the menu starts again
(START + Y1 (Y up) held for a second in the game, or the console turned
off and on), it writes the SRAM back to the `.sav` file, with the
backups set in the menu's settings.

A state (START + A, patch 187) is something else: the plugin's whole
memory at that moment, in a `.st0` file next to the ROM. It holds the
cartridge's RAM as it was, so bringing a state back undoes a save the
game made after it. A `.st0` file is that build's of the plugin only:
another patch number does not read it. ggswan, smsswan and sgswan have
states; sfswan has not.

## The numbers in the borders

Without Y1 (Y up) at the start, the black borders show diagnostics,
updated every second.

Left column:

| Label | Meaning |
|---|---|
| X | Code cache flushes (total) |
| FPS | Game Gear frames shown in the last second (the Game Gear runs at about 60) |
| T | Blocks translated in the last second |
| D | Returns to the dispatcher, hundreds a second |
| W, O, I | Memory writes, port outputs, port inputs through the C helpers, hundreds a second |
| S, N | Instructions run by the interpreter: inside blocks, outside them (hundreds a second) |
| Q | Interrupts taken, hundreds a second |
| Z | Only if it happens: the game mapped this ROM bank in slot 0 (under the FPS). The first KiB of the ROM stays visible there on a real console; translated code reads those addresses from the bank mapped. No game known to do it and read data there: worth reporting |

Right column (profile: percentage of the busy time):

| Label | Meaning |
|---|---|
| P | Patch number |
| CD | Translated code |
| DI | Dispatcher (finding the next block) |
| PO | Helpers in C (ports, memory, VRAM synchronization) |
| ST | Instructions interpreted inside blocks |
| IN | Interpreter (interrupts, code in RAM) |
| TR | Translating new code |
| VI | End of frame: scroll, sprites, colors, video memory |
| AL | Everything else (main loop, timing) |
| (hex, bottom) | The last block translated in the last second, or else the last address interpreted |

With Y4 (Y left) at the start, the right column shows instead: K (lines
taken by the video memory writes at the end of the screen), M (most
scroll values in a frame), O, I, Y, U (WS lines a second in the port
output, port input, VRAM sync and PSG queue helpers), S and V (lines in
the sprite building and in the whole end of frame), G (Game Gear
interrupts a second).

## Features

- Recompiler with block linking, inline caches for RET and JP (HL),
  wait-loop detection, and dedicated routines for the common VDP and copy
  instructions (OUTI/OTIR, LDI/LDIR, VDP control and data ports, the V
  counter).
- Video: background, sprites (8x8 and 8x16), per-line horizontal scroll,
  vertical scroll, Game Gear palette; tile and palette writes are applied
  at the end of the WonderSwan screen so a frame is never shown half
  updated.
- Sound: the three tone channels and the noise channel on the WonderSwan
  sound channels, stereo; samples played through the volume registers
  (Sailor Moon S's voices) through the WonderSwan Color sound DMA.
- Frame rate limited to the Game Gear's (59.92 frames a second).

## Limitations

- The Game Gear view is 160x144; the WonderSwan screen is 224x144, so the
  game is centered with borders on both sides.
- Background priority only with Y1 (Y up) at the start (see above);
  smsswan has it always, except while the numbers are shown.
- Some games run below full speed in their heaviest parts.
- Requires a WonderSwan Color (or SwanCrystal) for the color modes and
  the sound DMA.

## Source layout

- `core/`: Game Gear machine (Z80 interpreter, VDP, memory mapper).
- `drc/`: the Z80 to V30MZ recompiler.
- `ws/`: the WonderSwan side: runtime, video, sound, main loop.
- `host/`: PC test tools (comparison against the interpreter and a
  reference renderer, cycle profiling in an x86 emulator).
- `SG1000.md`: sgswan, the SG-1000 plugin being made from these sources
  (`-DGGSWAN_SG1000`): the plan, the memory map, what is done.
- `ws/main.c` and `core/gg.c` under `GGSWAN_COLECO`: cvswan, the
  ColecoVision plugin (below)
- `SF7000.md`: the SC-3000 with the SF-7000 and its disks
  (`-DGGSWAN_SF7000`): the machine, which runs on the PC only so far, the
  built-in IPL, what the plugin still needs.
- `GB-MEMORY-MAP.md`: gbswan, the Game Boy plugin being started (its own
  sources, in `gb/`): the memory map and the video test of step GB0
- `GB-ACCURACY.md`: the Game Boy's reference on the PC and the test ROMs
  it passes
- `GB-IMPLEMENTATION.md`: how gbswan is made and where it is
- `GB-ABI.md`: the code gbswan's recompiler writes

## gbswan: the Game Boy plugin

`PLUG_GB.BIN` (`make -f Makefile.ggswan GB=1`), `.gb` files, sources of
its own in `gb/`. The documents above say how it is made; here, what
the keys do.

| Keys | Function |
|---|---|
| X1-X4, A, B | The Game Boy's pad, A and B |
| START | START. It reaches the game a tenth of a second after it is pressed (pressed and let go sooner, it is pressed for the game then): pressed with another key within that time it is not the game's |
| Y3 (Y down), Y2 (Y right) | SELECT |
| START + A, held half a second | **The state kept**: the game as it is at that moment (`SAVE` near the bottom of the left border) |
| START + B, held half a second | **The state brought back** (`LOAD`; `NONE` when none has been kept). A state kept in this session comes back with what was translated still there (patch 476); one read from its file is followed by pauses as the game goes on, what was translated being translated again |
| START + Y1 (Y up), held for a second | Back to the menu |
| START + Y4 (Y left) | The numbers in the left border, on and off |
| START + Y3 (Y down) | The on-screen menu (patch 229): VIDEO (FRAMESKIP, REFRESH, PROFILER, PALETTE: GREY, GREEN, POCKET, LIGHT or SOFT, the four shades, patch 393; BORDER: BEZEL or BLACK, the bezel from `/NILESWAN/GBBEZEL.BIN`, patch 391), SCREEN: STOCK or IPS, for the screen kits on which REFRESH 60 and 50 moved the picture down, patch 454), AUDIO, STATES, OPTIONS (settings for all games, `/NILESWAN/PLUG_GB.CFG`, or for this game; DYN LOAD: the `.dyn`'s blocks translated IN PLAY, a few at the start and the rest while the frames wait, or all AT START, patch 462), ABOUT |

The state is kept in the cartridge's PSRAM and, since patch 182, in a
file next to the ROM with `.st0` for its extension, written when the
state is kept (a second or so, without sound; `FILE` in the border if
it could not be written - the state is then in memory only) and read
when the game is started: START + B works after the console has been
off. Neither is the `.sav` file or the SRAM the menu writes to it: the
game's own saves are as they were. A state holds the cartridge's RAM as
it was: bringing one back undoes a save the game made after it.

A `.st0` file is the plugin's own memory, so it is that build's of the
plugin: with another `PLUG_GB.BIN` it is passed over (`NONE`).

The `.dyn` file next to a game (or in `/NILESWAN/DYN`) lists the blocks
its code was translated in; `tools/gbdyn` makes them on a PC without
playing. `tools/gb2wsc` compiles a game ahead of time into a `.wsc` of
its own (`GB-AOT.md`; a work in progress).

## gbcswan: the Game Boy Color plugin

`PLUG_GBC.BIN` (`make -f Makefile.ggswan GBC=1`), `.gbc` files, sources of
its own in `gbc/` (forked from gbswan's, patch 400; `GBCSWAN-*.md` say how
the Color's machine is laid on the WonderSwan Color). The keys, the state,
the `.dyn` file and the on-screen menu are gbswan's, with these
differences:

- VIDEO also has COLOR FIX (the colors as the Color's screen showed
  them).
- The settings are in `/NILESWAN/PLUG_GBC.CFG`.
- A game compiled ahead of time by `tools/gb2wsc` (an image) keeps its
  state in `/NILESWAN/STATES/<game>.st0` and writes no settings file
  (patch 479). The file is that image's alone: another image of the same
  game passes it over, as another build's (patch 498). At an image's
  start `CARD` or `NOSD` near the bottom of the left border says whether
  the card was found (patches 487, 493). An image is 4 MiB, or 6 or 8 MiB
  (patches 494, 496; the menu starts those from patch 505).

What it does of the Color: the palettes (also changed at lines of the
picture, patch 506), both banks of the video memory with the
background-over-sprites bit of a map's attributes (patch 499),
the work RAM's banks, the double speed, the HBlank and the general DMA.
Not done: the infrared port, MBC7 (Kirby Tilt 'n' Tumble). Its heaviest
games run well below full speed: compiled ahead of time with patch 500,
on the console, Donkey Kong Country's first level 19 frames a second,
Mario Tennis in a match 17, Shantae's intro 11. Patches 501 to 515 are
about their speed (the list below has each one's figures): on the model
of the console the three scenes take 23%, 10% and 14% fewer cycles a
frame than with patch 506. Not measured on the console again.

## smsswan: the Master System plugin

`PLUG_SMS.BIN` is built from the same sources with `-DGGSWAN_SMS`
(`make -f Makefile.ggswan SMS=1`; the main build makes both plugins).
Copy it to `/NILESWAN/PLUG_SMS.BIN`: the menu starts it for `.sms`
files, with the same `.sav` saves. What is written above for the Game
Gear holds, with these differences.

The Master System shows a 256x192 picture; the WonderSwan shows 224x144
of it on its whole screen (no borders), and the view can be moved over
the picture while playing. The background priority is always on.

| Keys | Function |
|---|---|
| X1-X4, B, A | D-pad, button 1, button 2 (joypad 1; there is no second joypad) |
| START | The **Pause** button (sent to the game when START is let go) |
| Y1 (Y up), Y3 (Y down), Y4 (Y left), Y2 (Y right) | **Move the view** over the picture, 2 pixels a frame (X 0-32, Y 0-48; it starts in the middle). Not into the first 8 columns while the game blanks them. |
| Y2 (Y right) + Y4 (Y left) together | Pause and resume, frame by frame with Y3 (Y down), as on the Game Gear |
| START + A, held half a second | **The state kept** (patch 187): the game as it is at that moment, in memory and in a file next to the ROM (`.st0`); the sound stops for the second or two the file takes. `SAVE` over the side of the picture when the numbers are shown |
| START + B, held half a second | **The state brought back** (`LOAD`; `NONE` when none has been kept), also after the console has been off. What was translated is translated again: a pause of a moment |
| START + Y1 (Y up), held for a second | Back to the menu |
| START + Y4 (Y left) | **The numbers** (FPS, the recompiler's, the profile) over the sides of the picture, on and off (patch 151). They use screen 2, as the background's priority does: with the numbers on (also PROFILER FPS in the menu) every sprite is in front of the background (Micro Machines' boat over the bridge). To read the FPS with the priority on, see GAME FPS in the menu's VIDEO page |
| START + Y3 (Y down) | **The on-screen menu** (above). The **whole picture** (an experiment, VIDEO > STRETCH): the 192 lines squeezed into the 144 of the screen, one line in four left out. It takes about a quarter of the CPU, small text loses lines, and sprites keep their height (the pieces of a tall figure overlap). Sideways the view is still 224 columns. |
| Y1 (Y up) held at the start | **Diagnostics** over the sides of the picture (the same numbers as in the Game Gear's borders) instead of the background priority |

Mappers: Sega's, and Codemasters' (found from the cartridge header).

The 224-line mode (Codemasters' games) is there: the picture is then
256x224, the view moves over Y 0-80, and it starts in the middle.

Not done: PAL timing (313 lines, 50 Hz: Codemasters' games were made
for it; Micro Machines reaches its menus with the 262 lines here),
register 0 bit 7 (the right columns not scrolled up and down), the
sprite overflow flag, the limit of 8 sprites a line, FM sound, a second
joypad.

The sprite collision flag is worked out only for games seen to test
it right after reading the VDP status (it takes time: about 8% of a
frame in Sonic, which does not use it).

## sgswan: the SG-1000 plugin

`PLUG_SG.BIN` is built from the same sources with `-DGGSWAN_SG1000`
(`make -f Makefile.ggswan SG=1`; the main build makes all four
plugins). Copy it to `/NILESWAN/PLUG_SG.BIN`: the menu starts it for
`.sg` files (up to 48 KiB, no mapper). New in patch 143 and tried only
in the PC tools so far: see `SG1000.md` for how it is made and what was
measured.

The SG-1000 shows a 256x192 picture; the WonderSwan shows 224x144 of it
on its whole screen, and the view can be moved over the picture while
playing, as smsswan's.

| Keys | Function |
|---|---|
| X1-X4, B, A | D-pad, button 1, button 2 (joypad 1; there is no second joypad) |
| START | The **Pause** button (sent to the game when START is let go) |
| Y1 (Y up), Y3 (Y down), Y4 (Y left), Y2 (Y right) | **Move the view** over the picture, 2 pixels a frame (X 0-32, Y 0-48; it starts in the middle) |
| Y2 (Y right) + Y4 (Y left) together | Pause and resume, frame by frame with Y3 (Y down), as on the Game Gear |
| START + A, held half a second | **The state kept** (patch 188), as ggswan's: in memory and in a `.st0` file next to the ROM |
| START + B, held half a second | **The state brought back** |
| START + Y1 (Y up), held for a second | Back to the menu |
| START + Y4 (Y left) | **The numbers** over the sides of the picture, on and off (patch 151; as Y1 (Y up) held at the start) |
| START + Y3 (Y down) | **The on-screen menu** (above). The **whole picture** is its VIDEO > STRETCH (patch 150), as smsswan's: the 192 lines squeezed into the 144 of the screen, one line in four left out (lines 3 and 7 of each character); sprites keep their height (the pieces of a tall figure overlap by a quarter). It takes 4% of the console's time (8% before patch 513) and what six more rows and their sprites take. The view still moves sideways. A screen of more different characters than there are tiles for (558) shows some of them empty |
| START + Y2 (Y right) | **Four sprites to a line**, on and off (off at the start; also the menu's VIDEO > SPRITE LIMIT; it was START + Y3 (Y down) until patch 147). The SG-1000 draws four sprites on a line and leaves the others out, which is the flicker of its games; the WonderSwan can draw them all, and does. On: as the SG-1000 |
| Y1 (Y up) held at the start | **Diagnostics** over the sides of the picture (FPS and the recompiler's numbers; on the right, with Y4 (Y left) held too: K the tiles drawn in the last second, M the background tiles in use) |

There: Graphics I and II, multicolor, sprites of 8x8 and 16x16 pixels,
magnified too, the backdrop color, the sprite flags of the status
register (fifth sprite, overlap), the three sound channels and the noise.
Cartridges with their own RAM at 8000h (The Castle) and the games made
for the 8 KiB RAM adapter (TwinBee, Bomberman Special) run. No saves:
the SG-1000 has none.

Not done: a second joypad, the SC-3000's keyboard (`.sc` files are not for
this; the SF-7000's disks are sfswan's, below).

## sfswan: the SC-3000 with the SF-7000's disks (alpha, experimental)

`PLUG_SF.BIN` is built from the same sources with `-DGGSWAN_SG1000
-DGGSWAN_SF7000` (`make -f Makefile.ggswan SF=1`; the main build makes
all four plugins). Copy it to `/NILESWAN/PLUG_SF.BIN`: the menu starts it
for `.sf` files, disk images of 163,840 bytes. New in patch 148 and run
only in the PC tools so far: `SF7000.md` says how it is made, what was
measured and what is missing.

It needs a system disk: **a copy of a disk that has Disk BASIC on it, as
`/NILESWAN/SF7000.SF`** (The Complete Arcade Pack Collection's image is
one). A disk with no system of its own is started from that one and is
in the drive when Disk BASIC's prompt comes; so is any disk with B held
at the start. A disk whose system is not Disk BASIC (Kamikaze) is started
from it too, and `BOOT` is typed for it.

| Keys | Function |
|---|---|
| X1-X4, B, A | The joypad: D-pad, button 1, button 2 |
| START | **The keyboard** on the screen, on and off (when START is let go). With it: X1-X4 choose a key, A presses it, B is CR; the last row is SHIFT, BREAK, INS/DEL, space, CR and four lines typed for you (`FILES`, `LOAD "`, `RUN`, `BOOT`) |
| Y1 (Y up), Y3 (Y down), Y4 (Y left), Y2 (Y right) | Move the view over the picture, as sgswan's |
| START + Y1 (Y up), held for a second | Back to the menu |
| START + Y4 (Y left) | **The numbers** over the sides of the picture, on and off (patch 151; as Y1 (Y up) held at the start) |
| START + Y3 (Y down) | The on-screen menu; the whole picture squeezed is its VIDEO > STRETCH, as sgswan's (not in text mode: Disk BASIC's screen stays a view) |
| START + Y2 (Y right) | Four sprites to a line, on and off, as sgswan's |
| B held at the start | Start from the system disk |

Slow: about half the SF-7000's speed at Disk BASIC's prompt, less while
it reads the disk. What a program writes to the disk is lost when the
plugin is left.

## cvswan: the ColecoVision plugin

`PLUG_CV.BIN` is built from the same sources with `-DGGSWAN_SG1000
-DGGSWAN_COLECO` (`make -f Makefile.ggswan CV=1`; the main build makes it
too). Copy it to `/NILESWAN/PLUG_CV.BIN`: the menu starts it for `.col`
files, cartridges of up to 32 KiB (patches 268-276).

The ColecoVision's own BIOS is used when it is on the SD card: **its
8 KiB, copied as `/NILESWAN/COLECO.ROM`** (not included: it is not free
to give away). Without it the plugin uses a BIOS of its own, written from
scratch (`core/cv_bios.asm`, from patch 293; `host/mkcvbios.py` makes
`core/cv_bios.h` from it with z80asm). It is written from the public
documentation of the OS 7' functions and from what they are seen to do
when a test program calls them, and has none of the original's code. The
entry points, the data games read directly (0069h-006Dh, the font at
158Bh, the VDP ports at 1D43h and 1D47h) and the RAM the functions keep
are where the documentation puts them. In place of the ColecoVision
logo, a cartridge whose header asks for it (AAh 55h) gets a title screen
of 3 seconds (patch 297): CUSTOM BIOS, then the cartridge's own lines
and year from its header. What it has so far:

| Part | State |
|---|---|
| Start, the vectors (RST 08h-38h, NMI), RAND_GEN | done |
| The VDP: registers, VRAM reads, writes and fills, MODE_1, LOAD_ASCII, INIT_TABLE, PUT_VRAM, GET_VRAM, the sprite order | done |
| The controllers: POLLER, DECODER, CONTROLLER_SCAN, UPDATE_SPINNER | done |
| The timers: INIT_TIMER, REQUEST_SIGNAL, TEST_SIGNAL, FREE_SIGNAL, TIME_MGR | done |
| GAME_OPT (the screen of the eight options), the Pascal (P) entries | done |
| PUT_FRAME, GET_BKGRND, CALC_OFFSET, PX_TO_PTRN_POS, the nibble helpers | done |
| The sound engine: SOUND_INIT, PLAY_IT, PLAY_SONGS, SOUND_MAN, the sweeps, the songs' effect routines (patch 295) | done |
| The objects: ACTIVATE, PUTOBJ (semi-mobile, mobile, sprite and complex objects), INIT_WRITER and WRITER (the write queue), REFLECT_VERTICAL, REFLECT_HORIZONTAL, ROTATE_90, ENLARGE (patch 296; mobile objects patch 298, as the programmer's guide describes them: the original's own PUTOBJ for them has a known bug, and no game seen uses them) | done |

How it is checked: 253 test programs call each function with the same
inputs on the original BIOS and on this one, on the PC (the interpreter);
the RAM, the VRAM, the VDP registers and the sound writes must come out
the same (and the registers the original keeps, kept). 246 do; the other
7 are cases no game can use (a frame 0 rows high, a semi-mobile object
one row high that keeps its background in the VRAM, where the original
puts rubbish) or what ROTATE_90 leaves in WORK_BUFFER. Then 19 games:
with the original's font put in (for the test only), Zaxxon, Pitfall II,
Star Trek, Boulder Dash and Cabbage Patch Kids leave the same screen after
900 frames; Donkey Kong, Smurf, Burgertime and Tapper (the objects, patch
296) draw the same pictures, their play going apart after a few hundred
frames as the BIOS takes a different time. The sound engine (patch 295): 21 test songs (every
kind of note, the sweeps and their limits, repeats, priorities, two songs
on one area, effects) give the same PSG writes, frame by frame, and the
same data areas as the original; Zaxxon's 4,192 PSG writes in 900 frames
are the same.

Some BIOS routines are done natively instead of as Z80 code (patch 301;
OPTIONS > BIOS NATIVE turns it off for the session), with the built-in
BIOS only (with COLECO.ROM its own code runs): the recompiler gives their
public entries (the jump table at 1F61h-1FFFh) a block of V30MZ code of
their own, written in drc.c, that does the same work on the RAM with the
same registers, flags, cycles and R as the interpreter running the
built-in BIOS's code: TEST_SIGNAL, TIME_MGR, READ_REGISTER and RAND_GEN
(Donkey Kong in play: 106,462 -> 99,349 V30MZ cycles a frame, -7%). A
first version calling C code through the recompiler's helper was slower
(115,330): the helper's way in and out costs more than the timers' Z80
code. Patch 302 adds WR_SPR_NM_TBL (the sprite table copied to the VRAM
in the records' order, when each record is inside the RAM and the VDP
address is an ordinary one; otherwise the BIOS's code does that record
and the rest), a faster TEST_SIGNAL, and, in the game's code, VBlank
polling loops that find the status still clear skip their empty turns
at once (cycles and R charged as the loop would). PUTOBJ in C was tried
and left out: it gives up on too many objects, and the BIOS's code then
runs anyway, so the game got slower.

The machine is the SG-1000's video chip (TMS9918A, as sgswan's: the
256x192 picture, a 224x144 view of it that the Y buttons move, the whole
picture squeezed in the menu's VIDEO > STRETCH), the SN76489 sound, the
Z80 through the recompiler, 1 KiB of RAM repeated from 6000h, the
cartridge from 8000h, and the video chip's interrupt as an NMI.

| Keys | Function |
|---|---|
| X1-X4 | The joystick |
| A, B | Left fire, right fire |
| Y1 (Y up), Y3 (Y down), Y4 (Y left), Y2 (Y right) | Move the view over the picture, as sgswan's |
| START + Y2 (Y right) | **The keypad** on the screen, bottom right (`1 2 3 / 4 5 6 / 7 8 9 / * 0 #`): X1-X4 choose a key, A presses it (held while A is), B or START + Y2 (Y right) closes it; the key used last stays chosen. Joystick and fires are not the game's while it is open |
| START + Y3 (Y down) | The on-screen menu; sprites four to a line is its VIDEO > SPRITE LIMIT, the whole picture squeezed into the 144 lines its VIDEO > STRETCH (as sgswan's; 4% of the console's time from patch 513) |
| START + A, held half a second | The state kept, in memory and in a `.st0` file next to the ROM |
| START + B, held half a second | The state brought back |
| START + Y1 (Y up), held for a second | Back to the menu |
| START + Y4 (Y left) | The numbers over the sides of the picture, on and off |
| Y2 (Y right) + Y4 (Y left) together | Pause and resume, frame by frame with Y3 (Y down) |

START alone does nothing: the ColecoVision has no Pause key. Games ask
for a level with the keypad: Donkey Kong is START + Y2 (Y right), A (on
`1`), B.

MegaCart cartridges (over 32 KiB, up to 1 MiB, patch 292): the last 16 KiB
bank fixed at 8000h, the others at C000h, chosen by any access to
FFC0h-FFFFh; translated code kept apart for each bank.

Not done yet: the Super Game Module, a second controller, the Super Action controller.

## msxswan: the MSX1 plugin

`PLUG_MSX.BIN` is built from the same sources with `-DGGSWAN_SG1000
-DGGSWAN_MSX -DMSX_LOW_RAM_NATIVE` (`make -f Makefile.ggswan MSX=1`; the main
build makes it too). The menu starts it for `.rom` and `.mx1` files (`.uxn`
went to Uxn for this), cartridges of 8 KiB to 512 KiB (patches 327-364).

The machine: the Z80 through the recompiler (3.58 MHz, the MSX's wait cycle
on each opcode fetch counted in the line's length, patch 363), the TMS9918A
as in sgswan and cvswan, the AY-3-8910 on the WonderSwan's channels, the
keyboard matrix and the joystick port, 64 KiB of RAM in slot 3 (E000h-FFFFh
in the console's internal RAM, the rest in the cartridge's PSRAM).

The BIOS: C-BIOS 0.33 (MSX1), the free MSX BIOS, from the card:
`/NILESWAN/cbios_main_msx1.rom` and `cbios_logo_msx1.rom`, copied to
`dist/NILESWAN` by the build (`src/ggswan/cbios`, with its licence). A 32 KiB
`/NILESWAN/MSX.ROM` is used first when it is there. The start-up pause and
the RAM test of C-BIOS are found by their bytes and shortened.

Cartridges: plain (8-64 KiB) and the MegaROM mappers Konami, Konami SCC
(the SCC's five wave channels, AUDIO > SCC, off at the start), ASCII8,
ASCII16 and R-Type's, guessed from the writes the code makes to the mappers'
registers (OPTIONS can force one). Cartridges of up to 128 KiB sit in the
cartridge's linear area and are read straight; larger ones go through a
cache of 8 KiB slots.

What makes it fast, besides the recompiler's own work: the mappers' bank
switches, the VDP's ports (`OUT (C),r` too) and the PSG's register 15 in the
translated code; writes to the low RAM (C000h-DFFFh) and the shifts on it in
the translated code (patches 361-364); VRAM uploads from the low RAM in bulk;
blocks for a stack in the low RAM (SDCC's homebrew); the `.dyn` file's blocks
translated at the start.

| Keys | Function |
|---|---|
| X1-X4 | The joystick (and the cursor keys) |
| B | Trigger 1, SPACE |
| A | Trigger 2, GRAPH |
| START | F1 (pause in many games) |
| Y1-Y4 | Move the view over the picture |
| START + Y2 (Y right) | **The keyboard** on the screen: the X pad chooses, A holds the key down, B or START + Y2 closes it; SH and CT are for the next key |
| START + Y3 (Y down) | The on-screen menu; the whole picture squeezed into the 144 lines is its VIDEO > STRETCH (as sgswan's; 4% of the console's time from patch 513) |
| START + A / START + B, held half a second | The state kept / brought back |
| START + Y1 (Y up), held for a second | Back to the menu |
| START + Y4 (Y left) | The numbers, on and off |

Not done: the MSX2, disks and cassettes, a second joystick.

## zxswan: the ZX Spectrum 48K plugin (experimental)

`PLUG_ZX.BIN` (`make -f Makefile.ggswan ZX=1`; the main build makes it too)
runs `.sna` and `.z80` snapshots of the 48K and `.tap` tapes (patches
348-358). It needs the Spectrum's ROM, 16 KiB, your own: `/NILESWAN/SPEC48.ROM`.
For a tape, `LOAD ""` is typed and the ROM's loader is given each block at
once.

The machine: the Z80 through the recompiler (sfswan's flat memory: the
48K's 64 KiB as one, the screen's writes marked as they happen), the ULA's
picture (pixels and attributes, FLASH included) on the WonderSwan's tiles,
the beeper on a sound channel, the keyboard's half-rows, the
Kempston port and the floating bus.

What makes it faster: LDIR, LDDR and their kind done at once, with the
screen's cells marked; `IN r,(C)` through the helper's short way; waits on
the floating bus skipped to the line they wait for; only the cells whose
bytes were written (or whose FLASH changed phase) converted again, each to a
WonderSwan tile of its own.

| Keys | Function |
|---|---|
| X1-X4, A | The joystick: Kempston, Sinclair, Cursor, QAOP or none (OPTIONS, or the last place of the keyboard) |
| B | SPACE (ENTER with QAOP) |
| Y1-Y4 | Move the view over the picture |
| START + Y2 (Y right) | **The keyboard** on the screen, at the bottom: the X pad chooses, A holds the key down, B is ENTER; CS and SS (CAPS and SYMBOL SHIFT) are for the next key; BK is BREAK |
| START + Y3 (Y down) | The on-screen menu; the whole picture squeezed into the 144 lines is its VIDEO > STRETCH (4% of the console's time from patch 514) |
| START + Y1 (Y up), held for a second | Back to the menu |
| START + Y4 (Y left) | The numbers, on and off |

Why experimental: the Spectrum draws everything with its CPU, so games that
redraw much of the screen each frame (Batman, Back to Skool, Arkanoid) run
well below full speed; the beeper's sound follows the game's speed. Not done
yet: the 128K and its AY, the border, `.tzx`, tapes with a loader of their
own.

## Changelog

One line per commit, oldest first. The patch number (shown as `P` at
the top right while playing) exists from patch 90; the commits before
it are listed in order without one.

### Before patch 90

- Game Gear emulator plugin (experimental)
- Z80 -> V30MZ recompiler, first part (PC only, not built yet)
- fix the build (MAP_SIZE), no far memcmp
- recompiler runtime, the recompiler is now the default CPU
- recompiler: do not read the bank ports back; diagnostics
- recompiler diagnostics: self-check mode, PSRAM bank test
- recompiler: fix the work RAM segments with 16-bit ints
- faster timing, VRAM fast path, dynamic block lookup; clearer diagnostics
- sampling profiler in the right border
- 6 code cache banks, RETI/RETN translated, flush counter shown
- shared OUTI routine, wait loops end the run, EI without the interpreter
- native LDI runs, SBC/ADC HL, INC/DEC (IX+d); repeated instructions without the dispatcher
- far links between code banks, guarded links between slots, helpers without leaving the block, VDP ports, native LDIR
- shorter linked exits and RAM writes through (HL)
- L0 cache in IRAM for RET / JP (HL) lookups; fix the start-up checks
- fix the WS build of the recompiler (drc_tramp declared after use)
- translate code in work RAM, with self-modifying LD A,(nn)
- start-up text on every other row
- start the lines reached by the CPU in one pass (AL time)
- OUTI runs that leave the VRAM path finish in C, not instruction by instruction
- link into blocks in work RAM, and find them through DYN
- longer blocks through JP/JR and short CALLed routines
- fix the 16-bit overflow warnings in gg_run_frame
- VDP status reads and the fixed ports without the C helper
- frame limiter at 59.92 FPS; scroll register writes that change nothing stay in the code
- move big buffers out of the internal RAM below 4000h (stack room)
- diagnostics, switch off JP/JR following or CALL inlining at start
- turn off following JP/JR inside blocks by default
- lighter dispatcher (L0 lookup in C, self-check sums only when on)
- take IM 1 interrupts in the dispatcher
- start the next line from the dispatcher, not the frame loop
- line interrupts handled without leaving drc_enter
- OUTI and LDI runs copied with rep movsb
- rotates and shifts keep their flags in x86 flags when they can
- name table routine with a row table
- cld before the rep movsb of the OUTI and LDI routines
- diagnostics, X4 at start turns off patches 29-32
- LDI rep movsb path, refuse destinations in the RAM mirror
- OTIR translated (the OUTI routine, 64 bytes per turn)
- line events at the block exits, in the generated code
- horizontal scroll splits recorded by the VDP control routine
- name table routine, palette and flip bits from a table
- OUTI routine, one page-class lookup instead of three range checks
- keep the WS screens on when the display was on at the frame start
- single VRAM writes find the name and sprite tables from the page class
- LD A,I and LD I,A translated
- block copies to PSRAM with _fmemcpy, table entries in one window switch
- VDP data writes to CRAM through a generated routine, not the helper
- port helpers without the mapper snapshot, PSG tone divider from a table
- flags in AH only as far as they are read later
- runs of LDI/OUTI in RAM code cut to the RAM block size
- sprite tile writes in the frame interrupt deferred to the end of the frame
- Sonic, screen shown when the display goes on during the frame
- vertical scroll set at the end of the WS screen, like the horizontal one
- sprites outside the view not given to the WS
- scroll splits the WS line interrupt reaches late are applied at once
- defer all VRAM tile/name-table writes to the end of the WS screen
- defer only tile data; scroll before the VRAM commit; no vblank spin
- diagnostics for the end-of-screen interrupt (L, K, E)
- tile log copied with REP MOVSW; diagnostics M, Y, J
- diagnostics for Sonic's device-only scroll split (G, registers, RAM)
- diagnostics column (Y4 at the start): where Sonic's frame interrupt is taken
- diagnostics: the frame position when a scroll split is recorded
- cycles left after a mapping change: 32-bit and the real count
- map relaid with room around the view; two sprite tables
- interrupt entries in assembler that load DS and ES
- present a Game Gear frame only after the last one was shown
- a VRAM read applies only the byte it reads, not the whole log
- Sailor Moon S: RRD/RLD translated, PSG writes queued, frame shown at line 193
- declare video_present before gg_platform_frame_end
- no split dropped at the bottom when the list is full; SYNC profiled as PO
- same-value bank and VDP register writes without a helper; video_present timing
- line interrupt, sprite table and PSG queue in assembly
- psg_st not static on the WS
- line interrupt back to the full entry
- slot 1/2 bank changes and joypad reads without helpers
- VRAM reads with a long tile log, helper time in the Y4 column
- V counter without the helper, no deferring after many VRAM reads
- translator reads Z80 bytes through a kept pointer; wsprof.py
- translator byte reads inline
- diagnostics show the last block translated
- mapper routines write the WS bank ports; wsrun.py
- IXH/IXL translated; quick redispatch from L0 in drc_fast_reentry
- LD A,R and IN r,(C) on the VDP data port translated
- optional niledebug poll in the frame loop (NILEDBG=1); ggsyms.py
- cheaper OUTI/OUTD runs (flags in the caller, only when live)
- Game Gear ROMs up to 1 MiB
- long OUTI-only blocks in RAM, checked with one REPE SCASW
- VRAM reads outside the deferred pages skip the log scan
- lighter DYN lookup and class routine for deferred tile bytes
- OUTI runs to CRAM handled in the run routine

### On the console

Until 2026-11-16 everything was run in nileswan-medem and in the PC
tools. On a SwanCrystal with a nileswan (Gio's), measured with the test
in gbswan (`make -f Makefile.ggswan GB=1 GBX=-DGB_HWTEST`: five pages
before the game, START for the next) and with ggswan's X3 (X down):

- A write to the linear area (segments 4000h-F000h) does nothing. PSRAM is
  written through the RAM window (segment 1000h) with port CEh bit 0 set,
  at bank ((port C0h << 4) | segment's top digit) & the ROM banks' mask
  (port E4h: C0h was 3Fh, the mask 01Fh, so segment 4000h is bank 14h).
- The tile bank bit of a screen entry works in the 2 bits a pixel color
  mode. A program is started in the mono mode (port 60h read 0Ah, or 00h
  with the menu's "fast SRAM" on); the first screen drawn right after
  setting port 60h to 80h showed its tiles read another way, the second
  was right. Set at the start of the vertical blank and again two frames
  later, the first is right too.
- Code runs exactly as fast from PSRAM (the linear area) as from the
  internal RAM, in all fifteen tests.
- What things cost, in cycles (a line of the display is 256): a NOP 1;
  `mov al, [bx]` and `mov ax, [bx]` 2; `mov ax, [bx + 1]` (a word at an
  odd address) 3.5; `mov al, es:[bx]` in the cartridge's RAM 3.5, and 2.5
  with its wait off (port 60h bit 1); PUSH AX and POP AX 3 the pair;
  `shl ax, 4` 3; a short jump 4 to an even address and 5 to an odd one, a
  near jump 5 and 6; a near call, its return and a short jump 20; `in ax,
  D2h` and `out D2h, ax` 10, and 8 with the ports' wait off (port 60h bit
  3); sixteen bytes like translated code (`add bx, dx` / `mov al, [bx]` /
  `mov [m], al` / `sub word [m], 5` / `jle` / `mov ah, al`) 15. So: an
  instruction costs the larger of what it takes to run and half a cycle a
  byte of its code, plus a cycle for each access to data (two for a word
  at an odd address, one more in the cartridge's RAM with its wait on),
  plus 3 for a jump taken (4 to an odd address). The tables of cycles the
  emulators and `gbrun.py`/`wsrun.py` use (an instruction 1 to 3, a jump
  4) are about a third short of this for translated code.
- Frames a second, ggswan, Sailor Moon S: title 45 (59 in nileswan-medem),
  in the game 37 (50). The menu's "fast SRAM" (port 60h bits 1 and 3
  clear) made no difference to be seen there and nothing went wrong with
  it on.
- From patch 185 `gbrun.py` and `wsrun.py` count these costs
  (`GBRUN_HW=1`, `WSRUN_HW=1`). The same scenes come to 1.34 (Super Mario
  Land 2) to 1.41 (Donkey Kong Land, X) times the cycles of the old count,
  which is the console's three quarters of the emulator's speed; ZAS in
  play is 36 frames a second there and 32-39 in Gio's photographs. Where
  the time goes does not change much (the console is slower nearly evenly):
  what the new count shows is what it goes on - in the translated code of
  Super Mario Land 2, 17% unconditional jumps, 16% instructions longer to
  fetch than to run, 14% accesses to data, 7.5% counting the Game Boy's
  cycles at each block's end, 5% storing N, 3% jumps to odd addresses.

### Patches 90-193

| Patch | Change |
|---|---|
| 90 | patch number on the start screen; profiling options |
| 91 | patch number also in the top right corner while playing |
| 92 | present the frame at line 168, after the last line shown |
| 93 | VRAM reads outside the tile log do not turn deferring off |
| 94 | tile log and sprite table handed to the WS together, off the last lines |
| 95 | wait loops on (IX+d)/(IY+d) skipped; HL's segment kept when only L changes |
| 96 | OUTI runs into the name table at once, one map conversion a word |
| 97 | wait loops with EI, and DI loops that go through EI / JP back |
| 98 | wait loops that leave with a conditional branch and come back with JR |
| 99 | fixes from ChatGPT's review of patches 89-98 |
| 100 | translator compiled with -O3 -fno-tree-vrp -fno-tree-pre |
| 101 | long blocks stop where a translated block starts |
| 102 | the profile column every second |
| 103 | IRAM/PSRAM benchmark (X3 at start), stub and link profiling |
| 104 | OUTI runs up to 4 bytes copied with a byte loop |
| 105 | inline cache at the DYN exits (RET, JP (HL)) |
| 106 | one routine for Shinobi's OUTI / OUTI / DEC L x 4 rows |
| 107 | OUTI runs to the VDP control port without the helper |
| 108 | samples played through the PSG volumes (Sailor Moon S voices) |
| 109 | background tile priority, faster DJNZ $ delays, longer PSG queue |
| 110 | background priority off by default, Y1 switches it |
| 111 | Y1 at the start selects the background priority |
| 112 | frame by frame (Y2 + Y4 stop, Y3 one frame) |
| 113 | V counter wait loops skipped at once (Sonic Spinball) |
| 114 | RRD / RLD without flags when nothing reads them |
| 115 | tile bytes appended to the log inside the block |
| 116 | START + Y1 held for a second goes back to the menu; cartridge RAM saved to .sav by the menu |
| 117 | frame by frame fixed (the pause waited for a line it never saw), frame number F while paused; cartridge reset before the soft reset to the menu |
| 118 | smsswan, step 1: PLUG_SMS.BIN from the same sources (-DGGSWAN_SMS), the 224x144 view over the whole WS screen, priority always on, .sms in the menu |
| 119 | line interrupts taken at their line (Super Monaco GP II: the status bar's digits torn, its scroll set lines late) |
| 120 | smsswan, step 2: the Master System palette and ports |
| 121 | a frame's scroll list starts at the end of the WS screen, with its tiles and sprites (half the screen jerking sideways for an instant) |
| 122 | a scroll split's line interrupt no longer lost when its line starts while it is being set (half the screen jerking sideways for an instant) |
| 123 | the map laid out again after the end of the WS screen, ahead of the raster (Sonic: a few rows jumping when the camera moves up or down) |
| 124 | smsswan, step 3: the Pause button (START, a non-maskable interrupt) |
| 125 | smsswan, steps 5 and 6: the view moved with the Y buttons, diagnostics with Y1 at the start, the Codemasters mapper |
| 126 | smsswan: the whole picture squeezed vertically (START + Y3), an experiment; the scroll list prepared with interrupts on |
| 127 | smsswan: the first 16 lines not scrolled sideways (register 0 bit 6: Wonder Boy III's status bar) |
| 128 | smsswan: palette writes in the recompiler without the C helper |
| 129 | smsswan: the 224-line mode (Micro Machines and the other Codemasters games) |
| 130 | smsswan: the sprite collision flag, for the games that test it |
| 131 | line interrupts every few lines taken without going back to C (Sonic Spinball: about a fifth less time a frame) |
| 132 | the loop OUTI / JR NZ (OTIR written as a loop: Shinobi, Columns, Alex Kidd) sent to VRAM in one go |
| 133 | Sonic while playing: name table entries from two OUTIs in their own routine, nothing done for bytes already there, a single LDI and sprite table bytes without a routine call (about 14% less time a frame) |
| 134 | routines for a tile row sent as OUTI x 3 + OUT (Sonic's own tiles) and for a name table entry sent as OUTI + OUT (Columns: its wells, 59 k cycles a frame to 37 k) |
| 135 | an OUTI alone through the single write's code, sprite table words in the entry routine, name table runs already in VRAM skipped (Super Monaco GP II); wsrun counts cycles as Mednafen does |
| 136 | translated code: (IX+d) in work RAM in place, RAM writes through HL, DE, BC shorter and without losing the segment of HL, INC HL keeps it too, EXX with MOVs; the scroll splits' merge stops at the first pair one apart |
| 137 | more scroll splits than fit: thinned out a quarter at a time with a threshold for the frame, looking only at the ones added since the last pass (Super Monaco GP's road in a bend spent 18% of its time dropping them one by one) |
| 138 | 64 scroll splits a frame instead of 24 (the road of Super Monaco GP: its edges in steps of 4 pixels), paid for by a short path in assembly for the line interrupt of a split; irqtest.py compares it with the C handler |
| 139 | Shinobi: a block in RAM that finds its code changed empties its own L0 entry, not the whole cache (6000 cycles every other frame, and the line interrupt late in nileswan-medem: the fence broken in two); long copies in pieces; the backdrop from the tiles that show color 0 (the map screen's brown bar); wsrun lists the long REPs, wssim probes a pixel |
| 140 | from a review of smsswan: the stack outside the work RAM (a table in ROM read with POPs, the RAM's mirror) goes to the interpreter instead of other bytes of IRAM; smsswan starts with the VDP registers as the BIOS leaves them; PSG: tone 0 as 1, noise that follows tone 2 below the WS's slowest rate; the collision flag also for a status kept and tested later; LD A,R moves with the cycles; Codemasters cartridges without the Sega mapper's routines; mksptest.py |
| 141 | diagnostics: Z and the bank, under the FPS, when a game maps a ROM bank other than 0 in slot 0 (the one case left from the review of patch 140) |
| 142 | sgswan (the SG-1000), step 1, nothing on the WonderSwan yet: the machine in `core/` under `-DGGSWAN_SG1000` (ports, the TMS9918A's registers and status, the sprites' flags worked out once a frame), `host/sgtest` with a reference renderer of the four screen modes and the sprites, the test ROMs of `mksgtest.py`; the plan and the memory map in `SG1000.md`. `PLUG_GG.BIN` and `PLUG_SMS.BIN` are the same bytes as patch 141 but for this number |
| 143 | sgswan, the SG-1000 plugin: `PLUG_SG.BIN` (`SG=1`), `.sg` in the menu. The TMS9918A's screen on the WonderSwan (`ws/sg_video.inc`: patterns turned into tiles when a character in the view shows them, sprites 8x8, 16x16 and magnified, the 224x144 view), its ports and block I/O in the recompiler, RAM at 8000h after a short ROM (The Castle) and at 2000h where the ROM is empty (the 8 KiB RAM adapter's games); `wssim_sg`, `libdrcsys_sg.so`, `wsshot.py`. Not yet tried on a device or in nileswan-medem. `PLUG_GG.BIN` and `PLUG_SMS.BIN`: the same bytes as patch 142 but for this number |
| 144 | LDIR and LDDR to somewhere outside the work RAM (the cartridge RAM, ROM), in all three plugins: after the interpreter had done the copy, the block went back to the instruction with BC = 0 and copied 64 KiB more, over all of the memory; and its cycles were counted with a byte too many, most of a frame lost or gained each time. Found with sgswan's The Castle; `mkldirtest.py` |
| 145 | sgswan: the four sprites to a line of the TMS9918A, on and off with START + Y3 (Y down), off at the start (all the sprites shown, as before). The lines of a sprite the chip leaves out are empty in a set of tiles made for it; the picture is then the reference's to the pixel in Star Force, TwinBee and Zoom 909. The sprites' tiles were not made again when a game changed the sprites' size and wrote the table in the same frame. `PLUG_GG.BIN` and `PLUG_SMS.BIN`: the same bytes as patch 144 but for this number |
| 146 | The SF-7000 (the SC-3000's disk unit), step 1, nothing on the WonderSwan yet: the machine in `core/` under `-DGGSWAN_SF7000` (64 KiB of RAM with the IPL over the first 16, the two 8255s, the keyboard matrix, the uPD765 and its disk with the index hole Disk BASIC times), an IPL of its own in place of Sega's (`host/mksfipl.py`), `host/sftest` (keys typed, the disk changed) and `host/sf_unit` (56 checks through the ports). On the PC the three disks tried start: Disk BASIC 1.0p and Astro from The Complete Arcade Pack, Kamikaze with `BOOT`, Poseidon Wars. `SF7000.md`. `PLUG_GG.BIN`, `PLUG_SMS.BIN` and `PLUG_SG.BIN` are the same bytes as patch 145 but for this number |
| 147 | The palette with the frame, in ggswan and smsswan: a color the game writes goes to the WonderSwan's palettes at the end of the WS screen, with the scroll, the tiles and the sprites of the frame it belongs to, and no longer at once, in the middle of the screen being drawn and a WS screen or two before the rest. Shinobi moves the bars of its fence by turning four colors round: the fence was broken in two, one part two pixels ahead of the other. In `wssim` the WS picture of Sonic, Shinobi, Super Monaco GP, Aladdin, Columns, Batman Returns and Sailor Moon S differs from the Game Gear's by 0.0-1.4% of the pixels on average, from 1.0-9.0%. `drcsys.py --pal`. The menu: Settings > System > Save data management, first in the list and on by default; off, no save data is loaded into the cartridge at launch and none is written back to the card when the menu starts again (for where the save memory is not the physical cartridge's). `PLUG_SG.BIN`: the same bytes as patch 146 but for this number |
| 148 | sfswan, the SC-3000 with the SF-7000's disks: `PLUG_SF.BIN` (`SF=1`), `.sf` in the menu. The recompiler with all of the memory RAM (one WonderSwan segment, a map of where code was translated from, code that writes over code run by the interpreter where it is), the disk and a system disk (`/NILESWAN/SF7000.SF`) in PSRAM, the TMS9918A's text mode (in sgswan too), a keyboard on the screen (START), the built-in IPL's long parts done by the machine. Run in the PC tools only, the device build in `wsrun.py` too (to Disk BASIC's prompt and `FILES` through the keyboard on the screen); about half the SF-7000's speed at the prompt. `SF7000.md`. sgswan and sfswan: the four sprites to a line are START + Y2 (Y right) now, START + Y3 (Y down) is kept in every plugin for the whole picture squeezed. ggswan, smsswan, sgswan: the translator writes the same bytes as patch 147 (`drcsys.py --same-code`); `wsrun.py` with the WonderSwan's keys (`WSRUN_WSKEYS`) and a second file (`WSRUN_SYS`) |
| 149 | ggswan: the sprite collision flag (VDP status bit 5), which only smsswan had: Batman Returns reads it for its hits (`IN A,(BFh)` / `AND 20h`) and walked through everything. As smsswan's: worked out once a frame, only for a game found to test the flag (of seven games tried only Batman Returns), and it costs: Batman Returns in its first level goes from about 70 k to 84-98 k cycles a frame in `wsrun.py`. In both plugins a sprite with no pixel is left out early (a sprite table never written, 64 empty sprites in one place, took 1.4 million cycles a frame); the flag is the same as a count of the sprites on each pixel in every frame tried (`GGSWAN_COLL=1` in `wssim`, now for ggswan too). The menu: the game icon for `.gg`, `.sms`, `.sg` and `.sf` files. `drcsys.py` moved the windows only for ports C0h-CEh: with the bank ports at D0h-D5h since patch 148, games with a mapper ran wrong in it (patch 148's `--same-code` check was repeated with this corrected: the same result). The sgswan and sfswan binaries are not the same from one build to the next (their size changes by a few bytes with the same sources: to be looked at) |
| 150 | sgswan, sfswan: the whole picture squeezed, START + Y3 (Y down), as smsswan's: the view is all 24 rows and the line interrupt adds 1 to the Y scroll every three lines (`sg_line_entry` in assembly, 47 a WS screen); sprites placed on the squeezed picture, their height kept; not in text mode. `sgirqtest.py` (the interrupt in Unicorn, served late too), `GGSWAN_SQUEEZE=1` in `wssim_sg` with the reference squeezed. Not on a device: `wsrun.py` has no interrupts. sfswan: a disk whose system is not Disk BASIC (Kamikaze, to be started with `BOOT`: by itself its screen is mirrored) is started from the system disk and `BOOT` typed for it |
| 151 | START + Y4 (Y left) shows and hides the numbers while playing, in the four plugins (ggswan: Y4 first; smsswan: the numbers or the background's priority). The sprite collision flag: the pairs compared sideways first, from a table of the X positions (measured in `wsrun.py`: no gain, the routine is 9-15% of Batman Returns' frame all the same: 100 pairs looked at, 2 compared by rows; the C of the loop is what costs). From the list of smsswan optimizations reviewed with measurements (`GGSWAN_COLLSTAT=1` in `wssim`): keeping the flag's result between frames is not worth it (what it is made from is the same as the frame before in a tenth of Batman Returns' frames in the game, half of Castle of Illusion's with its title); the squeezed picture's Y-only events and the sprite builder's tests would save 3 or 4 instructions each: left as they are |
| 152 | The sprite collision flag's walk of the sprite table in assembly (`coll_scan`, `drc_asm.s`; the rows of a pair that overlaps stay in C, `coll_pair`), and the sprites with a tile found to have no pixel passed over at once. Batman Returns in `wsrun.py`: 96/86/83 k cycles a frame in its first level before, 93/83/79 k now; before the game 94/31/59/30 k, now 87/22/50/22 k (85/20/48/19 k with no flag at all, patch 148). `colltest.py`: the device's routine in Unicorn on 3,102 states saved by `wssim` (`GGSWAN_COLLDUMP`), the same flag as the C in all of them |
| 153 | gbswan, a Game Boy plugin, step GB0: nothing of the Game Boy yet. `PLUG_GB.BIN` (`GB=1`, sources of its own in `gb/`), `.gb` in the menu; it shows a test of the video planned: the WonderSwan Color's 2 bits a pixel color mode, whose tiles are the Game Boy's byte for byte, the Game Boy's video memory at 2000h-3FFFh of the internal RAM so that background and sprites use the patterns where the program writes them, the C data and stack below 2000h (checked at build), screen 1 for color 0's shade, screen 2 in a 160 x 144 window, sprites over and behind it cut by the sprite window. `GB-MEMORY-MAP.md`; `host/gbrun.py` runs the device build in Unicorn and draws that mode. Not run on a WonderSwan. The other four plugins: the same sources |
| 154 | gbswan: START + Y1 (Y up) stopped the emulator instead of going back to the menu (Gio, nileswan-medem; the rest of step GB0's test was as expected there). The plugin now sets the nileswan up as the other plugins do before anything else (clock, I/O and SRAM on, the RAM window's mask): the difference found with their way out, not confirmed as the cause |
| 155 | gbswan, step GB1, on the PC only: the Game Boy itself as a reference, in `gb/core` (the SM83 with every bus access a machine cycle, the bus, MBC1, MBC2, MBC3 without its clock, MBC5, the timer, the serial port, the keys, the OAM DMA, and the LCD with a picture drawn a line at a time); `gb/host/gbtest` runs a ROM (trace, keys, picture) and `gb/host/gbsuite.py` the test ROMs: Blargg's `cpu_instrs`, `instr_timing`, `mem_timing`, `mem_timing-2`, `halt_bug`, the 54 of Mooneye's acceptance tests for the DMG that are not about the LCD, 27 of 28 of its cartridge tests, dmg-acid2; 5 of 12 of Mooneye's LCD tests. `GB-ACCURACY.md`. The plugin on the WonderSwan is still the video test (its sources moved to `gb/ws`) |
| 156 | gbswan, step GB2, on the PC only: the LCD's timing as the test ROMs measure it (when STAT shows each mode and when its interrupts are asked, the video memory and the OAM refused to reads and writes at their own dots, the line after the LCD is turned on, LYC's comparison kept with the LCD off, what the sprites add to the drawing of a line). Mooneye's `acceptance/ppu`: 12 of 12 (5 before); dmg-acid2 the same picture as its reference; 33 of 47 of the older LCD tests of wilbertpol's fork, run by `gbsuite.py` from the text they leave on the screen (`gbtest -s`). `GB-ACCURACY.md` |
| 157 | gbswan, steps GB3-GB5: the plugin runs Game Boy programs, far too slowly to play (about a frame a second: the CPU is the C interpreter). `gb/core/gbf_hw.c`, the machine by events (cycles counted to the next thing due; LY, STAT, DIV, TIMA worked out when read), with the reference's CPU and mappers; on the PC with the reference's renderer (`gbftest`) it shows the same pictures as the reference in the eight games tried, and passes the tests that are not about timing. `gb/ws`: the ROM read into PSRAM and mapped by the cartridge's windows (1 MiB at most), the picture with the WonderSwan's hardware (the video memory as the tiles, a WonderSwan map kept for each Game Boy map, screen 2 for background and window switched at their lines by the line interrupt, the sprites sorted as the DMG covers them), the keys. `host/gbrun.py` now runs the plugin with a ROM and the interrupts; `host/gbcmp.py`: the plugin's first screens are the PC's in six games of eight, pixel for pixel. `GB-IMPLEMENTATION.md`. Not run on a WonderSwan |
| 158 | gbswan, step GB7 first: a recompiler for the Game Boy's CPU (`gb/ws/gb_drc.c`, `gb_drc_asm.s`, `GB-ABI.md`): A, BC, DE, HL, SP in AL, CX, DX, BX, BP; Z, H, C the V30MZ's own flags, kept in AH only when something would lose them (a pass over the block finds which are still wanted); everything from 8000h up but the cartridge's RAM 6000h lower in the internal RAM, the high RAM and the I/O registers too; blocks joined by jumps, returns looked up by an assembly routine; code in RAM translated with a copy of its bytes to compare; loops that wait on memory, LY or STAT given their time at once; what is not translated left to the interpreter an instruction at a time. In `gbrun.py`: Blargg's 11 CPU test ROMs pass in the plugin, the first screens are as before, and a frame costs 31-62 thousand V30MZ cycles in Batman, Super Mario Land and Balloon Kid (51,430 is full speed), 110 thousand in R-Type, half a million and more in Castlevania II, Yoshi and Super Mario Land 2 (`GB-IMPLEMENTATION.md`). Figures on the screen with START + Y4 (Y left). Not run on a WonderSwan |
| 159 | gbswan: sound (`gb/ws/gb_sound.c`: the two squares, the wave with the Game Boy's own samples and the noise on the WonderSwan's four channels, lengths, envelopes and sweep stepped once a frame); a cartridge with a battery saved to `.sav` by the menu as the Game Gear's are (the menu's part only compiled); and speed. The STAT interrupt's events only where its signal can rise; P1, the ROM bank register, the cartridge's RAM and a stack in it by the assembly routines; writes to the scroll, palettes and DMA registers that stay in the block; the sprite table in assembly; a fault of 158 fixed (a loop that jumps back to its start taken for one that waits whichever of its jumps did it: Balloon Kid's water a frame out). In `gbrun.py`, cycles a frame with sound (51,430 is full speed): Castlevania II 27 thousand (470 before), Balloon Kid 30, Super Mario Land 31, Bubble Ghost 34, Batman 48, Yoshi 55 (510), R-Type 65 (110), Super Mario Land 2 70 (895). `gbrun.py`: a profile by routine and by block, the sound registers as a WAV, HLT told from a stop elsewhere. Not run on a WonderSwan |
| 160 | gbswan: faster, and a fault of 159. The fault: the table's key for the second ROM area's bank was no longer set when the bank changed through C (a line lost in 159: MBC1 cartridges over 512 KiB, MBC5's ninth bit), so a return could find the wrong bank's block; 13 of Mooneye's cartridge tests now run in the plugin. Faster: after a write to an I/O register the block goes on unless an interrupt can be taken or the time is up (it left for the dispatcher every time); a loop that waits for a STAT mode is one routine call that passes the time and reads STAT; returns jump through the blocks' table; the sprites sorted from last frame's order. The background's palette is now set at the lines the program changes it at. `gbrun.py` can count frames, keys and the profile in Game Boy frames (`GBRUN_GBTIME`), which is what makes two builds comparable: 159's table was not. Cycles a frame, 159 then 160 (51,430 is full speed): Batman 68,590 to 45,927, R-Type 69,048 to 58,492, Castlevania II 72,209 to 64,653, Yoshi 54,982 to 53,694, the other four 17-33 thousand as before. With keys, at frame 840, five games' pictures are the PC's to a few pixels. Not run on a WonderSwan |
| 161 | gbswan: MBC3's clock, and faster again. The clock (the registers' behaviour as Peanut-GB, MIT, has it) counts the Game Boy's frames while the game runs and is not kept between runs; rtc3test's basic and range tests pass but "Tick". Faster: PUSH AF and POP AF with the stack in the high RAM went through C for every byte (Castlevania II); a wait for a STAT mode is found anywhere in a block, not only at its start, and where it ends comes from a table; a constant written to P1 is one byte moved (Yoshi reads the keys two hundred times a frame). Cycles a frame, 160 then 161 (51,430 is full speed): Castlevania II 64,653 to 45,478, R-Type 58,492 to 50,425, Yoshi 54,034 to 46,035, Bubble Ghost's title 33,228 to 16,602, the other four within 5%: all eight under a frame's time in the scenes measured. `gbrun.py` counted a Game Boy frame twice now and then (keys a frame off in some runs): corrected, and it prints checksums of the Game Boy's memory to tell two builds apart. Not run on a WonderSwan |
| 162 | gbswan, the picture: the patterns' place (LCDC bit 4) and the sprites' size (bit 2) changed in the middle of the frame. Each of the Game Boy's two maps is now kept as two WS maps, one for each place the patterns can come from, and the line's list names the one to show (before, the whole frame had the bit's last value: a status bar with its own patterns was wrong); a sprite is 8 x 16 if the bit was set at its top line. For the two more maps (they must be below 8000h) the stack went to D000h-D7FFh and the sound's waves to 0FC0h. dmg-acid2 in the plugin: right but for the "!" (an eleventh sprite, shown) and the lines of a window starting in the middle of the screen. `gbrun.py` drew its pictures a line early at every split and with the last palettes: with that corrected the eight games' pictures at frame 860, with keys, are the PC's pixel for pixel (the few to a thousand pixels of difference in the notes of 159-161 were the tool's). Cycles a frame within 1% of 161. Not run on a WonderSwan |
| 163 | gbswan after its first run in nileswan-medem (Gio, patch 161): the pictures right, the games in play far slower than the scenes measured here said (Yoshi 8 frames a second, Super Mario Land 2 27-35). In the recompiler now: DAA; RLC, RL, SLA, SWAP, SRL, RES, SET and the like on (HL) (they went to the interpreter, an instruction at a time); the high RAM through HL, BC, DE with no routine; a pointer loaded with a constant in the block (LD HL, nn, then INC and DEC) is that address, with nothing checked; a constant address in the cartridge's RAM and a stack there, in line. Yoshi in play 349,589 cycles a frame to 53,446, Super Mario Land 2 in its first level 82,174 to 59,132 (51,430 is full speed: both still over). START + Y4 (Y left) shows the patch number too (PAT). Not run on a WonderSwan |
| 164 | gbswan: a scrolling picture went a step back every few frames (Gio: Super Mario Land's scroll in jerks). Two faults in how a frame's list of scroll and map changes reaches the screen. The list was marked ready after the wait for the frame's time, by when the vertical blank interrupt, served during the wait, could have shown it already: the mark then stood for the other list, an older frame's, shown next. And the frames' time was counted in whole WonderSwan frames, so every Game Boy frame started at a vertical blank and ended near the next: a little more work and its picture missed it. Now the list is ready when made, one not shown yet is not made over, and the frames start 200.91 WonderSwan lines apart by the line counter. In `gbrun.py`, walking right in Super Mario Land, screen 2's scroll at each WonderSwan frame: before 252 252 254 255 0 0 255 1 (back and forth), now every value once and in order, one frame in four or five shown twice (59.7 pictures a second on a 75.5 Hz screen). Not run on a WonderSwan |
| 165 | gbswan: the blocks' table has 8,192 places (4,096: with about 3,000 blocks a new one found no place in 8 tries and everything was forgotten and translated again, which is the pause Gio saw in Castlevania II with FLS at 1); the translator reads a block's bytes once, from where they are; a pointer the block loads into the cartridge's RAM is accessed in line; the OAM copied from the cartridge's RAM in one move (Super Mario Land 2, every frame). Super Mario Land 2 in its first level 59,132 cycles a frame to 55,454, Yoshi in play 53,446 to 52,490 (51,430 is full speed). Balloon Kid in play measured for the first time: 62,267, of which about 17,000 are the translation of the two new blocks a frame that scene meets (some 9,000 cycles a block: the translator is slow, and that is what a game does when something new comes on the screen). Not run on a WonderSwan |
| 166 | gbswan: six scenes in play are now what is measured (Castlevania II's Crystal Castle, Batman's and R-Type's first levels, Yoshi, Super Mario Land 2's first level, Balloon Kid's stage 1: `GB-IMPLEMENTATION.md`). The translated code calls its routines where they are (it went through a table of jumps: 4 cycles a call, thousands of calls a frame); a return's lookup starts from the flags of the cycles' subtraction; a loop that only counts BC down is passed over to its last turn; the translator's first pass does less for each instruction. Cycles a frame in play, 165 then 166 (51,430 is full speed): Castlevania II 63,426 to 60,906, Batman 63,630 to 61,353, R-Type 54,691 to 53,042, Super Mario Land 2 55,454 to 53,013, Balloon Kid 62,267 to 58,809, Yoshi 52,490 to 50,548: only Yoshi under a frame's time. Not run on a WonderSwan |
| 167 | gbswan: Super Mario Land's picture jumping sideways for an instant (Gio, patch 166 in nileswan-medem): its status bar's STAT interrupt was lost when a timer interrupt came just before it; events that are due are now done before the next is looked for. Speed, on a new set of eight scenes in play (the three slow ones of the old set and five ROMs of his: `GB-IMPLEMENTATION.md`): returns look their block up in two small tables in the console's RAM first; loops that only copy or fill are done at once; reads from ROM through a pointer are in line; `CP (HL) / JR` waits are passed over; code in RAM that changes is kept in each of its forms instead of being translated again every time (R-Type II 45,756 cycles a frame to 35,563, Donkey Kong Land 143,178 to 90,499), or run by the interpreter when it is made anew for every use; a block's places in the table are spread (Donkey Kong Land forgot all its blocks with the table an eighth full); cartridge register writes that change nothing cost little. Castlevania II 60,906 to 58,256, Batman 61,353 to 58,734, Super Mario Land 2 53,013 to 51,606, Race Drivin' 151,752 to 142,393, X 111,375 to 114,516 (slower: see there), ZAS 67,813 (51,430 is full speed): only R-Type II is under a frame's time. Not run on a WonderSwan |
| 168 | gbswan: R-Type II's status bar jumping sideways (Gio, patch 167 in nileswan-medem; not the fault 167 guessed): a wait for the horizontal blank begun in the vertical blank was passed over in one step, to the next frame's first line, and the vertical blank's interrupt taken only there; every dozen frames the game had not set its line interrupt in time. No wait is now passed over beyond the next event (`GB-ABI.md`, "Time"): the bar is right in 60 frames of 60 in `gbrun.py`. Code in RAM that is made anew for every use goes straight to the interpreter (Donkey Kong Land 90,561 cycles a frame to 89,045). The others cost up to 2% more (X 116,665, Race Drivin' 143,685, ZAS 68,549, Castlevania II 58,583, Batman 58,986). Not found: R-Type's top row of tiles wrong at a point of its first level, Donkey Kong Land's Kong broken at times (`GB-IMPLEMENTATION.md`). Not run on a WonderSwan |
| 169 | gbswan: R-Type II's status bar, the rest of it (Gio, patch 168: the bottom still flickering): RETI went on by the return cache without a look at the interrupts waiting, so the STAT interrupt behind the vertical blank's, where the game sets its line interrupt, was at times taken a frame late. RETI now leaves through the dispatcher when one waits. And speed for the slow games, cycles a Game Boy frame in `gbrun.py`: ZAS's logo 159,543 to 72,387 (a line that changes only the scroll is a short list entry; SCY, SCX, BGP, WY and WX written by a routine of the recompiler's), Race Drivin' 143,685 to 109,938 (operands of code in RAM that the game changes read at run time, not a new form each time; "RAM on" written again with the same value returns at once), X 116,665 to 92,239 (the quick ROM bank write also for MBC2), Donkey Kong Land 89,045 to 85,404. Not run on a WonderSwan or in nileswan-medem |
| 170 | gbswan, the slow games again. Race Drivin' has more code than the recompiler has room for (1,737 blocks, 460,000 bytes, in its first twenty seconds; then everything is forgotten and translated again, five seconds at a frame or two a second): a block now ends where another already starts (from its sixth instruction), not with a second translation of the same code: 357,000 bytes at the same point. Code in RAM compared in one pass of the plugin's own routine, not by the C library first; `op_flags` from a table; a pointer whose high byte the block sets (`LD H, n`) read and written with nothing checked. Cycles a Game Boy frame in `gbrun.py`: Donkey Kong Land 85,404 to 78,192, Race Drivin' 109,938 to 104,873, the rest 0 to 2% less. Tried and left out: the tiles written in line, a compact translation after the room runs out (17% slower). Not run on a WonderSwan or in nileswan-medem |
| 171 | gbswan: leaving a block without the dispatcher. What most leavings are for (the event that is due, an interrupt to take, HALT's wait, on to the next block) is done by a routine in each code segment (`s_exit`), not in C; HALT is translated; a write to a sound register through a pointer is a byte moved; the dispatcher fills the two small tables; `gbf_hw.c` works out less for a STAT interrupt on LYC alone (asked for in patch 170's report: Batman's water, X's title at 8 frames a second, Castlevania II). Cycles a Game Boy frame in `gbrun.py`: X's title 343,316 to 232,860; Batman 58,191 to 51,752, Castlevania II 56,998 to 51,351, X 92,045 to 86,054, Donkey Kong Land 78,192 to 74,851, the other four 3 to 6% less. Not run on a WonderSwan or in nileswan-medem |
| 172 | gbswan: Donkey Kong Land's Kong no longer broken up. The game draws his next pose into a second set of tiles while the first is still on the WonderSwan's screen (which shows the patterns as they are, a frame behind the program); when a program is seen to write patterns of sprites on the screen while the picture is drawn, those writes now reach the tiles with the picture of the frame after (`gb_video.c`, "the patterns a frame late"): of 186 pictures in a row with Kong moving, 121 wrong before, none now; that scene 5% slower. `schedule()` in assembly and LYC written without C, for programs with an interrupt at a line or at every line (asked for in patch 171's report: Batman's and Castlevania II's water, X's fades): X's title 232,860 cycles a frame to 202,664, its fade 234,546 to 208,785. Not run on a WonderSwan or in nileswan-medem |
| 173 | gbswan: two more things out of C. The event in the middle of a frame (the timer's and LYC's: `gbf_event_asm`), with a short way through `schedule()` for LYC's interrupt alone; and code in the work RAM or the high RAM entered from the routine that looks blocks up (`s_lookup_ram`: its bytes compared there), not through the dispatcher. Cycles a Game Boy frame in `gbrun.py`: X's title 202,664 to 178,085, its fade 208,785 to 188,889; Donkey Kong Land 78,869 to 73,897, R-Type II 31,723 to 29,652, Batman 51,612 to 49,933, Race Drivin' 102,821 to 100,014, the other four 1 to 1.6% less; the same memory everywhere. The translator profiled by function and by instruction: no routine in it to convert, its time is spread evenly over the two long functions. Not run on a WonderSwan or in nileswan-medem |
| 174 | gbswan: the translator itself, a tenth to a fifth faster, the code it makes unchanged (the same blocks at the same places, the same memory in every scene). Profiled line by line (`gbrun.py` `GBRUN_FUNCDUMP`, the object linked with `-g`): three fifths of `translate_block`'s own time was what it does before each instruction. One table by opcode (flags, length, cycles, "the interpreter's") read once in the first pass and kept for the second, for three far tables and a switch of seventeen compares; a block put together in the console's RAM and copied to its segment once; tests and reads done once. Cycles a block: `translate_block` 5,682 to 4,548 at Race Drivin's start, 4,784 to 3,771 in Batman, 4,530 to 3,622 in Donkey Kong Land, 4,193 to 3,286 in X; `scan_block` 5,517 to 5,121, 5,378 to 5,005, 4,351 to 4,034, 3,924 to 3,590. Race Drivin's start, cycles a frame: 696,375 to 628,159. Not run on a WonderSwan or in nileswan-medem |
| 175 | gbswan: what the hottest blocks of the slow scenes showed. Super Mario Land 2's map (37 frames a second on Gio's screen) reads its data through a routine that sets the ROM bank and sets it back, 160 times a frame, each through the general write routine: `LD (nn), A` to the bank register now calls a routine of its own (`s_bankx`, `s_bank0`), and writes to the cartridge's RAM are looked for sooner: 84,014 cycles a frame to 74,163. ZAS: `ADD HL, rr` was seven instructions to keep flags nothing read; `add bx, rr` when H and C are set again first: 64,404 to 60,174. `s_wrt` tries the patterns first, then the maps. The translator asks the table whether a block starts at the next instruction only when a bit says one may (`DRC_HAS`): Race Drivin's start 628,159 to 603,032. Race Drivin' 99,125 to 93,065, X 86,072 to 82,479, Donkey Kong Land 72,329 to 69,631, Batman 49,528 to 48,029. Not run on a WonderSwan or in nileswan-medem |
| 176 | gbswan: the work RAM's echo put right, and four of the second opinion's small proposals. The code made took C000h-FDFFh as one piece at `[address - 6000h]`: E000h-FDFFh, the echo, was the console's 8000h-9DFFh, where the translator has had its buffer and its bitmap since 174 and 175; the range in line now ends at DFFFh and the routines do the echo (a stack in the echo is still not supported: the stack's own path is left as it was for the games whose stack is in the high RAM). A write the block knows is to the video memory calls `s_wrv`, with nothing after the call (11 bytes for 37); INC and DEC of BC, DE, HL are the V30MZ's one-byte ones when the flags are in AH or dead; INC and DEC (HL) work in place when HL is known to be in the work RAM; `ADD HL, rr` with only C needed is three instructions. Under 1% in the scenes (Batman and ZAS -0.7%, Race Drivin' -0.3%), the same memory everywhere; 24 tests pass. Not run on a WonderSwan or in nileswan-medem; no test ROM for the echo. |
| 177 | gbswan: Donkey Kong Land's Kong still broken up in some frames, most when he jumps (Gio, on patch 176). The game keeps two sets of tiles for him: it draws the next picture in the set that is not shown and then points his sprites at it. The patterns were kept a frame late (patch 172) only when the last one written was a tile of a sprite of the last frame's picture, which with two sets happens only now and then, and the keeping ended after 120 frames. Now the tile is also looked for among the sprites the program has just set (the OAM), and once on, the patterns stay late until the screen is turned off or a frame writes more tiles than can be kept. In a longer walk with jumps: 27 wrong pictures of 756 to 3 of 760 (the first picture drawn after the level's start, one Game Boy frame). The lines of the text shown at the start have a row between them (they touched). The other scenes within 0.3%. Not run on a WonderSwan or in nileswan-medem. |
| 178 | gbswan: the translator again, by its source lines' cycles. In the pass that writes the code, three fifths of the time were what is made ready for every instruction before anything is written: its three bytes read through a function, what is known of BC, DE, HL fetched, the EI before it looked for. In the pass that looks the block over, a quarter were compares for a few rare instructions made for all of them. Now: the bytes straight from the buffer; the rare ones marked in the opcodes' table and passed over with one test; what is known of the pointers neither cleared nor fetched before the block's first `LD rr, nn`; the hash for "a block already starts here" with the key's part ready. Race Drivin's start 605,626 cycles a frame to 522,307 (-13.8%), Batman's level 127,900 to 118,142, the same blocks and the same memory. In the game: Donkey Kong Land -2.7%, Race Drivin' -1.1%. Also measured, and not done: code interpreted the first time it is met (the numbers are in `GB-IMPLEMENTATION.md`, patch 177). Not run on a WonderSwan or in nileswan-medem. |
| 179 | gbswan: sprites in pieces for a frame when their picture changes - the coin that turns in Donkey Kong Land's "Select Game", its enemies (Gio, on patch 178 in nileswan-medem). Two things, neither seen by `gbrun.py`, which drew the sprites from the table as it was at the picture's end: the WonderSwan takes the table at line 142, for the next frame (`GBRUN_SPRLATCH=1` now does the same). The game copies its sprites to the OAM at line 128 of every frame, and the frame's sprites were set from the OAM at the frame's end: the next frame's sprites on this frame's patterns. What the OAM was before a copy made while the picture is drawn is now kept and used. And a frame that ended just before line 142 had its table half taken, or taken a frame after its list: such a frame now waits for the vertical blank. The coin against the reference's poses: 25 pictures of 131 wrong, then none of 172. Donkey Kong Land 0.9% slower in the game, the others the same. Not run on a WonderSwan or in nileswan-medem. |
| 180 | gbswan: the translator's first pass in assembly. `scan_block`'s loop, for the instructions it has nothing of its own to do for (most), is `gbd_scan_fast` in `gb_asm.s`; the rare ones, and those that change what is known of BC, DE, HL, are still the C's, one at a time; the flags needed before each instruction are `gbd_scan_live`. The code made is the same. Race Drivin's start 522,307 cycles a frame to 489,794 (-6.2%; 605,626 in 177), Batman's level 118,142 to 112,967. Tried and taken out: the same for the second pass's simplest instructions (LD r, r, the ALU with a register, LD r, n) - right, and slower (499,003): going from the C to the assembly and back for each run of them cost more than they saved. Not run on a WonderSwan or in nileswan-medem. |
| 181 | gbswan: a state kept and brought back, START + A and START + B held half a second (Gio's request): the whole internal RAM and the cartridge's RAM copied to two PSRAM banks the recompiler does not use, between two frames; on the way back the ROM's banks are set again and everything translated is forgotten. In memory only for now (lost on leaving the game); the `.sav` file is not touched. START reaches the game a tenth of a second late, so that a key pressed with it does not pause the game first. Super Mario Land 2 slow at times (Gio, on 180: 41 frames a second): its levels and its map are read a byte at a time through three routines that set the ROM bank, copy a byte and set the bank back, some 190 times a frame where a level scrolls; the seven instructions are now one routine (`s_far`) that moves no bank unless the byte is in the other bank, and then only the ROM window for the read: the slow stretch 70,387 cycles a frame to 63,279, the map 73,857 to 64,143. INC and DEC of an 8-bit register whose Z and H are set again before they are read are the V30MZ's and nothing else. Not run on a WonderSwan or in nileswan-medem. |
| 182 | gbswan: the state as a file on the card. START + A also writes it next to the ROM, `.st0` for the extension (16 bytes of header, the internal RAM from 0040h, the cartridge's 32 KiB: 98,256 bytes), and the game's start reads it if it is there and is this build's: a state survives the console being turned off. A fault of 181: a state kept in one game was still in the PSRAM when another was started, and START + B there brought the first game's memory back; the mark is now cleared at the start. In `gbrun.py`, which stands in for the card: kept in one run, brought back from the title screen of a fresh one with the same checksums, and the game goes on. Not tried with a card: nileswan-medem or the console. |
| 183 | gbswan: Super Mario Land 2's slow stretches again. After 181 the next thing in them was a loop that clears a row of the level in the cartridge's RAM, `LD (HL+), A / DEC D / JR NZ`, each byte the general write. The routine there was for that loop with B (`s_fill0`) is also for D (`s_fill1`), and both also fill the cartridge's RAM when it is plain RAM. The slow stretch 63,279 cycles a frame to 59,021 (70,387 in 180: 73% of full speed to 87%), the map 64,143 to 57,760 (73,857 in 180), the same memory; the four slowest games as they were. Not run on a WonderSwan or in nileswan-medem. |
| 184 | gbswan runs on the console. First run on a WonderSwan (Gio's SwanCrystal, 2026-11-16): the other four plugins ran, gbswan showed a screen of wrong tiles and then stopped. Two things the emulator and `gbrun.py` had let through: a write to the linear area (where the translated code and its table are read and run) does nothing on the cartridge, and the 2 bits a pixel mode set coming from the menu was not in effect for the first screen. Now every such write (the table, the code, the links between blocks, a state kept) goes through the RAM window with the PSRAM mapped there, as ggswan's always did, and the mode is set at the vertical blank, twice. `gbrun.py` stops at a write to the linear area. A test of the hardware in the plugin (`GBX=-DGB_HWTEST`): what works, and what instructions cost. Measured: code runs as fast from PSRAM as from the internal RAM; the console is at about three quarters of the emulator's frames a second (Sailor Moon S: 37 against 50), because an instruction costs at least half a cycle a byte of its code and a cycle for each access to data, a taken jump 3 more (4 to an odd address), a call and its return about 16, a port 8-10: "On the console" below. Also: the slow ways of PUSH and POP out of line (ZAS -2.4%, X -2.4%, Race Drivin' -0.7%, Super Mario Land 2 +0.2%, Donkey Kong Land +1.9%, in `gbrun.py`'s old cycles); ggswan's X3 (X down) test on a screen of its own. On the console: the games start, a state is kept and brought back (Gio). |
| 185 | The console's cycles in the PC tools, and the first things they showed. `gbrun.py GBRUN_HW=1` (and `wsrun.py WSRUN_HW=1`) count an instruction as measured on the SwanCrystal in 184; `GBRUN_KIND=1` says what the translated code's cycles go on. Then, each measured alone with that count: (1) a block joined to one a conditional jump can reach is "jg there; jmp short slow" in place of "jle slow; jmp near there" (four cycles for six); (2) every block starts at an even address (a jump to an odd one is a cycle more); (3) N is not stored before a jump to code that writes it before reading it (`n_dead`: three cycles and a half at most exits), nor before a write through a pointer that stays in the work RAM; (4) a program that keeps its variables in the cartridge's RAM and goes to them through pointers (Super Mario Land 2: 135 reads and 58 writes a frame through `s_rd` and `s_wrt`, 57 cycles each) gets that access in its blocks' own code (30 cycles), once the routines have counted 3000 such accesses in 32 frames - everything is then translated again, once; (5) POP with the stack pointer in the ROM (Donkey Kong Land draws from tables so, 64 a frame) reads its word from the ROM's segment, not through two calls of `s_rd`, and POP AF has the work RAM's case in itself; (6) the slow ways of PUSH and POP that 184 put apart go after the jump a following access already has, not after it under a jump of their own (a read after a PUSH ended with two jumps, ten cycles for four). Cycles a Game Boy frame, the console's count, 184 -> 185: Super Mario Land 2 62,726 -> 56,177 (-10.4%), Donkey Kong Land 97,300 -> 91,629 (-5.8%), ZAS 80,504 -> 77,203 (-4.1%), X 113,720 -> 108,368 (-4.7%), Race Drivin' 124,696 -> 122,135 (-2.1%); the Game Boy's memory the same in all five, the 24 tests pass. Tried and left out: the read's and the write's slow ways apart, and the routine's call before the ROM's read (each worse in Super Mario Land 2, by 0.7% to 2.2%). Not run on the console yet. |
| 186 | PUSH AF and POP AF in the block's own code. Each was a routine (`s_push_af`, `s_pop_af`: F made from AH and `drc_n`, or back) that then went through the push's or the pop's: about 54 and 48 cycles on the console, half of them the call, the jump between the two and the return. ZAS and X do some ninety a frame (their interrupt routines and their drawing): the routines were 7-8% of a frame there. Now the pop or the push is the block's usual one and the dozen instructions that turn the flags are after or before it; N is a constant there when the block knows it. Also the sprites' sorting loop tighter (a key below all the others ends the moves, one jump a move, no segment prefixes): ZAS -0.5%. Looked at and left: the Game Boy's cycle count in a register (DI is the temporary of nearly every routine: one to three cycles more at each of their calls for three less at each block's end); the sprites' order of two frames ago (ZAS moves its sprites round the OAM every frame, 195 moves a frame to sort them, and that order is no better); skipping the sprites when the OAM has not changed (never in ZAS; 35% of the frames in Super Mario Land 2, where the sprites are 5% of a frame). Cycles a Game Boy frame, the console's count, 185 -> 186: ZAS 77,203 -> 71,649 (-7.2%), X 108,368 -> 100,884 (-6.9%), Donkey Kong Land 91,629 -> 90,960 (-0.7%), Super Mario Land 2 56,177 -> 55,939 (-0.4%), Race Drivin' 122,135 -> 119,916 (-1.8%); the Game Boy's memory the same, the 24 tests pass. Not run on the console yet. |
| 187 | ggswan and smsswan: a state kept and brought back, as gbswan's (Gio's request): START + A and START + B held half a second. The whole internal RAM (the Z80's memory, the video memory, the screens, every variable) and the 64 KiB of SRAM behind the RAM window go to the two PSRAM banks after the block table's (linear segments B000h and C000h), and to a file next to the ROM, `.st0` (131,072 bytes), read at the start if it is this build's and this plugin's. Coming back: everything but the stack, the ROM's banks set again, everything translated forgotten, the sound's registers written again. On the Game Gear START reaches the game after eight frames of it alone, or as a short press when let go sooner (it is the game's Start, and was sent as soon as pressed: with A or B a moment later the game would have paused first); on the Master System START with A or B is not a Pause when let go. In `wsrun.py`, which now stands in for the file: Sonic (Game Gear) kept at frame 338 and brought back at 558 has at frame 700 the work RAM of a plain run at 480, and so has a Master System game; kept in one run and brought back at frame 138 of a fresh one, the work RAM at 300 is the plain run's at 500. Not sgswan (its screen's tables are in a PSRAM bank) nor sfswan (its memory is in PSRAM): next. Not run on the console or in nileswan-medem; the note on the screen was not looked at. |
| 188 | A fault of 187, and sgswan's states. 187 copied the SRAM and read the state's file through 2 KiB of the internal RAM at E000h, taken for free between frames: the table of the Game Gear's colors is at E600h and the sound's samples at E400h. Keeping a state put them back; the file read when the game starts did not, so with a `.st0` file there and not brought back the colors could be wrong for the whole game. Now the copies go through 512 bytes of the plugin's own, and FatFs's volume is left out of what is brought back rather than saved on the stack. sgswan keeps a state too: its second bank is the bank of the screen's tables and the ROM's bank from 8000h (the RAM of a cartridge that has some, the TMS9918A's video memory), and the RAM window is put back as it was. In `wsrun.py` (`WSRUN_STCMP=1`): right after a state is brought back, the internal RAM but the stack, both PSRAM banks and the SRAM are as they were when it was kept; ggswan's and smsswan's games then go on as a plain run does (the same checksums as 187's); sgswan's Gulkave does not - but there a single flush of the code cache at the same frame, in a plain run, changes its course as much (`WSRUN_POKE1`): something of sgswan's timing depends on how the code is cut into blocks, to be looked at. sfswan: no states - written (a third bank for its 64 KiB of RAM), its first try ran over its 4 KiB of stack, and Gio can do without. Not run on the console. |
| 189 | gbswan, the three things ChatGPT proposed for the video, each measured (the console's count). (1) and (3), not rebuilding the sprites when the OAM has not changed: `GBRUN_OAMSAME=1` counts it - never in ZAS in 160 frames, 11 times in Donkey Kong Land, 42 in 120 in Super Mario Land 2's scene. Knowing it costs either a compare and a copy of the OAM every frame (about +1% in Super Mario Land 2, -0.6% in ZAS) or a flag set wherever the OAM can be written (the DMA, the write routine, the C side, the copy and fill loops, addresses the block knows, pushes), with stale sprites for the one missed: left out. (2), the patterns kept for the next frame (`gbv_tq_*`): in Donkey Kong Land the cost is not in `gbv_tq_new` (1.3% of a frame) or `gbv_tq_copy_asm` (0.7%) but in the write of each byte, 125 a frame, through `s_wrt`, `wrt_pat_late`, `wrt_tq` and back - some 70 cycles. The tile being the one written last, as it is fifteen times in sixteen, is now done at `s_wrt`'s head: Donkey Kong Land 90,960 -> 89,530 (-1.6%), X 100,884 -> 100,745 (-0.1%); the Game Boy's memory the same, the 24 tests pass. Not run on the console. |
| 190 | gbswan, the Game Boy's cycles left to the next event in a register while translated code runs. Gio asked for another profile now that the console's costs are known: in ZAS a block's end, `sub word [gbf_cyc], n`, was run 2,457 times a frame at four cycles and a half - 13% of the translated code's time. Now `sub di, n` (one and a half): DI holds the count from `gbd_enter` on; `gbf_cyc` is written before a routine that needs it and DI taken back after. The routines called most leave DI alone (`s_rd`, `s_wrt`, `s_wrv`, `s_pop`, `s_rdt`, `s_bank0`, DAA, P1, INC/DEC (HL); LY and STAT are worked out from DI) and write `gbf_cyc` only on their long ways, so nothing is added around a read or a write; the exit to an address not known (`s_exit_dyn`) tests DI and keeps it in ES while it looks in the tables. PUSH AF and ADD HL, which had DI as their scratch, use SI. Console count, a Game Boy frame: ZAS 71,582 -> 70,562 (-1.4%), Super Mario Land 2 55,939 -> 55,044 (-1.6%), X 100,745 -> 99,347 (-1.4%), Donkey Kong Land 89,530 -> 89,415 (-0.1%), Race Drivin' 119,916 -> 119,800 (-0.1%); the memory at the end of each scene the same as before, 24 tests of 24. Less than the instruction counts promised (I had told Gio 8% for ZAS): the translated code is 1,836 cycles a frame shorter there, and some of it comes back in the routines - three cycles more at each exit through the tables to park DI, and the long ways of a write now pay the store and the load that the block paid. `gbrun.py`: `GBRUN_KIND` knows the new instructions; `GBRUN_STUBS=1` (how many times each routine is entered) is there but too slow to be of use. Not run on the console. |
| 191 | gbswan, the cartridge's RAM taken for open. After 190 Gio asked whether to go on this way at all; the answer was to measure every game there is here (two of twelve at full speed, five between 83% and 93%) and to try something larger, traces - but the profile for that showed first where Super Mario Land 2's time is: it keeps its variables in the cartridge's RAM, and every access there was `cmp byte [drc_ram_ok], 1` / `jne` / `mov es, [drc_ram_seg]` / the access / `jmp` over the other way, some 14 cycles for three; with the tests around an access through a pointer, half the translated code's time. Now a block is translated taking that RAM for what it is at the time, plain and enabled (`cart_sure`): no test and, for a known address, no other way; and ES is loaded once for accesses in a row (`es_ram`). The first time `gbf_plat_ram` finds the RAM otherwise, everything translated is forgotten and nothing is taken for sure again (`drc_cart_unsure`): a program that closes its RAM after every use pays one flush and runs as before. Console count, a Game Boy frame: Super Mario Land 2 55,044 -> 46,981 (-14.6%), under the 51,430 of full speed; the others as they were (ZAS 70,533, Donkey Kong Land 89,446, X 99,314, Race Drivin' 119,825: none of them goes to that RAM that way); the memory at each scene's end the same, 24 tests of 24. The forgetting itself is gone through by Mooneye's `mbc1/bits_ramg` and `mbc1/ram_64kb` (one each, and they pass); no game here closes its RAM while it runs. Not run on the console. |
| 192 | gbswan, an exit to an address found as the program runs (RET, JP (HL)) remembers where it went first. The larger attempt Gio agreed to after 190, measured before written: in Castlevania II the jumps between blocks that traces would remove are 4% of a frame, and `s_lookup`, which finds the block a RET goes to, 12.3% - 182 times a frame at 42 cycles on the console; and four exits in five go where that same exit went the first time (`GBRUN_DYNSITE=1`: 82% in Castlevania II and in Super Mario Land 2). So the exit is now `cmp si, (that address)` / `jne` / `jmp far (its block)`, some 12 cycles, with the tables for any other address; from a block in the first ROM area the second area's bank is compared too. The address, the bank's key and the jump are written by the dispatcher the first time the exit is taken (`s_dyn_first`, `drc_dlink`); the Game Boy's time is counted exactly as before. Console count, a Game Boy frame: Castlevania II 61,878 -> 57,844 (-6.5%), Super Mario Land 2 46,981 -> 44,596 (-5.1%), Super Mario Land 35,158 -> 32,334 (-8.0%), X 99,314 -> 95,005 (-4.3%), R-Type 58,978 -> 57,304 (-2.8%), Yoshi 58,206 -> 56,566 (-2.8%), Donkey Kong Land 89,446 -> 87,005 (-2.7%), R-Type II 35,697 -> 34,785 (-2.6%), ZAS 70,533 -> 69,193 (-1.9%), Batman 61,357 -> 60,387 (-1.6%), Race Drivin' 119,825 -> 118,276 (-1.3%), Balloon Kid 69,281 -> 68,659 (-0.9%). The memory at each scene's end the same, 24 tests of 24. Not run on the console. |
| 193 | gbswan, the sprites off the screen are no longer sorted. After 192 Gio asked what could still matter and proposed asking ChatGPT (reasoning High; the brief and its answer are in GB-IMPLEMENTATION.md). Its first proposal, the next block put right after the one that jumps to it, measured before anything was written: those jumps are 215 cycles of Castlevania II's 57,806, 0.4% - not done. (And a fault of mine found on the way: `gbrun.py`'s counts of how many times an instruction runs, the `xN` of `GBRUN_JMPS`, come out some nine times too many; the cycles are right. The estimates made from them - 190's above all - were wrong for that.) What the routines' profile showed instead: `gbv_sprites_asm` is 8.5% of that frame, and half of it the insertion sort's moves, 165 a frame - the game has four or five of its forty sprites on the screen and moves them round the OAM, and each one that came onto the screen was moved past all those that were not, which were sorted too, last. Now only the ones on the screen are sorted; the others are written to next frame's order as they come. The WonderSwan's sprite table is the same at every frame (`GBRUN_SPRHASH=1`: one checksum of all of them, equal for the two builds in three games). Console count, a Game Boy frame: Castlevania II 57,806 -> 54,689 (-5.4%), Super Mario Land 32,334 -> 31,288 (-3.2%), R-Type II 34,785 -> 33,844 (-2.7%), Super Mario Land 2 44,550 -> 43,609 (-2.1%), R-Type 57,304 -> 56,498 (-1.4%), Batman 60,387 -> 59,591 (-1.3%), Yoshi 56,566 -> 55,882 (-1.2%), Balloon Kid 68,659 -> 67,897 (-1.1%), ZAS 69,193 -> 68,626 (-0.8%), Donkey Kong Land 87,005 -> 86,522 (-0.6%), Race Drivin' 118,276 -> 117,951 (-0.3%), X 95,005 -> 94,870 (-0.1%). 24 tests of 24, the memory at each scene's end the same. Not run on the console. |

### After patch 193

One line per commit, oldest first (the subject of each; the commits
say more). Some have no patch number in their subject.

- menu: the thumbnail comes up and goes away faster
- menu: the thumbnail after a quarter of a second
- menu: the wallpaper under the thumbnail comes back from the PSRAM
- menu: START + Y1 in a WonderSwan game goes back to the menu
- menu: the START+Y1 choice is kept in the settings file
- menu: START+Y1 only in Settings > System > Advanced
- menu: the game's sound is silenced when the menu starts
- bootstub: START+Y1 hook only in real padding; safer delay-loop check
- bootstub: START+Y1 hook reached by a far call through the bank's segment
- bootstub: flash kept awake whenever START+Y1 is on
- menu: START+Y1 patches from /NILESWAN/PATCHES, recognised by the footer
- menu: START+Y1 automatic patch moved from the bootstub to the menu, more forms
- menu: START+Y1 second read reuses the hook already placed
- menu: START+Y1 banked read without room calls a hook in a linear bank
- ggswan/smsswan/sgswan: cartridge windows back after the card is used
- menu: "Show save files" also hides the plugins' .sav and .st0
- gbswan: sound frame faster (Gemini GB-1, fixed)
- gbswan: s_wrt without dead code, DI kept on the quick paths (Gemini GB-4)
- gbswan: line and cycle from a remembered line, wait for STAT on DI (Gemini GB-3)
- gbswan: small cuts - ALU A,(HL) in the cartridge's RAM, one keypad scan, IME first (Gemini GB-6)
- gbswan: flags built only when read (Gemini GB-5)
- gbswan: a found exit jumps short when it can; ROM0 -> ROMX constant exits (Gemini GB-2)
- gbswan: the cartridge's RAM through HL tested first when HL points there (WIP-194 finished)
- ggswan: links within 127 bytes as "jg rel8", no needless relinking (Gemini Z-1)
- ggswan: BIT b,r / BIT b,(HL) as one TEST when only Z is read after it (Gemini Z-3)
- smsswan: Codemasters bank writes through the map routine (Gemini Z-4)
- ggswan: RET / JP (HL) inline cache without [z80.pc] on a hit, slot 0 -> slot 1 too (Gemini Z-5)
- sgswan: sprite collisions in 16 bits for magnification 1, no div in sg_line_entry (Gemini Z-6)
- sgswan: sprite cache without thrashing, sg_dirty skips non-BG pages (Gemini Z-7)
- sgswan: TMS9918A tile conversion in V30MZ assembly (Gemini Z-8)
- sgswan: name table update in V30MZ assembly (Gemini Z-9)
- ggswan: slow ways of write_byte, ix_ram, ix_write at the block's end; BIT b,(IX+d) for Z only (Gemini Z-10)
- ggswan: P/V overflow set in the cold tail, no taken jump when there is no overflow
- ggswan: rare paths in the cold tail (segment after INC HL, CRAM, full PSG queue, RMW outside work RAM), loops fall through (ChatGPT)
- ggswan: SBC/ADC HL and ADD IX with lazy flags, H only when read, more rare paths in the cold tail (Gemini)
- sgswan: dirty tiles of Graphics I/II in one V30MZ pass (Gemini G1, 4 fixes)
- ggswan/smsswan: V counter wait loop through an emitted routine, not the C helper (Gemini G2)
- ggswan: dispatcher hot path in V30MZ (quick re-entry, lookup, block setup and accounting) (Gemini G3)
- ggswan: name table rows and the backdrop's tile count in V30MZ, no 32-bit multiply in event_step (Gemini G4)
- ggswan: patch number 218 on the screen
- ggswan: translation with fewer checks per instruction, emitted code unchanged (Gemini G5a, G5b)
- ggswan/smsswan/sgswan/sfswan: on-screen menu, START + Y3 (first step: VIDEO, STATES, ABOUT)
- ggswan/smsswan/sgswan/sfswan: menu fixes after the first console test (patch 221)
- ggswan/smsswan: menu, the profiler switch moved screen 2 (patch 222)
- ggswan/smsswan/sgswan/sfswan: menu VIDEO, frameskip (patch 223)
- ggswan/smsswan/sgswan/sfswan: profiler, the frameskip under the FPS (patch 224)
- ggswan/smsswan/sgswan/sfswan: menu AUDIO, volume and sound on/off (patch 225)
- ggswan/smsswan/sgswan/sfswan: menu OPTIONS, settings saved per plugin or per game (patch 226)
- ggswan/smsswan/sgswan/sfswan: menu PROFILER OFF / FPS / ON (patch 227)
- plugins: start screen, the game's name and the size in KB (patch 228)
- gbswan: the on-screen menu, START + Y3; start screen title lines together (patch 229)
- gbswan: menu VIDEO frameskip; the backdrop back after the menu (patch 230)
- menu: "Last directory" also puts the cursor on the last file opened (patch 231)
- ggswan: event_step without divisions on the usual positions, next_event inline (Gemini G6a, patch 232)
- ggswan: gg_run_frame reads z80.cycles directly, pos_from_left inline (Gemini G6b, patch 233)
- ggswan: video_present, the diagnostics' timing only in diagnostic mode, no nested interrupt saves (Gemini G6c, patch 234)
- ggswan: the keys read once a frame (Gemini G6d, adapted to the menu, patch 235)
- ggswan/smsswan/sgswan/sfswan: the menu leaves the line interrupt on (patch 236)
- ggswan/smsswan/sgswan/sfswan: menu, the front tiles' switch kept across a change (patch 237)
- ggswan/smsswan/sgswan/sfswan: settings file, the cartridge windows back from the plugin's values (patch 238)
- gbswan: settings file, the cartridge windows back from the Game Boy's banks (patch 239)
- ggswan: event_step, a short path for the four usual events, the rest out of line (Gemini G7a, patch 240)
- ggswan: gg_run_frame compact, the per-line test mode out of line; gg_line_event tests the position first (Gemini G7b, patch 241)
- ggswan, gbswan: read the ROM straight into PSRAM; no fixed wait at start (patch 242)
- ggswan: event_step fast paths for line IRQ on, mid-VBlank stops, GG present-to-VBL (Gemini G8a, patch 243)
- ggswan, gbswan: back to the 8 KiB ROM loader through IRAM (patch 244)
- ggswan: show the start-up times on the start screen (patch 245)
- ggswan, gbswan: read the card at the fast SPI clock (patch 246)
- Repository text in English only, before publishing (patch 247)
- README: SwanShellDX, not swanshell's (patch 248)
- README: screenshots of the menu, the plugins and the tools (patch 249)
- Plugins: patch number at the top, scope option on one row (patch 250)
- Menu: VGM player no longer runs out of stack; PCM-heavy tracks keep the keys (patch 251)
- README: the VGM player (patch 252)
- ggswan: vwait in O(1), also for AND A / OR A and JP cc (Gemini G10a, patch 253)
- Plugins: the game's FPS on the menu's VIDEO page (patch 254)
- .gitignore: the PC test libraries and local plugin copies (patch 255)
- ggswan README and the plugins' help pages up to date (patch 256)
- GitHub: build on SwanShellDX, a release from a tag (patch 257)
- GitHub release: action-gh-release v3, on Node.js 24 (patch 258)
- Plugins: the patch number past 255 on the screen (patch 259)
- ggswan: DEC r / JR NZ or JP NZ back to itself skips its turns (Gemini G10b, patch 260)
- Help: START + Y3 on the first page of every plugin (patch 261)
- Settings: START+Y1 back to menu and Force fast SRAM on by default (patch 262)
- ggswan DRC: runs of LD A,(rr) / OUT (BEh),A / INC rr in one go (Gemini G10c, patch 263)
- Menu: upstream swanshell 1.3.0pre1 fixes (patch 264)
- Build: no compiler warnings left (patch 265)
- ggswan DRC: constant VRAM fill loops in one go (Gemini G10d, patch 266)
- ggswan DRC: exact wait loops that reload A and change it (Gemini G10e, patch 267)
- cvswan: ColecoVision plugin, first step (CV1, patch 268)
- cvswan: controllers, sound and the VDP's NMI (CV2, patch 269)
- ggswan DRC: Sonic's VRAM loops and name table word pairs (Gemini G10f, patch 270)
- cvswan: the recompiler for the ColecoVision (CV3, patch 271)
- cvswan: the keypad on the screen, START + Y2 (CV4, patch 272)
- ggswan DRC: CRAM bursts in Sonic GG's DJNZ loop and SMS OTIR (Gemini G10g, patch 273)
- cvswan: savestates brought back after a reboot (CV5, patch 274)
- ggswan DRC: Micro Machines' OTIR tile rows as one burst, word copies in the OUTI runs (Gemini G10h, patch 275)
- sgswan/cvswan: the sprite collision flags worked out faster (CV7a, patch 276)
- GitHub release: the changes since the previous release in its notes (patch 277)
- README: the ColecoVision plugin (patch 278)
- cvswan DRC: the BIOS's OUTI / NOP / NOP / JP NZ loops as one copy (CV7b, patch 279)
- ggswan DRC: Sonic's compressed tile loader in bursts, GG and SMS (G10i, patch 280)
- cvswan DRC: the BIOS's table search in one go, the sprite lines kept (CV7c, patch 281)
- Menu: Advanced > Hardware diagnostics, the accelerometer's live values (patch 282)
- ggswan DRC: Sonic's sprite table builder in bursts, SMS loop and GG writes (G10j, patch 283)
- Menu: Hardware diagnostics > Keys, presses and bounces of every key (patch 284)
- Menu: pinned files, at the top of their folder (patch 285)
- ggswan: DRC: Sonic SMS's multiply loop and sprite table loops in registers (patch 286)
- ggswan: DRC: Sonic's tile loader with one ES and no cycle checks per row, unchanged palettes skipped (patch 287)
- Menu: favorites on top of their folder, as an option (patch 288)
- Menu: "Scroll long names" obeyed again, with a key of its own (patch 289)
- Menu: long names scroll by default (patch 290)
- sgswan/cvswan: build_sprites' two hot passes in assembly (patch 291)
- cvswan: MegaCart cartridges, banks kept apart in the translation cache (CV8, patch 292)
- cvswan: a built-in BIOS written from scratch, used without COLECO.ROM (CV10a, patch 293)
- ggswan/smsswan: faster block copies and name table runs in the recompiler (G11a, patch 294)
- cvswan: the built-in BIOS's sound engine (CV10b, patch 295)
- cvswan: the built-in BIOS's objects and graphics transforms (CV10c, patch 296)
- cvswan: a CUSTOM BIOS title screen in place of the logo (patch 297)
- cvswan: mobile objects in the built-in BIOS (patch 298)
- Plugins: file dates from the cartridge's RTC, not a fixed date (patch 299)
- cvswan: INIT_TABLE keeps DE, as the original BIOS (Congo Bongo) (patch 300)
- cvswan: BIOS timers, READ_REGISTER and RAND_GEN as native code (CV11, patch 301)
- cvswan: WR_SPR_NM_TBL native, faster TEST_SIGNAL, VBlank poll skip (CV11b/e, patch 302)
- gbswan: ADC/SBC A,(HL) on the cartridge's RAM read the wrong segment (patch 303)
- sgswan/cvswan: faster tile converter in sg_dirty_tiles_asm (patch 304)
- cvswan: keeping a state wrote over the plugin's own code (hang, patch 305)
- Repo: the .orig leftovers committed by mistake taken out (patch 306)
- Plugins: files' dates and times from the RTC (patch 307)
- sgswan/cvswan: VDP ports, sprites and CPIR/CPDR faster (AI Studio bundle, patch 308)
- sgswan/cvswan: back to patch 307's sprite status, 308 made Star Force 2x slower (patch 309)
- sgswan/cvswan: sprite status faster, without 308's slowdown (AI Studio, patch 310)
- Plugins: .dyn files, translated blocks kept and translated at the start (patch 311)
- Plugins: .dyn grows, blocks in translation order, other banks too (patch 312)
- Recompiler: 4-way inline cache on RET / JP (HL), fast DYN entry (AI Studio) (patch 313)
- Plugins: state kept below the code cache, plugins up to 256 KiB (patch 314)
- Menu: .dyn files hidden with saves; plugins: functions at even addresses (patch 315)
- ggswan: START held is a 6-frame Start for the game, as a tap (patch 316)
- Host: wsrun.py counts cycles as the console takes them; states of other builds (patch 317)
- Recompiler: RLC..SRL (HL) and (IX+d) translated, not interpreted (patch 318)
- Recompiler: cold islands in long blocks (patch 319)
- Plugins: a state brought back keeps what was translated (patch 320)
- Recompiler: DAA translated; wsrun.py: smsswan's keys in the right place (patch 321)
- Recompiler: Agassi's wait loop skips whole turns, cycles kept exact (patch 322)
- Recompiler: shorter stack check in the ColecoVision and SG-1000 builds (patch 323)
- Recompiler: one stack check a block in the ColecoVision and SG-1000 builds (patch 324)
- cvswan, sgswan: the .dyn keeps the game's SP, its blocks translated for it (patch 325)
- Recompiler: Sonic Spinball's VRAM upload loop as one burst (patch 326)
- msxswan: an MSX1 plugin (C-BIOS, plain and MegaROM cartridges) (patch 327)
- msxswan: .rom files, SCC audio off at the start, the keyboard on the screen, a quicker start (patch 328)
- msxswan: faster: cartridges up to 128 KiB in the linear area, VRAM loops, LDIR to the low RAM (patch 329)
- msxswan: VRAM uploads from the low RAM in bulk, LD (IX+d) at E000h-E07Fh direct (patch 330)
- msxswan: the run goes on after a bank switch of another page; sprite tiles on the screen not written over (patch 331)
- msxswan: the .dyn's cartridge blocks translated at the start (patch 332)
- msxswan: Konami SCC bank switches in the generated code (patch 333)
- msxswan: R-Type's mapper; Konami, ASCII8, ASCII16 bank switches and OUT (C),r to the VDP in the generated code; PSG R15 native (patch 334)
- msxswan: the AY's envelope steps on every frame, whatever path ends it (patch 335)
- msxswan: blocks for the stack in low RAM (SDCC's homebrew) (patch 336)
- msxswan: a fifth bank for the code cache (patch 337)
- msxswan: the exits' short form; DYN's fast entry with msxswan's keys (patch 338)
- msxswan: left and right, or up and down, held together are neither (patch 339)
- Plugins: the menu written where it changed, not cleared on each key (patch 340)
- msxswan: MegaROMs over 128 KiB, 16 more cache slots in the linear area (patch 341)
- gbswan: the windows after a state's file, the frames' time after a pause, LY past the frame, the sound's sweep, NR52 and low waves (patch 342)
- cvswan: the controllers' ports in the translated code, the built-in BIOS's sprites at the left, timers, tones and fills (patch 343)
- Recompiler: a wait on the TMS9918A's status (IN A,(status) / RLA / JR NC) ends the run (patch 344)
- sfswan: Disk BASIC's sector loop, the bytes of a sector at once (patch 345)
- Every plugin: the screen's refresh in the VIDEO page, 60 Hz by default (75, 50) (patch 346)
- Every plugin: the back porch line written after the frame's last line too (patch 347)
- zxswan: a new plugin, the ZX Spectrum 48K (.SNA and .Z80 snapshots) (patch 348)
- zxswan: .TAP tapes (the ROM's loader given the blocks at once) (patch 349)
- Every plugin but gbswan: PROFILER SAVE, the numbers to a .pf0-.pf9 file (patch 350)
- gbswan: PROFILER SAVE, as the other plugins (patch 350) (patch 351)
- Every plugin: 75 Hz the default refresh again (Gio's screen kit) (patch 352)
- plugins: an error at loading leaves with A, back to the menu (patch 353)
- menu: the Spectrum a .sna, .z80 or .tap needs, in the status bar (patch 354)
- zxswan: the keyboard with START + Y2 only (patch 355)
- zxswan: Arkanoid and Back to Skool faster; the joystick on the keyboard (patch 356)
- gbswan: s_far moves the ROM1 window only when needed; zxswan: the keyboard at the bottom (patch 357)
- zxswan: Commando, Batman, Back to Skool faster; quit to the menu from ABOUT (patch 358)
- msxswan: C-BIOS from the card (0.33), 32 KiB less of plugin (patch 359)
- msxswan: ASCII8 known by its registers' whole ranges; plugins' menus round (patch 360)
- msxswan: writes to the low RAM (C000h-DFFFh) in the translated code (patch 361)
- msxswan: shifts on the low RAM translated (Thexder); keyboards without flicker (patch 362)
- msxswan: the MSX's M1 wait cycles in the line's length (Seleniak) (patch 363)
- msxswan: a low RAM write through HL's segment as it is (Thexder) (patch 364)
- Menu: Most played opens quickly, long helps fit; plugins' start screens (patch 365)
- README: the eight plugins, the ColecoVision BIOS, speeds, new screenshots (patch 366)
- sgswan/cvswan/msxswan: a patterns' table moved remakes the tiles in place (BC's Quest) (patch 367)
- TMS video: a moved table's tiles made aside, the map switched at once; the frames' waits in the .pf (patch 368)
- TMS video: the moved table's map pass kept ahead of the screen; the waits' WS frames in the .pf (patch 369)
- End of the WS screen: done by the VBlank when its line interrupt was not served (patch 370)
- End of the WS screen: the VBlank does it whatever the line match waits on (patch 371)
- Waits for the picture shown: no HLT (an interrupt before it slept a WS screen) (patch 372)
- TMS video: a moved table's tiles and the new names switched together (patch 373)
- README: each plugin's manual linked from the main README, this list brought up to date, Alex Kidd and Bank Panic at 60 frames a second (patch 374)
- Recompiler: wait loops with constant loads end the run (Battle Out Run, patch 375)
- Release notes: the eight plugins, the Spectrum ROM and C-BIOS (release v1.3-p375)
- README: the ColecoVision games' speeds measured with patch 375 (release v1.3-p375)
- TMS video: a sprite pass 1 missed looks only among the kinds made in this pass (patch 376)
- TMS video: the sprite kinds kept when only the attribute table moves (R-Type, patch 377)
- TMS video: the dirty marks of the names and the pages looked through with REPE SCASB (patch 378)
- gbswan: LD HL, SP + e and ADD SP, e translated, not interpreted (GBDK's games, patch 379)
- gbswan: ADD HL, SP translated; mkgbsptest.py, the test ROM of 379 and 380 (patch 380)
- gbswan: two STAT waits in a row done by one call (Castlevania II's wait for the horizontal blank), a STAT wait in the vertical blank answered at once, a loop to its block's own start a short jump, the way on after a conditional exit at an even address (patch 381)
- gbswan: the .dyn file, as the Z80 plugins' (patch 311): the blocks translated, kept next to the ROM when a state is kept or START + Y1 goes back to the menu, translated again at the start; FatFs's volume kept while a state is brought back moved out of the plugin's own bank (patch 382)
- gbswan: ROMs up to 4 MiB (1 MiB until now): the linear area moved to the PSRAM banks 70h-7Fh at the start (the ROM banks' mask made 7Fh), the ROM in banks 0-63 (patch 383)
- gbswan: STOP right after KEY1 written with bit 0 (a Color-compatible game asking for the double speed: marcbla, Infinity) goes on as a DMG would, reading FFh in KEY1; writes to the Color's registers (FF4Ch-FF7Fh) translated as nothing (patch 384)
- gbswan: a STAT interrupt at every line's end (mode 0, with or without mode 1's and LYC's: G-ZERO's road) no longer goes through `event()` in C: `gbf_event_asm` takes it, and when nothing else is on (no LYC's, timer and serial port off) the routine `s_exit_event` does the event itself and sets the next line's; no SS prefixes in `gbf_sched_asm` / `gbf_event_asm`; after an event the routines go straight to the interrupt test. G-ZERO in the race 225,425 -> 91,682 cycles a Game Boy frame (patch 385)
- gbswan: `s_lookup_ram` compares a block of code in RAM with the bytes translated by words (REPE CMPSW: 9 cycles a word, as a byte was), by bytes from a word that differs on. marcbla 201,760 -> 178,680 cycles a Game Boy frame, Race Drivin' -1.8% (patch 386)
- gbswan: the STAT interrupt at every line's end done by `s_exit_event` also with the timer on, while TIMA's overflow is more than a line away (`gbf_m0_lim`, set by `gbf_sched_asm`); the test of the picture's last line folded into that limit. Cave Noire 153,328 -> 99,675 cycles a Game Boy frame (234,697 at patch 384), G-ZERO 91,682 -> 91,331 (patch 387)
- gbswan: a cartridge with a mapper (MBC1, MBC3, MBC5) whose header says it has no RAM is given 8 KiB of RAM at A000h-BFFFh, always on whatever "RAM on" says (`gb_ram_fixed`). Yar's Revenge keeps its variables at B000h and never turns RAM on: it stopped at its logo (reads gave FFh), now it reaches its title and its game. Not saved to a file (patch 388)
- gbswan: a window that is a panel at the right of the background on the same lines (whole cells from the left and the top, to the picture's end: Tobu Tobu Girl's status strip) is drawn by copying its cells into screen 1's own map, the background on screen 2 cut at its edge: the playfield showed the window's map through the background's color 0, and the black at the sides was lost (patch 390)
- gbswan: the border's bezel. With `/NILESWAN/GBBEZEL.BIN` on the card (the extras: a dark grey frame, a red LED and BATTERY on the left; `tools/gb_bezel.py` makes one from any 224x144 picture, `misc/gbswan/`), the two 32-pixel columns at the sides of the Game Boy's picture show it instead of black: screen 1's tiles and palettes, drawn by the hardware, nothing a frame. Up to 103 tiles of its own (WS tiles 976-1022 and 584-639, the second ones screen 1's map rows that are never shown), palettes 2, 3, 8-11. START + Y3 > VIDEO > BORDER: BEZEL or BLACK (NONE without the file); kept with the other settings. The figures (START + Y4) and the notes still go on black at the left (patch 391)
- gbswan: the loops done by one routine call (`s_copy*`, `s_fill*`) also for code in the work RAM or the high RAM, and with C for the count (`s_copy5`, `s_fill2`; `DEC BC / LD A, C / OR B` too); EI's delay done by `s_exit` itself, not through the dispatcher. Castlevania Legends in its forest 130,898 -> 109,163 cycles a Game Boy frame (patch 392)
- gbswan: the four shades chosen in the menu, START + Y3 (Y down) > VIDEO > PALETTE: GREY (as before, the default), GREEN (the first Game Boy's screen), POCKET (the Game Boy Pocket's), LIGHT (the Game Boy Light's, lit), SOFT (a paler green). Kept with the other settings (`/NILESWAN/PLUG_GB.CFG`, or the game's own); the background's from the next frame, the sprites' at once (`gbv_palette_set` in `gb_video.c`) (patch 393)
- gbswan: `s_wait_stat2`, a horizontal blank's start waited for (two STAT loops: in mode 0, then in modes 2-3): worked out with no table, no loop and no stack when the reads are fewer than 50 cycles apart in a picture's line up to 140 (both waits end at mode 0, cycle 64 up, in this line or the next); any other case the general way. Castlevania II 42,253 -> 39,174 V30MZ cycles a Game Boy frame (from frame 700), Gemini's suggestion (patch 394)
- gbcswan, the Game Boy Color plugin, begins: `src/ggswan/gbc` is a copy of gbswan's sources at patch 395, built as `dist/NILESWAN/PLUG_GBC.BIN` (`make -f Makefile.ggswan GBC=1`, and by the full build). It is still a Game Boy (DMG) emulator, identical to gbswan: the menu does not start it yet. The Color's work follows Fable's order (`GBCSWAN-PLAN-REVIEW.md`, section 4); what of gbswan's later CPU work it takes is in `GBCSWAN-DMG-SYNC.md` (patch 396)
- gbcswan: the one rule of gbswan's memory (every Game Boy address from 8000h up but the cartridge's RAM is 6000h lower in the console's internal RAM) has names in `src/ggswan/gbc/core/gb_map.h` (`GB_OFS`, `GB_VOFS`, `GB_IO(n)`, `GB_OAM`, `GB_IE`...), used at all its 120-odd places in gbcswan's C and assembly instead of the numbers. Same values: the same code, instruction for instruction; the Color's map will change them (patch 397)
- gbcswan: libnile's disk buffer (a card sector read by general DMA) has a place of its own, 8E00h, the top of the recompiler's block buffer, instead of libnile's weak one at 4000h, where the Color's tiles will be; the build stops if it is below 8000h (patch 398)
- gbcswan: out of the internal RAM, for the Color's map: the picture's two lists of changes by line (9.4 KiB) are in the linear area's segment D000h (the line interrupt reads them through DS; made through the RAM window), the state kept in PSRAM banks 40h-41h (through the RAM window), and the menu's and messages' strings in the ROM; the C data now end at 0CA0h (0E45h before) (patch 399)
- gbcswan: the Color's memory map (`src/ggswan/gbc/core/gb_map.h`; `GBCSWAN-PLAN-REVIEW.md`, 2.A), still running Game Boy (DMG) games: the WS in its 4 bits a pixel mode, the Game Boy's patterns as 4 bpp tiles at 4000h (planes 0 and 1), its two maps kept only as screen 2's WS maps (one each, numbered for the patterns it is shown with: 8000h or 8800h, numbered again when that changes), the work RAM, OAM, I/O and high RAM at the Game Boy's address + 1000h, the recompiler's small tables at 256 places, the font at tiles 386-433 (its background color 4), no bezel and no patterns kept a frame late. Super Mario Land 2, X, Castlevania II, ZAS, Race Drivin', Donkey Kong Land, Super Mario Land: the same Game Boy memory as gbswan at every frame in the simulator; about 8% slower (Super Mario Land 2: 47,416 -> 51,308 cycles a frame) (patch 400)
- gbcswan runs Game Boy Color programs in the Color's mode, first version: the header (0143h bit 7) and the Color's boot registers (A = 11h), the palettes (BCPD, OCPD: as WS palettes 0-7 and 8-15, 15 bits of color to 12, at a frame's end), the second video bank (VBK: patterns at WS tiles 512 up, attributes - palette, bank, flips - in the map entries), the work RAM's banks (SVBK: 4 KiB copied out and in at a change; slow when a program changes it often: Link's Awakening DX), the general and horizontal blank DMA (at once), the speed switch (STOP after KEY1: a cycle at double speed counts half; the timer and DIV as at the normal speed), the sprites' Color flags and order, a sprite from bank 1 through a copy of its tile; states keep the work RAM's banks. The menu starts it for .gbc files and for .gb files marked Color only. Not yet: a tile's priority over sprites, a background color 0 other than palette 0's, palettes changed during the picture (patch 401)
- gbcswan: the work RAM's banks (SVBK) mapped instead of copied for a program that changes them often (four times or more in a frame): all seven in the cartridge's SRAM, bank 0, 8000h-EFFFh, D000h-DFFFh reached through a segment of their own; a change is two bytes written, in the block (LDH (70h), A), not 8 KiB copied. The blocks reach D000h-DFFFh through ES in their slow ways (reads, writes, PUSH and POP when the stack is there), the routines too. And a pattern's byte (8000h-97FFh) is written in the block, by its slow way or the video memory's, not through `s_wrt` and `vram_pat_wr`. Link's Awakening DX in the simulator: 1,165,709 V30MZ cycles a Game Boy frame to 119,319 (2-4 frames a second to some 25); the Game Boy (DMG) games 3-7% faster (Donkey Kong Land 63,985 to 59,348), the same memory at the end of the test (patch 402)
- gbcswan: the Color's registers written through a pointer or LD (C), A done in `s_wrt` without C: the palettes' data (BCPD, OCPD, with the index's increment) and indexes, VBK, SVBK when the banks are mapped; the work RAM's banks mapped from the first frame that changes them (was four changes a frame); D000h-DFFFh in the block when the banks are mapped: es:[HL] when HL is there for sure (the translator's class 5: LD, ALU, INC and DEC (HL)), and first in the tests when HL is there as the block is translated, ES loaded once for accesses in a row. Link's Awakening DX in the simulator: 119,319 V30MZ cycles a Game Boy frame to 91,366; Toki Tori 44,179 to 39,572, Tetris DX 48,978 to 46,445; the DMG games as before, the same memory frame by frame (patch 403)
- gbcswan: the window shown with LCDC bit 0 off on the Color (there the bit is the background's priority, not whether background and window are shown: Toki Tori's story hid its top 16 lines); the Color's sprites from VRAM bank 1 keep their place among the copies (tile 434 on) from frame to frame - the tile's number modulo the copies' count - so a copy made while the picture is drawn no longer shows another tile for a frame (Link's Awakening DX: Link flickering and torn as he walks); the general and horizontal blank DMA from the ROM or the work RAM by far pointers, to the patterns a word at a time, to the maps by gbv_vram_put, not byte by byte through gbf_read (Toki Tori: 39,572 V30MZ cycles a Game Boy frame to 30,941, the same memory frame by frame); gbrun.py: GBRUN_SHOTS_GB=1 (the pictures by Game Boy frame with GBRUN_GBTIME), GBRUN_SHOTSYMS, GBRUN_SHOTLIST, GBRUN_EMITLOG (patch 404)
- gbcswan: POP and RET with the stack in the ROM (as the block is translated) read the word from the area's segment in the block, not through s_pop (Donkey Kong Land: 59,408 V30MZ cycles a Game Boy frame to 57,590); the Color's palette data (BCPD, OCPD) by s_cpd from the block for LDH (69h/6Bh), A and for LD (C), A when C was 69h or 6Bh as the block was translated, not through s_wrt; gbrun.py: GBRUN_TRLOG (the blocks translated from a frame on: Link's Awakening DX about one a frame, Donkey Kong Land one every four - no translating over and over) and GBRUN_WRTHIST (the addresses s_wrt is called for); the same memory frame by frame (patch 405)
- gbcswan: the .dyn file says whether the game had the work RAM's banks mapped ("GDYM" in place of "GDY1"): mapped from the start then, before its blocks are translated (mapping them later threw all that was translated away, the .dyn's blocks too); the banks mapped after a frame that changes them 4 times or more, or after 8 frames in a row that change them (403 mapped them at the first change: a game that changes them now and then paid the mapped D000h-DFFFh for good - Tetris DX mapped, 59,005 V30MZ cycles a Game Boy frame for 46,677) (patch 406)
- gbcswan: the DMA into the maps 16 entries at a time with the map, the bank and the numbering taken once, not gbv_vram_put byte by byte (Toki Tori: 30,631 V30MZ cycles a Game Boy frame to 28,625, the same memory frame by frame) (patch 407)
- gbcswan: the plugin's menu font in palette 0's colors 4 and 5 and its text in palette 1's color 5 (the Color's palettes write only colors 1-3: the menu was drawn in the game's colors); the screen's backdrop (port 01h) the palette most of the visible background cells use, counted every 8 frames (a Color game's palette color 0 is opaque, the WonderSwan's transparent: Toki Tori's story text had a black shadow on the wrong background); the general DMA into the patterns and maps by asm loops (gbc_dma_pat, gbc_dma_m0, gbc_dma_m1); copy_do copies into the patterns too (8000h-97FFh, as WS tiles), so the copy loops and the new s_unr_de / s_unr_bc stubs reach the video memory: a run of 4 or more LD A, (HL+) / LD (DE), A / INC E (or LD (BC), A / INC C), Toki Tori's unrolled tile copies, done at once with its cycles taken off together (one by one as before when the page would wrap); the copy, fill and BC-countdown stubs count half their cycles at double speed (they counted them all: Link's Awakening DX ran its loading 2 frames late once its pattern copies went through them); gbrun.py: GBRUN_PATLOG, GBRUN_TRAIL dumps the memory around the last instructions. The DMG games, Tetris DX and Toki Tori the same memory frame by frame; Link's Awakening DX the same picture frame by frame, its random rain drops apart (patch 408)
- gbcswan: the backdrop is palette 0's color 0 again, set from the chosen palette's color 0 (408 pointed port 01h at another WS palette's color 0, never written: a color left in memory - light blue on the console - behind Toki Tori's title and its language box's text), and the chosen palette only when nine tenths of the visible cells use it (the title's letters and the box's text are two palettes' colors 0); copy_do copies to D000h-DFFFh with the work RAM's banks mapped (gbc_wseg: Toki Tori's unrolled copies there ran one by one); the Color's sprites from bank 0 copied with their OAM too, as bank 1's (gbv_copy32): Link's Awakening DX swaps the patterns of Link's halves in the vertical blank and their flips at the next frame's end, and Link walking up or down was in pieces for a frame at every step (about 6% more for Link's Awakening DX); gbrun.py: GBRUN_UNRLOG, GBRUN_SHOTSPR. The same memory frame by frame (patch 409)
- gbswan: a state's cartridge RAM and its mark kept in the PSRAM bank 72h (gbd_lin_open) instead of E000:0000h-8003h, where the plugin's own code begins since it is over 98,288 bytes: START + A wrote the cartridge's RAM over 1,610 bytes of the plugin's code and the console hung (all games; in the simulator Donkey Kong Land went on at 4 frames a second with its pointers wrong from patch 394, whose code landed there); Makefile.ggswan's size check and GB-MEMORY-MAP.md corrected (patch 410)
- gbcswan: a write of HDMA5 with bit 7 clear while an HBlank DMA would still be going (a line a block, from its start) stops it, as on the Color, instead of starting a general DMA: Pokemon Crystal starts an HBlank DMA of two blocks and writes 7Fh just after, taken as 128 blocks - 2 KiB over the patterns, its text box's frame dotted and its "…" a blot; copy_do puts ES back to SS after every copy: a copy to the mapped work RAM banks (patch 409) left the bank's segment in ES, and Tetris DX stopped at its copyright screen (patch 411)
- gbcswan: a sprite tile whose pattern changed is copied to a place the last frame's sprite table does not use (the WS takes the table at its vertical blank but draws the patterns as they are): the copy no longer lands on a place on the screen, and the new patterns show with the new flips - Link's Awakening DX, Link walking up or down flickered on the console; an unchanged pattern is not copied again (patch 412)
- gbcswan: the sprite tiles' compare (patch 412) in assembly, gbv_same32 (repe cmpsw) for the C library's _fmemcmp: Pokemon Crystal 167,617 V30MZ cycles a Game Boy frame -> 163,111 (_fmemcmp 6.0% -> 3.3%), the same picture and memory (patch 413)
- gbcswan: LD A, (nn) / LD (nn), A at D000h-DFFFh with the work RAM's banks mapped read and write the bank through gbc_wseg in the block, not through s_rd / s_wrt (Link's Awakening DX: some 75 a frame, its variables at D3xxh and DBxxh, 70-95 cycles each in the routine); Toki Tori 28,466 -> 27,934 cycles a Game Boy frame (patch 414)
- gbcswan: a change of the work RAM's bank (SVBK) with the banks mapped forgets that ES holds the bank in view, so the next D000h-DFFFh access in the block loads it again; it read and wrote the old bank (Shantae froze after the title: the object lists cleared in bank 7, then the objects' state read from bank 7 too, not bank 3; an object with no handler run, a jump to 0000h) (patch 415)
- gbrun.py (the simulator): GBRUN_FHASH_CGB=1 with GBRUN_FHASH adds, for gbcswan, the CRCs of video bank 1 (its patterns and the map attributes kept), the BG and OBJ palettes, all eight work RAM banks and the I/O registers (the four columns before missed them: a fault in bank 1 or the palettes left the hashes the same); GBRUN_OAMSAME, GBRUN_DUMPW, GBRUN_SCROLL and GBRUN_TEXT read gbcswan's map, not gbswan's (patch 416)
- gbcswan: a sprite tile's last copy place found by an index (512 bytes at 2000h, where the text before the game was) instead of a search from its number modulo 78 through the places; the owners start empty (FFFFh) at each reset, not as tile 0; Tetris DX 48,633 -> 47,696, Crystal 149,524 -> 148,286 cycles a Game Boy frame (patch 417)
- gbcswan: a bank 0 sprite tile with no free copy place off screen is shown from its own WS tile instead of taking a place the WS is showing (Shantae draws its title logo and boxes, 34 tall sprites, into video bank 0 and bank 1 by turns: the other bank's 68 tiles filled the places on screen and were written over every frame, the logo in pieces) (patch 418)
- gbcswan: patch 418 undone (bank 0 sprite tiles copied again: Shantae writes the bank shown over right after the frame, the status screen's body flickered); a tile with no free copy place off screen takes the place of the other bank's tile of the same number first - Shantae draws its big figures in both banks by turns with the same numbers and places - so a place written over while shown shows the next picture of the same piece (patch 419)
- gbcswan: two WS sprite tables, one shown while the next is made, swapped at the vertical blank (the table was made in the one shown, in two passes; the WS took it half made at its line 142 and showed the raw tiles: Shantae's title logo and status screen body in pieces every other frame) (patch 420)
- gbcswan: the sprite table no longer waits for the next vertical blank when it would not be done by line 142 (spr_lines): it is made in the table not shown (patch 420) and shown from line 142 when done before it, else from the next vertical blank (Link's Awakening DX and Tetris DX a few frames faster) (patch 421)
- gbcswan: VIDEO > COLOR FIX (Color games, in place of PALETTE; on unless turned off): the Color's colors as its screen showed them, softer and mixed, from a formula fitted to a reference emulator's colors of Shantae (its title deep rose, not bright red); saved in the .cfg (patch 422)
- gbcswan: the solid layer: in Color games the background's color 0 is its own palette's, not one color for all (Shantae's File Select: skin, hair and the menu box in their colors, not blue); sprites keep their color 0 clear (patch 423)
- gbrun.py: with a profile from a WonderSwan frame (GBRUN_PROF_FROM, not GBRUN_GBTIME) the calls, the blocks' entries and the function's counts start there too, not at the start, as the cycles do (patch 424)
- gbcswan: three small savings in the recompiler's routines: the code in RAM's table place with one instruction less, the STAT interrupt chosen with no jump back, and a ROM bank written again (the same bank) with DX not saved (patch 425)
- gbcswan: SVBK read and the palettes' indexes (BCPS, OCPS) written in the translated code, with no call (patch 426)
- gbcswan: R-Type DX's two STAT waits at a block's start done by one call, as two waits further on already were (patch 427)
- gbcswan: the map entries a Color game's DMA changes are shown together, tile numbers and attributes: Shantae's File Select showed other tiles, the new numbers with the old bank, for most of a WS frame (patch 428)
- gbcswan: a whole screen's map entries changed by DMA held too (blocks of 8, room for 56), and a Color game's sprites find a copy by its pattern and write a copy on screen at the vertical blank: Shantae's body mixed up when File Select comes in and while she makes the magic (patch 429)
- gbcswan: a Color game's sprite copies written at the vertical blank only once their table is taken (one was made at the vertical blank before, over a copy still shown: a frame of squares of one color over Shantae's body in File Select); a table being made is not swapped in half made; a sprite with no place at all for its copy is not shown for that frame, not a solid block (patch 430)
- gbswan: the timer's overflow worked out from TIMA as it was when last brought up and the steps since, not from TIMA as kept: after a write of STAT or LYC (or the LCD turned off) the timer's interrupt came that many steps late (patch 431)
- gbswan: a state's file written through 8000h-87FFh (the recompiler's block buffer, free between frames) instead of 9000h-97FFh, where the bezel's map is: the file's last pieces were left in it, the side borders drawn wrong once the menu had been open (patch 432)
- gbcswan: the .dyn file's blocks seen kept in two maps of a bit a block, by two hashes: a block is left out of the file only when others set both its bits (one map left out 62 of 3,001 Color blocks, the 414 analysis) (patch 433)
- gbcswan: patch 431's timer fix (the overflow worked out from TIMA as it was when last brought up and the steps since: after a write of STAT or LYC the timer's interrupt came late) (patch 434)
- gbcswan: a countdown of BC with a NOP first (NOP / DEC BC / LD A, B / OR C / JR NZ, 8 cycles a turn: R-Type DX's wait, 27% of its time) done as the one without it, all the turns there is time for at once (s_delay_bc8): R-Type DX 58,630 -> 39,416 V30MZ cycles a Game Boy frame (patch 435)
- gbcswan: a CALL to a routine that only waits for the horizontal blank's start (PUSH AF / two STAT loops / POP AF / RET: R-Type DX's at 130Eh, 40 calls a frame) done at the call: both waits at once (s_wait_stat2), the stack written as the routine writes it and on to the next instruction; when the wait cannot be worked out, the call as ever. R-Type DX's title 38,481 -> 36,551 V30MZ cycles a Game Boy frame (patch 436)
- gbcswan, gbswan: more loops that wait seen as waits: one that reads the byte at HL (LD A, (HL) or BIT n, (HL)), passed to the next event when HL is in the work RAM or the high RAM, to the next mode when HL is STAT; and one with conditional jumps out of it before its jump back. Pokemon Pinball 110,437 -> 39,685 V30MZ cycles a Game Boy frame, Crystalis 263,843 -> 205,353 (patch 437)
- gbcswan, gbswan: after a state is loaded, the .dyn's blocks translated again at once (the load throws all the translated code away: before, they were translated again one by one as the game came to them) (patch 438)
- gbcswan: the copying loops also from D000h-DFFFh when the work RAM's banks are mapped, and the one with LD A, B / OR A for its test (s_copy6, 12 cycles a turn): Crystalis's rows, 22% of its translated code -> 5%, 205,353 -> 200,982 V30MZ cycles a Game Boy frame (patch 439)
- gbcswan, gbswan: after a flush for a change of mode (the work RAM's banks mapped, the cartridge's RAM through pointers, another bank in the first ROM area) the .dyn's blocks translated again at once, up to 4 times a game: R-Type DX's two such flushes, its TRN gone from the profile (patch 440)
- menu: START + Y1 (Y up) in the file list: only one category's games (/NILESWAN/GENRES.DB, from libretro-database's genres: misc/genres), again for another or all; "Show save files" off also hides the "media" folders, in every folder (patch 441)
- menu: the category filter holds in the folder it was chosen in and the folders inside it (they are listed while filtering); going up out of that folder shows everything again (patch 442)
- gbcswan, gbswan: a game's .dyn is also looked for in /NILESWAN/DYN/ by the game's name (after the one beside it, which gets the new blocks): the .dyn files made without playing by tools/gbdyn, a C# tool with a window (build.cmd, the csc of Windows' .NET Framework 4) that runs each game on a Game Boy (Color) of its own and writes where the translator would start its blocks - one game, some, or a whole folder (patch 443)
- gbswan: AOT milestone 1 (GB-AOT.md): tools/gb2wsc.py makes a .wsc of a Game Boy game with the whole game translated before it runs - the blocks of tools/gbdyn's run and of tools/gb_scan.py's static walk, translated by the plugin's own build in the simulator (a "GDYA" list: drc_aot) - and nothing in the ROM translated in the image: what was not found is the interpreter's, code in the Game Boy's RAM is translated in the last code segment; nileswan only, up to seven code segments (patch 444)
- gbswan: AOT milestone 2 (GB-AOT.md): an image with more code than seven segments has up to four regions of the linear area (port C0h), each with the plugin's code, its own table, the first ROM area's blocks and the RAM's code segment, and its banks' own blocks; the region in view follows the second ROM area's bank (gbd_reg_sync, reg_switch); tools/gb2wsc.py plans them (patch 445)
- tools/gbdyn: a game that goes astray (an opcode the SM83 has not) says where, at which frame and in how many passes, with the signs of a mapper that is not the header's (a bootleg's or a prototype's); the refusals name the cartridge type and the sizes; a batch ends with a summary by outcome. The 59 such games of a 2,471-game run all go astray in the plugin too (patch 446)
- tools/gb2wsc: GB2WSC.exe, the image builder as a Windows program with a window (build.bat and csc; unicorn.dll beside it): the plugin's files, the games' and the .wsc folders, one game, some or all, the static walk's depth, the plugin's settings the image starts with (frameskip, volume, palette, refresh, border, bezel); the same image as tools/gb2wsc.py's, byte for byte; when the regions are full the run's and the played blocks go in first; the tools' version is 1.p and the patch (patch 447)
- gbswan: AOT milestone 3 (GB-AOT.md): the image's builder translates, after each block, the addresses in the ROM that block goes on to (aot_want): the image's interpreter was called at every block cut short that the list had no start for - Race Drivin' 61,370 instructions in 1,200 frames, 335 after; six hard games (Super Mario Land 2, Race Drivin', Donkey Kong Land, X, ZAS, Castlevania II) run as images in the simulator (patch 448)
- gbswan: AOT milestone 4.1 (GB-AOT.md): the image's builder translates its list twice and writes the exits to known addresses already joined (the tools write the list, FFFFh FC00h, the list again; a block the second pass puts elsewhere stops the build, "AOT LAYOUT"); with FC01h (gb2wsc.py --ro 1) nothing is written into the ROM's translated code while the game runs (GBRUN_ROCODE=1 counts: 0 bytes, ZAS). Six games against the images of patch 448: four the same at all 1,200 frames, two but for 1 and 13 frames, all the same at the end, 0.4-1.3% fewer WonderSwan frames. The plugin given an image's exact cuts as a .dyn is that image at every frame (ZAS): the frames that differ from the cold plugin are the cuts'. GB2WSC 1.p449 (a plugin from before this patch gets the list once) (patch 449)
- gbswan: an image's first ROM area whole (GB-AOT.md): the plan gives 0000h-3FFFh the segments all its blocks take (five at most), its blocks go to the builder from the highest address down and the builder ends a block where another already starts from the second instruction (scan_min) - Super Mario Land 2 had 590 of 1,925 of them and 102,892 instructions interpreted in 1,900 frames of map and first level (5,867 WonderSwan frames; the plugin 3,229), now 1,924, 57 and 3,882. Markers FFFFh FB00h+n for the stack and the pointers in the cartridge's RAM, off unless asked. tools: no TrimStart(char), Split(char), Queue<T>. GB2WSC 1.p450 (patch 450)
- gbswan: an image's regions inside the image too (GB-AOT.md): port C0h 1-3, the file's own banks n4h-nBh above the game, written by the tools where they are and not copied at the start; every region keeps in the file its own banks only (16 sections at most); up to seven regions in 4 MiB - Super Mario Land 2 has 21 segments for its banks, 12 before; the start's copies a bank at once through the ROM window (bank_copy); the banks to the regions in the order they first come; the cartridge's RAM hints on by default in Gb2Wsc.exe. Super Mario Land 2 to the first level, 1,900 frames: 3,343 WonderSwan frames (450: 3,882, 449: 5,867, the plugin 3,229). gbrun.py: ports C2h/D2h read back as one register, GBRUN_PSEND. GB2WSC 1.p451 (patch 451)
- tools/gbdyn, tools/gb2wsc: the window's choices kept from one run to the next - GbDyn.cfg, Gb2Wsc.cfg beside the program, name=value a line (the folders, the plugin's files, the run's and the scan's choices, the settings the image starts with, the window's size), written when the window closes or a run starts (ToolSettings, GbDynCore.cs). GbDyn and GB2WSC 1.p452 (patch 452)
- gbswan: VIDEO > SCREEN: STOCK / IPS (GB-IPS.md): REFRESH 60 and 50 Hz on a SwanCrystal with an IPS screen kit, where the longer frame showed the picture moved down - the kit takes the 144 lines that start 4 after the frame pulse, which stays at line 155. With IPS the frame is two runs of the line counter, the console's 159 lines and 41 or 81 more with no pulse (60.00 and 50.00 frames a second); the picture's first rows are drawn in the short run and the rest in the other, the sprites twice, each copy shown in its run by the sprite window. Kept in the settings' file; STOCK is as before. tools/ipstest: the console test it comes from. host/gbrun.py: GBRUN_CFG, GBRUN_KIT (the picture as the kit takes it) (patch 453)
- gbswan: SCREEN: IPS on the console (patch 453 rolled the picture and stopped the plugin at 60 and 50 Hz): the frame's last line was put back to 158 by a line interrupt at the line after the short run's last, which the console lost - port 16h stayed at the short run's value and no vertical blank came. Now the short run's last line's interrupt waits for the line to end and writes the port itself, the short run's own value is written at its line 1 (as tools/ipstest did, which the console showed right), and the line interrupt asks for the next entry's before its own work (GB-IPS.md) (patch 454)
- gbswan: an image starts sooner (GB-AOT.md, the start): what every region has the same - the plugin's code, the first area's segments, C000h, up to eight banks a region - is no longer copied into all the regions at the start. A region gets it when it is first put in view (half a second, once) and before that a piece at a time while a frame waits for its time. Super Mario Land 2, seven regions, simulator: the first frame after about 2.2 seconds, 4.6 before. Images have to be made again with this plugin (patch 455)
- gbcswan: VIDEO > SCREEN: STOCK / IPS as gbswan's (GB-IPS.md): REFRESH 60 and 50 Hz on a SwanCrystal with an IPS screen kit, the frame in two runs of the line counter. Without the black sprites at the picture's sides (no sprite palette is free on the Color): in the short run's rows a sprite half out of the picture shows over the border. ws/refresh.h: its three tables out of the plugins' near data (gbcswan's was full); and in both, a list made before REFRESH or SCREEN changed is no longer followed (patch 455 stopped on the console going from 50 to 60 HZ with SCREEN: IPS: the waiting list's marks were the other frame's and the short run was never ended) (patch 456)
- gbswan: the game starts at once with a long .dyn (GB-MEMORY-MAP.md): the files' blocks were all translated before the first frame - six seconds and more on the console with a list of thousands. Now they wait in a list (PSRAM bank 71h), 64 are translated at the start and the rest one at a time while the frames wait for their time; a block met before its turn is translated there. Castlevania Legends with tools/gbdyn's list of 21,463 blocks, simulator: the first frame after 1.5 seconds, 8.8 before. A state's load no longer reads the file again (patch 457)
- gbcswan: the .dyn's blocks as gbswan's since patch 457 - a list in PSRAM bank 71h, 64 translated at the start, the rest while the frames wait; both of its maps of the blocks seen marked as the list is read. Castlevania Legends with the 21,463 blocks' list, simulator: the first frames within 2 seconds, 8 before (patch 458)
- gbswan, gbcswan: the sound after the menu - the menu turns the WonderSwan's channels off and the sound writes a port only when its value changes, so it was silent until the game's channels changed (a new scene); every port is written again at the next frame. REFRESH and SCREEN applied again after a state is loaded (the variables came back, not the ports). gbswan's images (GB-AOT.md, the start, second part): a byte written out of place since patch 455 took the sixth region of a seven-region image out of the list (Super Mario Land 2 slower on the console); the code of the regions above the image copied when wanted, not at the start; tools 1.p459 put the sections clear of the regions' copies and give the first banks to the plugin's own region - Super Mario Land 2's first frames within 1.5 seconds, 2.3 before; GB2WSC's settings at the start: 60 Hz IPS, 50 Hz IPS (patch 459)
- gbswan, gbcswan: REFRESH 50 HZ at the game's own speed with FRAMESKIP OFF - a frame waited for the one before to be shown, one a screen frame, so the game ran at 50 frames a second (five sixths of its speed); now a frame that ends while the one before still waits is left out, one in six, and the Game Boy runs its 59.7 (patch 460)
- gbcswan: Pokemon Pinball a tenth faster (100,300 to 90,300 cycles a frame on its table, the console's costs). The IE register written in place when nothing can come of it (no event due, no interrupt enabled, asked for and allowed): the game writes it 25 times a frame, around every change of bank, and each went through C and often the dispatcher. The sprites' copies of their tiles compared with them only after a pattern was written (gbv_pat_dirty, set by every write of a pattern): 32 bytes a tile a frame until now, for patterns that change in one frame of twenty-five there (patch 461)
- gbswan, gbcswan: OPTIONS > DYN LOAD, IN PLAY (as since 457: the .dyn's blocks translated while the frames wait) or AT START (all of them before the first frame, as before 457: a longer start, and as long again after each time the translated code is thrown away), kept with the game's settings. No rule chooses it: one that translated the whole list when the frames had not waited for a while made Toki Tori's first 700 frames take 2,550 screen frames for 1,711, and AT START takes 2,637 there. (patch 462)
- gbswan, gbcswan: the loops that copy bytes move words (half the time a byte), also from and to the cartridge's RAM when it is plain RAM, and the loop with INC E for INC DE is one of them - Super Mario Land 2, which copies to and from its cartridge's RAM all the time, 5.5% faster in a level (54,500 to 51,500 cycles a frame, the console's costs). gbcswan: a DMA to the maps compared whole when no block waits, not 16 entries at a time - Toki Tori, which writes its screen's maps every frame: its first 700 frames in 1,529 screen frames for 1,711; Super Mario Bros. Deluxe and Pokemon Pinball 3-4% fewer screen frames over their first 600. (patch 463)
- gbswan, gbcswan: mode 0's interrupt at every line done by the short way with the timer on too - the cycle TIMA overflows at, when 8000h cycles or more away, was taken for passed, and the short way never used: half the time with the timer at 4096 Hz. Pokemon Crystal's opening 24% faster (148,300 to 112,800 cycles a frame, the console's costs). (patch 464)
- gbswan, gbcswan: a loop that waits for a line (LDH A, (44h) / CP n / JR C or NZ to itself) taken to the line before it at once, not a line a turn - Wario Land 3, which waits so for five lines of its picture every frame, 23% faster there (65,800 to 50,300 cycles a frame, the console's costs). The menu: VIDEO's seventh row (BORDER) was drawn on the keys' line and written over by it since SCREEN was added; DYN LOAD's value was cut at the right edge. (patch 465)
- The "414" proposals for the Z80 plugins, those that hold: cvswan's native WR_SPR_NM_TBL counts the BIOS's time as it is since patch 343 (Donkey Kong: the recompiler's picture the interpreter's in 598 frames of 600, for 472) and TEST_SIGNAL leaves a stack across the RAM's mirrors to the BIOS; smsswan ends a block when LD (nn), HL's second byte is the Codemasters mapper's; ggswan and smsswan look again for the reader of a kept collision bit when the banks have changed (8 times at most) and take C012h and E012h for one byte; sgswan forgets the sprites' status while the display is off; sfswan's READ ID and FORMAT fail on a track or sector that is not there; msxswan scores the two LD (nn), A across the first 8 KiB's end and does not scan with the SCC chosen by hand; zxswan reads a tape's block once, leaves an incomplete last one unloaded and checks a .Z80's longer header before reading it, FLASH's cells drawn in one pass. The PC's test programs: wssim_msx builds again, drcsys takes 1 MiB of a Game Gear or Master System ROM. Not taken: smsswan's writes below C000h left out (a Codemasters cartridge with RAM), cvswan's three speed experiments, sfswan's fill (does not apply). (patch 466)
- gbswan, gbcswan: a wait for the horizontal blank (round while STAT's mode is 2 or 3) in a line of the picture done in a few instructions, not through the table of all the waits - ZAS, which waits so twice for every byte it writes to the video memory, 4.6% faster (59,800 to 57,000 cycles a frame, the console's costs). gbswan, the "414" proposals left: FEA0h-FEFFh reads 0 and is not written through a pointer either, as through C (Donkey Kong Land reads there: ten frames of 900 with other bytes in the video memory at their end, the picture the same but for three pixels of one frame); POP from the ROM in the block's own code, as gbcswan; the frame's end does not look for a sprite's pattern again once the patterns are kept late. (patch 467)
- gbcswan: the static compiler (GB-AOT.md, "The Color"): tools/gb2wsc.py given gbcswan's ELF and plugin makes a .wsc of a Color game, the game translated before it runs - one region (some 2,300 blocks, the first of the list that fit), the image's state with the work RAM's banks, the builder's notes out of the Color's second bank of patterns; the list's first entry (FFFFh, FB00h + n: tools/gb_scan.py --elf writes it from its run, or --wmap, --double, --spmap) says what the plugin finds out by running - the work RAM's banks mapped, the double speed (the blocks' cycles counted half), the stack in the mapped banks; a game's frames at the other speed (Wario Land 3's first seven) and the ROM's code the list has not are translated as they come into the last code segment. Against the cold plugin over 900 frames, nine hashes a frame: Tetris DX the same at every frame, Super Mario Bros. Deluxe but for 2, Wario Land 3 but for 5, R-Type DX but for bytes below its stack, Link's Awakening DX apart from frame 30 on (its random numbers take in where in the frame an interrupt comes, at a block's end; the pictures the same); 9 to 26% fewer WonderSwan frames. gbcswan: LD (nn), A to the cartridge's registers left its block without the cycles of the instructions before it (28 in a routine of R-Type DX's): taken off first. The simulator: GBRUN_ENTER shows the interpreter's instructions too, a "Color:" line at the end (patch 468)
- gbswan, gbcswan: DYN LOAD: AT START shows "LOADING DYN" and a bar of twenty steps while the list is translated (screen 1, as the menu shows itself; the picture's two rows put back after), at the start and when the blocks are translated again after a change of mode (patch 469)
- gbswan: LD (nn), A to the cartridge's registers (or through the generic way to an I/O register) takes the cycles of the instructions before it off the count before its call, as gbcswan since patch 468: a block left there for the dispatcher lost them (patch 470)
- gbcswan: the image's regions (GB-AOT.md, "The Color's regions"): the frame's lists, which are in the plugin's own region, copied to a region's bank nDh when it is put in view after one was made (drc_lz.ok 2: the lists too); the ROM's code not in the image translated at run time with regions too, entered in every region's table; two faults of patch 468's port (the small tables cleared with gbswan's one memset, over the sprites' tables; sizeof of a list that is now a pointer: two regions at most); tools/gb2wsc.py plans gbcswan's regions with its own sizes and keeps the regions' banks nDh free. Super Mario Bros. Deluxe with its static walk's 8,827 blocks: seven regions, 6,829 translated, the plugin's frames but for 5 of 900; Tetris DX in two regions the plugin's at every frame (patch 471)
- gbswan, gbcswan: DYN LOAD: AT START without the note and the bar of patch 469, which is taken out whole: on the console it slowed and broke up the load (patch 472)
- gbcswan: gb_main.c (the menu, the states, the lists, the image's start) built for size, -Os (Makefile.ggswan, GBC_MAIN_OPT): PLUG_GBC.BIN 129,906 -> 124,210 bytes of the 131,056 it may be; the same frames (patch 473)
- tools/gb2wsc (Gb2Wsc.exe, 1.p474): gbcswan's images - given gbcswan.elf and PLUG_GBC.BIN it takes .gbc games, runs them on GbDyn's Color, tells the builder what the run saw (FB00h + 4 the work RAM's banks mapped, 8 the double speed, 16 the stack in them), plans the regions with gbcswan's sizes, keeps the state's two banks more and the regions' banks nDh; gbswan's images byte for byte as before. Super Mario Bros. Deluxe and Link's Awakening DX in seven regions, the frames those of tools/gb2wsc.py's images (patch 474)
- gbcswan: what a session finds out of a game is kept in its .dyn (an entry FFFFh, FB00h + 2 the cartridge's RAM through pointers, 8 the double speed, 20h the cartridge's RAM not taken for sure) and set at the next start before a block is translated - each was a flush in the first frames, and with DYN LOAD: AT START the whole list translated again at each (Wario Land 3: at frames 9 and 16, three loads; now one, 400 frames in 1,620 WonderSwan frames for 2,443). The blocks of the speed the list is not for have keys of their own (bit 14 in drc_key0 and drc_keyx; code in the RAM under BFFFh), so the speed's switch throws nothing away; an image does the same. START + B: a state the plugin kept itself, with no flush since, is loaded with what is translated left as it is - no flush, the list not gone through again (patch 475)
- gbswan: as gbcswan's patch 475 - what a session finds out of the cartridge's RAM (FFFFh, FB00h + 2 through pointers, 20h not taken for sure) kept in the .dyn and set at the next start before a block is translated (Super Mario Land 2: the list loaded once, not again at frame 6; 300 frames in 1,047 WonderSwan frames for 1,630 with DYN LOAD: AT START); START + B of a state the plugin kept itself, with no flush since: what is translated stays, the list is not gone through again (patch 476)
- tools/gb2wsc (1.p477): an .elf picked in the window puts its plugin in the box below whatever was there - PLUG_GBC.BIN for gbcswan.elf, PLUG_GB.BIN for gbswan.elf, from beside it or from dist/NILESWAN (patch 477)
- gbcswan, tools/gb2wsc (1.p478): an image of a game of two speeds (R-Type DX: menus at the normal speed, play at the double; 3 frames a second in play on the console, the segment for what is translated at run time filled by the menus). The tool gives the blocks its run entered at the other speed again with bit 14 in the key and the builder translates them for that speed; and when that segment is full its blocks are thrown away and it is used again, not the interpreter for good (GB-AOT.md, "a game of two speeds") (patch 478)
- gbcswan, tools/gb2wsc (1.p479): an image's state and profiles on the card - the tool writes the game's name in the image, the image powers the card again at its start and mounts it; /NILESWAN/STATES/<name>.st0 (read at the start, written at START + A) and .pf0-.pf9. In the simulator a state kept in one run of an image is brought back in the next; not yet seen on the console (patch 479)
- gbswan, gbcswan: a block of code in the Game Boy's RAM goes on after it changes the second ROM area's bank (its own code is not there), as one of the first area does - until now it left for the dispatcher. Wario Land 3's far call in the high RAM (bank, CALL, bank back, RET), 13 times a frame in a level, was four blocks looked up and their bytes compared each time, 14% of the frame: two (patch 480)
- gbswan, gbcswan: two more loops done at once when they write into the work RAM or the high RAM, as the fills of one byte a turn are: LD (HL+), A four times / DEC B / JR NZ (Wario Land 3 clears its list of sprites with it every frame, 9% of its translated code) and LD (HL+), A / INC HL three times / DEC B / JR NZ (Super Mario Bros. Deluxe puts its sprites away with it). In the simulator, with the console's costs: Wario Land 3 56,043 -> 54,225 cycles a frame, Super Mario Bros. Deluxe 64,755 -> 64,151. gbrun.py: GBRUN_BLKREG. Gb2Wsc.exe 1.p481: a filter over the list of games; a game checked stays checked while the filter hides it and when it is cleared (patch 481)
- gbcswan: LD A, (BC) and LD A, (DE) where the pair points into the ROM as the block is translated read it first by one test of the pair's high byte and the area's segment (12 cycles on the console), the usual tests - the RAM first, some 25 cycles for the ROM - after it. Wario Land 3's list of sprites is built from tables read through DE. In the simulator, with the console's costs: Wario Land 3 54,225 -> 53,517 cycles a frame, Super Mario Bros. Deluxe 64,151 -> 63,401, Zelda DX and Tetris DX as they were. Not in gbswan: 0.4% at most in three games there. gbrun.py prints the blocks, the flushes and the blocks translated twice (patch 482)
- Gb2Wsc.exe 1.p483: 1.p481 stopped with an exception as its window opened on Windows (an item's Checked asked while the list was still putting the item in place: .NET throws there, Mono does not). The games checked are now kept by the window itself (patch 483)
- gbcswan, with the work RAM's banks mapped: an access through a pointer to D000h-DFFFh is the first of the slow ways, by one test where the fast test's jump lands (20 cycles on the console for 28 and more: it came after the tests for the high RAM and the ROM), and BIT n, (HL) and A op (HL), which went to the routine for it (some 60 cycles), have that way too. Wario Land 3 keeps what moves in a level there: in the simulator, with the console's costs, 53,517 -> 49,051 cycles a frame; Super Mario Bros. Deluxe 63,401 -> 62,872, Zelda DX 36,729 -> 36,096, Tetris DX (no banks mapped) 62,787 -> 62,894 (patch 484)
- README: the Game Boy Color plugin, the Game Boy plugins' new settings, GbDyn and Gb2Wsc, and the games compiled ahead of time as a work in progress; gbcswan's manual; the release has a third zip, the two PC tools with the Game Boy plugins' builds Gb2Wsc asks for (patch 485)
- Release: a fourth zip, the Game Boy plugins' .dyn files made without playing (misc/dyn, for /NILESWAN/DYN) (patch 486)
- gbcswan, a game compiled ahead of time: the state's file on the card, read at the start, went through the game's work RAM (the image's own state had already brought it back; now 2 KiB at a time through the state's buffer), and the note at the start is CARD or NOSD (CARD OK and NO CARD were cut at four characters). gbrun.py: GBRUN_DYNSITE=2, GBRUN_SRAMBAD (patch 487)
- gbswan, gbcswan, a game compiled ahead of time: a block translated as the game runs (code in the Game Boy's RAM, mostly) was written to the regions that had their copy of what every region has, not to the one the copy was being made for - which had the segment already and so never got the block. Wario Land 3, whose far call in the high RAM is translated again for each bank it calls: a black screen on the console after the language's choice, when the region of the next scene's bank was that one. Now the region the pieces go to gets what is written to the segments its copy is past (patch 488)
- menu, from swanshell 1.3.1-1.3.2: a dialog whose text had a new line in it stopped the menu (the box's measure went round the new line for ever) - the text boxes' lines are split as upstream now does, an empty line still a line; a file's error code was made a 1 by "result || f_close()" in two places; the About pages, SHA-1 and the WonderWitch image's extraction compiled for size (MENU.WS 1,200 bytes less) (patch 489)
- gbcswan, a game compiled ahead of time: when the segment of the code translated as the game runs is emptied to be used again, the tables of the regions with no copy yet were left as they were and kept places into it (a block translated at run time is entered in every region's table); and an exit still to be joined came back with an image's state. gbswan, gbcswan: a copying or filling loop is not taken for one when its bytes cross 4000h or 8000h (found by the reviews of patches 481-488) (patch 490)
- gbcswan, a game compiled ahead of time, faster (Wario Land 3's image 54,458 -> 50,269 cycles a Game Boy frame, under the frame's 51,430; Tetris DX, Zelda DX and Super Mario Bros. Deluxe 7 to 10% less): the reads through HL, BC and DE get in the image's blocks the one-test ways patches 482 and 484 gave the plugin's - Gb2Wsc's run of the game says, for each instruction, where its pointer went (FFFFh, F9nnh in the list); code in the Game Boy's RAM found at its second and third places of the table without the dispatcher; one of the frame's two lists copied to a region, not both, and none to the plugin's own; an exit into the run-time segment sent on by the tables. Gb2Wsc and GbDyn 1.p491 (patch 491)
- gbcswan, a game compiled ahead of time, two things tried for the console (the simulator has neither an MCU nor a card): the MCU restarted again when the card is mounted, for the files in /NILESWAN/STATES to have the day and the time and not 31 October 2025; the card mounted up to three times, its power off a quarter of a second in between (NOSD reported with a card that was there) (patch 492)
- gbswan, gbcswan: the notes (`SAVE`, `LOAD`, `NONE`, `CARD`, `NOSD`, `PFn` and the like) are shown near the bottom of the left border, on the row where the figures have `PAT`, and no longer on the border's first row: a screen fitted a little low in its case hides that row. With the figures on, the note takes the place of `PAT` (or `FSK`) for its second and the figures write the row again after it (patch 493)
- gbcswan, tools/gb2wsc (Gb2Wsc.exe 1.p494): a Color game of 4 MiB compiled ahead of time (Donkey Kong Country, Shantae: "the game is too big for an image of 4 MiB" until now). Its image is 6 MiB, or 8 MiB when the blocks that count need more regions than 6 MiB keep (`-bigsize 96|128` asks for one), loaded by the menu at the end of the PSRAM's first 8 MiB. The plugin, started with 8 MiB in view, makes the ROM banks' mask FFh: its own region is the banks F0h-FFh, the game is from bank 20h (`drc_rom_base`, added to what the ROM windows' ports get), the state's banks are 80h-83h, the regions are port C0h's 6 (and 1) in the file and 8, Ah-Dh, 9 above it; the builder runs in the same layout. An image of 4 MiB is as before. GB-AOT.md. Simulator: Donkey Kong Country (6 and 8 MiB) and Shantae against the plugin; not run on the console (patch 494)
- every plugin's menu (START + Y3, Y down): moving the choice up or down moves the mark alone. gbswan and gbcswan cleared the page and wrote it all again at every key, which showed; the others (ggswan's source) wrote only what differed but made the whole page eighteen times to find it, a wait at every key. A value changed or another page opened writes the page as before (Gio's request) (patch 495)
- tools/gb2wsc (Gb2Wsc.exe 1.p496), a game compiled ahead of time: the image is planned by the blocks the game was seen to run (the tool's run, the played `.dyn`), not by the static walk's. Mario Tennis on the console: 18 frames a second in a match, stopping every few seconds - 1,343 of the 6,701 blocks seen were not in the image made with no walk and 2,147 with the whole walk (its blocks took the room), and what is missing is translated in play in one segment, emptied when full. Now the first ROM area gets the segments its seen blocks take, the banks are dealt out over the regions by their seen blocks and, after a build that leaves seen blocks out, by the bytes their code took; `-bigsize 96|128` and the window's new **image** choice make any Color game's image of 6 or 8 MiB with eight regions (patch 494's layout); the result says how many seen blocks were left out. Mario Tennis: 1,500 left out in 4 MiB, 43 in 6 MiB. The plugins are not changed (patch 496)
- gbcswan, a game compiled ahead of time: the code of the second ROM area an image has not is translated, as the game runs, after its bank's region's own blocks - in that region alone and for good - not in the one last segment every region has, which holds some 350 blocks and was emptied and filled again when the game ran more than that (Mario Tennis's match: a second or two of still picture every few seconds on the console). The builder leaves where each region's blocks end (`AOT_RPOS`); a bank the tool never met is given a region at its first block; the last segment still takes the RAM's code, the first area's, and a full region's. tools/gb2wsc 1.p497 leaves the room: the walk's blocks only up to what a region is reckoned to hold. GB-AOT.md. Simulator: an image of Mario Tennis made from a quarter of its seen blocks - the last segment never emptied (once before), the game's memory the same at every frame of 1,400, 3% fewer of the console's cycles; not run on the console (patch 497)
- gbcswan, tools/gb2wsc 1.p498, a game compiled ahead of time: the state's file on the card is one image's. Another image of the same game (other lists, the walk on or off, another size) took the first one's `.st0` for its own - the same build of the plugin, the same name - and START + B brought back a memory that says where the other image's regions and blocks are. The tool writes a mark of the image before its name and the plugin puts it into the head of the states that image keeps: another image's file is not taken (NONE until a state is kept), as another build's. And room in gbcswan: the interpreter (`gb_cpu.c`) is built for size, 1,700 bytes under the plugin's limit where 218 were left (patch 498)
- gbcswan: the Color's background-over-sprites bit (a map's attribute bit 7). Wario Land 3's Wario was drawn in front of the rocks and of the cave's mouth he walks behind (Gio, the console): the bit was dropped as the attribute was written - a WS map entry has no bit left for it - and read back as 0. Now it is a bit an entry in the internal RAM (`GB_BGPRI`, gb_map.h: 256 bytes in the half of `DRC_HAS` that table gave up, 4,096 bits now for 8,192), kept by every write of a map's attributes (the translated code's, the DMA's, the C side's) and read back with them. At each frame a sprite in front whose middle is over a tile with the bit - the background's or the window's at that line - is put behind the background, as one the OAM puts there. The WS chooses by sprite, not by pixel, and the solid layer leaves no clear pixel in the background: the sprite's 8 x 8 piece is hidden whole, when half of it is in, also where the tile has its color 0 (the Color would show the sprite there); the masks of GBCSWAN-PLAN-REVIEW.md are not made. Nothing is done while no map has a tile with the bit, and with one only for the sprites from the first line down where that map is shown (Toki Tori's window, the text under its story's pictures, has the bit in every entry and the sprites are all above it): some 50 cycles a piece gone through (Wario's walk: 900 cycles a frame, 1.7% of a frame's time; Toki Tori's story, where no sprite is hidden: 2.1% more cycles a frame), 12 one passed over; a DMA to the attributes costs two cycles a byte more (patch 499)
- gbcswan, tools/gb2wsc 1.p500: room for the plugin's code. It had the linear area's last two segments, 131,056 bytes, and was some 400 bytes from them after patch 499; building more of it for size costs speed (gb_video.c or gbf_hw.c with -Os: 2,800 and 2,300 bytes for 1.3% more cycles a frame each; the translator: 16,900 bytes, and a game's first seconds 19% slower). Now it may start in the upper half of segment D000h, of which only the first 10 KiB were used (the frame's lists): 163,824 bytes. What copies the plugin's code - to the banks the linear area moves to, into an image's regions - copies that half too, and the image's start leaves it alone (GB-AOT.md, "The plugin's size"). The tool takes a plugin of that size. Nothing is there until the plugin grows over 131,056 bytes; gbswan stays as it was. And the near data, which ends at 0E00h and had 2 bytes left: the menu's switches are no longer made into tables of values there (gb_main.c built with -fno-tree-switch-conversion), 98 bytes free (patch 500)
- gbcswan: the translator faster. gb_drc.c is built with -finline-functions (Makefile.ggswan, GBC_DRC_OPT): its small functions - the table's lookups, the cold pieces' and the memory classes' helpers - go into the functions that call them, which -O2 does only where the code gets no larger. Measured in the simulator, memory the same at every frame: Tetris DX from cold, 500 WS frames, 192 Game Boy frames for 179 (84,300 cycles a frame for 91,750); Wario Land 3 from cold, 1,500 WS frames, 687 for 671. Once a game runs from translated code little changes (Tetris DX 18,856 cycles a frame for 19,031), and a game compiled ahead of time gains only where it still translates. All of -O3 gives no more (191 frames) for twice the bytes. PLUG_GBC.BIN 130,850 -> 142,660 bytes of its 163,824: with this patch the plugin's code is in segment D000h for the first time (patch 500) - `make GBC=1 GBC_DRC_OPT=` builds it as before, under 131,056 (patch 501)
- tools/gb2wsc 1.p502: (1) several games built at a time (the window's "jobs") shared what a build sets for itself - the big layout's flag, the banks' sizes of the plan, the hints read from a played `.dyn`: a game of 2 MiB started while one of 4 MiB was being built made that one fail ("the game is too big for an image of 4 MiB": Gio's Shantae beside Wario Land 3; the other way round, "Value has to be >= 0"), and a game's plan or hints could be another's with no message. They are by thread now. (2) **image** on auto, the default: an image of 4 MiB that leaves out more than one in fifty of the blocks seen in the run or played is built again as one of 6 MiB and that one kept if it leaves out fewer (Mario Tennis: 1,589 of 6,701 left out of 4 MiB, 91 of 6 MiB, in twice the time) - which games want 6 MiB no longer has to be known. "4 MiB" alone is still a choice (`-bigsize 64`). (3) `-jobs N` on the command line (patch 502)
- gbswan, gbcswan: EI no longer ends the block. The instruction after EI ended it, for the routine to put the interrupts on, take one already asked for and find the next block - some hundred cycles for what is, with none asked for, two bytes written; and for code in RAM a second block, entered through the comparison of its bytes. Now the block goes on: before the instruction that follows, IF and IE are tested in the block's own code (`ei_on`), IME is set, and only with an interrupt asked for is it out by the routine as before. Not after DI (`ei; di`), and whatever leaves the block from the instruction after EI still goes to the routine. Castlevania Legends writes the video memory a byte at a time between DI and EI in a loop it keeps in the work RAM: 43,494 -> 41,757 console cycles a frame over its first scenes (-4.0%), the entries of that loop's blocks from 40 a frame to 8. Other games the same within the cold start's translation (Bugs Bunny Crazy Castle 2, Contra, Star Saver, Tetris DX, Toki Tori: +0.1 to +0.6% over the first 400-700 frames, the blocks being longer; memory identical frame by frame but for the work RAM of a few frames in two of them, where an interrupt is taken an instruction apart). The test ROMs that passed still pass, 31 of 75 in both plugins, Mooneye's EI tests among them (patch 503)
- sgswan/cvswan/msxswan/sfswan: a move of the patterns' table costs less than half. BC's Quest for Tires scrolls its ground by moving the patterns' table around four places, every 18 frames at its slowest and every 4 at its fastest, and each move was a frame of 200,000 cycles and more - five of the WonderSwan's screens with the game standing still. (1) Graphics I: a character's key is its pattern's place among the four tables of its half of the VRAM (`sg_g1k`), not its name alone; the tiles made from the table left stay good in the ring, and when it comes back only the map is written, where every tile shown was made again at each move (`sg_pool_remake`, still what a move of the colors' table or to the other half does). The marks of the patterns written are looked at for every table a tile was made from (`sg_g1use`). (2) The passes over the tiles' slots at a move of the tables look at the slots that have a key (`sg_keyed_from`: REPE SCASW), in one pass where two were; `sg_relayout` looks for what left the view outside it only, not at all 768 places. (3) `sg_nt_span_asm`: the cells of a row with the same name that showed the same tile are written as a run, the two tiles' counts changed once for all of them (a sky, a ground: when every cell changes each paid the counts and the ring). BC's Quest with the whole picture on the screen and a move every 4 frames (wsrun, console cycles): a frame with a move 209,600 -> 86,400 (130-170,000 the first time a table is shown), 72,400 -> 41,700 a frame over all. Same pictures as before in the PC builds (BC's Quest 1,700 frames with the scroll at every speed, Burgertime, Donkey Kong, Congo Bongo, Gyruss, Star Force, Thexder, Penguin Adventure). BC's Quest's fast flicker to a black screen that Gio sees on the console, from the game's start, is not this and is not found yet: wsrun shows no blank screen and no blank cell with his settings (STRETCH on, 75 Hz, the FPS shown) in the title or in some 1,400 screens of the first level (patch 504)
- the menu's bootstub (gbcswan's images of 6 MiB): a ROM whose size is not a power of two, started from the PSRAM, never ran - every image of 6 MiB stopped at a white screen on the console (Donkey Kong Country, Mario Tennis, Shantae), while an image of 4 MiB ran. With "START+Y1 back to menu" on (it is, unless turned off) the menu loads every .ws/.wsc into the PSRAM itself, from bank 0, and the bootstub then moves a file that does not fill a power of two up to the end of it - 6 MiB to banks 20h-7Fh - one bank at a time from the last (`pad_image_in_memory`). The move called `progress_tick` for the bar with the source bank in DX; that is C, it divides, and came back with DX 0, which the move takes for "the first bank is done": one bank moved of 96, the game started with its last bank in place and the others 2 MiB below. Upstream's bootstub has the same lines (swanshell 1.3.2), where only a ROM sent over the serial link or patched in memory goes that way. DX is kept across the call. `host/padsim.py` runs the compiled function on a model of the PSRAM: a file of 96 banks, 1 right before and 96 after; 3, 5, 48 banks and sizes that are not whole banks right too. The move is a byte at a time through the two windows, some ten seconds for 6 MiB by the cycle counts (not measured on the console): with the option off the bootstub reads the file from the card straight to its place, as it always did - which is what the tools' simulator did, and why the images ran there. Not the cartridge's second PSRAM, taken for missing at first: a test ROM on Gio's console found it, and the menu itself runs from its last banks. `host/gbrun.py`: GBRUN_COLD=1 starts an image as the bootstub leaves the cartridge (the windows' registers FFFFh, the mask over them, bank indexes of 9 bits, noise in every bank not loaded, the image's own copy of the plugin) - Gio's three images run the same so (patch 505)
- gbcswan: the Color's palettes changed in the middle of the picture. They were made the WS's once a frame, at its end, so a palette written while the picture is drawn showed everywhere as it was last: Donkey Kong Country's title, which sets palettes at 9 lines of every frame from its STAT interrupt (one for the logo's two halves, seven for the scene below), had its logo in the scene's colors and a band of the wrong background across it. A palette's byte about to change at a line of the picture now opens a change of that palette at that line (`gbv_cpal_touch`: from `gbc_io_write` and from the recompiler's two palette routines, which work the line out as `s_vreg` does and go on at once in the vertical blank or when the palette already has a change open at the line); the change is closed with the palette's colors when the palette changes again at a later line or the frame ends, and the palette's colors before its first change of the frame are kept as its colors at the first line. `make_list` puts them in the frame's list as entries of their own (FEh in byte 9): after the first entry one for each such palette, set by the vertical blank interrupt at every WS frame, then the changes at their lines, set by the line interrupt; a whole entry's palette 4 colors are that palette's at its line. The line interrupt now asks for the next entry's interrupt, acknowledges its own and then, if that entry's line is already there, does it at once - the same line's next palette, or an interrupt served late: until now an entry that came after its line had begun waited for the next frame, and every entry after it too (found here as the palettes of seven consecutive lines left unset for a frame, in one of four pictures taken of the title, none of forty after; a scroll changed at every line had the same fault). Such a palette is the list's alone, also in the frame after its last change; a frame with more than 56 changes, or the frame in two runs (SCREEN: IPS at 60 or 50 Hz), shows as before. A change is set at its own line and not a line early like the scroll, the WS reading its palettes as it draws: on the console it is expected within the first pixels of that line, in the simulator (a line drawn with what it has at its start) it shows a line late. The staging is in the rows of screen 1's map below the screen (1480h-17FFh), with 32 of the Color's colors and the WS colors made of them (`cgb_col`: a program that sets its palettes again every frame sets the same few). Donkey Kong Country's title now as a reference emulator's (PyBoy), but for one line above the octopus in the simulator; the same from an image of 6 MiB started as the console starts it. Nine Color games' state is the same frame by frame as before. What it costs: Tetris DX and Shantae +0.2% of a frame's cycles (no palette changed in the picture); R-Type DX's text screen, which changes some, 27,300 -> 31,100; Donkey Kong Country's title 214,100 -> 238,400. Also: `Makefile.ggswan` stops a gbcswan whose routines are an odd number of bytes (patch 506)
- gbcswan: the sprites' table made in less time. From Gio's three states of images of build 500 (Donkey Kong Country in a level, Mario Tennis in a match, Shantae's intro; simulator, the console's costs): making the table took 7%, 10% and 3% of a frame there, nearly all of it in four loops of `sprites()` and `pri_sprites()` (gb_video.c) that the compiler had made of bytes on the stack - 170 cycles a sprite to find that its tile's copy is still the one to use, 160 to look at the background's priority bit under it, 60 for every place looked at when a copy needs a new one, 3,000 a frame to forget the copies no sprite has in every frame a pattern is written in. With Donkey Kong running through a level, every sprite's pattern another at every frame, the table was 22% of the frame: 345 places looked at for a free one. The four are routines of gb_asm.s now: `gbv_spr_kept` goes through the sprites that keep their copy, comparing copy and tile itself when a pattern was written, and stops at the first that is `sprites()`'s to do (a tile with no copy, a pattern that changed); `gbv_spr_free` finds a free place by the byte, a byte of places all in use passed over at once, and `sprites()` does not look again in a frame once there was none (the places taken only fill); `gbv_spr_forget`; `gbv_pri_spr`, which looks for the list's entry at a sprite's line from the last one on when the line is further down. A DMG game's table does not go through the copies' loop at all (it did nothing there for each sprite). `host/sprsim.py` runs the four as compiled, in Unicorn, against the C loops written out in Python, on random tables: the same memory and the same result in 9,000 rounds, and each of nine changes made to the Python, one at a time, is found. In the plugin, against patch 506 frame by frame (`gbrun.py`, new: `GBRUN_SPRHASH`, the table each Game Boy frame made as it will be seen, whatever places the copies got; `GBRUN_HW_FROM`, the cycles counted only from a frame on, to get far into a game in minutes; `GBRUN_IOHIST`, the registers written through C): Mario Tennis's match 134,400 -> 124,700 cycles a Game Boy frame (the table 18,900 -> 9,600 of them), Donkey Kong running through his first level 182,600 -> 164,500 (41,000 -> 21,000), the game's title 124,700 -> 114,000, Link's Awakening DX's intro 87,700 -> 79,000, Wario Land 3's 57,000 -> 54,200, Pokemon Pinball 29,900 -> 29,100, Pokemon Crystal 116,200 -> 114,100, Super Mario Land 2 (a DMG game) 24,700 -> 24,200; Shantae's first screen, R-Type DX, Toki Tori, Metal Gear Solid, Crystalis, Oracle of Ages and Castlevania Legends within half a percent. The Game Boy's state and the table made are the same at every one of 11,870 frames of those fifteen runs. On Gio's states, by what the loops took there: some 6,000 cycles a frame less for Donkey Kong Country, 7,000 for Mario Tennis, 3,500 for Shantae (4%, 5%, 1.5%) - an image has to be made again with the new plugin to have it (patch 507)
- gbcswan: the Color's DMA registers HDMA1-HDMA4 (FF51h-FF54h: the source and the destination) written in place. A DMA is five registers written and only the fifth, HDMA5, does anything; the other four are kept as written, no more (`gbc_io_write`), and each went there through `gbd_write` and `gbf_io_write`, 270 cycles. Found with `GBRUN_IOHIST` on Gio's states of images of build 500: Donkey Kong Country starts 3.3 DMAs a frame there - 13 of the 17 writes a frame that go through C are these - and Shantae 5.8 (23 of 26). Now `s_wrt` keeps them itself (gb_drc_asm.s, with the Color's other registers written through a pointer) and the translator makes `LDH (51h)..(54h), A` a `mov` (gb_drc.c, `io_write`, as for the palettes' indexes). Cycles a Game Boy frame against patch 507 (the plugin in the simulator, the console's costs): Shantae's first screen 187,650 -> 182,362 (-2.8%), Donkey Kong running through his first level 164,540 -> 157,301 (-4.4%: more DMAs a frame there), Mario Tennis's match 124,669 -> 123,876 (-0.6%). The Game Boy's state is the same frame by frame in the three, but for one frame of Donkey Kong Country's 2,530: a write through C is also a place where an event that has come due is done, and the vertical blank that came due at one of these four writes is now done at the next such place, HDMA5's write a few instructions on - that one frame ends with a byte of the high RAM the game sets in between, the next is the same again (patch 508)
- gbcswan: code in a mapped bank of the Color's work RAM (D000h-DFFFh) entered without the dispatcher, with the operands it changes read as it runs. Shantae keeps its objects in bank 3, 7Eh bytes each, and in each two `JP nn` - the object's routines now - that it calls every frame, changing the nn as the object goes from one thing to the next; in Gio's state of its intro (an image of build 500) 13 such blocks a frame went through the dispatcher, some 15,000 cycles of the frame's 233,000. Two things kept them there. `s_lookup_ram` (gb_drc_asm.s), which enters a block of code in the RAM when its bytes are still the ones translated, compared them only where the work RAM is in the internal RAM - C000h-CFFFh when the banks are mapped; it now compares in the bank's segment too. And the operands seen to change, which are read as the code runs and left out of that comparison (gb_drc.c, `operand`: the n of LD r, n, the nn of LD rr, nn, JP and CALL, the e of JR), were for blocks in the internal RAM: in a bank a JP whose nn changed was translated again under a key of its bytes, up to six forms that only the dispatcher finds, and then left to the interpreter. `ram_where` now says where a block's bytes are, the five places that read an operand read it through ES in a bank (`operand_at`), `ram_same` leaves those bytes out there as `gbd_ram_cmp` does elsewhere, and the dispatcher asks for them in a bank too. Cycles a Game Boy frame against patch 508 (the plugin in the simulator, the console's costs): Shantae's intro, reached from the start, 240,931 -> 229,182 (-4.9%); its first screen, where the dispatcher was entered four times a frame and is now once, 182,362 -> 178,425 (-2.2%). The state is the same as patch 508's at every frame of 2,600 from the start through title, File Select and intro (patch 509)
- gbcswan: a byte written to a map through a pointer without `vram_map_wr`'s call. Donkey Kong Country writes 128 bytes of its maps in every frame of a level (Gio's state), each 114 cycles through `s_wrt` and `vram_map_wr` - four comparisons, AX kept, the call, entries of a DMA looked for, three registers kept for the routine's other callers, the map and the bank found, two returns. `s_wrt` now does it itself when no entries of a DMA are waiting: a tile's number (video bank 0) in place, for each of the two maps, and an attribute byte (bank 1: the entry's palette, flips and bank, and its priority bit in `GB_BGPRI`) in `wrt_map_att`, the same instructions as `vram_map_wr`'s with one jump to them and none back; with entries waiting it calls `vram_map_wr` as before. `s_wrt` of the builds before and after, run on the same random memory (wrtsim.py, not in the repo: maps in both banks, patterns), leaves the same maps, tiles, priority bits and registers in 6,000 rounds. Donkey Kong running through his first level: 157,312 -> 153,874 cycles a frame (-2.2%), the state the same at every one of 2,530 frames. **A build is not the same game to the cycle as the one before when the routines change size**: Mario Tennis, which in the plugin fills the code's room five times in its first 969 frames, has another state from frame 969 on - the routines are 186 bytes longer in each of the code's segments, the room fills at other moments, the blocks made again start at other places, the vertical blank's interrupt lands at other instructions and a value the game takes from its timing (C0FEh) is another. The build before this patch with 186 NOPs has this patch's state at every frame of the 2,040: to compare two builds' states, the routines the same size (patch 510)
- gbcswan: the sprites whose pattern changed, in assembly too. After patch 507 the sprites' table was still 21,000 cycles of the frame where Donkey Kong runs through a level: some 28 sprites a frame have a pattern that is no longer their copy's and went through `sprites()`'s C, 600 cycles each, and the search for a place with the same pattern looked at 77 places a frame, 60 cycles each. `gbv_spr_kept` is now `gbv_spr_copies` (gb_asm.s) and does those too: a copy whose place the WS is not showing is made again where it is; one it may be showing leaves its place and the tile gets the first place that is free and off the screen, from its number modulo the places on (`gbv_spr_free`'s search, by a near call), where the copy is made; a tile with no place yet the same. It stops only at a sprite for which no such place is free (`gbv_spr_full`, which it sets and `sprites()` reads), and that one is `sprites()`'s as before: a place with the same pattern - `gbv_spr_twin`, by the places' hashes, with `gbv_spr_hash` for the hash (both were C) -, the other bank's place, one on the screen. `host/sprsim.py` has the three new ones against the C written out in Python: the same in 9,000 rounds with the plugin as built for this patch, and each of twelve changes made to the Python one at a time is found. Against patch 510: Donkey Kong running through his first level 153,874 -> 142,452 cycles a frame (-7.4%), Mario Tennis's match 123,867 -> 123,092 (-0.6%); the Game Boy's state and the sprites' table the same at every frame of both (2,530 and 2,040). From patch 506 to here (507-511): Donkey Kong running through his first level 182,607 -> 142,452 cycles a frame (-22%), Mario Tennis's match 134,367 -> 123,092 (-8.4%), Shantae's first screen 187,876 -> 175,189 (-6.8%). Patch 507's fifteen runs with this build against patch 507's: the sprites' table the same at every frame of all, the state at every frame of thirteen - Donkey Kong Country's one frame is patch 508's, Mario Tennis's 584 patch 510's - and four of them 0.2-0.3% slower (Link's Awakening DX, Oracle of Ages, R-Type DX, Pokemon Pinball: patch 508's two comparisons in the way of the LCD's registers written through a pointer; see patch 512) (patch 511)
- gbcswan: a palette's byte without the taken jump patch 508 had given it. After patch 511 four of the fifteen runs were 0.2-0.3% slower than with patch 507 (Link's Awakening DX, Oracle of Ages, R-Type DX, Pokemon Pinball); Link's Awakening DX build by build is 78,987 cycles a frame (507), 79,369 (508), 79,430, 79,432, 79,186 (511). **The cause is not the one patch 511's line gives.** Patch 508 put the DMA's registers between `wrt_vsame`'s first comparisons and `.Lwrt_cgb_svbk`, and `jae .Lwrt_cgb_svbk` no longer reached it as a short jump: the assembler makes of such a jump "jb +3; jmp near", five bytes for two, without a word. A byte of a palette goes on from that comparison: it took a jump (4 cycles) and its routine was 3 bytes further on, at the other parity - "routine s_cpd" 4,266 -> 4,576 cycles a frame with the 65 bytes of palettes Link's Awakening DX writes in each (the two comparisons 508 added, which 511's line blames, are 50 of that). Now the comparison jumps to `.Lwrt_cgb_svbk_j`, after the palettes' code and within reach, which jumps on; the palettes' code is where it was in patch 507 to the byte, and `drc_stubs`..`drc_stubs_end` is still 2010h, so the code's room is emptied at the same points as with patch 511. `host/gbrelax.py build/gbcswan.elf drc_stubs drc_stubs_end` (new) lists the conditional jumps of a build's routines that were made long, by label: 53 in patch 507's build, 54 in 508-511's, 53 now - **to run after any change of `gb_drc_asm.s`** (patch 510 found one such jump because it looked; 508 did not look). Patch 511 -> 512, cycles a frame: Link's Awakening DX 79,186 -> 78,834 (-0.4%; below patch 507's), Oracle of Ages 77,609 -> 77,535 (-0.1%; 77,482 with patch 507); Mario Tennis's match, Donkey Kong Country's level, Shantae, Pokemon Crystal, Castlevania Legends, R-Type DX and Pokemon Pinball the same to within 20 cycles - so the last two are still 51 and 86 cycles a frame (0.2%, 0.3%) over patch 507, most likely for the two comparisons, which stay (to move them takes two more bytes of routines, and both games leave a third of the console's time unused). The state and the sprites' table the same as patch 511's at every frame of the nine runs (8,170 frames), Mario Tennis among them. Nothing on the console (patch 512)
- sgswan, cvswan, msxswan, sfswan: the whole picture (VIDEO > STRETCH) with half the line interrupts, the same picture. Gio asked whether the ColecoVision's games can be made faster with it. cvswan in play (simulator, the console's costs): Donkey Kong 70,000 cycles a frame without and 79,000 with it, Burgertime 58,000 and 66,000, BC's Quest for Tires 29,000 and 33,000. Of Donkey Kong's 9,000, 6,400 were the line interrupt that added 1 to the Y scroll every three lines - 47 a WS screen, 73 cycles each: 8.4% of the console's time in any game - and 1,500 the sprites, which with the whole picture did not go the short ways of `sg_spr_pass2_asm` but tile by tile. Now a tile of the whole picture is made with the six lines of the character that are shown (0, 1, 2, 4, 5, 6) as its first six rows (`sg_sq_pack`), a row of characters is six lines of the screen, and `sg_line_entry` adds 2 to the scroll every six lines: 23 interrupts a screen, 4.1%. A sprite of 16x16 whole on the screen and one of 8x8 go the short ways (the lower tiles of a 16x16 one are always 6 lines down). The tiles are all made again when the whole picture goes on or off. zxswan keeps its whole tiles and the 47 steps. With the whole picture, before -> after (thousands of cycles a frame, three stretches of 150 frames in play; without it in brackets): Donkey Kong 98.3 -> 93.9, 83.6 -> 78.8, 79.3 -> 74.6 (87.7, 74.5, 70.5: what the whole picture adds goes from 12% to 6%); Burgertime 71 -> 67.3, 80 -> 74.3, 66 -> 61.1 (63, 71, 58); BC's Quest for Tires 63 -> 60.0, 33 -> 30.9, 29 -> 27.8 (56, 29, 26). Without the whole picture nothing changes (Donkey Kong 87.7, 74.5, 70.5 with this build, 88, 74, 70 before). Checked: `sgirqtest.py` (the interrupt in Unicorn, late too: 2 * (line / 6)); `sgsprtest.py` and `sgtiletest.py` (new: `sg_spr_pass2_asm` and `sg_dirty_tiles_asm` as compiled against the same in Python, 3,000 and 2,000 rounds, twelve changes made to the code each found); `wssim` with `GGSWAN_SQUEEZE=1`, the four test ROMs and five ColecoVision games: the picture files the same as the build before's, byte for byte; in `wsrun.py` with the interrupts in real time, the screen drawn from a dump of the internal RAM with the scroll each scheme gives every line is the same as the build before's, sprites and all, at every dump of Donkey Kong (frames 600, 750, 900) and BC's Quest (600 to 1050), and with the whole picture turned on, off and on again in Donkey Kong; Burgertime's background is the same at its four dumps and its sprites at the first - then the same sprites in another order, and at the last one figure a step of its animation on: the game turns its sprites' order every frame, and a dump shows the frame last presented, not the same one in a faster build. The lines drawn with another scroll than theirs (a step served late) go from 132 of 143,729 to 41 of 133,006 in Donkey Kong. **Which lines are left out** is still 3 and 7 of each character: the letters lose their middle bar ("PLAYER" reads "PLAYCR"). Lines 1 and 5 keep it but take every rung off Donkey Kong's ladders; choosing them character by character (the lines that are the same as the one next to them) kept both in the three games tried, with the risk of a step of a pixel where a line crosses two characters. Shown to Gio, who chose to leave it as it is. Nothing on the console (patch 513)
- zxswan: the whole picture (VIDEO > STRETCH) with half the line interrupts, as patch 513 did for the plugins of `sg_video.inc`; the same picture. A cell of the Spectrum's picture has a tile of its own, made by `zx_cell`: with the whole picture `zx_cell_sq` makes it with the six lines shown (0, 1, 2, 4, 5, 6) as its first six rows - six rows for eight - and `sg_line_entry`, now one way for every plugin, adds 2 to the scroll every six lines. The tiles are all made again when the whole picture goes on or off. Thousands of cycles a frame, simulator, four stretches of 40 frames: Atic Atac's menu (every cell made again in each frame) with the whole picture 160.5, 161.2, 157.2, 161.1 -> 152.2, 151.8, 152.0, 148.0 (without it 147.0-147.5 before and after: what the whole picture adds goes from 9% to 3%); Jet Set Willy's title 110.0, 111.8, 110.1, 111.7 -> 110.7, 104.1, 105.2, 106.7 (101.6 without). `host/zxtiletest.py` (new: the two functions as compiled against the same in Python, 4,000 rounds, six changes made to the Python each found); `sgirqtest.py` 0 wrong; in `wsrun.py` the screen drawn from the dumps is the same as patch 513's at four frames of each run - with the whole picture, without it, and turned on, off and on. No game in play was run (the keyboard on the screen did not come back in the simulator, with patch 513's build too: not looked into). smsswan's whole picture is as it was. Nothing on the console (patch 514)
- gbcswan: the assembly's jumps, two things the console charges for and the assembler decides without a word. (1) A conditional jump that does not reach is made "the opposite jump over a jmp" (patch 512), and the way that goes on then pays a jump taken. `GBRUN_LONGJ=1` (new in `gbrun.py`) counts them as a game runs: on patch 512's build those short jumps were taken 380 to 583 times a Game Boy frame in five scenes. The ones of the assembly on ways taken often now reach - by a jump nearby: `s_exit`'s to the dispatcher (the jump was there already), `s_wrt`'s to the cartridge's RAM, to the OAM and to the registers of a Game Boy that is not the Color, `wrt_lyc`'s four and `wrt_bank`'s three ways to C, `s_exit_dyn`'s time out, `gbv_spr_copies`'s two for a new pattern, `gbv_pri_spr`'s one for a sprite behind already; by a second copy of `copy_do`'s way out (four bytes) for its seven; `s_rd`'s cartridge RAM by its test turned round. `gbrelax.py`: 53 -> 33 in the routines; taken 180 to 358 times a frame now, what is left nearly all in C. (2) A jump, a call or a return to an odd address takes a cycle more. `host/gbpar.py` (new) cuts the assembly into the stretches nothing falls into - after a jmp or a ret - and, from where the jumps of the simulator's runs landed (`GBRUN_LAND=file`, new), says for each whether it is better started at an even or at an odd address; `AT_EVEN` and `AT_ODD` (a byte never run before what follows, when one is needed) put 94 places of `gb_drc_asm.s` and `gb_asm.s` where it says. Odd landings a frame, the mean of the five scenes: 1,111 -> 232 in the routines, 659 -> 188 in `gb_asm.s`. The ten NOPs that earlier patches had left for the parity or for an even size are gone (two were on ways that run), and the routines are 2004h bytes for 2010h. `gb_asm.s`'s code comes right after crt0's start-up code and starts at an odd address, which nothing aligns: an even offset there is an odd address (its one `.balign 2` had been aligning to one), so its two macros are written the other way round and the Makefile checks it - `gb_line_entry` at an even address. Cycles a Game Boy frame, simulator, patch 512's build -> this one: Link's Awakening DX 78,834 -> 77,206 (-2.1%), Mario Tennis in a match 123,092 -> 120,487 (-2.1%), Donkey Kong Country in a level 133,897 -> 131,373 (-1.9%; 142,452 -> 139,668 over the 300 frames of patch 511's line), Pokemon Crystal 110,534 -> 108,620 (-1.7%), Shantae's intro 187,441 -> 185,336 (-1.1%), Pokemon Pinball -1.3%, Oracle of Ages -1.1%, R-Type DX -0.4%, Castlevania Legends -1.6%; the jumps that reach are 1.0-1.4% of it (0.4% in Shantae), the parity the rest. With this code and the routines padded to patch 512's 2010h bytes - the code's room emptied at the same places - the game's state and the sprites' table are the same at every frame of the ten runs (10,420 frames, Mario Tennis and Shantae's intro among them); the pictures that differ (7 of 41) differ by what moves between two frames: the faster build is caught one frame on. An image of Tetris DX made by Gb2Wsc 1.p502 from this build starts as the plugin does. Not done: gbswan's own assembly (its files are apart); the translated code, where a third of the landings are odd (1,270 of 3,990 a frame); the jumps the compiler's code has made long. Nothing on the console (patch 515)
- README and release notes: what is new since release v1.5-p486 (patches 487 to 515). The main README: the Color plugin's section (palettes changed in the middle of the picture, the background over the sprites, the console's frames a second with patch 500 and what patches 501-515 made of those scenes on the model), the games compiled ahead of time (images of 6 and 8 MiB and the tool's own choice of the size, a state's file one image's, `CARD` / `NOSD`, what was checked on the console up to patch 505 and what was not), what the whole picture costs now, the V30MZ's small costs among the ways the plugins are made fast, Gb2Wsc's news under Tools. This file: gbcswan's manual, and VIDEO > STRETCH in cvswan's, msxswan's and zxswan's tables of keys. `tools/gb2wsc/README.md`: its versions from 1.p494 to 1.p502, one by one. The release's notes: the known limits of the Color plugin and of the images. No code is changed (patch 516)
- README, "Speed on the console": the Game Boy Color's rows, from Gio's profiles of games compiled ahead of time - Donkey Kong Country's first level 19 frames a second, Mario Tennis in a match 17, Shantae's intro 11 (images of patch 500, a profile each, 75 Hz, no frame skip), Wario Land 3 16 to 33 (patch 493: 30 and 33, then 16 and 18 eleven seconds on, in two runs). Patches 501-515 are not in these figures; the other rows are as they were (patches 364-375). No code is changed (patch 517)
- sgswan, cvswan: the sprites' bits of the TMS9918A's status - two sprites over each other, a fifth on a line and which - are worked out only for a program that may look at them. They were worked out at the end of every frame whose sprites had changed, and that was a tenth of a frame of Donkey Kong and a third of one of Star Force - games that read the status for its bit 7 and nothing else (Donkey Kong stores the byte at 73C5h and never reads it back). Now each read of the status is asked about first: `core/sg_stat.inc` (new) follows the Z80 code after it, every way it can go - calls gone into, four deep; 200 instructions in all - and says "not looked at" only when on all of them A is written over, and the flags made from it, before anything is done with them. A conditional jump on one of those flags, a copy of A to a register, to memory, to a port or to the stack, a jump through a register, code in RAM, code too long: all "looked at". The tests of bit 7 leave nothing behind (`BIT 7,A`, `RLCA`, `AND 80h`, `OR A` for the sign, `CP 80h`), and only while A is the status as it was read: once added to or rotated, its bit 7 is of the other bits too. `gg.coll_used` is 0 until a read gets the answer "looked at", and from that read on - with that frame's bits put in before it has them - everything is as before, for good. Who asks: the recompiler when it translates an `IN A,(n)` of the status in the program's own code, once; the interpreter when it runs one; and a routine that reads the status for whoever called it (`IN A,(n)` / `RET`: the ColecoVision BIOS's READ_REGISTER, and the end of its FILL_VRAM, which leaves the status in A) asks as it runs, for each place it returns to - the last six known are tested in the translated code itself, the others by a helper (`emit_stat_ask`, `DRC_H_SG_STAT`). When the code followed returns to its own caller with the status still in A and nothing else of it, the question goes on at that caller, found on the Z80's stack, three callers up at most (Burgertime and Gyruss call FILL_VRAM from a routine of their own that returns with what it left in A). What is found is kept: 40 places that never look, 8 that hand it on. One copy in memory is let through: the ColecoVision's `VDP_STATUS_BYTE` (73C5h), when no instruction of the BIOS or of the cartridge has that address (all of both are read, once: `repne scasb` for the low byte); on the SG-1000 a status stored is a status looked at. Another way to read it (`IN r,(C)`, `INI`) is one too. msxswan (its BIOS hands the status to hooks in RAM) and sfswan (its programs are in RAM) work the bits out always, as before. Checked: `host/sgstattest.c` (new, `make sgstatcheck`) has 104 pieces of code with the answer each must get, then makes random Z80 programs, and each one the answer is "not looked at" for is run twice in the Z80 core with two statuses that differ in bits 0-6: the two runs must take the same way at every instruction, write the same bytes to the ports and end with the same registers, flags and memory. 40 million programs with four mixes of instructions, 16.8 million of them "not looked at" (595,000 through their callers' code): none differs. That test found the first version's mistakes - `AND 80h` after `SBC A,B` taken for a test of the frame's flag; a routine that pops its return address; `CPIR` - before any game did, and of 19 mistakes put into the code on purpose, one at a time (`host/sgstatmut.py`, new), the cases find 18 and the random programs all 19. Donkey Kong, Burgertime, Congo Bongo, Gyruss and BC's Quest for Tires (cvswan) and Star Force (sgswan) never look: on the PC, 6,000 frames of each with keys, next to a build that works the bits out always (`-DGGSWAN_SG_STAT_EAGER`), the Z80's registers, the RAM, the video memory and the pictures are the same at every frame - but the byte at 73C5h, and A in the few frames that end right after a read (the status itself, on its way to being thrown away); a fifth sprite was on a line, and its bit in the status, in 173 to 5,957 of those frames. On the simulator, cvswan and sgswan against patch 517's builds, 900 frames from the start of each of the six: the same state at every frame, the same exceptions, the same six pictures. A test ROM that keeps the status, one that counts the frames with a sprite bit and one that drops it (`mksgtest.py`, `look` and `drop`): worked out, worked out, not (`make sgcheck`), and the same state as the build that always does. Cycles a frame in play, simulator, patch 517 -> this one: Donkey Kong 70,500 -> 62,000 (-12.1%; -11.3% and -9.1% in the 150 frames before and the 150 before those, where it also translates), Burgertime 58,500 -> 51,100 (-12.6%; -11.5%, -17.4%), Congo Bongo 59,700 -> 56,200 (-5.9%), BC's Quest for Tires 29,000 -> 26,000 (-10.3%) and 26,500 -> 25,800 in a stretch that is half translation; on sgswan Star Force 67,100 -> 45,700 (-31.9%; 60,100 -> 39,700 in the 150 frames before), its 32 sprites of 16x16 a third of the frame before. Gyruss did not leave its title with these keys. The frames in which the game starts cost what they did: Donkey Kong 118,000 -> 114,200 a frame over the 150 of them, Burgertime 85,500 -> 86,400. cvswan's stack went down to 868 bytes of its 2,481 (834 of 2,603). `PLUG_CV.BIN` 248,918 bytes (241,948), `PLUG_SG.BIN` 216,874 (210,870). Not covered: a program that keeps the status at 73C5h and reads it back through a pointer it works out, which no instruction's address shows; one that writes over a return address through a pointer; the two flag bits that no instruction tests (they come out with `PUSH AF`, which is "looked at" while anything is marked, and not after); the sprite bits of the frames before the first read that looks, but the last one's. Nothing on the console (patch 518)
- sgswan, cvswan, sfswan, msxswan (and a byte in ggswan, smsswan and zxswan): the assembly's jumps, the two things the console charges for and the assembler decides without a word, as gbcswan's in patch 515. (1) A conditional jump that does not reach is made "the opposite jump over a jmp", and the way that goes on then pays a jump taken. `WSRUN_LONGJ=1` (new in `wsrun.py`) counts them as a game runs: Donkey Kong came to such jumps 518 times a frame and took the short one 265 times, Star Force 611 and 353. The ones of `ws/drc_asm.s` that every sprite and every cell of the name table went through now reach: `sg_spr_pass2_asm`'s "next sprite" is above its loop and runs into it (a sprite that is not on the picture, most of them, took the jump over a long jump and then the jump back up), and its four ways out go through a jump nearby; `sg_spr_pass1_asm`'s end of the table and `sg_nt_span_asm`'s cell that needs nothing and its ways out, the same. `gbrelax.py`: 15 -> 5 in each of the four plugins; taken, a frame: Donkey Kong 265 -> 132, Star Force 353 -> 249, Salamander 600 -> 557 (what is left is C). (2) A jump, a call or a return to an odd address takes a cycle more. `AT_EVEN` (a byte never run, or run once before a loop) puts `sg_spr_pass1_asm`'s loop and its place for a sprite that is not shown, `sg_spr_pass2_asm`'s next sprite and `psg_run` at even addresses. This file's code comes right after crt0's start-up code, 87h bytes from an even address, and nothing aligns it: an even offset is an odd address, the macro is written for that, and `Makefile.ggswan` stops the build if `psg_run` is not at an even address. `WSRUN_LAND=file` (new) writes where the jumps of a run land, and `host/gbpar.py` reads it for these plugins too: the assembly's stretches with the parity each is better at, and by kind the translated blocks' starts (all even already), the translated code, the routines of each bank of code. Odd landings in the assembly, a frame: Donkey Kong 141 -> 51, Star Force 157 -> 68. Tried and left out: a byte before the places of the translated code that only jumps come to (what follows a `jmp short`, the slow paths after the block or in an island). It took Donkey Kong's odd landings in translated code from 901 a frame to 538 - 0.6% of the frame - Star Force's from 174 to 140 and Sonic's from 235 to 213, and made the translation 3 to 7% slower (`land8` no longer in line: in line, at its 500 places, `PLUG_CV.BIN` went over 256 KiB; and one block in forty made again without the bytes, when a slow path no longer reached). The blocks came out the same but for the bytes, 20,631 of them in 34 games compared instruction by instruction; not worth its time at the start of a game. Cycles a frame in play, simulator, patch 518 -> this one: Donkey Kong 62.0 -> 61.5 thousand (-0.8%; 66.1 -> 65.6 in the 150 frames before), Star Force 45.7 -> 45.2 (-1.1%; 39.7 -> 39.2), Salamander 49.1 -> 48.9 (-0.4%); `wsrun.py` now prints them with a decimal. Checked on the simulator against patch 518's builds: Donkey Kong and Star Force 900 frames, Salamander 750 - the Z80's registers and the RAM the same at every frame (the video memory too, the first two), the WonderSwan's screen the same at every 150th. All nine plugins build without warnings; `PLUG_CV.BIN` 248,962 bytes, `PLUG_SG.BIN` 216,944, the near data as it was. Not covered: sfswan and zxswan were built, not run (zxswan has `AT_EVEN` before `psg_run` alone); the five conditional jumps still long in the four plugins (`sg_spr_pass1_asm`'s loop is 110h bytes: its jump back is a `jmp` after a `jae`, 2 cycles a sprite more than a short jump would be); the stretches of C, where most of the long jumps and of the odd landings now are. Nothing on the console (patch 519)
- ggswan: the long bench. The simulator's cycles are below the console's - the same saved game runs at 36 FPS on the console and 45 by `wsrun.py` with `WSRUN_HW=1` (Donkey Kong, cvswan), 13-30% in the games measured on 2026-12-24 - and the bench there was (X3 (X down) held as a game starts: three loops) says only that the hardware is as expected: the same lines from the internal RAM and from the PSRAM, 15.04 cycles for the mixed body where `v30mz_timer.py` gives 13.46 and `cost_hw` 14.43. Three loops cannot say which instructions are counted too cheap. Now, in ggswan (the others keep the three loops; no room is taken from them), X3 (X down) held as a Game Gear game starts runs 107 loops for about twenty seconds - one for each kind of instruction today's translated code is made of (registers, reads and writes of bytes and words at even and odd addresses, through BX, BP, a fixed address and a segment override, the cartridge's windows, the stack, the jumps taken and not, to even and odd addresses, the string instructions, and the sequences the translator emits: a Z80 read, a PUSH, a CALL, the flags, the cycles' count) - each run 2,000 times with the interrupts off and timed in lines by the HBlank timer, and writes `/NILESWAN/BENCH.TXT`: `patch N`, `bench turns N`, then `name es copies bytes lines` a test (shown on the screen, fourteen at a time, when the file cannot be written). `host/benchmodel.py [BENCH.TXT]` reads the same table from `ws/drc_rt.c`, builds the same loops, runs them in Unicorn and prints for each test the cycles of one body by the console, by `v30mz_timer.py` and by `cost_hw`, with the totals: what to correct the two by. `wsrun.py`: the HBlank timer's ports (the bench runs in the simulator, four minutes: 102 of its 107 lines are within two of what `benchmodel.py` says for `v30mz_timer.py`, and the other five - JTE, JTO, MIX, ZCALL, ZCALLO - are the tests with a conditional jump to the next instruction, which `wsrun.py` cannot tell from one not taken and `benchmodel.py` can, by the flags), `WSRUN_STARTKEYS="reads:hex,..."` (the keys while the plugin starts) and the bench's file printed at the end. Checked: each of the 108 loops (the 107 and the empty one) run 2,000 times in Unicorn writes to the 64 bytes of scratch and to 64 bytes of stack at most, and leaves the stack pointer, the segments and the direction flag as they were; in the simulator the file comes out and the game starts after it. Nothing on the console yet: the first run there is the measure itself. (patch 520)
- The simulator's cycles, by the long bench on the console (`BENCH.TXT`, 2026-12-24: 107 loops, 228,205 lines; kept as `host/BENCH-520.TXT`). `v30mz_timer.py` gave 199,495 of them (87%) and `cost_hw` 213,697 (94%). Most instructions were right to the hundredth of a cycle; what was missing was in a few places, and they are what translated code is made of: (1) an instruction of 3 bytes on registers (`mov r16, imm16`, `add r16, imm8`, `lea r, [bx + d8]`) takes 2 cycles in a row of them, not 1.5: the decoder takes 2 bytes of an instruction a cycle - and 1 after a slower instruction, during which it was decoded; (2) a conditional jump **not taken** costs 2 fetches, which the instructions after it then wait for (`sub [m], n; jle`: 11.4 cycles, not 9.5; a Z80 read with its range test: 12, not 10); (3) a word at an odd address is a cycle more, and `wsrun.py` did not tell the model which ones are; (4) `[bx + si]` is 2 cycles more; (5) `REP MOVS` is 2 + 7 a turn and `REP STOS` 2 + 6 (5 + 4 and 5 + 3 in Mednafen's table), and `v30mz_timer.py` counted a turn too many for each REP; (6) a jump taken executes for 2 cycles, conditional or not, then what it lands on is fetched and decoded (4 in all, 5 for a `jmp near`, 1 more to an odd address). `v30mz_timer.py` is now that: the bus, the decoder (2 bytes a cycle, one decoded instruction held) and the execution, a cycle at a time, with Mednafen's table for the execution. On the bench: 227,928 lines (99.9%), 103 loops of 107 within 0.12 cycles a body and the four with REP within 0.31 in 58-122 (`host/benchmodel.py host/BENCH-520.TXT` is the check). `wsrun.py` gives it the registers an address is made of; `gbrun.py` uses it too with `GBRUN_HW=1` (it had `cost_hw`: `GBRUN_HW=old`, as `WSRUN_HW=old`). On the games' states of 2026-12-24 with the builds that saved them, FPS on the console | before | now: Donkey Kong 36 | 45 | 38, Congo Bongo 41 | 54 | 40, Pitfall II 26 | 32 | 27, Cabbage Patch Kids 47 | 60 | 51 (cvswan), Super Monaco GP II 22 | 27 | 23, Batman & Robin 30-32 | 36 | 27 (ggswan); the video's lines a frame, console | now: 46.2 | 45.4, 48.8 | 49.0, 38.5 | 38.3, 32.0 | 31.3; a WRITE helper's lines in Batman 1.34 | 1.34 (1.13 before). From 20-30% fast to within 8% either way (12% slow in Batman, where the simulator's seconds are not the console's: it goes on from the state with no keys). **Every figure in cycles before this patch is 15-25% low for the Z80 plugins** (Donkey Kong: 65.5 thousand cycles a frame were 78.8), and the shares change: what is made of short instructions and conditional jumps - translated code - weighs more than it seemed. The model runs behind by the instruction being decoded, so a count by address is shifted by one instruction. Not in the bench, so as Mednafen has them less the fetches: far and indirect calls and jumps, IRET, LOOP, multiplications and divisions, the string instructions on words alone: the bench's second round (patch 522) has them. (patch 521)
- ggswan: the long bench's second round - 74 more loops after the 108, for what the first did not have and for what the model fitted to it leaves open (the games are within 8% of the console, not within 1%): jumps and calls through a register and through memory, far calls and jumps, RETF and IRET (each copy finds its own address with `call +0; pop ax; add ax, n`; `LCALL` calls a `retf` kept in the scratch's last bytes), LOOP and JCXZ; MOVS, STOS and LODS on words alone, ADC, NEG, TEST, IMUL, MUL, DIV, AAM, DAA, CWD, CMC, CLI, STD/CLD, a shift by CL, `xchg ax, r`, PUSH of a number and of memory, POP to memory, ENTER/LEAVE, `mov` from a segment register, `xchg` with memory; the addresses with two registers for words, LEA, with a displacement, with BP, for an addition and for a write; a word through the RAM window; a prefix, a memory operand, a read-modify-write and `mov es, [m]` each followed by two LAHF, so that the bus is not what is waited for and the execution's own cycles show; what a jump lands on (a fast instruction of 1, 2, 3 and 4 bytes, LAHF, a read; at an odd address); conditional jumps after CMP, taken and not, alone and with instructions after them, with the queue full, after SAHF; REP with no turn, one and two. X3 (X down) held as a Game Gear game starts: about forty seconds now, 184 lines in `/NILESWAN/BENCH.TXT`. `benchmodel.py` puts the `retf` where the plugin does. Checked: the 182 loops run 2,000 times each in Unicorn write to the scratch below its last three bytes and to 64 bytes of stack at most, and leave the stack pointer, the segments and the direction flag as they were; the plugin's bench run in the simulator to its end, with the model of patch 521: the file comes out with its 184 lines, and the first round's are 97.8% of the console's of 2026-12-24 - 4,888 of the 5,135 lines missing are in the five loops with a conditional jump taken to the next instruction, which `wsrun.py` sees as not taken and `benchmodel.py` does not. The model's figures for the new loops are a forecast, not a measure: what the console says goes into `v30mz_timer.py` next. (patch 522)
- The simulator's cycles, by the bench's second round on the console (2026-12-24; `host/BENCH-522.TXT`: 182 loops, 453,698 lines). The first round's 108 loops, run again, came out the same: 91 with the same lines, 17 a line apart. Of the 74 new ones the model of patch 521 had 52 within 0.1 cycles a body before seeing them (96% of the lines in all). What the others say, now in `v30mz_timer.py`: jumps and calls that are not near and direct execute for longer than Mednafen's table less the fetches (`jmp r` 3 cycles, `jmp [m]` 5, `jmp far [m]` 9, `call r` 4, `call far` 10, `call far [m]` 11); the cycle more of a slow first instruction after a jump goes to the first of that kind among the first two instructions, not to the very first only; an ALU instruction reading memory executes a cycle more than a `mov` (the bus hid it), `mov es, [m]` at a fixed address too; `lea` with two registers is 1 cycle more, not 2; `mov r, sreg` 1, `imul r, r, n` 3, `jcxz` not taken 3, AAM 16, ENTER with LEAVE 11; a REP whose prefix is at an odd address 1 more. A segment prefix and a memory operand cost the execution nothing. On the two files now: 228,210 lines for the first round's 228,205 and 453,858 for 453,698; 173 loops of 181 within 0.07 cycles a body - the others are the six with REP (0.2 in 15-122), LOOP to itself (1.4 in 52) and the cycles' count (0.07). `benchmodel.py`: with a console's file the totals are of its loops only. Not measured still: INT and an interrupt's entry, `jmp far` direct, `call [m]`, AAD, REP on words at odd addresses, REP LODS, CMPS, SCAS. (patch 523)
- The Z80 plugins' translated code (ggswan, smsswan, sgswan, cvswan, msxswan; sfswan's cartridges): **a block's end builds only the flags that the code it goes on to reads**. Every exit to a constant address brought all six of the Z80's flags to AH before it counted the cycles - `lahf`, a `jo` to the block's cold tail for P/V, `and ah, n` - and by the cycle model of patch 523 the instructions that bring the flags to AH (`lahf`, `jo`, `and ah`, `or ah`, `test ah`) were 8% of the time in translated code in Donkey Kong, 11% in Super Monaco GP II, 15% in Pitfall II and 18% in Congo Bongo (the states Gio kept with patch 518), most of them at these exits and for nobody: what a jump goes to usually loads something and compares again. Now `flags_need` (`drc/drc.c`) reads ahead, before a block is generated, from the two addresses its last instruction can go on at (a conditional jump's target and the instruction after it; one of them for JR, JP, CALL and a block cut short; after `RET cc` the instruction that follows): up to 12 instructions all ways together, on through JR, JP and CALL, both ways of a conditional jump (3 forks), back after a CALL at its RET when the PUSHes and POPs in between pair. What it cannot follow counts as reading every flag not written by then: the twelfth instruction, a RET that is not the CALL's own, `JP (HL)`, RST, `PUSH AF`, `EX AF, AF'`, `LD SP, HL`, EI, HALT, an instruction the interpreter runs, code in RAM, another 16 KiB slot above 4000h (ggswan, smsswan, sgswan), a BIOS routine done natively and a MegaCart's C000h seen from below (cvswan), anything but the block's own 8 KiB page, any address for a block of the BIOS, and whatever follows `OUT (C), r` or `OUT (A8h), A` (msxswan). An exit to one of the two addresses builds the flags read there (`exit_need`), the liveness inside the block starts from them and not from all six, and `materialize_need` does less for less: nothing for no flag, a bare `lahf` after SUB, CP and DEC unless P/V is wanted, no `and ah, n` after ADD and INC unless N or P/V is, none after AND, OR and XOR unless H or N is. A flag that is not built stays in AH as it was, and the program cannot tell: an interrupt's `PUSH AF` stores those bits and its `POP AF` brings them back. As before: an exit through a register (RET, `JP (HL)`), code in RAM (so sfswan from a disk, and zxswan), a block that writes no flag (not looked at), and every block when the links are off, the self-check is on (it compares F after each block) or "no fast" is set. The instructions without a prefix are read from a table, a byte each (what they do to the flags, their length), the others by `decode()`. Found on the way: `decode()` gave `is_cond_true_flag()` the condition already halved, so `RET cc`, `JP cc` and `CALL cc` were said to read Z for NC and C, and C for PO, PE, P and M - with no effect, a block's last instruction had every flag live; and `make drctest` had been failing on every block since the translator's `env` got `exit_lnk_off` and `exit_nl_off` (`drctest_lib.c` filled it by position; `drcgame` still does). By the model, each game started from reset and Gio's state loaded at WS frame 100 (the cache is empty again then), cycles a frame before -> after. WS frames 221-330, the game playing: Donkey Kong 85.5k -> 82.6k (-3.4%), Pitfall II 110.2k -> 105.5k (-4.3%), Congo Bongo 76.9k -> 72.8k (-5.3%), Cabbage Patch Kids 62.3k -> 59.4k (-4.7%), Batman & Robin 114.2k -> 110.6k (-3.2%), Super Monaco GP II 134.5k -> 132.5k (-1.5%); the instructions that bring the flags to AH are 5%, 2%, 4%, 8%, 5% and 7% of the time in translated code there (8%, 15%, 18%, 13%, 13% and 11% before). Frames 1-110, every block made for the first time and half of the time the translator's: 130.7k -> 137.4k, 242.5k -> 244.8k, 133.6k -> 138.3k, 91.2k -> 93.0k, 141.8k -> 151.5k, 148.4k -> 155.1k (+1% to +7%: making a block takes 4% to 17% longer, once for each block; on the console Gio's `.pf` files of those games have one block made in their last second at most, and the cache never emptied after the start). The 225-230 emulated frames after each load end with the same registers but F and the same RAM but the F that `PUSH AF` left by SP (1 byte at most). Checked on the PC: `drctest.py` 3,000 random blocks, seeds 1 and 2, 0 failing; `--need` (new: the blocks end in jumps into a soup of instructions, F is compared in the flags the exit had to build, and for those it left the interpreter is run twice from the exit's target, the left flags turned over the second time: the registers, the memory and the ports must come out the same, and F after 64 instructions) seeds 11, 12, 13, 0 failing; `--scan 200000` (new: `flags_need` alone at random addresses, half of them inside a CALL, judged the same way, and its table against `decode()` for every byte) seeds 1, 2, 3, 0 failing; `needmut.py` (new): 21 mistakes put into copies of `drc.c`, one at a time, `--scan` fails for each; `drcsys.py --flags-left --ref-flags-all` (new: the plugin's runtime against itself building all the flags) on 34 games - 7 Game Gear, 7 Master System, Star Force, 8 ColecoVision, 11 MSX - 1,000 frames each: the same screen, VRAM and CRAM in every frame, RAM different in 3 bytes at most, by SP; against the libraries of patch 523, 600 frames each: the same screens. `make needcheck` runs the first of `--need` and of `--scan`. `PLUG_CV.BIN` 249,008 -> 251,530 bytes (of 262,144); cvswan's near data 14 bytes more, 2,467 for the stack. The nine plugins build with no warning. Not run on the console; sfswan and zxswan built, not run (patch 524)
