# SwanShellDX

SwanShellDX is an extended build of [swanshell](https://github.com/asiekierka/swanshell),
the file selector and launcher of the [nileswan](https://49bitcat.com/docs/nileswan/)
flash cartridge for the WonderSwan, WonderSwan Color and SwanCrystal.

It keeps everything swanshell does and adds:

- **Nine emulator plugins**: Game Gear, Master System, SG-1000, Game Boy,
  Game Boy Color, ColecoVision, MSX1, and two still experimental: the ZX
  Spectrum 48K and the SC-3000 with the SF-7000 disk unit. They run on the console's own 3 MHz V30MZ, each with a
  **dynamic recompiler** that turns the guest CPU's code into V30MZ code as
  the game runs.
- **Game Boy and Game Boy Color games compiled ahead of time** (a work in
  progress): a PC tool translates the whole game beforehand and writes it as
  a `.wsc` file that starts from the menu like a WonderSwan game.
- **A ColecoVision BIOS written from scratch**, free to distribute, which also
  lets the recompiler run its routines as native code.
- **START + Y1 back to the menu from any WonderSwan game**, by patching the
  game's key-reading routine live, at launch.
- **Game pictures**, IPS/BPS patches applied at launch, menu music, themes and
  many menu features.

<p>
<img src="docs/images/menu-list.png" alt="The file list with a wallpaper and an icon set" width="448">
</p>

From the list to the game: the thumbnail and the ROM's details in the status
bar (mono or color, size, save memory, orientation, times played), the
pictures in the viewer, the game's picture behind the list while the ROM loads, the game:

<p>
<img src="docs/images/launch-1-list.png" alt="A WonderSwan game with its thumbnail and details" width="224">
<img src="docs/images/launch-2-viewer.png" alt="The game's pictures in the viewer" width="224">
<img src="docs/images/launch-3-loading.png" alt="The game's picture while the ROM loads" width="224">
<img src="docs/images/launch-4-game.png" alt="The game running" width="224">
</p>

SwanShellDX is **not** the official swanshell: for that, see
[asiekierka/swanshell](https://github.com/asiekierka/swanshell). Please do not
report SwanShellDX problems to the swanshell project.

## 🎮 SwanShellDX in Action

**One handheld. Multiple systems. Endless possibilities.**

Discover SwanShellDX for the WonderSwan,
WonderSwan Color and SwanCrystal.

**Exclusively for the nileswan flash cartridge.**

### ⚡ Official Trailer · 2 minutes

https://github.com/user-attachments/assets/2c906772-4cd5-47e7-a4e9-80ed5f4506b9

### 🕹️ Extended Gameplay Showcase · 7 minutes

Explore the interface, game previews, music player
and emulator plugins in action.

https://github.com/user-attachments/assets/6cc2d5f2-15fa-4aef-b614-9eb46ee7e1de

## Emulator plugins

Files of these systems are started from the menu like WonderSwan games, from
any folder (one a system, for example). Each plugin is a file in `/NILESWAN`
on the microSD card.

<p>
<img src="docs/images/menu-folders.png" alt="A folder for each system" width="336">
</p>

| Plugin | System | Files | State | Manual |
|---|---|---|---|---|
| `PLUG_GG.BIN` (ggswan) | Sega Game Gear | `.gg` (up to 1 MiB) | stable | [manual](src/ggswan/README.md#ggswan-game-gear-on-the-wonderswan-color) |
| `PLUG_SMS.BIN` (smsswan) | Sega Master System | `.sms` (Codemasters mapper too) | stable | [manual](src/ggswan/README.md#smsswan-the-master-system-plugin) |
| `PLUG_SG.BIN` (sgswan) | Sega SG-1000 | `.sg` | stable | [manual](src/ggswan/README.md#sgswan-the-sg-1000-plugin) |
| `PLUG_SF.BIN` (sfswan) | Sega SC-3000 with the SF-7000 disk unit | `.sf` disk images | **alpha, experimental** | [manual](src/ggswan/README.md#sfswan-the-sc-3000-with-the-sf-7000s-disks-alpha-experimental) |
| `PLUG_GB.BIN` (gbswan) | Nintendo Game Boy | `.gb` (MBC1, MBC2, MBC3 with its clock, MBC5) | stable | [manual](src/ggswan/README.md#gbswan-the-game-boy-plugin) |
| `PLUG_GBC.BIN` (gbcswan) | Nintendo Game Boy Color | `.gbc` | new | [manual](src/ggswan/README.md#gbcswan-the-game-boy-color-plugin) |
| `PLUG_CV.BIN` (cvswan) | ColecoVision | `.col` (up to 32 KiB, or MegaCart up to 1 MiB) | stable | [manual](src/ggswan/README.md#cvswan-the-colecovision-plugin) |
| `PLUG_MSX.BIN` (msxswan) | MSX1 | `.rom`, `.mx1` (plain and MegaROM, up to 512 KiB) | new | [manual](src/ggswan/README.md#msxswan-the-msx1-plugin) |
| `PLUG_ZX.BIN` (zxswan) | ZX Spectrum 48K | `.sna`, `.z80` snapshots, `.tap` tapes | **experimental** | [manual](src/ggswan/README.md#zxswan-the-zx-spectrum-48k-plugin-experimental) |

<p>
<img src="docs/images/gg-aladdin.png" alt="Game Gear: Aladdin" width="224">
<img src="docs/images/sms-alex.png" alt="Master System: Alex Kidd in Miracle World" width="224">
<img src="docs/images/sg-congo.png" alt="SG-1000: Congo Bongo" width="224">
<img src="docs/images/gb-sml2.png" alt="Game Boy: Super Mario Land 2" width="224">
<img src="docs/images/cv-burgertime.png" alt="ColecoVision: Burgertime" width="224">
<img src="docs/images/msx-salamander.png" alt="MSX: Salamander" width="224">
<img src="docs/images/sf-bomber.png" alt="SC-3000 with the SF-7000: Bomber" width="224">
<img src="docs/images/zx-bruce.png" alt="ZX Spectrum: Bruce Lee" width="224">
</p>

### What every plugin offers

- Battery saves (`.sav` next to the ROM).
- **Save states** (`.st0` next to the ROM): START + A held to save, START + B
  held to load. A state brought back keeps the code already translated.
  A state belongs to the plugin's build that made it: after an update the
  old `.st0` is passed over (the game's own `.sav` is not touched).
- **An on-screen menu** (START + Y3 (Y down)) with video, audio, state and
  option pages; the options are saved for the plugin or for one game. In it:
  - the screen's **refresh rate**, 75, 60 or 50 Hz, for the original screen
    and for IPS screens (gbswan and gbcswan also have **SCREEN: STOCK / IPS**,
    for the screen kits on which 60 and 50 Hz moved the picture down);
  - frame skip, and a stretch of the whole picture into the 144 lines where
    the system's picture is taller (for the SG-1000, ColecoVision, MSX,
    SC-3000 and Spectrum plugins it takes half the time it took: 4% of the
    console's, patches 513 and 514);
  - the profiler: frames a second, where the time goes, and **PROFILER
    SAVE**, which writes the numbers to a `.pf` file to send in a report
    (from patch 572 the Z80 plugins' file also names the instructions that
    are still interpreted);
  - OPTIONS > DYN LOAD (the Game Boy plugins; from patch 556 ggswan,
    smsswan, sgswan and cvswan too): the code listed in a game's `.dyn`
    file translated all AT START, or IN PLAY - a little at the start and
    the rest while the frames wait;
  - ABOUT, with the plugin's patch number and a way back to the menu even
    when a game runs slowly.
- START + Y1 (Y up) held: back to the menu.
- Y1-Y4 move the view where the system's picture is larger than the
  WonderSwan's 224x144 (Master System, SG-1000, ColecoVision, MSX, Spectrum).
- Pause and frame-by-frame stepping (Y2 (Y right) + Y4 (Y left), then Y3 (Y down)).
- An error at loading (a missing BIOS, a file too large) is shown on the
  screen, and A goes back to the menu.

The on-screen menu (START + Y3 (Y down)):

<p>
<img src="docs/images/plugin-menu.png" alt="The plugins' on-screen menu" width="224">
<img src="docs/images/plugin-video.png" alt="VIDEO: frame skip, refresh, stretch, profiler" width="224">
<img src="docs/images/plugin-audio.png" alt="AUDIO" width="224">
<img src="docs/images/plugin-states.png" alt="STATES" width="224">
<img src="docs/images/plugin-options.png" alt="OPTIONS" width="224">
<img src="docs/images/plugin-about.png" alt="ABOUT, with the way back to the menu" width="224">
</p>

The start screen: the plugin's patch number, the game, the card, the ROM's
banks and the start-up times in milliseconds (the card's mount, the ROM's
read, the rest):

<p>
<img src="docs/images/cv-list.png" alt="A folder of ColecoVision games" width="336">
<img src="docs/images/cv-start.png" alt="The plugin's start screen" width="336">
</p>

### Game Gear (ggswan) and Master System (smsswan)

The Game Gear's 160x144 picture fits the WonderSwan's screen whole, with its
4,096 colours brought to the WonderSwan Color's; the Master System's 256x192
is shown 224x144 at a time (Y1-Y4 move the view) or squeezed whole. Mappers
up to 1 MiB, the Codemasters one too, the SN76489 on the WonderSwan's sound
channels, and (held Y1 (Y up) at the start) background tiles in front of
the sprites, on the second screen layer.

<p>
<img src="docs/images/gg-start-aladdin.png" alt="The plugin's start screen" width="224">
<img src="docs/images/gg-aladdin.png" alt="Game Gear: Aladdin" width="224">
<img src="docs/images/gg-aladdin2.png" alt="Game Gear: Aladdin, a cut scene" width="224">
<img src="docs/images/gg-smgp2.png" alt="Game Gear: Ayrton Senna's Super Monaco GP II" width="224">
<img src="docs/images/gg-columns.png" alt="Game Gear: Columns" width="224">
</p>

<p>
<img src="docs/images/sms-alex-title.png" alt="Master System: Alex Kidd in Miracle World" width="224">
<img src="docs/images/sms-alex.png" alt="Master System: Alex Kidd in Miracle World in play" width="224">
<img src="docs/images/sms-coi-title.png" alt="Master System: Castle of Illusion" width="224">
<img src="docs/images/sms-coi.png" alt="Master System: Castle of Illusion in play" width="224">
<img src="docs/images/sms-coi-stretch.png" alt="Castle of Illusion, the whole picture squeezed in (STRETCH)" width="224">
</p>

### SG-1000 (sgswan)

Sega's first console: the TMS9918A video chip, the SN76489, cartridges of up
to 48 KiB. The 256x192 picture is shown 224x144 at a time (Y1-Y4 move the
view) or squeezed whole with VIDEO > STRETCH; four sprites to a line, as the
chip, are VIDEO > SPRITE LIMIT.

<p>
<img src="docs/images/sg-start-bankpanic.png" alt="The plugin's start screen" width="224">
<img src="docs/images/sg-bankpanic.png" alt="SG-1000: Bank Panic" width="224">
<img src="docs/images/sg-bankpanic-stretch.png" alt="Bank Panic, the whole picture squeezed in (STRETCH)" width="224">
<img src="docs/images/sg-congo-title.png" alt="SG-1000: Congo Bongo" width="224">
<img src="docs/images/sg-congo.png" alt="SG-1000: Congo Bongo in play" width="224">
</p>

### Game Boy (gbswan)

The Game Boy's 160x144 picture fits the WonderSwan's screen whole, with its
four shades (five palettes to choose from, VIDEO > PALETTE) and, in the side
borders, a bezel (`/NILESWAN/GBBEZEL.BIN`, in the extras) or black. Its CPU
has a recompiler of its own; cartridges with MBC1, MBC2, MBC3 (with its clock)
and MBC5, up to 4 MiB, and their battery saves.

<p>
<img src="docs/images/gb-list.png" alt="A folder of Game Boy games, with a thumbnail" width="224">
<img src="docs/images/gb-start-sml2.png" alt="The plugin's start screen" width="224">
<img src="docs/images/gb-sml.png" alt="Game Boy: Super Mario Land" width="224">
<img src="docs/images/gb-sml2.png" alt="Game Boy: Super Mario Land 2" width="224">
</p>

### Game Boy Color (gbcswan)

A plugin of its own, made from gbswan: the Color's palettes on the
WonderSwan Color's own - also when a game changes them in the middle of the
picture - both banks of the video memory, with the background drawn over
the sprites where a game asks for it (Wario Land 3's rocks), the eight banks
of work RAM, the double speed, the HBlank and general DMA. `.gbc` files, up
to 4 MiB. VIDEO > COLOR FIX shows the colors as the Color's screen did.

It is new, and its heaviest games are below full speed: compiled ahead of
time with patch 500, the console ran Donkey Kong Country's first level at 19
frames a second, Mario Tennis in a match at 17 and Shantae's intro at 11.
Their speed is what patches 501 to 515 worked on - the sprites' table, the
DMA's registers, code in the work RAM's banks, the maps written through
pointers, the Color's palettes, where the routines' jumps land. On the model
of the console those three scenes take 23%, 10% and 14% fewer cycles a frame
than they did with patch 506; they were not measured on the console
again until patch 586.

Patches 543 and 577 to 585 went on from there: four times the room for
translated code, no event at every line for an interrupt that a game asks
for and never takes, the copies a game writes out instruction by
instruction, the DMA's loops, the palette's data written through HL. By
the model Toki Tori takes 21% fewer cycles a frame than with patch 578,
Mario Tennis 16% fewer, and Crystalis in play 27% fewer than with patch
581 (below, "New since patch 516"). On the console the plugin of patch
586, with no frame skip, runs the three scenes at 25, 24 and 11 frames a
second, and Wario Land 3 at 21 ("Speed on the console", below).

Patches 598 to 605 are about the same games, each from a state and a
profile taken on the console: Shantae's wait and its sprites, Donkey Kong
Country's maps, what a DMA sends again unchanged, Crystalis's screen,
code kept in RAM (below, "New since patch 586"). On the console with
patch 601 Donkey Kong Country runs a level at 28 frames a second, Shantae
in play at 14 to 21, Crystalis at 33 standing and 24 to 27 walking.

Not done: a picture that sets the Color's palettes at every line - more
colors on the screen than the palettes hold, as Crystalis's title and the
pictures of its opening have (the title writes four of the eight palettes
at each of some 130 lines). More than 56 changes of a palette in a frame
are not followed (patch 506), so such a picture shows in vertical bands,
each with the colors of one line, and runs at 2 to 4 frames a second.

Both Game Boy plugins keep a `.dyn` file next to a game (below, "Translation
kept between sessions"); OPTIONS > DYN LOAD says when its blocks are
translated: IN PLAY, a few at the start and the rest while the frames wait,
or all AT START.

### MSX1 (msxswan)

- **C-BIOS** 0.33, the free MSX BIOS, is on the card (`cbios_main_msx1.rom`
  and `cbios_logo_msx1.rom` in `/NILESWAN`, put there by the build); your own
  32 KiB BIOS can be used instead, copied as `/NILESWAN/MSX.ROM`.
- Plain cartridges and the MegaROM mappers: Konami, Konami SCC (with the
  SCC's sound, on or off in the AUDIO page), ASCII8, ASCII16 and R-Type's.
- The TMS9918A video chip on the WonderSwan's tiles and sprites, the AY-3-8910
  on its sound channels, the joystick on the X pad: B is trigger 1 / SPACE,
  A trigger 2 / GRAPH, START is F1.
- **An MSX keyboard on the screen** (START + Y2 (Y right)), over the bottom
  of the picture: every key of the MSX, F1-F5, ESC, TAB, STOP, SELECT, INS,
  DEL, CAPS and GRAPH, with SHIFT and CTRL for the next key.

<p>
<img src="docs/images/msx-start-abbaye.png" alt="The plugin's start screen: C-BIOS and its logo from the card" width="224">
<img src="docs/images/msx-abbaye-title.png" alt="MSX: L'Abbaye des Morts" width="224">
<img src="docs/images/msx-abbaye.png" alt="MSX: L'Abbaye des Morts in play" width="224">
<img src="docs/images/msx-abbaye-stretch.png" alt="L'Abbaye des Morts, the whole picture squeezed in (STRETCH)" width="224">
<img src="docs/images/msx-salamander.png" alt="MSX: Salamander (Konami SCC)" width="224">
<img src="docs/images/msx-salamander-stretch.png" alt="Salamander, the whole picture squeezed in (STRETCH)" width="224">
<img src="docs/images/msx-arkanoid.png" alt="MSX: Arkanoid" width="224">
<img src="docs/images/msx-arkanoid-stretch.png" alt="Arkanoid, the whole picture squeezed in (STRETCH)" width="224">
<img src="docs/images/msx-keyboard.png" alt="MSX: the keyboard on the screen" width="224">
</p>

The MSX's picture is 256x192: the WonderSwan shows 224x144 of it, moved
with Y1-Y4, or all of it squeezed in with VIDEO > STRETCH (the status bars
of Salamander and Arkanoid come into view).

### ZX Spectrum 48K (zxswan, experimental)

The newest plugin. It runs `.sna` and `.z80` snapshots of the 48K and `.tap`
tapes, for which `LOAD ""` is typed and the ROM's loader is given the blocks
at once. It needs the Spectrum's 16 KiB ROM, your own, copied as
`/NILESWAN/SPEC48.ROM`.

- The joystick on the X pad and A, as Kempston, Sinclair, Cursor or QAOP (or
  none), chosen in OPTIONS or on the keyboard; B is SPACE.
- **A Spectrum keyboard on the screen** (START + Y2 (Y right)), with CAPS
  SHIFT, SYMBOL SHIFT and BREAK.
- Save states as the other plugins' (START + A, START + B, the menu's
  STATES), in a `.st0` next to the snapshot or tape.
- The beeper's sound, the screen's attributes and the "floating bus" some
  games read.
- The menu's status bar tells, for a `.sna`, `.z80` or `.tap`, which Spectrum
  it needs (48K or 128K) and whether a tape has a loader of its own.

<p>
<img src="docs/images/zx-menu-48k.png" alt="The menu's status bar on a 48K snapshot: 48K, its size" width="336">
<img src="docs/images/zx-menu-128k.png" alt="The menu's status bar on a 128K snapshot: 128K NOT YET" width="336">
</p>

Why experimental: the Spectrum draws everything through its CPU, and many
games run well below full speed. Not done yet: the 128K and its AY sound,
the border, `.tzx` tapes, tapes with a loader of their own.

<p>
<img src="docs/images/zx-start-arkanoid.png" alt="The plugin's start screen" width="224">
<img src="docs/images/zx-arkanoid-title.png" alt="ZX Spectrum: Arkanoid" width="224">
<img src="docs/images/zx-keyboard.png" alt="ZX Spectrum: the keyboard on the screen, with the joystick's place (KM: Kempston)" width="224">
<img src="docs/images/zx-options.png" alt="ZX Spectrum: the joystick chosen in OPTIONS" width="224">
<img src="docs/images/zx-bruce.png" alt="ZX Spectrum: Bruce Lee" width="224">
<img src="docs/images/zx-bruce-stretch.png" alt="Bruce Lee, the whole picture squeezed in (STRETCH)" width="224">
</p>

### ColecoVision (cvswan) and its BIOS written from scratch

The ColecoVision's games call the routines of its BIOS (OS 7) for nearly
everything: the video, the sound, the controllers, the timers, the moving
objects. Its 8 KiB are not free to give away. So cvswan comes with **a BIOS
of its own, written from scratch** (`src/ggswan/core/cv_bios.asm`), clean
room: from the public documentation of the OS 7 functions and from what they
are seen to do when a test program calls them, with none of the original's
code. Its title screen says CUSTOM BIOS, followed by the cartridge's own
lines.

- **Complete**: start-up, the VDP routines, the controllers, the timers,
  GAME_OPT, the sound engine with its songs and effects, and the objects
  (PUTOBJ with its semi-mobile, mobile, sprite and complex objects,
  reflections, rotation, enlargement).
- **Checked against the original**: 253 test programs call each function with
  the same inputs on both BIOSes, and the RAM, the video memory, the video
  registers and the sound writes must come out the same; 21 test songs give
  the same sound writes frame by frame. Games such as Zaxxon, Pitfall II,
  Star Trek and Boulder Dash leave the same screen after 900 frames.
- **Why we use it, and not only for the licence**: because its code is ours,
  the recompiler can replace its busiest routines with V30MZ code of its own
  that does the same work, with the same registers, flags and cycles:
  TEST_SIGNAL, TIME_MGR, READ_REGISTER, RAND_GEN and the sprite table's
  upload. Donkey Kong in play needs 7% less time a frame this way. With the
  original BIOS this cannot be done: its code must run as it is.

<p>
<img src="docs/images/cv-custom-bios.png" alt="The built-in BIOS's title screen: CUSTOM BIOS" width="224">
<img src="docs/images/cv-burgertime.png" alt="ColecoVision: Burgertime" width="224">
<img src="docs/images/cv-burgertime-stretch.png" alt="Burgertime, the whole picture squeezed in (STRETCH)" width="224">
<img src="docs/images/cv-bc.png" alt="ColecoVision: BC's Quest for Tires" width="224">
<img src="docs/images/cv-bc-stretch.png" alt="BC's Quest for Tires, the whole picture squeezed in (STRETCH)" width="224">
<img src="docs/images/cv-fps.png" alt="ColecoVision: Gyruss, with the frames a second shown" width="224">
</p>

The ColecoVision's picture is 192 lines high: the WonderSwan shows 144 of
them, moved with Y1-Y4, or all of them squeezed in with VIDEO > STRETCH (the
second picture of each pair above).

The original BIOS is still used when it is on the card, copied as
`/NILESWAN/COLECO.ROM` (8 KiB, not included). The keypad is on the screen:
START + Y2 (Y right) opens it, X1-X4 choose a key, A presses it, B closes it.
MegaCart cartridges work; the Super Game Module is not supported.

### SC-3000 with the SF-7000 disk unit (sfswan, alpha)

Still at an early, experimental stage: Disk BASIC and its programs run,
but slowly.

Sega's home computer with its disk unit: the plugin boots Disk BASIC and
reads `.sf` disk images, with the SC-3000's keyboard on the screen (START),
whose last row also types `FILES`, `LOAD "`, `RUN` and `BOOT` for you. It needs a disk with
Disk BASIC on it, copied as `/NILESWAN/SF7000.SF` (not included).

<p>
<img src="docs/images/sf-basic.png" alt="SC-3000: Disk BASIC ready" width="224">
<img src="docs/images/sf-keyboard.png" alt="SC-3000: the keyboard on the screen" width="224">
<img src="docs/images/sf-files.png" alt="SC-3000: FILES lists a disk" width="224">
<img src="docs/images/sf-game-menu.png" alt="SC-3000: a game from the disk" width="224">
<img src="docs/images/sf-bomber.png" alt="SC-3000: Bomber, from the disk" width="224">
</p>

### New since patch 516

What patches 517 to 585 changed, plugin by plugin. Each patch has its entry,
with what was measured, in the plugins'
[changelog](src/ggswan/README.md#changelog). The cycles are those of the
model of the console (below, "Measured, not guessed"), not frames a second
counted on the console: those are in "Speed on the console", below.

- **The Z80 plugins.** `.dyn` files made on a PC without playing, read
  from `/NILESWAN/DYN` (patch 554: the Game Gear, Master System, SG-1000,
  ColecoVision and MSX plugins), and for the first four OPTIONS > DYN
  LOAD, AT START or IN PLAY, as the Game Boy plugins have (patch 556). The
  end of a block builds only the flags that the code it goes on to reads
  (patch 524: 3 to 5% of a frame in five games, 1.5% in a sixth).
  PROFILER SAVE names the instructions that are still interpreted (patch
  572). Nine mends from an outside audit of the code (patch 560), and a
  block that could run on for 32,767 cycles with no line started (patch
  533).
- **Game Gear, Master System.** Ayrton Senna's Super Monaco GP II no longer
  crawls at its titles' picture of the helmet, which is two pictures shown
  in turn for more colours: 195,000 → 43,900 cycles a frame, and the
  colours are right (patches 549, 550). For games with an interrupt at
  every line of the picture (OutRun, Super Monaco GP II in a race) the
  line's routine is shorter and takes more of the lines without going back
  to C (patches 541, 558, 559), the WonderSwan's own work for the scroll
  splits is shorter (patch 551), and the Master System's squeezed picture
  is stepped by the HBlank timer (patch 552: OutRun squeezed, 11 to 12%
  fewer cycles a frame). Batman & Robin takes a quarter fewer cycles a
  frame (patch 528), and GG Aleste 3's sound no longer goes through the C
  helper (patch 530). A line interrupt turned on with the frame under way
  came lines late (patch 534).
- **SG-1000, ColecoVision.** The video chip's sprite bits are worked out
  only for a game that looks at them (patch 518: Donkey Kong and
  Burgertime 12 to 13% fewer cycles a frame, Star Force 32%). Three games'
  loops are done in one go: Pitfall II's bytes to the video chip (patch
  525, 12% fewer), Congo Bongo's delay (patch 526, 17%), Cabbage Patch
  Kids' text (patch 527, 15%). With STRETCH, Popeye has its last rows
  (patch 537).
- **MSX.** The sound chip written with `OUT (C),r` and `OUTI` without the
  C helper (patch 545: L'Abbaye des Morts 67,000 → 53,200, 41,700 → 26,300
  and 31,600 → 15,800 cycles a frame in three stretches). On the console
  an `OTIR` or a run of `OUTI` to the video chip counted its bytes wrong
  (patch 561).
- **ZX Spectrum.** Save states (patch 575). On the console the plugin ran
  on what the program before it had left in two of its tables: Sabre Wulf
  at 4 frames a second, Atic Atac at 2 (patch 570). Ultimate's games write
  over their own code as they draw, and those instructions are now
  translated, not interpreted (patches 565, 569, 571). A byte the picture
  already has leaves its cell alone (patch 548: Atic Atac 44% fewer cycles
  a frame, Jet Pac 45%), the beeper's samples go by runs (patch 547), and
  the floating bus is read by a routine (patch 576: Arkanoid 252,000 →
  161,600 cycles a frame). In the menu a Spectrum file is read for its
  status line only once the selection has stayed on it for half a second
  (patches 573, 574).
- **Game Boy, Game Boy Color.** A wait for a line or for STAT is passed at
  once when the loop runs from RAM too (patch 577: infinity.gb 513,400 →
  237,700 cycles a frame). A STAT interrupt whose routine does nothing at
  a line costs no blocks (gbswan, patch 540: G-ZERO). The `.dyn` no longer
  leaves blocks out (gbswan, patch 538) and a `JR` to the next instruction
  no longer ends a block (patch 539): Black Castle and Retroid paused to
  translate at the same places every time they were started. Metal Gear
  Solid's side panel no longer covers the borders and the menu (patch
  567). Four mends from the audit, a HALT that stuck among them (patch
  563), and a stack outside the RAM (patch 564).
- **Game Boy Color.** Room for 1.7 MiB of translated code where there were
  426 KiB (patch 543: Mario Tennis threw its translation away five times
  in a minute). No event at every line for a STAT interrupt that a game
  asks for and keeps masked (patch 582: Mario Tennis 12% fewer cycles a
  frame). Copies written out instruction by instruction, and the Color's
  DMA loops (patches 579, 580, 583, 584: Toki Tori 136,983 → 107,722
  cycles a frame, 21% fewer). Crystalis in play 106,861 → 78,327 (27%
  fewer, patches 582 and 583); the palette's data written through HL
  (patch 585: Crystalis' opening, 1,049,351 → 699,169).
- **The model of the console.** Its cycles were fitted to a bench of 182
  loops timed on the console (patches 520 to 523).
- **Menu.** A launch looks its file up by name once, not twice (patch
  568).

### New since patch 586

What patches 587 to 605 changed, as above: each has its entry in the
plugins' [changelog](src/ggswan/README.md#changelog), and the cycles are
the model's.

- **All the plugins.** FRAMESKIP AUTO has a new rule: a frame's picture is
  left out only when the one before it has not been shown yet, where
  FRAMESKIP OFF waits for the screen (patch 593: Burgertime on the
  ColecoVision 49.3 frames a second with OFF and 51.5 with AUTO, 37
  pictures of 238 left out and never two in a row). START + Y1 (Y up)
  goes back to the menu after a second of the console's time, not sixty
  of the game's frames (patch 596).
- **The Z80 plugins.** With the stack out of the work RAM the interpreter
  goes on from one instruction to the next (patch 589: L'Abbaye des Morts
  62,300 → 59,500 cycles a frame). The sprites' kinds are found without a
  search (cvswan, sgswan, msxswan, patch 592: Gyruss 57,200 → 55,900,
  Burgertime 64,900 → 62,300).
- **ColecoVision.** The loop of the BIOS's WRITER is done natively (patch
  597: Donkey Kong 74,969 → 70,093 cycles a frame, 41.0 → 43.8 frames a
  second at that place).
- **MSX.** A table in the cartridge read with `POP`s runs as translated
  code (patch 595: L'Abbaye des Morts 59,100 → 48,600).
- **ZX Spectrum.** Bruce Lee RX's wait for its frame ends the run and an
  `LDIR` into the picture is copied by a routine (patch 590: 105,700 →
  66,200 cycles a frame). A frame's interrupt is no longer lost after a
  block that went past the frame's end (patch 591: the game stood still
  for 52 frames of 418). The picture is taken as the beam comes to row
  20, not at the frame's end (patch 594: Arkanoid's bat flickered on the
  console).
- **Game Boy, Game Boy Color.** DIV written while a serial transfer runs
  no longer drops the transfer (patch 587: Shin Megami Tensei Devil
  Children stopped at a black screen after its title).
- **Game Boy Color.** Shantae: its wait for the vertical blank, which
  steps a random seed as it goes round, is passed at once (patch 598: the
  title 255,918 → 206,675 cycles a frame); a sprite's copy is found where
  it was, with no search (patch 599: 206,675 → 158,965); a DMA that sends
  the maps what they already have is passed over (patch 601: 155,230 →
  135,622, and Crystalis standing 90,071 → 78,154). Donkey Kong Country:
  the columns and rows of its maps, its stack and a fill (patch 600: a
  level 114,773 → 94,295, 26.8 → 32.6 frames a second by the model).
  Crystalis: the routine that copies its screen's rectangles (patch 604:
  walking into the town 103,784 → 92,763). Code a game keeps in RAM is
  left with less and its written-out copies are done at once (patch 605:
  Donkey Kong Country's game selection 525,285 → 465,757, Shantae's File
  Select 191,055 → 183,260). Two pictures mended: the sprites of
  Shantae's File Select, which patch 599 had spoiled (patch 602), and
  Donkey Kong Country's game selection, a map shown with both numberings
  of its tiles in one frame (patch 603).

## How the plugins are made fast

The WonderSwan's V30MZ runs at 3.072 MHz; a Z80 at 3.58 MHz, and the Game
Boy's CPU, would take far longer to interpret one instruction at a time. Each
plugin therefore translates the game's code into V30MZ code as it reaches it,
and runs the translation.

- **Dynamic recompiler.** Blocks of guest code are translated once, kept in a
  code cache in the cartridge's PSRAM and run from there. Z80 registers live in
  V30MZ registers; the flags are worked out only where something reads them
  (a liveness pass over each block finds which are still wanted).
- **Blocks linked to each other.** A jump to a block already translated is
  patched into a direct jump; a return or a `JP (HL)` goes through a 4-way
  inline cache that remembers where it went before. Rarely used paths are moved
  out of the way ("cold islands") so the usual path runs straight.
- **Translation kept between sessions.** The blocks a game needs are listed in
  a `.dyn` file next to the ROM (or in `/NILESWAN/DYN`) and translated at the
  start, so the game does not stutter the first time it reaches new code. For
  the Game Boy plugins a PC tool, GbDyn, makes these files without playing
  (below, "Tools"), and each release has them ready-made for the games of
  the No-Intro sets, in its `SwanShellDX-dyn` zip ([misc/dyn](misc/dyn/README.md)).
  For the Z80 plugins `src/ggswan/host/z80dyn.py` makes them on a PC with
  the plugin's own translator; they go in a folder for each plugin
  (`/NILESWAN/DYN/GG`, `SMS`, `SG`, `CV`, `MSX`). OPTIONS > DYN LOAD says
  when a file's blocks are translated: all AT START, or IN PLAY - the
  first ones at the start and the others one a frame, while the game has
  time to spare.
- **The hardware where the game waits on it.** Loops that wait for the video
  chip's status or a timer are recognised and their time passed at once, with
  the cycles counted exactly. Copies and fills of video memory are done in
  bulk. Memory-mapped bank switches, writes to the video ports and the sound
  chips are done in the translated code instead of through C.
- **The video chip on the WonderSwan's own hardware.** The TMS9918A, the Game
  Gear and Master System VDP and the Game Boy's PPU are mapped onto the
  WonderSwan's tiles, two screen layers and sprites; only the tiles that
  changed are converted.
- **Measured, not guessed.** Every change is measured on a model of the console
  that counts its real costs (fetch, wait states, jumps), and checked by
  running each game with the recompiler and with a plain interpreter side by
  side, comparing memory and screens. Proposals that measured slower, or no
  faster, were left out. The model's cycles were fitted to the console's
  own: a bench of 182 loops of instructions, timed there (patches 520 to
  523).
- **The V30MZ's small costs.** A jump to an odd address takes it a cycle
  more than one to an even address, and a conditional jump that does not
  reach is assembled, without a word, as two. The Color plugin's hand-written
  routines are laid out from where the jumps of real games were counted to
  land, and their busiest tests reach in one jump (patch 515: 1 to 2% of a
  frame); the other plugins' routines followed (patches 519 and 544).
- **Test modes** for finding a problem: the recompiler without links, without
  fast paths, or checking every block against the interpreter.

The two Game Boy plugins have their own recompiler for the Game Boy's CPU;
the other seven share the Z80 recompiler.

### Games compiled ahead of time (work in progress)

A dynamic recompiler translates while the game runs, on the console. For the
Game Boy and the Game Boy Color the same translator can also be run
beforehand, on a PC: **Gb2Wsc** (below, "Tools") finds a game's code - by
running it with its keys pressed, from a played `.dyn`, and by walking the
ROM - has the plugin's own build translate all of it, and writes a `.wsc`
file holding the game, the translation and the plugin. The file starts from
the menu like a WonderSwan game, with nothing left to translate for the code
that was found; code met later is still translated as it comes. A Color
image keeps its state (START + A / START + B) in `/NILESWAN/STATES`, in a
file that is that image's alone (another image of the same game passes it
over); `CARD` or `NOSD` in the left border at the start says whether the
card was found. A Game Boy image keeps its state in memory only, for now.

This is a work in progress:

- it is for the nileswan only (the image uses the cartridge's PSRAM and
  card). An image is 4 MiB with the game's ROM in it; a Color game's can be
  6 or 8 MiB, which have more room for the translation. The tool makes one
  of 6 MiB by itself when 4 MiB would leave out more than one in fifty of
  the blocks the game was seen to run (Mario Tennis: 1,589 of 6,701 left
  out of 4 MiB, 91 of 6), and a game of 4 MiB (Donkey Kong Country,
  Shantae) is always 6 or 8;
- an image holds the plugin it was made with: to get a newer plugin's fixes
  the image is made again, and a state made by the old image is passed over;
- images of Tetris DX, Super Mario Bros. Deluxe, The Legend of Zelda: Link's
  Awakening DX, Wario Land 3, R-Type DX, Donkey Kong Country, Mario Tennis,
  Shantae, Super Mario Land and Super Mario Land 2 have been made. On the
  console, up to patch 505: Wario Land 3 no longer stops at a black screen
  after the language is chosen, the images of 6 MiB start (Donkey Kong
  Country, Mario Tennis, Shantae: below full speed, see the Color plugin
  above), the card is found every time and the states' files have their
  dates. Before that Zelda DX played well, R-Type DX was very slow in play
  and Super Mario Land 2 slower than in the plugin. What was made from
  patch 506 on - Donkey Kong Country's title colors, the speed - is not yet
  checked on the console;
- an image has the settings it was made with (the tool sets them); it has no
  on-card settings file yet.

How it is made: [src/ggswan/GB-AOT.md](src/ggswan/GB-AOT.md).

### Speed on the console

Frames a second on a SwanCrystal with a nileswan, the screen at 75 Hz and
FRAMESKIP OFF in every plugin, from profiles taken in play with PROFILER
SAVE. The systems run at 60 frames a second (the Spectrum at 50).

"Patch 586" is every plugin as of patch 586, two to four profiles a game
(Wario Land 3: one). A profile is the frames of one second: 60 at most,
and 60 when the plugin sat idle for a third of the second or more - a game
that keeps up shows 53 to 63 in any one second; a second cut short by the
menu is brought to a whole one. A game's figure is their average. "Before"
is this table as it was: the plugins of patch 364 (Alex Kidd and Bank
Panic 372, the ColecoVision games 375), one to four profiles a game. The
Game Boy's two games had FRAMESKIP AUTO then, and the Color's four were
games compiled ahead of time with patch 500 (Wario Land 3: 493), not run
by the plugin: those six rows are not like for like.

| Plugin | Game | Before | Patch 586 |
|---|---|---|---|
| Game Gear | Columns | 57 | 60 |
| Game Gear | Aladdin | 34 | 46 |
| Game Gear | Ayrton Senna's Super Monaco GP II | 22 | 27 |
| Master System | Castle of Illusion | 55 | 56 |
| Master System | Alex Kidd in Miracle World | 60 | 60 |
| SG-1000 | Bank Panic | 60 | 60 |
| SG-1000 | Congo Bongo | 42 | 59 |
| ColecoVision | Burgertime | 43 | 48 |
| ColecoVision | BC's Quest for Tires | 58 | 60 |
| ColecoVision | Gyruss | 48 | 42 |
| ColecoVision | Donkey Kong | 37 | 43 |
| Game Boy | Super Mario Land | 56 | 60 |
| Game Boy | Super Mario Land 2 | 54 | 58 |
| Game Boy Color | Wario Land 3 | 16 to 33 | 21 |
| Game Boy Color | Donkey Kong Country, the first level | 19 | 25 |
| Game Boy Color | Mario Tennis, a match | 17 | 24 |
| Game Boy Color | Shantae, the intro | 11 | 11 |
| MSX | Arkanoid | 56 | 54 |
| MSX | Salamander | 28 | 35 |
| MSX | L'Abbaye des Morts | 26 | 34 |
| ZX Spectrum | Bruce Lee (now: Bruce Lee RX) | 23 (of 50) | 29 (of 50) |
| ZX Spectrum | Arkanoid | 21 (of 50) | 22 (of 50) |

The moments profiled are not the same in the two columns, and a game's
speed changes with what is on the screen: Gyruss, lower here, gave 36 to
46 frames a second in the profiles of patches 518 to 541, and one of MSX
Arkanoid's two seconds was translating new code (52 and 56).

The Color's games were profiled again while patches 598 to 604 were made,
a second or two each and not at the table's scenes. With patch 601: Donkey
Kong Country in a level 28 frames a second, Shantae in play 21, 14 and
15, Crystalis 33 standing and 24 and 27 walking, Mario Tennis 23 and 26
(15 while it translated). With patch 603: Shantae on its first dock 12,
Donkey Kong Country's game selection 5 and 7. With patch 604: Pokémon
Crystal 19, Pokémon Pinball 30 and 34, Toki Tori 24, Mario Tennis 17.

Games run at their own speed when the WonderSwan keeps up, and slower
(never faster) when it does not: a game at 30 frames a second plays at half
speed, its music too.

## Back to the menu from WonderSwan games (START + Y1)

With *Settings > System > Advanced > START+Y1 back to menu* on, holding
START + Y1 (Y up) in a WonderSwan or WonderSwan Color game resets to the menu,
keeping the game's save. The game's key-reading routine is patched in memory
when the game is launched, the ROM on the card is never changed:
- by a patch file for that game from `/NILESWAN/PATCHES` (`.Y1P`), when
  there is one;
- otherwise by searching the ROM for the usual forms of that routine.

The patch files are made with [SwanShell_RebootPatcher](https://github.com/mariovirgili/SwanShell_RebootPatcher),
which also ships the database of patches for the games that need one of their
own.

## Menu

- **Game pictures:** screenshots and a thumbnail for each game, in
  `/NILESWAN/IMAGES/<ROM name>/` (`1.bmp`, `2.bmp`, ... and `thumb.bmp`). There
  is a viewer, a preview and an indicator in the list. Make them with
  [SwanShell_ImageBuilder](https://github.com/mariovirgili/SwanShell_ImageBuilder).
- **IPS and BPS patches** applied on the fly at launch.
- **Icon sets** chosen from the card (*Theme > Icons*, `/NILESWAN/ICONS/*.ICN`).
  Make and edit them with [SwanShell_IconEditor](https://github.com/mariovirgili/SwanShell_IconEditor).
- **Wallpapers** chosen from the card (`/NILESWAN/WALLPAPERS`, 224x144 BMP).
- **Menu music** with volume and on/off. A track of the VGM player can be
  used as menu music, or `/NILESWAN/MENU.VGM`. The VGM player gained `.vgz`,
  PCM, auto-advance, shuffle, position and time.
- **Finding games:**
  - favorites and recent games;
  - pinned files, kept at the top of their folder with a star (*File... > Pin to top*); optionally the favorites too (*Settings > Interface > Theme > Favorites on top*);
  - a most played list (launch count and last date);
  - categories: START + Y1 (Y up) in the file list shows only the games of one category (Action, Platform, Shooter, RPG, Puzzle, Sports...), the same keys again pick another or all; it holds in that folder and the folders inside it, and going up out of it shows everything again; the categories come from `/NILESWAN/GENRES.DB`, made from libretro-database's genre data (CC BY-SA 4.0, [misc/genres](misc/genres/README.md));
  - letter jump;
  - extensions shown;
  - a ROM index for faster listing of large folders.
- **Back where you left off:**
  - *Last directory* puts the cursor on the last game opened;
  - hold Y1 (Y up) at start-up to launch the last recent game.
- **Long names** scroll pixel by pixel, at a speed you set.
- **ROM info** in the status bar and in a page: header details, publisher and
  checksum check for WonderSwan games, the Spectrum model for Spectrum files.
- **Save backups** in `/NILESWAN/SAVES`, made at launch (as many as you
  choose), with restore and erase; the save to use can be chosen at launch.
- **Help:** a page after *Settings* in the START menu, with the keys of the
  plugin of the selected file.
- **Other options:** hide the `NILESWAN` folder, hide save files, and a
  low-battery warning at start-up.
- **Help for every setting:** Y1 (Y up) on a setting explains it.
- **Hardware diagnostics** (*Settings > System > Advanced*): a test of every
  key, and the cartridge's accelerometer's values live.

<p>
<img src="docs/images/menu-splash.png" alt="The start-up screen" width="336">
<img src="docs/images/menu-list.png" alt="The file list" width="336">
</p>

Game pictures: the thumbnail in the list (here in *Most played*, with the
launch count and the last date), and the viewer (Y3 (Y down), or *Images*
in the START menu):

<p>
<img src="docs/images/menu-thumbnail.png" alt="Thumbnail of the selected game" width="336">
<img src="docs/images/menu-viewer.png" alt="The picture viewer" width="336">
</p>

The START menu, the file's own menu and the tools:

<p>
<img src="docs/images/menu-start.png" alt="The START menu" width="336">
<img src="docs/images/menu-file.png" alt="The File... menu" width="336">
<img src="docs/images/menu-tools.png" alt="The Tools menu" width="336">
<img src="docs/images/menu-help.png" alt="Help for the Game Boy plugin" width="336">
</p>

The VGM player: a folder of tracks; Start chooses next, shuffle or repeat,
or makes the track the menu music:

<p>
<img src="docs/images/menu-vgm-list.png" alt="A folder of VGM tracks" width="336">
<img src="docs/images/menu-vgm-mode.png" alt="The VGM player's Start menu" width="336">
</p>

Theme: wallpapers and icon sets from the card, with a preview:

<p>
<img src="docs/images/menu-theme.png" alt="Theme settings" width="336">
<img src="docs/images/menu-wallpaper.png" alt="Choosing a wallpaper" width="336">
<img src="docs/images/menu-wallpaper-full.png" alt="A wallpaper's preview" width="336">
<img src="docs/images/menu-icons.png" alt="Choosing an icon set" width="336">
</p>

Settings: the file browser, the saves, the advanced page with START + Y1 back
to the menu, the hardware diagnostics, and the help of a setting:

<p>
<img src="docs/images/menu-settings.png" alt="Settings" width="336">
<img src="docs/images/menu-browser.png" alt="File browser settings" width="336">
<img src="docs/images/menu-browser2.png" alt="File browser settings, page 2" width="336">
<img src="docs/images/menu-system.png" alt="System settings" width="336">
<img src="docs/images/menu-advanced.png" alt="Advanced settings" width="336">
<img src="docs/images/menu-diagnostics.png" alt="Hardware diagnostics" width="336">
<img src="docs/images/menu-option-help.png" alt="The help of a setting" width="336">
</p>

## Tools

Windows tools make the files that SwanShellDX reads from the card. The first
three have repositories of their own; GbDyn and Gb2Wsc are in this one, under
`tools/`, and in each release's `SwanShellDX-tools` zip.

### SwanShell_ImageBuilder

[SwanShell_ImageBuilder](https://github.com/mariovirgili/SwanShell_ImageBuilder)
takes the game names from your ROM folders and the pictures from your image
folders (or from the internet), converts them to the format the menu reads
(224x144 pictures and 112x72 thumbnails, 16 colours) and writes them to
`/NILESWAN/IMAGES`.

<p>
<img src="docs/images/tool-imagebuilder.jpg" alt="SwanShell_ImageBuilder" width="640">
</p>

### SwanShell_RebootPatcher

[SwanShell_RebootPatcher](https://github.com/mariovirgili/SwanShell_RebootPatcher)
makes the START + Y1 patch files (`.Y1P`) for `/NILESWAN/PATCHES`, checking each
one in an emulated test. A list of ROMs, from files or folders, is patched in
one go.

<p>
<img src="docs/images/tool-patcher.png" alt="SwanShell_RebootPatcher" width="640">
</p>

### SwanShell_IconEditor

[SwanShell_IconEditor](https://github.com/mariovirgili/SwanShell_IconEditor)
draws and edits icon sets (`.ICN`) for *Theme > Icons*, with a preview as on the
console in color and mono, 16x16 and 8x8.

<p>
<img src="docs/images/tool-iconeditor.png" alt="SwanShell_IconEditor" width="640">
</p>

### GbDyn

[tools/gbdyn](tools/gbdyn/README.md) makes the Game Boy plugins' `.dyn` files
without playing: it runs each `.gb` / `.gbc` game for some thousands of frames
with its keys pressed and writes down the blocks the plugin would translate.
A folder of games at a time; the files go next to the games or in
`/NILESWAN/DYN`. Built with the C# compiler that Windows has (`build.cmd`).

### Gb2Wsc (work in progress)

[tools/gb2wsc](tools/gb2wsc/README.md) compiles Game Boy and Game Boy Color
games ahead of time into `.wsc` files (above, "Games compiled ahead of
time"). It needs the plugin's build it is to put in the images, both files of
one build: `gbswan.elf` with `PLUG_GB.BIN`, or `gbcswan.elf` with
`PLUG_GBC.BIN` (in the tools zip, or `build/` and `dist/NILESWAN/` after
`make`). A window with the games' folder, a filter over the list, the
plugin's settings for the images, several games at once; or a command line.
Built with `build.bat`; `unicorn.dll` (Unicorn Engine, GPL-2.0) is beside it.

New since release v1.5-p486 (the tool is 1.p502; its number is in the
window's title): a Color game of 4 MiB can be compiled; an image is planned
by the blocks the game was seen to run, not by all that a walk of the ROM
finds; a Color game's image can be 6 or 8 MiB, and with **image** on auto
the tool chooses; games built side by side no longer disturb each other; a
state's file belongs to the image that made it. An image is still the work
of the plugin's build given to the tool: after a plugin's update, make the
images again with that update's `.elf` and `.BIN`.

## Installation

1. Get the files: take them from a
   [release](https://github.com/mariovirgili/swanshellDX/releases), or build
   them (below).
2. Copy the contents of `dist/` to the root of the nileswan's microSD card
   (FAT32). This gives the menu, the BIOS files, the fonts, the plugins and
   C-BIOS in `/NILESWAN`.
3. Optional, in `/NILESWAN`:
   - `COLECO.ROM` (the ColecoVision BIOS, 8 KiB): without it, the built-in one;
   - `MSX.ROM` (an MSX1 BIOS, 32 KiB): without it, C-BIOS;
   - `SPEC48.ROM` (the Spectrum 48K ROM, 16 KiB): needed by zxswan;
   - `SF7000.SF` (a Disk BASIC disk): needed by sfswan;
   - patch files in `PATCHES`, from
     [SwanShell_RebootPatcher](https://github.com/mariovirgili/SwanShell_RebootPatcher);
   - pictures in `IMAGES`, icon sets in `ICONS`, wallpapers in `WALLPAPERS`.
4. Put your ROMs anywhere on the card.

## Building

Requirements, as for swanshell:

- [Wonderful Toolchain](https://wonderful.asie.pl/wiki/doku.php?id=getting_started)
  - `wf-pacman -S target-wswan wf-superfamiconv wf-zx0-salvador`
- Python >= 3.11 + uv

Then:

    git submodule update --init --recursive
    make          # the menu and the nine plugins
    make dist     # also the BIOS files, C-BIOS, fonts and licences, in dist/

`make plugin-ggswan` builds only the plugins. The plugins and how they are
made are described in [src/ggswan/README.md](src/ggswan/README.md) and the
documents next to it.

## Credits

- **swanshell**: Adrian "asie" Siekierka and the swanshell contributors.
  SwanShellDX is built on swanshell, and its translations come from
  swanshell's [Weblate](https://weblate.asie.pl/projects/49bitcat/swanshell/).
- **nileswan**: the cartridge, its firmware, libnile and nileswan-medem, by
  [49bitcat](https://49bitcat.com/). The reset
  code that the START+Y1 patches put in games follows libnile's
  `nile_soft_reset`.
- **AthenaOS** (the BIOS files) and **uxnws** (`PLUG_UXN.BIN`): asie.
- **Wonderful Toolchain**: asie.
- **C-BIOS** (the MSX BIOS on the card): the C-BIOS team, under its own
  licence (in `/NILESWAN/license` in a build, and `src/ggswan/cbios`).
- **Game Boy MBC3 clock**: the registers' behaviour follows
  [Peanut-GB](https://github.com/deltabeard/Peanut-GB) by Mahyar Koshkouei
  (MIT licence).
- **Plugins' PSG sound**: follows the SN76489 driver of swanshell's VGM player
  (asie, zlib licence).
- **Fonts**: Misaki, Boutique bitmap, M+, Baekmuk and Ark Pixel, under their
  own licences (in `fonts/` and `vendor/`; in a build, in `/NILESWAN/license`).
- **SwanShellDX**, the plugins, the ColecoVision BIOS and the tools above:
  Gio-74, made with Claude (Anthropic). Some optimisation proposals came from
  Gemini and ChatGPT and were verified and measured before going in.

## License

- `docs/`: CC BY-SA 4.0. The screenshots in `docs/images` show games and
  pictures that belong to their owners; they are there only to show
  SwanShellDX at work.
- `src/`: GPLv3
- Fonts, C-BIOS and vendored components: their own licences (see `fonts/`,
  `vendor/`, `src/ggswan/cbios` and `docs/license`).
