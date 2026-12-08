# gbcswan: review of the memory plan (Fable, 2026-12-08)

Read-only review of `GBCSWAN-MEMORY-PLAN.md` on gbswan patch 393
(`/tmp/pic` 8080556). Nothing of gbswan was changed; the one experiment
(section 2, question C) was built in a scratch copy. Labels as the guide
asks: **VERIFIED** (from the compiled ELF, the sources, libws's headers or
a measurement made here), **CANDIDATE** (a design to be tried), **NOT
FAITHFUL**, **BLOCKING**.

## 0. Summary

1. The plan's hardware limits are right (VERIFIED against libws). The map
   itself does not hold as drawn: **six things are missing or cannot be
   where the plan puts them** (section 1): `raw` cannot be in PSRAM, the
   patterns kept a frame cannot either, the line interrupt cannot read the
   lists through a ROM window cheaply, libnile's disk buffer is linked at
   4000h (tile 0), the 2 KiB scratch area has no place, and the
   OAM/I/O/HRAM page at 3E00h breaks the recompiler's one-displacement rule.
2. Question A: **four WS maps in the internal RAM** (screen 1 + screen 2
   for each Game Boy map), the tile numbering (LCDC bit 4) kept per map,
   and **no copy of the maps "as written"**: a WS entry pair holds every
   bit of the Game Boy's two bytes. That pays for the two extra maps.
   The bank-1 sprite copies stay at tiles 385-511.
3. The work RAM's bank switch as planned (4 KiB out, 4 KiB in) costs
   about **20,500 V30MZ cycles a switch** (5 cycles a word in the
   simulator's count; an estimate): 40% of a frame. This must be decided with a measurement of how
   often Color games write SVBK, before Gate E.
4. Double speed: the emulator's time follows the instructions the game
   really runs, not its clock. A game that switches to 8 MHz and still
   waits in HALT most of the frame costs what it costs today; one that
   needs the speed cannot reach full speed (estimate: 30-58% of real
   time). The plan must change in one place now: **the unit of time** of
   the scheduler, so that double speed is not a rewrite later.
5. A proposed order of small patches is in section 4; the first ones are
   testable against gbswan itself (same games, same memory hashes).

## 1. Errors and gaps in the map

### 1.1 What is right (VERIFIED, libws `ws/ports.h`, `ws/display.h`, `ws/system.h`)

| claim in the plan | check |
|---|---|
| 4 bpp tiles at 4000h + 32 n, n 0-1023; sprites name 0-511 only | `WS_TILE_4BPP_MEM(i) = 0x4000 + (i << 5)`; screen entry: tile 9 bits + bank bit 13; sprite entry: tile 9 bits, no bank bit |
| screens' maps 2 KiB aligned, below 8000h | port 07h: a nibble each, address >> 11 (0000h-7800h) |
| sprite table 512 aligned, below 8000h | port 04h: address >> 9, 6 bits in color mode |
| waves 64 aligned, below 4000h | port 8Fh: address >> 6, 8 bits |
| palettes FE00h-FFFFh, 16 of 16 words | `WS_DISPLAY_COLOR_MEM(i) = 0xFE00 + (i << 5)` |
| screens use palettes 0-15, sprites 8-15 | screen palette mask `0xF << 9`, sprite `0x7 << 9` |
| planar 4 bpp, mode C0h | `WS_MODE_COLOR_4BPP = 0xC0` (E0h is the packed form: not to be used) |

Not checked on a console (none here): color 0 clear in every palette in
the 4 bpp modes, sprites all over screen 1. They are what gbswan's video
already relies on in 2 bpp for palettes 4-7 and 12-15; CANDIDATE until
Gate C's prototype shows them.

### 1.2 BLOCKING: `raw` cannot go to PSRAM

The plan's bank 41h holds "`raw`, `list_a`, `list_b`". `raw` (146 entries
of 8 bytes, 1,168 bytes) is written **in line by the recompiled code**:
`s_vreg` (gb_drc_asm.s) does `add bx, 0xA000 - 8 / mov [bx], ...` with
DS = 0 at every write to SCX, SCY, WY, WX, BGP that changes something
(VERIFIED, sources). A write to PSRAM is a bank switch of the RAM window
around it. `raw` stays in the internal RAM: 1,168 bytes the map does not
have. (The Color's `raw_t` has the same 8 bytes: LCDC, SCX, SCY, WY, WX
and the line; BGP's place can hold a "palettes changed" mark.)

### 1.3 BLOCKING: the patterns kept for the next frame (`TQ_*`) cannot go to PSRAM as they are

Bank 42h in the plan. They are written in line too (`wrt_tq`,
`gbv_tq_new`: `rep movsw` into `TQ_DAT` with ES = SS). In gbswan they take
2,496 bytes of internal RAM; for two banks and 32-byte tiles the same
design is about 4.9 KiB (index 2 x 768, 3 sets of 32 tiles of 16 bytes -
only P0/P1 need keeping - and their addresses). There is no such room.
Recommendation: **the first phases have no TQ at all** (the artifact it
cures - a figure's next pose seen a frame early - is NOT FAITHFUL, counted
and documented); it is designed again once the video stands, and section
2.B leaves 2 KiB for it.

### 1.4 The lists and the line interrupt: not "through a ROM window"

The plan: "the line interrupt reads them through a ROM window
(`gbd_lin_open`)". Both ROM windows are the Game Boy's two ROM areas while
the game runs (`drc_segtab`, segments 2000h and 3000h, used by every read
of the ROM in translated code and moved by `s_far`): an interrupt would
have to read the bank port, set it, and set it back at every line (three
port accesses with the cartridge's wait, about 35 cycles a line on top of
the 16 bytes it reads; some 6,000 cycles a Game Boy frame for a game with
a change at every line).
**CANDIDATE instead**: one bank of the *linear area* (segments 4000h-F000h
= banks 74h-7Fh, read with a segment override and nothing else) for the
two lists. The linear area is full today (table, 8 banks of code, 2 of
state, the plugin), but the plan already moves the state's new parts to
banks 43h-44h: move the whole state there (it is read and written by
`gbd_lin_open` / `gbd_lin_put` a few times an hour) and segment D000h
(bank 7Dh) is free for the lists. `make_list` runs between frames, in C,
with the game stopped: it can set the RAM window to that bank once, write
its entries through a far pointer, and call `gbf_plat_ram()` at the end -
no staging copy in the internal RAM.

### 1.5 BLOCKING: libnile's disk buffer is linked at 4000h

VERIFIED in `build/gbswan.elf`: section
`.iramC.nilefs_gdma_scratch_buffer`, address 04000h, 512 bytes. Gio's
libnile reads a card sector by general DMA into this buffer
(`storage/nile_disk_read_inner.s`), and the linker puts the section at the
start of the color-only internal RAM. In gbswan that is screen 1's first
rows (written again after a save); in the Color plugin 4000h-41FFh are
**the patterns of tiles 0-15 of video bank 0**: every state kept, every
`.dyn` or settings file written during a game would overwrite 16 tiles.
The symbol is weak: the Color plugin must give its own (an absolute symbol
in an assembly file, pointing into the scratch area of 1.6), and an
assert on its address belongs in the Makefile's checks.

### 1.6 The 2 KiB scratch area has no place (question B)

`COLD_SCR` (while translating), `ST_BUF` (a state's file), `MENU_KEEP`
(1,152 bytes, the menu open) share 9000h-97FFh in gbswan (VERIFIED,
sources): one area, three users that never overlap. The plan lists them as
if they could "move to PSRAM or share with `DRC_EBUF`":

- `ST_BUF`, `MENU_KEEP` and the disk buffer of 1.5 can lie over
  `DRC_EBUF`: nothing is being translated while the menu is open or a file
  is written (CANDIDATE; `ST_BUF` E000h-E7FFh, the disk buffer E800h-E9FFh:
  both are used during a state's file).
- `COLD_SCR` is used *with* `DRC_EBUF`. Either 2 KiB of its own, or the
  slow pieces are put together from `DRC_EBUF`'s top downward (a block's
  code and its slow pieces end up in the same block, so together they are
  never more than the buffer) with a check in `cold_begin` (CANDIDATE: a
  change in the translator, to be done in the Color copy only and measured:
  `drc_cold_fails`). The safe first step is 2 KiB of its own (section 2.B
  has it).

### 1.7 The OAM / I/O / HRAM page breaks the one-displacement rule

gbswan has **one rule** for every Game Boy address from 8000h up: the
internal RAM 6000h lower. 151 lines of the plugin lean on it (VERIFIED,
`grep`: gb_drc.c 59, gb_drc_asm.s 53, gb_asm.s 25, gbf_hw.c 5, gb.h 5,
others 4): `[bx - 6000h]` for the work RAM *and* the high RAM in the same
instruction (`slow_starts`: "the high RAM back to the fast case: its place
is by the same rule"), `[bp - 6002h]` for a PUSH wherever the stack is,
`0x9Fnn` for a register.

In the plan the work RAM is at C000h (displacement 0) and FE00h-FFFFh at
3E00h (displacement +4000h, since the WS's palettes are at FE00h). So an
access through HL that turns out to be in the high RAM needs **another
instruction**, not a jump back into the same one; the same for PUSH, POP,
CALL, RET with SP in the high RAM, `s_exit_irq`, `s_lookup_ram`,
`copy_do`, `FILL_LOOP`. It can be done, but it is not "as gbswan's 9E00h
block", and it is the part of the recompiler where a mistake is a wrong
byte in a game three hours later.

CANDIDATE that keeps the rule: **one displacement of +1000h** for the
fixed work RAM and the high page - the only one that fits: the Game Boy's
C000h-CFFFh at D000h-DFFFh, FE00h-FFFFh at 0E00h-0FFFh (the addition wraps
at 64 KiB, as `- 6000h` does today). Then every `0x6000` of the Color copy
becomes one named constant and the port is mechanical. The cost against
the plan's "no displacement": 2 bytes and about 1 cycle at each access of
the work RAM (the simulator's count: an instruction of 4 bytes is 2 cycles
of fetching against 1) - what gbswan pays today. The price in the map:
the C side must end by 0DFFh (3,520 bytes; it is 3,589 today, of which 554
are the strings of `.rodata.str1.1` that can be far), and `WAVES` moves
(any 64-byte place below 4000h). "No displacement" can be tried later as
an optimization of its own, with its two code paths, when there is a
Color plugin to measure it on.

### 1.8 Smaller points

- **0040h-0FBFh, 3,968 bytes**: VERIFIED today's use at 393:
  `__wf_heap_start` = 0E45h, 3,589 bytes (379 left; the plan's 3,547 was
  391). The largest: `fs` 566 (FatFs's volume), `.rodata.str1.1` 554
  (strings), `op_inf` 512 (the instruction table, read by `gbd_scan_fast`
  with DS: must stay near), `rom_path` 260, `i_dir` 240, `cold` 224. The
  strings to a far section give 554 bytes back; the Color's registers and
  the 128 bytes of palettes as written (BCPD/OCPD are read back in 15
  bits, the WS keeps 12) take some 250.
- **7000h-701Fh "solid tile"** and choice A.1 ("two more maps at
  7000h-7FFFh"): a map at 7000h would lie over that tile. Not needed (2.A).
- **The sprites' order (CB00h, 122 bytes of keys)**: a Color game in
  Color mode draws its sprites in the OAM's order, not by X: no sorting,
  no keys. `SPR_TALL` (176 bytes) stays: LCDC bit 2 can change in a frame.
- **DRC_RC0 at 256 places** needs the two masks in `s_lookup`
  (gb_drc_asm.s lines 183, 244), the one in `gbd_run_frame` and the two
  `memset` (gb_drc.c line 123: `0x2000` from `DRC_RC0` - wrong the moment
  the two tables are not next to each other; gb_main.c line 62). VERIFIED
  list, from the experiment of 2.C.
- **A state**: with tiles 4 bpp and four maps the internal RAM's copy is
  still 64 KiB; plus 28 KiB of work RAM banks and the cartridge's RAM
  (Color games have up to 32 KiB; 128 KiB with MBC5 is refused today).
  Three banks, not two.

## 2. The open questions

### A. The maps a frame needs - RECOMMENDATION (CANDIDATE)

**Four WS maps, always in the internal RAM, below 8000h: for each of the
Game Boy's two maps a screen 2 map and a screen 1 map. Nothing is copied
at a line: the line interrupt sets the two screens' bases (port 07h, one
byte) and scrolls, as gbswan does.**

1. *One numbering a map, not two.* gbswan keeps each map in both
   numberings of LCDC bit 4 because a DMG game flips the bit in a frame
   (status bar with other patterns). Keep instead, for each Game Boy map,
   the numbering it was last shown with. A map shown with the other
   numbering is rewritten (only the entries of tiles 0-127 change: bit 8;
   1,024 entries, some 6,000 to 8,000 cycles, once at a change of scene).
   The usual split - game on one map with one numbering, bar or window on
   the other map with the other - costs nothing. The same map with both
   numberings in one frame: NOT FAITHFUL, counted (`map_renumber`).
2. *No copy of the maps as written.* A screen 2 entry has the tile's low 8
   bits (the Game Boy's byte: 256 + n for n < 128 has the same low byte),
   bit 8 by the numbering, the palette (bits 9-11; bit 12 is 0: palettes
   0-7), the video bank (bit 13), the two flips (bits 14, 15). The screen
   1 entry is the solid tile with the same palette; its flip bits mean
   nothing to the picture (the tile is solid) and can hold the attribute's
   bit 7, priority. So the Game Boy's two bytes are both in the pair of
   entries: a read of the map memory by the CPU (rare, already through
   `s_rd`) is put together from them, and a write of either byte changes
   one or two words, as gbswan's two maps today. This frees the plan's
   B000h-BFFFh (4 KiB).
3. *The bank-1 sprite copies*: tiles 385-511 (127 places) as the guide
   has them, shared with the masks of the priority bit. A sprite on video
   bank 1 gets a copy of its 16 words (P0/P1) in a free place, by tile and
   bank, redone when the pattern is written (a mark by tile set in the
   pattern write path: 48 bytes of bits for one bank). Full: the sprite is
   not shown, counted (`obj_cache_full`).
4. *Cost a frame*: none for the maps beyond gbswan's (two words a write);
   the solid layer's scroll is two more port writes at each entry of the
   list in the interrupt.

The map that follows (CANDIDATE; with the +1000h rule of 1.7; the work
RAM's bank in view is question G below):

| internal RAM | bytes | what |
|---|---:|---|
| 0040h-0DFFh | 3,520 | C data and bss |
| 0E00h-0FFFh | 512 | the Game Boy's OAM, I/O, HRAM (FE00h-FFFFh + 1000h) |
| 1000h-17FFh | 2,048 | map 9800h, screen 1 (solid tile, palette, priority) |
| 1800h-1FFFh | 2,048 | map 9800h, screen 2 |
| 2000h-27FFh | 2,048 | map 9C00h, screen 1 |
| 2800h-2FFFh | 2,048 | map 9C00h, screen 2 |
| 3000h-37FFh | 2,048 | `DRC_RC0`, 256 places (question C) |
| 3800h-39FFh | 512 | sprite table |
| 3A00h-3DFFh | 1,024 | `DRC_HAS` |
| 3E00h-3FBFh | 448 | `OAM_KEPT` (160), `SPR_TALL` (176), 112 free |
| 3FC0h-3FFFh | 64 | `WAVES` |
| 4000h-6FFFh | 12,288 | tiles 0-383: video bank 0 |
| 7000h-7FFFh | 4,096 | tile 384 solid; 385-511 sprite copies and masks |
| 8000h-AFFFh | 12,288 | tiles 512-895: video bank 1 |
| B000h-BFFFh | 4,096 | `DRC_RCX`, 512 places (tiles 896-1023 are never named) |
| C000h-CFFFh | 4,096 | `DRC_EBUF`; over it, when nothing is translated: `ST_BUF`, `MENU_KEEP`, the disk buffer; `COLD_SCR` from its top down (1.6) |
| D000h-DFFFh | 4,096 | work RAM bank 0 (C000h-CFFFh + 1000h) |
| E000h-EFFFh | 4,096 | work RAM, the bank in view (D000h-DFFFh + 1000h): question G |
| F000h-F7FFh | 2,048 | the stack |
| F800h-FDFFh | 1,536 | `raw` (1,168), `OAM_KEPT` (160), `SPR_TALL` (176); 32 free |
| FE00h-FFFFh | 512 | the WS's palettes |

The budget, outside the tiles, the four maps, the sprite table and the two
halves of the work RAM: 14.9 KiB of internal RAM for the stack (2), the
block being made (4), the two caches (2 + 4), `DRC_HAS` (1), `raw` and the
sprites' two tables (1.5): 14.5 KiB. **It closes with 448 bytes to spare
and three conditions**: `DRC_RC0` at 256 places (C), `COLD_SCR` inside
`DRC_EBUF` (1.6), and no TQ. Each condition has a way out, and each way
out costs the next thing:

- `COLD_SCR` with 2 KiB of its own: `DRC_RCX` to 256 places (2 KiB at
  B800h, `COLD_SCR` at B000h). Measured in section 5.
- TQ (2 KiB at least): the same 2 KiB, or the work RAM's bank in view out
  of the internal RAM (G), which frees 4 KiB at once.

### B. What gbswan keeps in the internal RAM that the plan does not list

| structure | bytes | in the Color plugin |
|---|---:|---|
| the sprites' order and keys | 122 | not needed (OAM order) |
| `SPR_TALL` | 176 | internal RAM (above) |
| `OAM_KEPT` | 160 | internal RAM (above) |
| `raw` | 1,168 | internal RAM: written in line (1.2) |
| `COLD_SCR` | 2,048 | internal RAM, or `DRC_EBUF`'s top (1.6) |
| `ST_BUF`, `MENU_KEEP` | 2,048 / 1,152 | over `DRC_EBUF` (1.6) |
| libnile's disk buffer | 512 | over `DRC_EBUF` (1.5) - today at 4000h |
| `TQ_*` | 2,496 (4.9 KiB as is for the Color) | none at first (1.3) |
| the font and the text screen before the game | 1,536 + 2,048 | before the game only: over the tiles |
| `list_a`, `list_b` | 9,408 | a linear PSRAM bank (1.4) |

### C. `DRC_RC0` at 256 places (Gate B) - MEASURED, see section 5

Built in a scratch copy of 393 (`/tmp/fable2`, not gbswan): the first
area's table with 256 places, and a second build with both tables at 256.
The 8 games and Castlevania Legends' forest; results in section 5.

### D. The C side

3,589 bytes today (1.8). With the strings far and the Color's additions:
about 3,300. It fits 0040h-0DFFh. What must not happen silently: a
Makefile check on `__wf_heap_start` (gbswan's Makefile already checks the
plugin's size: the same kind of line).

### E. The window over a partial screen; the masks; the OAM

- A window from the left edge (WX = 7), from a line down: the two screens'
  bases and scrolls change at that line. Exact.
- **A window beside the background (WX > 7) has no hardware left**: the
  background needs both screens (its colors 1-3 and its solid layer) and
  so does the window. gbswan's way (patch 390: the window's cells put into
  screen 1) is not there, screen 1 being the solid layer. First release:
  the window is shown from the left edge of its cell column only when it
  covers the whole width, otherwise **not shown** (NOT FAITHFUL, counted:
  `win_partial`). Later, for a panel on whole cells: its cells copied into
  the background's own two WS maps where they are on the screen would need
  the background not to scroll - not general. To be looked at with real
  games' numbers.
- The masks (guide 3.4): palettes 8-15's colors 5-7 are free in this map;
  a mask's tile (P2 = P0 | P1) takes a place among tiles 385-511.
- The OAM: 40 sprites of 8 x 16 are 80 WS sprites; 48 are left for masks.
  On a line: the Game Boy's 10 and two masks each at most = 30 of the
  WS's 32. In all a sprite half can lie over four cells with the priority
  bit: 320 masks in the worst case against 48. Saturation is certain in
  some scenes: counted (`mask_full`), the sprites first, masks while there
  is room.

### F. Double speed: section 3.

### G. (new) The work RAM's bank at a change of SVBK - BLOCKING for the map

The plan: 4 KiB out to PSRAM, 4 KiB in. `REP MOVSW` is 5 cycles a word
in the simulator's count of the console (`wsrun.py`, `STR_CYC`; the
waits of a PSRAM write through the RAM window are not in it, and it has
not been timed on a console: ESTIMATE). 2 x 2,048 words and the two
changes of the window: **about 20,500 cycles a change of bank, 40% of a
frame's time.** A game that goes to another bank and back once a frame
loses most of a frame doing it.

CANDIDATE without copies: the seven banks in the **RAM window's bank**,
next to the cartridge's RAM (which is its first 32 KiB; 8000h-EFFFh are
free in the simulator's and gbswan's use - to be checked against what
swanshell keeps in that SRAM bank), reached as the cartridge's RAM is
today: `mov es, [drc_wram_seg]` / `es:[bx]`, the segment worked out at a
write of SVBK. A change of bank is then one word. The price: every access
to D000h-DFFFh is a segment load and a prefix (about 5 cycles more than
the fixed bank's), and the stack is often there (a program that sets SP
to DFFFh or E000h): PUSH, POP, CALL and RET would all pay it.

These two do not mix badly: a program whose stack is in D000h-DFFFh
cannot change SVBK freely (its stack would go away), and one that changes
it often keeps its stack in bank 0 or in the high RAM. **What decides is
a measurement on the 136 games, with the PyBoy tool that made the
double-speed list**: writes to SVBK that change the bank, a frame; and
where SP is. Until then the map above keeps the bank in view in the
internal RAM (the plan's choice), and the plan's sentence on the copy
gets its cost written next to it.

## 3. Double speed

### 3.1 What the emulator's time depends on

gbswan's cycles a frame are, to a good approximation,
`fixed + k x (Game Boy machine cycles the program really runs)`:

- **fixed**: sound, sprites, the frame's end, the keys, the vertical
  blank, a few events: about 8,000 to 10,000 cycles (Super Mario Land 2's
  map: 11,952 in all with the game mostly waiting; Cosmo Tank 9,470).
- **k**, cycles of the V30MZ for one machine cycle of the Game Boy
  (MEASURED here, on loops whose length is known):
  - Castlevania Legends' unrolled copy (`LD A, (HL+) / LD (DE), A /
    INC E`, 5 machine cycles): 13.5 cycles a byte: **2.7**;
  - Yar's Revenge's hung loop (`LD A, (nn) / SUB n / LD (nn), A / JP NC`,
    14 machine cycles, 1,254 turns a frame = the whole frame): translated
    code alone 72,000 cycles a frame: **4.1**; with its accesses through
    the routines 173,497: **9.9**;
  - whole scenes (routines, block lookups, interrupts included), from the
    budget: 4 to 6.
- HALT and the waits gbswan knows (`s_wait_stat`, `s_skip_line`...) cost
  nothing whatever the clock.

The time of a frame at full speed is 51,430 cycles: with k = 4.5 and 9,000
fixed, **gbswan keeps full speed while the program runs fewer than about
9,400 machine cycles a frame: 54% of a DMG's frame, 27% of a double-speed
frame.**

### 3.2 What double speed changes

Nothing by itself. The work a game does in a frame is its own; the clock
only says how much it *may* do. So (ESTIMATE from 3.1, not a measurement
of any Color game):

| kind of game | what it runs a frame | at 8 MHz on gbcswan |
|---|---|---|
| switches at boot, waits in HALT most of the frame (menus, RPG maps, puzzles, many platformers) | up to ~9,000 machine cycles | full speed, as a DMG game of the same weight |
| uses most of a DMG frame (busy action scenes) | 9,000-17,500 | 60-100% of real time |
| needs the double speed (more than a DMG frame of work: 3D-like engines, many big objects, decompression in play) | 17,500-35,000 | 88,000-170,000 cycles: 30-58% of real time |
| waits by polling LY / STAT in loops gbswan does not know | the whole frame | as the row above, until the loop is recognized |

There is no frame to skip: the picture is the hardware's, so the time is
all CPU; a game at 50% runs in slow motion.

On top, the Color's own costs, unknown until measured: HDMA at every
HBlank (an event a line with 16 bytes to the patterns through the
interleaved write: if it is 300-500 cycles a line, 43,000-72,000 a frame -
a game that streams graphics this way will be slow whatever its CPU does),
palettes written every line, the masks.

**The honest next step is a measurement, not a guess**: the same PyBoy
run that made `GBCSWAN-DOUBLE-SPEED.md`, counting for each game the
machine cycles not spent in HALT a frame (PyBoy's CPU loop knows), SVBK's
changes (2.G), HDMA's starts, and whether SP is in D000h-DFFFh. Calibrate
k by doing the same for the 8 DMG games whose cycles a frame are known.
That gives a list "full speed / playable / slow" for the 136 before any
Color code is written.

### 3.3 What must change in the plan for it

1. **The unit of time (decide at Gate D, not later).** gbswan counts
   machine cycles: 114 a line, 17,556 a frame, constants in 40-odd places
   of assembly (`POS_TO_LINE`, `stat_modes`, `gbf_sched_asm`, `s_exit_event`
   since 385...). In double speed the CPU runs 228 machine cycles a line.
   CANDIDATE: the Color's unit is **the double-speed machine cycle, always**
   (228 a line, 35,112 a frame); a block translated at normal speed takes
   2 n off the count, one translated at double speed n. The constants stay
   constants; the speed is a property of the translation, so nothing is
   paid while running. A switch of speed (STOP after KEY1, patch 384's
   place) flushes the translated code - games switch once, at their start.
   The `.dyn` file needs the speed in its key (or the blocks are
   translated again at the wrong weight).
2. **BLOCKING if forgotten: `gbf_cyc` is a signed 16-bit count.** Today
   the longest wait is a frame, 17,556. At 228 a line the vertical blank
   is at 32,833: more than 32,767. `schedule()` (C and `gbf_sched_asm`)
   must cap the wait (an empty event at most every 16,384 units).
   `gbf_ev_pos` (unsigned, a frame's 35,112) and the 8-bit divisions by
   the line's length (154 lines, remainders below 228) still fit
   (VERIFIED by the arithmetic; LYC x 228 = 34,884 at most).
3. **The cycles a block may hold.** `scan_block` stops at 90 machine
   cycles so that `sub di, n` has a byte for n. At 2 n: either 45 a block
   at normal speed (more exits) or the word form (a byte longer). The
   double-speed games are three in four: give them the byte.
4. **The timer and DIV** run on the CPU's clock: in the unit above the
   shifts of `tim_shift` are one more at normal speed. The sound's frame
   and the picture's line do not change with the speed.
5. **HDMA and the general DMA** take CPU time (8 machine cycles for 16
   bytes at normal speed, 16 at double): through the count, not as an
   instant copy.

Nothing in the memory map depends on double speed.

## 4. A proposed order (small patches, each one testable)

Before any code: the PyBoy measurements of 3.2 and 2.G (the coordinator's
tool), and Gio's choices on C and G.

**Gate D - the plugin exists and is still a DMG**

| # | patch | test |
|---|---|---|
| D1 | `src/ggswan/gbc` = a copy of `gb` at the fork point, target `GBC=1`, `PLUG_GBC.BIN`; nothing changed | gbswan's ELF byte-identical before and after; the copy runs the 8 games with gbswan's hashes |
| D2 | in the copy: every `0x6000`-family literal becomes a named displacement and a named base (no change of value) | the copy's ELF byte-identical to D1's |
| D3 | the disk buffer's own symbol, the Makefile's asserts (`__wf_heap_start`, the buffer, the stack) | the build |
| D4 | the unit of time: 228 a line, blocks take 2 n; the cap on `gbf_cyc` | the 8 games + G-ZERO, Cave Noire, mkgbstattest: Game Boy memory identical to gbswan at every frame; cycles within 1% |
| D5 | the lists to a linear PSRAM bank, the state to banks 40h up | pictures identical to gbswan's; the interrupt's cycles |

**Gate D' - the Color's memory map, the game still a DMG**

| # | patch | test |
|---|---|---|
| D6 | 4 bpp video for a DMG game: tiles interleaved at 4000h, the four WS maps, the solid layer, gbswan's shades through the Color's palettes; no TQ | the 8 games + Tobu Tobu Girl: **pictures compared pixel by pixel with gbswan's** (the simulator draws both); memory hashes identical |
| D7 | the internal RAM's map (displacement +1000h, the caches' new places and sizes, the scratch area, `raw`) | as D6; cycles against gbswan (the price of 4 bpp and of the smaller cache, by itself) |

A Color plugin that runs DMG games exactly as gbswan does is the
regression test for everything after: the Color-only parts are added to
something known to be right.

**Gate E - the Color's machine, one register family a patch**

| # | patch | test |
|---|---|---|
| E1 | the header (80h, C0h), the registers after the boot ROM, KEY1 read, MBC5 with 9 bits of bank | a Color ROM starts; cgb-acid2's first frame differs only in color |
| E2 | BCPS/BCPD, OCPS/OCPD: palettes as written, RGB555 to the WS's 444 | a test ROM: 8 + 8 palettes, read back |
| E3 | VBK: patterns of bank 1; the attributes (palette, bank, flips) into the WS maps | cgb-acid2 less the priority and window cases |
| E4 | the sprites: OAM order, palettes, bank 1 through tiles 385-511 | a test ROM: 40 sprites of both banks; `obj_cache_full` |
| E5 | SVBK (as chosen in G), code in the banked work RAM not taken for another bank's | a test ROM: the same bytes at the start, another tail, a switch |
| E6 | the general DMA, then HDMA (an event a line: in `gbf_event_asm` from the start, as 385 did for STAT) | test ROMs; cycles a line |
| E7 | double speed: STOP after KEY1 switches, the code flushed, blocks take n | the 101 games start; the timer's test ROMs |
| E8 | the priority bit's masks; the window beside the background; TQ again | pictures against a reference; the counters |

## 5. Gate B: measured (VERIFIED, in the simulator)

A scratch copy of gbswan 393 (`/tmp/fable2`; gbswan itself untouched, the
tables at gbswan's addresses), only the masks changed: `rc0_256` = the
first ROM area's small table with 256 places (`and di, 0x07F8` at the two
places of `s_lookup` and in `gbd_run_frame`); `rc_256_256` = both tables
with 256. V30MZ cycles a Game Boy frame (GBRUN_HW=1), the 8 games'
frames 700-1000 and Castlevania Legends' forest (frames 2300-2600, 267
lookups a frame: the heaviest user of the tables at hand):

| game | 393 (512 + 512) | RC0 256 | both 256 |
|---|---:|---:|---:|
| Super Mario Land 2 | 11,952 | 11,938 | 11,951 |
| ZAS | 21,127 | 21,117 | 21,126 |
| Donkey Kong Land | 62,743 | 62,630 | 62,770 |
| Fydo's Magic Tiles | 24,955 | 24,910 | 24,957 |
| Race Drivin' | 106,798 | 107,032 (+0.22%) | 107,191 (+0.37%) |
| Super Mario Land | 25,456 | 25,435 | 25,460 |
| X | 15,859 | 15,843 | 15,860 |
| Castlevania II | 42,253 | 42,230 | 42,282 |
| Castlevania Legends, forest | 109,159 | 109,735 (+0.53%) | 109,926 (+0.70%) |

The Game Boy's memory at the end is identical in all three builds for
every game (and at every one of the forest's 2,600 frames).

Reading: **256 places for the first area cost nothing that can be told
from the noise of code placement in seven games, 0.2% in Race Drivin' and
0.5% in the forest; 256 for both, 0.4% and 0.7%.** All under the guide's
2%. So `DRC_RC0` at 256 is safe, and `DRC_RCX` at 256 is a fair price for
2 KiB if the map needs them (2.A). Not covered: a Color game's larger ROM
with more banks in play (the second area's table is cleared by key, not by
size, so the loss should not grow with the ROM: CANDIDATE), and the
console.
