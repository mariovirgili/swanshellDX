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

## Milestone 2 as done (patch 445): regions, nileswan

A region is one of the linear area's 1 MiB views (port C0h). An image
with more code than seven segments has up to four: three between the
image and the plugin's own (C0h 4-6, banks 44h-6Bh, for an image of
4 MiB at most) and the plugin's own (C0h 7, banks 70h-7Fh), which gets its
blocks last. Every region has, at the same places, the plugin's code
(E000h-F000h), its own table (4000h), the first ROM area's blocks
(5000h up to `drc_rx_seg`, the same in all), its own second-area blocks
(`drc_rx_seg` to B000h) and the code from the Game Boy's RAM (C000h, the
same in all). `AOT_REG` (internal RAM 9C00h, 256 bytes) says, for each
ROM bank, the region with its blocks.

- The region in view is the bank in view's: `gbd_reg_sync` (from
  `gbf_plat_map` while no block runs, and before the dispatcher enters
  one) and `reg_switch` in `gb_drc_asm.s` (after `wrt_bank_al` and
  `s_cwrite` have read the block's own bytes, and in `s_bank0`, which only
  a block of the first area calls). So a block only ever runs with its
  own region in view: a second-area block's region is its bank's, and a
  first-area block is in every region at the same place - the moment of
  the switch inside it does not matter. The joins the dispatcher writes
  follow the same rule: into every region for a segment they all have
  (`gbd_lin_put`, `lin_put_all`), into the one in view for a region's own.
  The RAM's blocks go into every region's table.
- The builder: `tools/gb2wsc.py` plans it (`regions_plan`: how many of
  the seven segments the first area gets - the choice that fits the most
  blocks, about 140 bytes a block - the banks packed into the regions in
  the order they first come) and writes markers in the GDYA list:
  FFFFh, FD00h + n (the first area's blocks end before segment n) and
  FFFFh, FE00h + C0h (the blocks after it are that region's). At a
  region's marker the builder copies the plugin's code and the table (the
  first area's blocks only, so far) into it, puts it in view and goes on
  there (`aot_region`); a block with no room is left out. At the end the
  code the image translates from the Game Boy's RAM is made to start in
  segment C000h (`gbd_aot_built`).
- The image: the plugin's region's banks 74h-7Dh as in milestone 1, and
  each other region's banks n4h-nBh (table and its own code) as a section
  to an absolute PSRAM bank; at the start `gbd_aot_replicate` copies the
  plugin's code, the first area's segments and C000h from the plugin's
  region into the others.
- The simulator: port C0h moves the linear area (`gbrun.py`), the PSRAM
  dump has all 8 MiB, the builder's run ends at its state.

Measured (simulator, 1,500 Game Boy frames, the same keys as the plugin's
run): Super Mario Land split on purpose into two regions (`--regions 2`):
the same memory at every frame, 7,954 region moves; Bugs Bunny Crazy
Castle 2 with its run and the static walk's three tiers (8,114 blocks):
four regions, 6,435 translated (the first area's static blocks left out:
3,285 of them, the first area holds three segments), 1,433 of the run's
1,434 and 1,624 of Gio's played 1,649; the same memory at every frame, 27
instructions by the interpreter, 2,877 region moves. The image's start
copies about 3 MiB: some 270 WonderSwan frames in the simulator.

Kept in step with the review (ChatGPT): every segment of a region's own
gets the routines at its start, used or not (a block may move to another
region inside a routine and go on there); a state is kept and brought back
with the plugin's own region in view (`gbd_reg_home`: segment D000h is
read directly); a RAM block's place is looked for in each region's table
(`aot_ram_entry`: the places taken are not the same); an older GDYA
list's markers are left out of the plan. Not done: a stack in the
cartridge's registers (PUSH with SP at 2002h changes the bank without
moving the region: the plugin goes on in the old bank's code there too),
and a stack in the work RAM's echo (E000h-FDFFh: the internal RAM's
8000h-9DFFh, where `AOT_REG` is, as are the translator's buffers).

Not yet: joins written before the game runs (flash), the plain cartridge.

## GB2WSC.exe (patch 447)

`tools/gb2wsc`: the builder as a Windows program with a window (C# 5,
`build.bat`, the csc of .NET Framework 4), `unicorn.dll` beside it in
place of Python's Unicorn: the part of `gbrun.py` the builder needs, the
static walk's three tiers, `regions_plan`, the image. From the same lists
it writes the image `tools/gb2wsc.py` writes, byte for byte (Super Mario
Land, Castlevania Legends), in seconds (the hooks are compiled code). The
plugin's settings the image starts with are given to the plugin as its
`.cfg` while it builds. When the regions cannot hold everything, the
plan keeps the blocks that count most (the run's, the played ones): the
banks dealt out over the regions and each region's blocks in the order
given, the first area's share chosen for them first.

## Milestone 3 as done (patch 448): the hard games, the blocks closed over their exits

Six games built by GB2WSC.exe (the run, the whole static walk) and run in
the simulator for 1,200 Game Boy frames against the plugin (cold, the same
keys): Super Mario Land 2 (the stack in the cartridge's RAM, s_far), Race
Drivin' (code rewritten in RAM), Donkey Kong Land, X (MBC2, some 27
region moves a frame), ZAS, Castlevania II. None stops or goes astray.

Found: the image's interpreter was called tens of times a frame (Race
Drivin' 61,370 instructions in 1,200 frames, X 12,746) for the same few
addresses: where a block of the builder's ends by its 40 instructions or
its cost, the next address has to be a block's start, and the list's
starts are another run's cuts (tools/gbdyn's recorder), not the
builder's. So the builder closes its blocks over their own exits
(`aot_want`, `gb_drc.c`): every address in the ROM a block goes on to
(`exit_to`: the block's end, a jump, the way past a call; not the second
area from the first, whose bank is not known) is translated after it,
and theirs. After: Race Drivin' 335, X 11, Super Mario Land 2 311,
Donkey Kong Land, ZAS and Castlevania II 0; Race Drivin' takes 3,088
WonderSwan frames for the 1,200 (the image before 4,510, the plugin cold
3,463).

Against the plugin's memory at each frame: Super Mario Land 2 the same at
all 1,200. The others differ in some frames (Castlevania II 19, Donkey
Kong Land 9, ZAS 116, X 272, Race Drivin' 341) and three end the same;
ZAS ends with nine bytes of the work RAM and one of the OAM different (an
object's place, 3 pixels), X with its work RAM different. Where blocks
are cut decides where an interrupt can be taken (between blocks), and the
image's cuts are not the cold plugin's: the plugin itself, given the
same game's list as a `.dyn`, differs from itself cold (Race Drivin' at
the same frames as the image; X in 4 frames). ZAS at its first differing
frame: 8 bytes below the stack pointer (what interrupts pushed). Before
the closure, with other cuts, ZAS and Super Mario Land 2 were the same
at every frame, Donkey Kong Land but for 1, X but for 4. Not shown: that
every one of those differences is the cuts' and none a wrong
translation - a run of the plugin with the image's exact cuts would
show it, and there is no such run yet.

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
