# gbswan AOT: a Game Boy game as a .wsc of its own (the plan)

What this is to be: a tool that turns a `.gb` into a `.wsc` that runs by
itself - on the nileswan first, then on a plain cartridge (NOR flash and
SRAM, no PSRAM) - the whole game translated before it runs. It is built
from the repository's sources as they are: the plugin's translator, its
routines, its picture, sound, timing and cartridges. A newer plugin is
picked up by building the image again from the start.

Not the withdrawn GB2WSC (old patch 443), which froze the plugin's PSRAM
after a run: that image needed the nileswan, translated only what the run
had met, and kept translating at run time.

Reviewed with ChatGPT (GPT-6.3 Astra); AI Studio's proposal (a new
runtime and a Python lifter) was the starting idea, kept for what it says
of the register map and flags, which are the plugin's already.

## The parts

1. **The builder** (`GB_AOT_BUILDER`): the plugin's translator, built as
   an ELF of its own and run in the simulator (`host/gbrun.py`) on the
   PC. It is given every block start (`tools/gbdyn`'s run, the static
   walk, played `.dyn` files), the set frozen first (scan_block's "a block
   already starts here" asks the set, not what happened to be translated
   before), each translated with its bank mapped, and hands back the
   block's bytes, its length, its exits and the places to fix
   (relocations) - before `translate()`'s copy into PSRAM.
2. **The runtime** (`GB_AOT_RUNTIME`): the plugin without the translator:
   the routines, the picture, the sound, the timing, the cartridges, the
   interpreter (`gb_cpu.c`), and a dispatcher that looks in a table in
   ROM instead of translating. Its symbols are what the builder's code
   points at (`ADDR(drc_n)`, `ADDR(gb) + GB_PC`, the routines' offsets):
   the build stops if the two do not agree.
3. **The linker** (host): two passes - sizes and exits, then the blocks
   placed in segments and translated again at their places - every exit
   to a block that exists joined to it (the jumps the dispatcher writes at
   run time today, written once), the table written, the image put
   together: bootstub, runtime, the Game Boy's ROM, the code, the table.

## Rules the translated code keeps

- A block entered from another has the state every block has at its
  start today: A in AL, Z/H/C in AH (hfix done), N in `drc_n`, BC/DE/HL/SP
  in CX/DX/BX/BP, the cycles left in DI, DS = SS = 0. So joining is the
  existing `jle; jmp` site made a far jump at build time.
- `n_dead` off at first (N always stored at an exit that leaves the
  block).
- No assumption the plugin could throw away by a flush: `cart_sure` 0, no
  HL or SP guessed from their values at translation time; the cartridge
  RAM's, MBC1's first area and the speed's breaks (`drc_cart_break`,
  `drc_key0_break`) go to the dispatcher and the interpreter instead.
- A block does not cross 4000h or 8000h (an instruction across is the
  interpreter's): its bytes are from one bank.
- A block's key is the bank really in view (MBC1's first area can be
  another bank; MBC5 can show bank 0 at 4000h).
- What the table has not: the interpreter, a step at a time, until an
  address the table has; logged, for the next build.
- Code run from the Game Boy's RAM (high RAM DMA routines, work RAM
  code): the interpreter; later, if measured worth it, translations of
  the forms seen, checked byte by byte at their entry.

## Where things go (nileswan, then any cartridge)

The linear area shows 768 KiB of a 1 MiB region (port C0h). The runtime
and its interrupt handlers are copied into every region at the same
offsets, and a jump to a block in another region goes through a small
routine in the internal RAM (the translator's buffers are free in the
runtime) that sets C0h and jumps; the dispatcher's small caches keep the
region with the segment. Blocks are placed by how often they go to each
other (an edge profile from `tools/gbdyn`), to keep switches rare.

| segments | in each region |
|---|---|
| 1000h | the Game Boy's cartridge RAM (SRAM) |
| 2000h, 3000h | the Game Boy's ROM areas (ROM0, ROM1 windows) |
| 4000h-5000h | the table: (key, pc) -> (region, segment, offset), sorted by bank |
| 6000h-D000h | translated code, each segment starting with the routines |
| E000h-F000h | the runtime |

## Milestone 1 as done (patch 444): the plugin's own build, nileswan

A first step that needs no second build: the plugin's ELF is the builder
and the runtime at once (`drc_aot`, `gb_drc.c`), so the code it writes
points at the runtime's own symbols by construction.

- `tools/gb2wsc.py` merges the block lists (`tools/gbdyn`'s run, then
  `tools/gb_scan.py --tiers 2 --max 0`), writes them as a `GDYA` list and
  runs the plugin's ELF in the simulator on the game: `dyn_read` sees
  `GDYA`, sets `drc_aot` 2 (no flush; `drc_cart_unsure`: nothing taken for
  sure of the cartridge's RAM) and translates the list into the code's
  first seven segments (`gbd_dyn_pre` stops at the seventh's end). A state
  is kept before the game's first instruction and the PSRAM's banks
  74h-7Dh (table, code, state) go into the .wsc with the game and the
  plugin (as the withdrawn GB2WSC did).
- In the image (`drc_aot` 1): no flush, ever (MBC1's first area, the
  cartridge's RAM, a state brought back with START + B); a ROM block the
  table has not is the interpreter's (`drc_aot_miss` counts them); code
  run from the Game Boy's RAM is translated in the eighth segment while
  it has room, the interpreter after. The joins between blocks are still
  written as the game runs (the code is in PSRAM).

Measured (simulator, Super Mario Land, 1,500 Game Boy frames, the same
keys): 2,533 of 2,632 blocks translated (the seven segments full); the
Game Boy's memory at every frame the same as the plugin's own; 101
instructions by the interpreter in all; 60 frames a second from the
first frame (the plugin with no .dyn: 7 Game Boy frames in its first 75
WonderSwan frames; with the same blocks in a .dyn: 1,500 frames took
3,856 WonderSwan frames, 2,006 for the image); about 15,800 V30MZ
instructions a Game Boy frame, as the plugin's. With a state kept (START
+ A) and brought back (START + B): the same memory at the end; 16 frames
in between with a different word in the work RAM (where interrupts push
the address: the image's blocks are cut where the builder's list starts
them, the plugin's where its run met them, and an interrupt waits for a
block's end).

Kept in step with the review (ChatGPT): a state of the player's brought
back keeps where the next block goes (`gbd_code_pos`: the RAM's blocks
translated since stay); EI's delay and HALT's bug are the interpreter's
to end; a block of the first ROM area ends before an instruction that
could reach 4000h (`scan_block`, `n_dead`), and none starts at
3FFDh-3FFFh; `--keep` writes in a new folder inside it.

Not yet: more code than seven segments (the regions below), joins made
before the game runs (code in flash), a cartridge with no PSRAM.

## Milestones

1. DMG on the nileswan, one region, nothing written to code memory:
   Tetris, then Super Mario Land. Three builds compared frame by frame
   (registers, memory hashes, the picture): the plugin with a warm
   `.dyn`, the image with every exit through the dispatcher, the image
   with exits joined. Measured: translations at run time 0, the
   interpreter's share, cycles a frame against the plugin.
   The simulator first: `gbrun.py` has to map port C0h's regions (today
   0x3F0 is fixed) and drop Unicorn's translations when a region changes.
2. Two regions forced (a game split on purpose): switches, interrupts
   during one, RET and JP HL into the other region.
3. The hard games: Super Mario Land 2 (stack in cartridge RAM, s_far),
   Race Drivin' (code rewritten in RAM), Donkey Kong Land, R-Type II,
   Castlevania Legends (copies run from RAM), MBC2 games.
4. The plain cartridge: no PSRAM (no states, no `.dyn`, no FatFs), the
   cartridge's bank ports for D4h's uses (wrt_bank_al, s_bank0, s_far),
   battery RAM kept.
5. The Color (gbcswan) as its own: the work RAM's banks mapped from the
   start (SRAM), the video lists that are in segment D000h today moved to
   writable memory, code for the normal and the double speed.
