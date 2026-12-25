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
(E000h-F000h; gbcswan's since patch 500 from D000:8000h, the upper half
of the lists' segment, when it is over 128 KiB: "The plugin's size",
below), its own table (4000h), the first ROM area's blocks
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
  FFFFh, FD00h + n (the first area's blocks end before segment n),
  FFFFh, FE00h + C0h (the blocks after it are that region's) and,
  since patch 449, FFFFh, FC00h (the list again: milestone 4.1). At a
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
show it.

That run, since (patch 449): the image's blocks in the order the builder
translated them, given to the plugin as a `.dyn`. ZAS: the plugin with
the image's cuts is the image at all 1,200 frames, and differs from
itself cold at the image's 116 frames - the cuts, not the translation. X:
the whole image has 7,154 blocks and the plugin translates some 2,200 of
a `.dyn` at its start, so the cuts are not the same and the run says
nothing (310 frames differ); with an image small enough for the plugin to
take whole (one region, no static walk, 2,217 blocks) the plugin with its
cuts differs from it in 2 frames of 1,200, where the cold plugin differs
in 274.

## Milestone 4.1 as done (patch 449): the exits joined by the builder

The plugin joins an exit to a known address the first time it is taken:
the dispatcher writes the jump into the block's code (`drc_link`). An
image for a cartridge with its code in flash cannot, and on the nileswan
every exit's first time is a trip through the dispatcher. So the builder
translates its list twice (`aot_pass2`, `gb_drc.c`):

- the tools write the list, then FFFFh, FC00h, then the list again
  (`tools/gb2wsc.py`, `Gb2WscCore.cs`);
- at the marker the builder goes back to the first segment with the
  tables as they are. Every block is translated again, in the same order,
  to the same place: a block counts as there (`find_done`: where a block
  is cut, what is translated, `aot_want`) only once the second pass has
  written it - its place is before the place the next block goes - so
  the cuts and the sizes are the first pass's. DRC_HAS's bits are
  cleared at the marker and set again block by block for the same
  reason: `scan_block` asks about an address only where its bit is set,
  and where it asks, a block next to 4000h ends an instruction sooner
  (Bugs Bunny Crazy Castle 2: a RET at 3FFDh in the block or not, 14
  bytes, and the build stopped);
- an exit to a known address (`exit_to`) is written as the dispatcher
  would have joined it - `jg` there and a short jump to the way out when
  it is near, a near jump in the same segment, a far one to another
  segment - when the address is a block's in the table (of the region in
  view: the first area's blocks are in every table). The way out for the
  time used up stays, with nothing for the dispatcher to join. The same
  bytes in number as the exit not joined;
- a block of the second pass put elsewhere than in the first, or one
  more or less, and the builder stops ("AOT LAYOUT": `drc_aot_moved`):
  the joined exits say where the blocks are.

Marker FC01h does the same and writes the exits to an address in a
register (`dyn_site`, `dyn_const_site`) as a jump to the table's routine
from the start, not as the call that makes the dispatcher write where
the exit went the first time, and their test for that first address as
a jump past it (the address kept is FFFFh until written: an exit to
FFFFh would be taken for it): the image then writes nothing into the
ROM's translated code. Those exits keep their size - the test and the
far jump never used are still there, to be taken out when the cartridge
with no RAM for code is done. The tools ask for FC00h (the nileswan's code is in
RAM, and those exits go where they first went four times in five);
`gb2wsc.py --ro 1` asks for FC01h.

Measured (the simulator, 1,200 Game Boy frames, the six games of
milestone 3, against the images of patch 448): Race Drivin', Donkey Kong
Land, X and Castlevania II the same at every frame, Super Mario Land 2
but for 1 frame, ZAS but for 13, all six the same at the end (an exit's
first time through the dispatcher was a place an interrupt could be
taken with time still left; joined from the start it is not - the cuts
again). WonderSwan frames taken: Race Drivin' 3,048 (3,088), X 3,917
(3,944), ZAS 2,517 (2,542), Donkey Kong Land 2,138 (2,164), Castlevania
II 2,683 (2,693), Super Mario Land 2 1,778 (1,784).

`GBRUN_ROCODE=1` (`gbrun.py`) counts the bytes of the ROM's translated
code (segments 5-B of every region) that differ at the end from what
they were at the game's first block. With FC00h: 3,290 to 5,504 in those
six games (the exits to an address in a register, their first time).
With FC01h (ZAS, the static walk alone): 0, the same memory at every
frame as with FC00h, 2,746 WonderSwan frames for 2,729.

Not done: `GBRUN_ROCODE` sees what is different at the end, not a byte
written and put back (the simulator refusing the writes is the next
step); a ROM bank change of MBC1's mode 1 in the first area is not
followed by a joined exit, as it was not by one joined by the dispatcher,
only now from the first time; the code from the Game Boy's RAM is still translated and
joined as the game runs (the eighth segment; a cartridge with no RAM
there gets the interpreter for it); the start still copies the plugin's
code and the first area's blocks into every region.

## The first area whole (patch 450)

Seen on the console (Gio): Super Mario Land 2 as an image runs at 41 to
26 frames a second where the plugin runs at 60 to 41. The runs above
never showed it: their keys stop at the game's file select. With keys
that go on to the map and the first level (1,900 Game Boy frames): the
plugin 3,229 WonderSwan frames, the image of patch 449 5,867, with
102,892 instructions interpreted - 99.9% of them in the first ROM area
(0000h-3FFFh), one loop at 3CAAh 13,568 times in 200 frames.

Found: the plan gave the first area two of the seven segments (the
choice that fits the most blocks of the whole list), and of its 1,925
blocks 590 went in. That area is in view whatever the bank - the game's
own routines for everything - so a block of it left out is the
interpreter's all through the game, where a bank's block left out costs
only while that bank is in view.

Change:
- the plan (`regions_plan`, `MakePlan`): the first area gets the
  segments its blocks take, five at most (about 120 bytes a block), and
  one more after a build that still left some out. The blocks counted
  are the run's, the played ones and the walk's first two tiers; the raw
  ROM's tier finds a start every few bytes of what is data (ZAS: 6,160
  starts in the first area's 16 KiB) and its blocks are taken, in their
  order, while there is room - fewer after a build that left some of
  those taken out;
- its blocks are given from the highest address down, and the builder
  ends a block where another already starts from its second instruction
  on, not the seventh (`scan_min`, `gb_drc.c`, `gb_asm.s`): each block
  then ends where the next, already there, starts, and little is
  translated twice. Super Mario Land 2: 1,924 of the 1,925 in 3.4
  segments (in the list's order, 1,439 in four);
- markers FFFFh, FB00h + n (`gb2wsc.py --hints`, `Gb2Wsc.exe -hints`):
  1 the stack is in the cartridge's RAM (pushes and pops in the blocks'
  own code, tested, as the plugin writes them when it sees the stack
  there), 2 the cartridge's RAM through pointers (`drc_cartp`).
  Gb2Wsc.exe's run of the game counts both (`-hints -1`). Off unless
  asked: see below.

Measured (Super Mario Land 2, those 1,900 frames): 3,882 WonderSwan
frames, 57 instructions interpreted; the level's stretch at 6 to 9
frames a second is gone (28 to 60).

The six games of milestone 3 on their 1,200 frames (menus and first
screens, where the image of 449 already had its blocks): all run, no
block of the first area interpreted, and the shorter blocks cost 1 to 5%
- WonderSwan frames Race Drivin' 3,075 (449: 3,048), Donkey Kong Land
2,241 (2,138), X 4,060 (3,917), ZAS 2,576 (2,517), Castlevania II 2,761
(2,683), Super Mario Land 2 1,842 (1,778). The cuts are others again:
against the cold plugin the frames that differ are Race Drivin' 481,
X 508, Donkey Kong Land 270, ZAS 159, Castlevania II 41, and four of
the six end differently (two before). Not shown for these cuts that
none of it is a wrong translation (the same-cuts run was made for 448's
only). Bugs Bunny Crazy Castle 2's image is the plugin at all of 400
frames.

Not solved, and why the structure changes next:
- the first area's blocks are in every region, so four segments for
  them leave three a region for the banks: 5,552 blocks in the image
  for 9,606 before. The image is still slower than the plugin on the
  map (23 to 40 frames a second for 39 to 58);
- there the time is the cartridge's RAM: s_wrt, s_rd, s_push and s_pop
  are 31% of the image's cycles and 8% of the plugin's, which takes
  that RAM for sure and has the stack's code in its blocks. Hint 1 makes
  the code longer by enough to leave a bank out (43,222 instructions
  interpreted, 4,619 WonderSwan frames) and gains 4% on the map: no use
  until there is room.

## Regions inside the image (patch 451)

The first area's blocks are in every region, and a region had to be
above the image: three of them and the plugin's own, so four segments
for the first area left twelve for the banks. Now:

- a region can be inside the image: port C0h 1 to 3, PSRAM banks n4h-nBh
  - the file's own banks above the game (the menu loads the .wsc from
  bank 0). The builder's banks of such a region are written into the
  file where they are (`sections`, `gb2wsc.py`, `Gb2WscCore.cs`):
  nothing to copy at the start, no section for it. Its own banks only -
  the table (n4h) and the code after the first area's k segments; the
  rest of its banks (the first area's segments, the RAM's, the plugin's
  code) the start fills from the plugin's own region as it does for
  every region (`gbd_aot_replicate`), and until then the file keeps
  there the sections of the regions above. Region 3's last banks are
  the description and the plugin's own file image, read before;
- the regions above the image (C0h 4 to 6) keep in the file their own
  banks only too, in pieces where the room is in pieces (16 sections at
  most, `AOT_SECS`);
- so up to seven regions in an image of 4 MiB: Super Mario Land 2, four
  segments for the first area, 21 for the banks (12 before);
- `gbd_aot_replicate` copies a bank at once, the plugin's region read
  through the first ROM window (`bank_copy`), not 2 KiB at a time
  through the internal RAM twice: the image starts sooner than patch
  450's with almost twice the banks to fill;
- the banks go to the regions in the order they first come (the run's),
  cut into as many runs as there are regions by the blocks that count,
  not dealt out by size;
- Gb2Wsc.exe's run of the game says where the cartridge's RAM is used
  (markers FFFFh FB00h+n, patch 450) and the builder writes the stack's
  code and the pointers' in the blocks: on by default (`-hints 0`: off).

Measured, Super Mario Land 2, the 1,900 frames to the first level:
WonderSwan frames 3,343 with 56 instructions interpreted (patch 450:
3,882; patch 449: 5,867; the plugin: 3,229); without the hints 3,821.
After the start the image keeps the plugin's pace (30 to 60 frames a
second where the plugin has 39 to 58).

The six games on their 1,200 frames, WonderSwan frames (patch 450, the
plugin cold): Race Drivin' 2,990 (3,075, 3,463), Donkey Kong Land 2,147
(2,241, 2,403), X 4,013 (4,060, 4,165), ZAS 2,472 (2,576, 2,595),
Castlevania II 2,659 (2,761, 2,649), Super Mario Land 2 1,769 (1,842,
1,704). Bugs Bunny Crazy Castle 2 (five regions) is the plugin at all of
400 frames. The frames that differ from the cold plugin are as with
patch 450's cuts.

Found on the way:
- the compiler put `bank_copy`'s read of the ROM window's port after
  the write to it (the port functions are inline assembly with nothing
  that says they depend on each other): the window stayed on the last
  bank copied and the game read its own ROM as zeros - it never set its
  routine in the high RAM, ran from FFA0h through zeros to 0000h and
  started again, for ever or once. The read is into a volatile now.
  `gbrun.py` answered a read of D2h with what was last written to D2h
  only, not to C2h, the same register's low byte: both now;
- a routine in RAM met in more than six forms is the interpreter's from
  then on (RAM_FORMS). With the bug above the first form of Super Mario
  Land 2's routine at FFA0h was 30 bytes of zeros, the next six its
  real ones, and the seventh page it copies sprites from was
  interpreted: 26,580 turns of its loop in 800 frames. Not seen since,
  but the count of forms is never taken back in an image, which never
  throws its translation away.

Not done: a game over 1.25 MiB has fewer regions inside (its ROM is in
their banks); the image still copies at its start (the plugin's region
and the regions above from the file, then the shared banks into every
region).

## The start (patch 455)

An image started by copying: its sections from the file (the plugin's
own region's ten banks, the banks of the regions above the image) and
then, into every other region, what all regions have the same - the
plugin's code (E000h, F000h), the first area's segments, C000h: up to
eight banks a region, 48 for Super Mario Land 2's seven regions, at 70
ms a bank.

The second part is no longer done at the start:

- a region gets its copy when it is first put in view
  (`gbd_aot_need`, from `reg_switch` and `gbd_reg_sync`): the game
  stops for half a second then, once a region;
- before that, a piece of 1 KiB at a time while a frame waits for its
  time (`gbd_aot_idle`, from `gbv_wait`, with 24 lines or more to
  wait): a game that runs at its speed has all its regions in some
  seconds and never stops for one;
- `drc_lz` (gb_drc.h) says which regions have it and where the pieces
  are; it is the console's and stays through a state's load. What is
  written to a segment every region has goes to all regions as before,
  copied or not - the copy brings the same bytes again. The interrupts
  stay on during a copy (they use the internal RAM and the ports only).

The sections are copied at the start as before.

Measured (simulator, cycles counted; Super Mario Land 2, seven regions):
the first Game Boy frame after about 2.2 seconds, 4.6 before; the frames the
same as the image of patch 451's.

Not done: the sections of the regions above the image copied later too
(their tables are written at run time - `aot_ram_entry`); the banks
that come first given to the plugin's own region, which has everything
from the start; the menu's own time to load the 4 MiB file is not this
plugin's.

## The start, second part (patch 459)

- **A byte out of place in patch 455.** `drc_lz.ok` was indexed by port
  C0h's value, which for the plugin's own region is 3Fh (the linear area
  as the menu leaves it), not 7: the byte 63 past `drc_lz` was set, and
  in that build it was `drc_reg_list[5]` - the sixth region of an image
  with seven (Super Mario Land 2) was taken for region 1 again. It was
  never written to with the others (the code from the Game Boy's RAM,
  the table's entries for it): slower there, seen on the console. Now
  `LZ_OK(c0)`, the value's low three bits.
- **The regions above the image later too.** Their code (the file's
  sections for banks 4xh-6xh but the tables) is left in the file at the
  start and copied with the rest when the region is first wanted or
  while the frames wait (`drc_lz.late`, `lz_job`); the tables are copied
  at the start, since the code from the Game Boy's RAM is entered in
  every region's. A segment every region has is written only in the
  regions that are whole (`lin_put_all`): the others' banks may still
  hold sections.
- **The tools** (1.p459): the sections are put first in the file's banks
  no region's copy goes to (`sections`: the banks after the game, n0h-n3h
  and nDh of the regions inside the image), so a region inside the image
  is made whole without first copying out the regions above; and the
  banks that come first in the run are the plugin's own region's, whole
  from the start (its blocks still last in the list: the builder makes
  the other regions from its table while that has only the first
  area's).
- **REFRESH and SCREEN after a state.** A state brought back the
  variables and not the ports: an image started with the frame of the
  settings' variables and the screen's own 75 Hz, and a state of the
  player's kept at another REFRESH left the two apart. `state_load_x`
  applies them again - the image's at its start, the console's as they
  are for a state of the player's. GB2WSC's "Settings at the start" has
  60 Hz IPS and 50 Hz IPS (pad[2], GB-IPS.md).

Measured (simulator, cycles counted, Super Mario Land 2): the first
Game Boy frames within 1.5 seconds (2.3 with patch 455, 4.6 before);
1,200 frames with keys and the run to the first level: every frame's
hash as patch 451's and 455's images.

## The Color: gbcswan's image, one region (patch 468)

`tools/gb2wsc.py` given gbcswan's ELF and plugin makes a `.wsc` of a
Color game the same way: milestones 1, 3 and 4.1 and the start of patches
455 and 459, brought to `src/ggswan/gbc`. What is the Color's own:

- **The state.** The image's first state has, besides the internal RAM
  and the cartridge's RAM, PSRAM banks 40h and 43h (the internal RAM's
  copy and the work RAM's banks): two more sections, copied at the start
  with the tables, never later.
- **Where the builder's notes are.** gbswan's were at 9C00h-9DFFh, which
  is the Color's second bank of patterns: `AOT_REG` at B700h (the cold
  code's last 256 bytes), `AOT_WANT` on the maps' waiting list (not used
  while the builder runs), `drc_lz`, `drc_reg_list`, the sections' list
  and the builder's two tables at FC90h-FDFFh - the C data ends at 0E00h.
- **How the game runs, said by the list** (`FFFFh, FB00h + n`, the first
  entry; `tools/gb_scan.py --elf` writes it from what its run saw, the
  simulator's "Color:" line; `--wmap`, `--double`, `--spmap` by hand).
  The builder runs nothing, so what the plugin finds out by running has
  to be told: 4 the work RAM's banks mapped (the plugin maps them after
  counting SVBK's changes and translates everything again); 8 the double
  speed, the blocks' cycles counted half (`aot_dbl`); 16 the stack in the
  mapped banks (`sp_wmap`: without it Link's Awakening DX's image went
  through the routine at every PUSH, POP, CALL and RET, 31 frames a
  second where the plugin made 52).
- **The other speed.** A game at the double speed runs its first frames
  at the normal one (Wario Land 3: seven). The image's blocks would count
  those wrong; through the interpreter they took nine seconds. They are
  translated as they come, into the last code segment, under the bank's
  key with bit 14 (`drc_kodd`, since patch 475 in `drc_key0` and
  `drc_keyx` themselves, so the routines' lookups and the joined exits
  are each speed's own; the first area's small table, which has no key,
  is cleared at the switch). Code in the Game Boy's RAM has its first
  form under BFFFh then, found by the dispatcher only. The plugin does
  the same when its `.dyn` says the game's speed (below).
- **What the list has not.** One region holds some 2,300 blocks; a 1 MiB
  game's static walk finds 8,000 and more, and `gb2wsc.py` keeps the
  first that fit (the run's, then the walk's by bank). The ROM's code
  not in the image is translated at run time into the last segment
  while there is room, as the RAM's is - not the interpreter's as in
  gbswan's image, where the regions hold everything. Super Mario Bros.
  Deluxe's levels were 212,000 instructions the interpreter's in 900
  frames, 5 frames a second.
- **A fault of the plugin's seen against the image.** LD (nn), A to the
  cartridge's registers (and the generic way to an I/O register) could
  leave the block for the dispatcher without the cycles of the
  instructions before it: 28 lost in R-Type DX's routine that ends with
  the RAM turned off, where the image - which does not leave there -
  counted them. Taken off before the call now (gbcswan only; gbswan has
  the same code).

Not yet (the regions: patch 471; `GB2WSC.exe` for the Color: patch 474):
a game that changes speed as it plays (its other speed's blocks fill the
last segment once and stay); ROMs of 4 MiB (the image would be 8).

Measured (simulator, 900 Game Boy frames with keys, the image against
the cold plugin of the same build, nine hashes a frame - the video
memory's two banks, the work RAM in view and all its banks, the
sprites, the high RAM, both palettes, the I/O registers):

| game | speed, RAM | frames unlike | WonderSwan frames, image / plugin |
|---|---|---|---|
| Tetris DX | normal, copied | 0 | 1,499 / 1,954 |
| R-Type DX | normal, copied | 400, the high RAM only: bytes below the stack | 1,574 / 1,722 |
| Wario Land 3 | double, mapped | 5, in the first 21 | 2,198 / 2,430 |
| Super Mario Bros. Deluxe | double, mapped | 2 | 1,897 / 2,271 |
| Link's Awakening DX | double, mapped, stack there | 871 (below) | 1,633 / 2,198 |

Link's Awakening DX: the vertical blank's interrupt is taken at a
block's end, and the image's blocks are not the plugin's - 3 cycles
apart at frame 12 (`GBRUN_ENTER`), and the game's random numbers take
the time in. The work RAM and the sprites differ from frame 30 on; the
picture is the same at frames 600 and 899. The plugin given the list as
a `.dyn` is the cold plugin but for 4 frames of the first 80.
(R-Type DX and Wario Land 3 were run before the patch's last two
changes - the stack's hint, the ROM's code at run time - which their
images do not use: no miss, no stack there.)

## The Color's regions (patch 471)

gbcswan's image has regions as gbswan's (milestone 2, patches 450-459),
`tools/gb2wsc.py` plans them from the list. What was in the way:

- **The frame's lists.** The picture's two lists of changes by line are
  in segment D000h of the linear area - the plugin's own region's bank
  7Dh, where `make_list` writes them - and the line interrupt reads them
  through DS in whatever region is in view. Every other region keeps a
  copy in its own bank nDh: `drc_lz.ok` is 1 for a region that is whole
  with old lists and 2 with the lists too; `reg_switch` and
  `gbd_reg_sync` call `gbd_aot_need` for anything but 2, which copies
  the two lists (their length, to the end mark: `lists_piece`, read
  through the first ROM window); a list made while another region is in
  view goes to that region at once and makes the others' old
  (`gbd_lists_made`). The tool leaves bank nDh of the regions inside the
  image free of sections.
- **Two bugs of the port.** `aot_region` cleared "the small tables" with
  one memset of 2000h from DRC_RC0: gbswan's two are together, gbcswan's
  are 800h each and apart - the sprites' tables, DRC_HAS and the first
  patterns went with them (an image of two regions had no sprites).
  `sizeof(drc_reg_list)`, since patch 468 a pointer's: two regions at
  most, the rest never made.
- **The ROM's code not in the image, with regions too**: translated at
  run time into the last segment, which every region has, and entered in
  every region's table as the RAM's code is (`aot_ram_entry`); the
  interpreter only when there is no room left. So are the blocks of the
  other speed.
- **The plan's sizes** for gbcswan: its routines take 1D00h of a segment
  and its blocks are longer (180 bytes each planned, 130 the first
  area's).

Measured (simulator, 900 frames with keys, against the cold plugin):
Tetris DX split in two regions on purpose (`--regions 2`): every frame
the same, 3,943 region changes, 1,532 WonderSwan frames (one region
1,500, the plugin 1,954). Super Mario Bros. Deluxe with the static
walk's 8,827 blocks: seven regions, 6,829 translated, 5 frames unlike
(11, 12, 198, 371, 608), the pictures at 600 and 899 the same, 5,666
region changes, no instruction the interpreter's, 2,012 WonderSwan
frames (the plugin 2,271).

## The Color: a game of two speeds (patch 478)

R-Type DX's menus run at the normal speed and its play at the double
one. Its image, built for the double speed, translated every block of
the menus as the game ran into the one segment an image has for that
(patch 468) - the segment was full before the play began (58,686 of its
61,440 bytes at the game's choice of version), and the play, which runs
code from the Game Boy's RAM, found no room: the interpreter, 3 frames a
second on the console.

- **Both speeds in the image.** The tool's run notes the speed each
  block was entered at (`BlockRecorder.Speeds`); those entered at the
  speed the image is not for are given to the builder again, after their
  own entry, with bit 14 in the key. `gbd_dyn_pre` translates such an
  entry with `drc_kodd` set - for that speed, under that key, and the
  blocks it goes on to with it. R-Type DX at the same place: 7,876 bytes
  of the segment used (the routines' 7,430 and one block).
- **The segment used again.** When it is full the blocks in it are
  thrown away (`aot_rt_flush`): their places in every region's
  table marked FFFFh, 7FFFh - not free, so a probe goes on past them,
  and a new block may take one - the small tables emptied, the segment
  written from its start. So that nothing is left jumping into it,
  `gbd_run_frame` joins no exit of a block outside the segment to a
  block in it (those go through the dispatcher every time), and a
  state's load empties the small tables.

## The Color: an image's states and profiles on the card (patch 479)

An image kept its state in memory only: the menu starts a .wsc as any
ROM, with the card's power off, and the image knows neither its file's
name nor its folder. Now `tools/gb2wsc` writes the game's name in the
description's bank ("N" at FFh, the name at 100h: the output's name in
plain ASCII) and the image, at its start, gives the card its power
again (`IO_NILE_POW_CNT` | `NILE_POW_TF`; `main` has unlocked the
registers), mounts it and makes `/NILESWAN/STATES`: the state is
`/NILESWAN/STATES/<name>.st0`, read at the start if it is there and
written at START + A as the plugin's; PROFILER SAVE writes `.pf0`-`.pf9`
beside it. The settings and the list of blocks are not written. With no
card or no name the image is as before ("NOSD" at the start - "CARD" when
it is there: a note shows four characters -, FILE at
START + A). gbcswan only until it is seen to work on the console - in the
simulator the card's calls are answered by the host.

## The Color: a game of 4 MiB (patch 494)

Donkey Kong Country and Shantae are 4 MiB: an image of 4 MiB has no bank
left for them ("the game is too big for an image of 4 MiB"). The image
for such a game is 6 or 8 MiB, gbcswan's only, and the plugin runs it -
and the builder builds it - in a second layout, chosen by the ROM banks'
mask the plugin is started with (`gb_main.c`, `lin_move`):

| | an image of 4 MiB at most | a big image |
|---|---|---|
| the mask at the start (the menu's) | 3Fh or less | 7Fh |
| the mask the plugin sets | 7Fh | FFh |
| the plugin's own region | C0h 7, banks 70h-7Fh | C0h Fh, banks F0h-FFh |
| the game | from bank 0 | from bank 20h (`drc_rom_base`) |
| the state's banks | 40h-43h | 80h-83h (`drc_ps_x`, `gbd_ps_open`) |
| the regions | 1-3 in the file, 4-6 above it | 6 in the file (and 1 in a file of 8 MiB), 8, Ah-Dh and 9 above |

- **The file is loaded at the end of the PSRAM's first 8 MiB** by the
  menu's bootstub, as any ROM whose size is not a power of two: a file
  of 6 MiB (96 banks, the footer's size 07h) is the banks 20h-7Fh. So
  the game is from bank 20h in both sizes - in a file of 8 MiB the
  banks 00h-1Fh before it are room for a region (C0h 1) and sections -
  and the description is at bank 7Dh, the plugin at 7Eh-7Fh, as an
  image of 4 MiB has them three banks from its end.
- **The ROM windows** get `drc_rom_base` added: `gbf_plat_map`, the four
  writes of port D4h in `gb_drc_asm.s` (the bank's change from a block,
  `s_bank0`, a byte fetched from another bank and the bank put back),
  the plugin's own load of the ROM (the builder). The translated code
  has no bank number in it.
- **The state's banks** cannot stay at 40h-43h, in the game: every use
  goes through `gbd_ps_open`, which makes them 80h-83h.
- **The regions** are told apart in the plugin by the low three bits of
  port C0h's value (`drc_lz.ok`), eight at most: Fh, the plugin's own, is
  7 there; 6 and 1 are the file's own banks; 8, Ah, Bh, Ch, Dh (and 9 when
  there is no 1) are above the 8 MiB, their own banks kept in the file's
  free banks and copied up as a region is first wanted (patch 459). Eh
  would be 6's place and 7 holds the description and the plugin's first
  copy.
- **The builder runs in the same layout** (the tools start the plugin
  with the mask 7Fh): the state the image starts from has the game's
  first bank and the state's banks as the image wants them, and nothing
  is set again after it is brought back. The simulators have 16 MiB of
  PSRAM (`gbrun.py`, `Gb2WscCore.cs`: 8 before).
- **The file's size** (`Gb2WscCore.cs`, `MakePlan`): 6 MiB when the
  regions it has room for - the plugin's own, 6, and as many above as
  the 29 banks after the game can keep, one to four by the first area's
  share - hold the blocks that count (the run's, the played ones, the
  walk's first two tiers); 8 MiB, with all eight regions, when they do
  not. `-bigsize 96` or `128` on the command line asks for one.

Measured (simulator, against the cold plugin, the same keys):
- Donkey Kong Country, 8 MiB (as `-bigsize 128` makes it; regions 6 1 8 A B C D F,
  5,154 of the 46,361 blocks given - a run of 3,000 frames, the played
  list, the whole walk): 600 Game Boy frames, the Game Boy's memory the
  same at every frame but 2 (55, 56) and at the end; every region whole
  at the end, their tables' places into the last segment the same; 176
  region changes, no instruction the interpreter's, 1,222 WonderSwan
  frames (the plugin 1,374).
- Donkey Kong Country, 6 MiB (the tool's choice; regions 6 8 A B C F,
  4,445 blocks): 1,627 frames, through the titles to the file's screen:
  the video memory and the sprites the same at every frame, the
  pictures at 1,000 and 1,600 the same; the work RAM unlike in 300
  frames and the high RAM in 512 (and the same again in between).
- Shantae, 6 MiB (regions 6 8 A B C F, 3,887 of 118,223): 500 frames,
  the sprites the same at every frame, the video memory unlike in 15
  frames near the start, the picture at 499 the same, 7,082 region
  changes; the work RAM unlike in 481 frames: at frame 100 two bytes,
  C381h-C382h, a count that goes on while the game waits (the image's
  blocks and the cold plugin's are not cut at the same places:
  milestone 3).
- Tetris DX, an image of 4 MiB as before, built by the same tool and
  run by the same plugin (regions 1 2 3 4 7): 800 frames with keys, the
  Game Boy's memory the same as the plugin's at every frame.

Not done: gbswan (no Game Boy game of 4 MiB asked for); `tools/gb2wsc.py`
(the older builder in Python) does not make these; not run on the
console.

## The plan by what was seen (patch 496, the tools only)

Seen on the console (Gio): Mario Tennis as an image runs at 18 frames a
second in a match and stops for a second or more every few seconds,
with the whole static walk as with none. In the simulator, with the
console's states: the same figures, and the segment of the code
translated as the game runs emptied again and again (it holds some 350
blocks; a match of an image made with no walk wanted 348 blocks of one
bank the image had not).

What the tool's run sees of this game is 6,701 blocks, 958 of them in
bank 8 (the match). What the image had of them:

| the image | seen blocks left out |
|---|---|
| 4 MiB, no walk | 1,343 (bank 8: 719) |
| 4 MiB, the whole walk | 2,147 (bank 5: all its 615) |
| 4 MiB, this patch | 1,500 |
| 6 MiB (`-bigsize 96`), this patch | 43 |

- **The walk's blocks took room from the seen ones.** The first area's
  segments were counted for the walk's first two tiers too (four or
  five of the seven: three or two left for each region's own banks),
  and the banks were dealt out over the regions by those blocks - banks
  the run never entered got regions to themselves. Now both go by the
  blocks seen (the run's and the played ones, `prio`): the first area
  gets the segments its seen blocks take, more only while the regions
  still have room for the second area's seen blocks (`KHeld`), and a
  bank weighs what it has of seen blocks.
- **A region holds bytes, not blocks.** A block of the banks this game
  starts with is 340 bytes on average, one of its match's 127: dealt
  out by number, the plugin's own region held 471 blocks where another
  held 1,300, and left out half of its seen ones. After a build that
  leaves out more than one seen block in fifty, the banks are dealt out
  once more by the bytes their blocks took in that build (`BankSize`,
  read from the regions' tables).
- **An image of 4 MiB has five or six regions** for a game of 2 MiB,
  with three or four segments each for their own banks: not enough for
  this game whatever the plan. `-bigsize 96` or `128` (the window's
  **image**) makes any Color game's image in the layout of the games of
  4 MiB (patch 494): the game from bank 20h, eight regions - 6, 5, 4
  in the file where the game is not, 8, 9, Ah, Bh above it.
- The result's line says how many of the seen blocks were left out.

Not done: a bank with more seen code than a region's own segments hold
(one region a bank); the segment for the code translated as the game
runs is still one, emptied when full; nothing of this run on the
console (the big layout is patch 494's, not yet seen there).

## The Color: the code an image has not, after its region's blocks (patch 497)

What an image has not of the ROM's code it translates as the game runs.
Until now all of it went into the last segment (C000h), the one every
region has: some 350 blocks, written into every region and every
region's table, and when full thrown away whole and translated again as
it came (patch 478). A game that runs more than that of code the image
has not never settles: Mario Tennis's match, a second or two of still
picture every few seconds on the console.

Now a block of the second ROM area goes where the builder would have
put it: after its bank's region's own blocks, in that region alone
(`gb_drc.c`, `translate`).

- **`AOT_RPOS`** (`gb_drc.h`, a fixed place of the internal RAM, by
  port C0h's value & 7): where each region's own blocks end. The
  builder leaves it as it goes from a region to the next and at its end
  (`aot_region`, `gbd_aot_built`), the state the image starts from
  brings it, the image moves it on. A state brought back later does not
  touch it (`state_load_x`): the code in the PSRAM is not the state's.
- **The block** is written once, into the region in view, and entered
  in that region's table only; it is never thrown away, and exits are
  joined to it as to the builder's. When the region's last own segment
  is full the last segment takes its blocks again, as before.
- **A bank no region has** - the tool met none of its code - is given
  one when its first block is translated: the region in view while that
  has room (no change of region then, and banks that run together end
  up in one), else the one with the most room. Until now such a bank
  ran in whatever region was in view, all its blocks in the last
  segment.
- **The last segment** is still where the code from the Game Boy's RAM
  and the first area's blocks go: those every region wants.
- **The tool** (1.p497) no longer fills a region with the walk's blocks
  until the builder finds it full: the seen blocks all, the walk's up
  to what the region is reckoned to hold (`MakePlan`), so that room is
  left. The walk's last tier, a start every few bytes of whatever is in
  the ROM, was most of what filled them.

Measured (simulator):
- An image of Mario Tennis made from the first 1,500 of its seen blocks
  only (four regions), 1,400 Game Boy frames with keys - 2,500 blocks
  translated as the game runs. Before: 206 of them in the last segment
  at the end, emptied once. Now: 47 there (the first area's and the
  RAM's), never emptied, the rest after the regions' own blocks (the
  plugin's own region through three segments). The Game Boy's memory
  the same as before at every frame. The console's cycles, frames 600
  to 800: 144,485 a Game Boy frame before, 139,906 now (the block
  written once, not into four regions).
- The same with the regions made to count as full early (a test
  build): their own segments stop there, the last segment takes the
  rest and is emptied once; the memory the same at every frame.
- A state kept at frame 713 and brought back at 913: the memory as at
  713, the run goes on to 1,400, the tables consistent.
- Mario Tennis, 6 MiB with eight regions and the whole lists (8,526
  blocks; 10,194 with 1.p496, which filled the regions): 1,400 frames,
  28 blocks in the last segment, never emptied; against the cold
  plugin the sprites the same at every frame, the video memory but in
  one. Tetris DX (6,058 blocks; 8,116): 800 frames the same as the
  plugin's. Donkey Kong Country, 6 MiB: 600 frames the same but one.

Not done: gbswan; an image of one region (no `AOT_RPOS` there: the last
segment as before); the first area's blocks an image has not, still the
last segment's; not run on the console.

## The Color: a state is one image's (patch 498)

A state is the plugin's memory, and the head of its file on the card
said which build of the plugin kept it. An image's memory also has
where that image's regions and blocks are (`AOT_REG`, the regions'
list, the bits by table place): another image of the same game - made
with other lists, the walk on or off, 6 MiB in place of 4 - is run by
the same build, found the first one's file under the same name in
`/NILESWAN/STATES`, and START + B brought that memory back over its own
translation. (Asked by the review of patches 481-488; met here when
the same game was made again and again with other choices.)

The tool (1.p498) now writes a mark of two bytes before the name in the
description's bank (FDh-FEh; from the regions and their tables: the
same image made again has the same mark), and the plugin puts it into
the checksum of the state's head (`gb_main.c`, `state_head`, `st_id`:
`aot_name` reads it before the image's first state is brought back,
`aot_card` sets it after). Another image's file is then as another
build's: not taken, START + B shows NONE until a state is kept. A
plugin that is not an image has 0 there: its states' heads are as
before. An image of an earlier tool has FFFFh.

Measured (simulator): two images of Mario Tennis from different lists,
the marks 1E2Bh and 0C18h. A state kept by the first: the first, started
again, brings it back at START + B (the memory as it was kept); the
second with the same file does not (the memory as it is, the game goes
on).

## The plugin with no image: regions made as the game runs (patch 543, gbcswan)

The plugin's own translation had the eight segments of its own region
(5000h-C000h: some 426 KiB, the routines at each segment's start left
out) and one table. A game with more code than that never settled: when
the last segment was full everything was thrown away and translated
again as it came. Mario Tennis: 3,536 blocks in Gio's `.dyn`, 272 bytes
each on average - 960 KiB; the console's profile of patch 541 had 5
flushes in its first 58 seconds and a fifth of the time in the
translator.

Now the plugin uses, as it needs them, three more of the linear area's
views: port C0h 4, 5 and 6, the PSRAM banks 44h-6Fh, which nothing else
has while the mask is 7Fh (the ROM is below 40h, the state's banks are
40h-43h). Not as an image's regions are - parts of one translation, the
first area's blocks at the same place in all - but each a translation of
its own, as the one there was:

- **A region** has its table (segment 4000h), its eight segments of
  code and a copy of the plugin's code (D000:8000h-FFFFh, copied the
  first time the region is used: `dreg_new`). Where its next block goes
  is kept for each (`dreg`, `gb_drc.c`).
- **A bank of the second ROM area** has its blocks in one region
  (`AOT_REG`, which only an image used: the region's number + 1). It
  is given its region when its first block is translated
  (`dreg_bank`): the one in view if that has room for what the bank
  will want, else the one with the most room not spoken for, a new one
  when none has enough. What a bank will want is known when there is a
  `.dyn`: its blocks are counted by bank as the list is read
  (`gbd_dynq_add`; `DYN_CNT_OFF` in the PSRAM bank of the list's
  bits) and reckoned at what a block has taken on average so far in
  the run, between 128 and 256 bytes (`dreg_units`: Mario Tennis's
  first 256 blocks are 528 bytes each, all of them 270). The first area's count is the plugin's own
  region's from the start; another region keeps half of it spare, for
  the first area's code its banks call; every region keeps a segment
  spare. A bank the list has not takes what it finds.
- **A block of the first area or of the Game Boy's RAM** is translated
  in every region it is met in: the same code again, at another place.
  That is the price - in Mario Tennis a fifth of the blocks are the
  first area's - and what makes a region whole in itself.
- **The view changes in the dispatcher only**, before a block of the
  second area is looked for (with one region in use it is not even
  asked). Code that changes the bank goes on in the region it is in
  (the bank's bytes are read through the ROM window, whatever the
  view); when it jumps to an address of the second area it finds a
  block only if this region has one - the big table is the region's
  own, and a joined exit was joined to a block of this region.
  Otherwise it comes to the dispatcher, which puts the bank's region in
  view. An exit waiting to be joined is dropped at a change of view.
- **The two small tables** (256 places each, in the console's own RAM)
  are shared out: all of them to one region, a half each to two, a
  quarter each to three or four. A region's share - the mask of a
  place and where the share starts - is written into that region's
  own copies of `s_lookup`, in the routines at the start of each of
  its segments: twelve words (`drc_rc_sites`, `rc_patch`; again in
  every copy, and the tables emptied, when the shares change). So the
  routine is as long and as fast as it was, and with one region it is
  the same bytes.
- **Nothing in a region jumps into another.** So a region with no room
  for a block (`dreg_full`) can send it to another region - with its
  bank, if it is the second area's: what the bank has in the old region
  stays good for the code there that still reaches it - and a region
  can be emptied alone: when no other has room, or when it has sent 48
  blocks away (code of the first area met in a full region goes through
  the dispatcher to another region and back every time). Its banks are
  then given regions anew as they are met. Only a change of mode (the
  cartridge's RAM, the work RAM's banks, the speed) and a state of
  another run still throw everything away, and leave the plugin's own
  region alone in use.
- **The frame's lists** are in the plugin's own region (segment D000h's
  lower half) and are read by the line interrupt and at the vertical
  blank. With more than one region in use (`drc_reg_multi`) the line
  interrupt's routine is one that puts the plugin's own region in view
  first and the one that was back after (`gb_asm.s`,
  `gb_line_entry_r`; `drc_reg_c0` is written before the port, so the
  routine puts back what the program meant); the vertical blank's does
  the same. With one region the routines are the ones there were.
- **The `.dyn`'s blocks** are translated in their bank's region
  (`gbd_dyn_pre`: the view put back after, a block may be running); one
  whose region has less than two segments left is passed over, as the
  list stopped before when the one region had.
- **A state** is kept and brought back with the plugin's own region in
  view; the regions' record stays the console's when a state is brought
  back (`gbd_dreg_keep`: the state may be another run's, with regions
  this run has not made). START + Y1 leaves with the plugin's own
  region in view.
- **The profile** (`.pfN`) has one more line, `regions`.

An image is as it was (`drc_aot`): its regions are the builder's. So is
the plugin started with 8 MiB in view (the mask FFh).

Measured (simulator: the plugin from power on with Gio's `.dyn` beside
the game, against the plugin of patch 542; the Game Boy's memory hashed
at every one of its frames - video, work RAM and its banks, sprites,
high RAM, the palettes, the registers - `GBRUN_FHASH`):

- **Pokemon Crystal** (1,381 blocks in its `.dyn`; fits one region):
  one region, 900 frames the same at every frame. Cycles a Game Boy
  frame, frames 600-900 by the cycle model: 108,741 -> 108,867 (+0.1%).
- **Mario Tennis** (3,535 blocks), 1,600 frames: three regions (8, 4
  and 4 banks), 4,544 changes of view, nothing thrown away; the last
  picture and the memory at the end the same (the frames between
  differ in places, see below). Cycles, frames 900-1200: 76,571 ->
  79,528 (+3.9%), with 5.3 changes of view a frame - each one a turn
  through the dispatcher.
- **Mario Tennis, DYN LOAD: AT START**, 400 frames: 3,256 blocks
  translated in three regions (14, 4 and 5 banks); the plugin of 542
  stops at 1,062, with two segments left.
- **Regions made small** (a test build, `GBX=-DDREG_TEST_SEGS=n`:
  regions of n segments), Pokemon Crystal, 900 frames. Two segments:
  four regions, 1,913 changes of view. One segment: four regions, 499
  changes, a region emptied alone 7 times, 2,862 translations. The two
  the same as each other at every frame; the one-segment build the
  same again with noise in the banks 44h-6Fh (`GBRUN_NOISE`).
- **A state** kept at frame 500 and brought back at 700 (`GBRUN_STREQ`,
  `GBRUN_STBACK`), the two-segment build with four regions: frames
  1-700 as without, the translation kept at the load.
- **Mario Tennis with regions of two segments**, 1,600 frames: a
  region emptied alone 12 times, 5,275 blocks translated; the last
  picture the same.

Two runs whose blocks are not cut at the same places do not always
have the same memory at a frame's end: an interrupt is taken where a
block ends. Pokemon Crystal's vertical blank adds DIV into two bytes of
the high RAM, and with the regions made small (the routine that
unpacks its pictures is translated a second time, in another region,
from its middle) one of them, FFE2h, is 1 off the reference from frame
185 on; the work RAM differs at 69 frames of 900, the video memory,
the sprites, the palettes and the registers at none, and the last
picture is the same. Mario Tennis differs so between two runs of patch
542's own plugin, with its `.dyn` and without (91 frames of 300).
Before the `.dyn`'s counts chose the banks' regions the same test
builds had another layout, and were the same as the reference at every
frame of 900 (three regions and 1,104 changes of view; four regions and
6 emptied alone; the state kept and brought back, also where the load
finds a flush since and throws everything away).

Not done: gbswan. Not run on the console. The stop when a region is
made (192 KiB copied, a table emptied) is not measured: reckoned half
a second. A change of view goes through the dispatcher; one done in
the routines, as an image's is, would cost a tenth.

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

## The plugin's size (gbcswan, patch 500)

The plugin's code ends the linear area. Until patch 500 it had the last
two segments, E000h and F000h: 131,056 bytes, and gbcswan was 400 bytes
from them. Segment D000h has the frame's two lists (0000h-265Fh, gbc/
core/gb_map.h) and, as an image starts, its description (the same
bank's first bytes); the rest was unused. gbcswan's code may now start
at D000:8010h: 163,824 bytes (Makefile.ggswan, `GB_ROM_MAX`; gbswan's
stays 131,056). The linker fills from the top down, so nothing is in
that half until the plugin is over 131,056 bytes.

What copies the plugin's code copies that half too:

- `lin_move` (gb_main.c), to the banks the linear area is moved to at
  the start;
- the builder's `aot_region` (gb_drc.c), into each region it makes;
- an image's regions as they are made whole (`lz_seg`: D000h comes
  after C000h, from 8000h), before a region is ever put in view;
- `aot_copy` does not write it: the image keeps the builder's segment
  D000h for the lists, and its upper half there is the builder's copy
  of the plugin, with `aot_tag` off.

tools/gb2wsc 1.p500 takes a plugin of that size (an older one says "the
plugin is over 128 KiB"); nothing else changes in an image - the bank
before the plugin's two was already there for the description, and a
region's bank nDh was already kept free for its lists.

Tried with a build made larger on purpose (`make GBC=1
GBC_MAIN_OPT=-O2`, 138,278 bytes: 96 functions in segment D000h, among
them gbd_lin_open, bank_piece and gbd_reg_sync).
