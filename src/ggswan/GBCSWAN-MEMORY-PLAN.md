# gbcswan: the memory plan (CANDIDATE, to be checked before Gate D)

> **Superseded in part.** Fable's review (`GBCSWAN-PLAN-REVIEW.md`) found
> six places where this map cannot hold and gives the revised map (its
> section 2.A) and the order of patches (its section 4); that order is the
> one followed. Decisions taken since (2026-12-08):
>
> - **C**: `DRC_RC0` with 256 places. Measured by Fable on 8 games and
>   Castlevania Legends: at most 0.5% slower.
> - **G**: the work RAM's bank in view is **not** copied at a change of
>   SVBK: `GBCSWAN-GAMES-MEASURE.md` finds 56 of the 136 games switching
>   at least once a frame (25 of them otherwise full speed), and a copy
>   costs about 40% of a frame. The banks are mapped; how (the RAM
>   window's segment, or a choice made per game) is decided at Gate E5.

Written 2026-12-08 on gbswan patch 391 (`GBCSWAN-AUDIT-HEAD.md`, section
5), following `GBCSWAN_GUIDA_TECNICA_PER_CLAUDE.md` (Gio's guide, not in
the repository). Nothing here is code yet; every address is a candidate
until a linker map says otherwise. gbswan is not touched by any of it.

Decided by Gio: a separate plugin (`PLUG_GBC.BIN`), gbswan unchanged;
no bezel in the Color plugin; double speed later.

## 1. Fixed by the hardware

- 4 bits a pixel, planar: tiles at 4000h-7FFFh (bank 0, WS tiles 0-511,
  the only ones sprites can name) and 8000h-BFFFh (bank 1, 512-1023);
  32 bytes a tile, a row `[P0 P1 P2 P3]`. Color 0 is clear in every
  palette.
- The two screens' maps (2 KiB each, 2 KiB aligned) and the sprite table
  (512 bytes, 512 aligned) below 8000h.
- The sound's waves: 64 bytes, 64 aligned, below 4000h.
- Palettes at FE00h-FFFFh (16 of 16 colors).

## 2. The internal RAM (candidate)

| internal RAM | bytes | what | notes |
|---|---:|---|---|
| 0000h-003Fh | 64 | interrupt vectors | |
| 0040h-0FBFh | 3,968 | C data and bss | gbswan's is 3,547 today; the Color's registers (VBK, SVBK, palettes' indexes, HDMA) add some 100. **Check with the linker** |
| 0FC0h-0FFFh | 64 | `WAVES` | as gbswan |
| 1000h-17FFh | 2,048 | screen 1 | the solid layer: a cell's background color 0 (guide 3.2) |
| 1800h-1FFFh | 2,048 | screen 2 | the background and window (Game Boy colors 1-3) |
| 2000h-27FFh | 2,048 | `DRC_RC0` | 256 places of 8 (gbswan: 512, guide's Gate B measures the loss) |
| 2800h-37FFh | 4,096 | `DRC_RCX` | 512 places of 8 |
| 3800h-39FFh | 512 | sprite table | |
| 3A00h-3DFFh | 1,024 | `DRC_HAS` | as gbswan |
| 3E00h-3FFFh | 512 | Game Boy OAM, I/O, HRAM | as gbswan's 9E00h block: the Game Boy's FE00h-FFFFh less 0C000h |
| 4000h-6FFFh | 12,288 | WS tiles 0-383: the video RAM's bank 0 patterns | the CPU's byte N is at 4000h + ((N & ~1) << 1) + (N & 1) (guide 3.3); P2/P3 left 0 |
| 7000h-701Fh | 32 | WS tile 384: solid, every pixel color 4 | screen 1's tile |
| 7020h-7FFFh | 4,064 | WS tiles 385-511 | **open question A** (below) |
| 8000h-AFFFh | 12,288 | WS tiles 512-895: the video RAM's bank 1 patterns | same interleave |
| B000h-B7FFh | 2,048 | the Game Boy's two maps (9800h-9FFFh, bank 0), as written | the CPU reads and writes them here; never named as tiles |
| B800h-BFFFh | 2,048 | their attributes (bank 1), as written | |
| C000h-CFFFh | 4,096 | work RAM bank 0 | the recompiled code's `[bx]` with no displacement |
| D000h-DFFFh | 4,096 | work RAM bank in view (SVBK 1-7) | the other six in PSRAM |
| E000h-EFFFh | 4,096 | `DRC_EBUF` | as gbswan |
| F000h-F7FFh | 2,048 | the stack | as gbswan's D000h-D7FFh |
| F800h-FDFFh | 1,536 | palettes as written (2 × 64), `OAM_KEPT` (160), the sprites' order (304), what is left: **open question B** | |
| FE00h-FFFFh | 512 | the WS's palettes | |

All of 0000h-FFFFh is spoken for. The Game Boy's echo (E000h-FDFFh) is
reached through the helpers, never as the WS's own E000h-FDFFh (that is
`DRC_EBUF` and the stack).

## 3. PSRAM (banks 40h-6Fh, free since gbswan patch 383)

| PSRAM | what | written |
|---|---|---|
| bank 40h | work RAM banks 1-7 not in view: 7 × 4 KiB at 0000h-6FFFh | at a change of SVBK: 4 KiB out, 4 KiB in, through the RAM window |
| bank 41h | the frame's event lists (`raw`, `list_a`, `list_b`, 10.5 KiB) | once a frame, between frames; the line interrupt reads them through a ROM window (`gbd_lin_open`) |
| bank 42h | the patterns kept for the next frame (gbswan's `TQ_*`, to be designed for two banks and 4 bits a pixel) | |
| banks 43h-44h | a state: work RAM 1-7, the second video bank, the palettes | |
| banks 45h-6Fh | free | |

The ROM (up to 4 MiB) stays at banks 0-3Fh, the recompiler at 70h-7Fh,
as gbswan.

## 4. Open questions for the check (Fable)

A. **The maps a frame needs.** gbswan keeps four WS maps (8 KiB: both
   Game Boy maps, in both of LCDC bit 4's tile numberings) and changes
   the screen's base at a line, never copying a map. The Color needs,
   for each Game Boy map, a screen 2 map (tile, bank, palette, flips)
   and a screen 1 map (the solid tile, the cell's palette): four maps
   for one numbering, eight for both. Here there is room for none of
   them beyond the two screens. Choices:
   1. 7020h-7FFFh (4 KiB) holds two more maps (screens' bases can be
      there), leaving tiles 385-511 to nothing: then the sprites that use
      video bank 1 have no tiles to be copied to (guide 3.3).
   2. The maps are built into the two screens at the lines where they
      change (a copy of up to 2 KiB at a line: too slow?).
   3. The four or eight maps in PSRAM, the screens' bases cannot point
      there: copies again.
   Which, and what it costs a frame?
B. **What gbswan keeps in the internal RAM that is not listed**: the
   sprites' order and keys (CB00h), `SPR_TALL`, `COLD_SCR` (a slow way
   put together while translating, 2 KiB), `ST_BUF` (a state's file,
   2 KiB), the menu's copy of the screen (1,152 bytes). Here there are
   some 1,000 bytes left at F800h-FDFFh. Which can move to PSRAM, or
   share with `DRC_EBUF` (only while translating)?
C. **`DRC_RC0` at 256 places**: the guide's Gate B. Measured in a copy of
   gbswan, not in gbswan.
D. **The C side**: 3,968 bytes assumed. gbswan has 421 left today. If
   the Color's C side is larger, what moves?
E. **The window over a partial screen** (WX not a multiple of 8) and the
   priority bit (guide 3.4-3.5): the sprites used as masks need the
   palettes 8-15's colors 5-7, which this map has; check that the OAM
   (128 entries, 32 a line) holds the Game Boy's 40 plus the masks.
F. **Double speed** (later, Gio): not in this map's budget; nothing here
   assumes it.

## 5. The games

Gio's three sets of Color games (read only): 136 Color ROMs. Which ones switch to double speed: `GBCSWAN-DOUBLE-SPEED.md`,
measured by running each one: **101 of 136, almost all from their first
frame**. Open question F is therefore not a later detail: a plugin
without double speed runs 35 of them.
