# GbDyn: .dyn files without playing

gbswan and gbcswan keep, next to a game, a `.dyn` file: the places of the
game's code their translator has translated, in the order it met them.
When the game starts again they are translated before it runs, so the game
does not stop to translate them the first time it gets there (patch 382).
Until now a `.dyn` came only from playing.

GbDyn makes them without playing. It runs each game on a Game Boy (Color)
of its own (no picture, no sound) for some thousands of frames, its keys
pressed for it, and writes down where the plugin's translator would start
its blocks, as `gb_drc.c` cuts them (`op_inf`, 40 instructions or a cost of
90 at most, a block stopping where one already met starts).

Measured against the plugin itself (the simulator, the same keys, 3,000
frames): 97% and 100% of its blocks found (Bugs Bunny Crazy Castle 2,
Castlevania Legends). Against `.dyn` files made by playing, with the
defaults: 81-99% for most games tried (Pokemon Crystal 98%, Metal Gear
Solid 99%, Tetris DX 100%, Shantae 95%, Crystalis 98%, Cave Noire 99%,
Castlevania Legends 92%), less for games whose later parts the keys do
not reach (Wario Land 3 45%, Toki Tori 57%). The work RAM's banks mapped
from the start (`GDYM`, gbcswan) are found as the plugin finds them: the
same mark as the played file for all 12 Color games tried. 99 Color games
run with no hang (one left out: Kirby Tilt 'n' Tumble's MBC7, which the
plugin does not run either).

## Building

With the C# compiler of the .NET Framework 4 that Windows has:

    build.cmd

or by hand:

    %WINDIR%\Microsoft.NET\Framework64\v4.0.30319\csc.exe /target:winexe /optimize+ /out:GbDyn.exe /r:System.Windows.Forms.dll /r:System.Drawing.dll GbDynCore.cs GbDynForm.cs

(Mono's `mcs` builds it too, with the same arguments.)

## Using it

- **Games' folder**: where the `.gb` and `.gbc` files are (*Subfolders too*
  for the ones inside). The games are listed, all checked: uncheck some,
  check a few (several selected and the space bar), or *Check all*.
- **.dyn folder**: where the files go: one folder, the one that goes on the
  card as `/NILESWAN/DYN` (the plugins look there by the game's name
  alone). *Same subfolders* keeps the games' folders in it instead, for
  `.dyn` files to put next to the games. Two games that would make the
  same `.dyn` (`Game.gb` and `Game.gbc`, or one name in two folders): the
  second is left out, and the log says so. A name longer than 113
  characters (with `.dyn`) is not looked for in `/NILESWAN/DYN`: the log
  says so too.
- **Frames** (6,000) and **Passes** (3): each pass runs the game that long.
  The first presses the keys as `tools/gb_scan.py` had the simulator press
  them (START, A, the pad, B, held a second or so); the others tap keys at
  random (menus, names to enter). More of either finds more, and takes
  longer: 5 to 15 seconds a game with the defaults (Mono, one core), the games done side by
  side on the PC's cores.
- **Played .dyn first**: a `.dyn` already next to the game
  (played) is kept, its blocks first, the new ones after it.
- **Static walk too**: the ROM's code followed without running it as well.
  Off: measured in the plugin, those blocks (code the game may never run)
  fill its table and make it slower (Castlevania Legends 70,738 V30MZ
  cycles a frame with the run's blocks, 80,636 with the walk's too).
- **Max blocks** (0: all): the file cut to that many blocks (a played
  `.dyn`'s first, then the run's first pass). Every block of a `.dyn` is
  translated before the game starts, and again after a flush for a change
  of mode (patch 440): measured in the simulator, some 4 ms a block in
  gbswan and 7 in gbcswan (Bugs Bunny Crazy Castle 2's 1,434 blocks: 5
  seconds; Crystalis' 1,836: 13). The plugin stops at some 2,200 blocks
  anyway (its room for code nearly full).

The folders and every choice of the window are kept in `GbDyn.cfg`
beside the program (a text file, name=value a line) when the window
closes or a run starts, and read back at the next start. Delete it for
the defaults.

## The log

One line a game, and at the end of a batch a summary: how many games of
each outcome (written, written but the program went astray, refused by the
plugin and why, left out).

- **refused**: the plugin would not run it either (`gb_cart.c`,
  `gb_cart_header`): a cartridge type it does not do (named when known:
  MMM01, MBC6, MBC7, HuC1, HuC3, TAMA5, Pocket Camera; an unknown type is
  a bootleg's, or not a Game Boy ROM), a file shorter than its header says
  (a bad dump, or a bootleg's header), a ROM or RAM size the header does
  not say, less than 32 KiB. No `.dyn` is written.
- **the program went astray**: the CPU met an opcode the SM83 has not
  (D3h, DBh, DDh, E3h, E4h, EBh-EDh, F4h, FCh, FDh), where and at which
  frame. The plugin stops there too (`gb_cpu.c`, `gb.locked`): the game
  cannot be played past it on the card either. The pass ends there; what
  it found before is kept (a `.dyn` is written).
  When the program had asked the cartridge for what the header's mapper
  does not do, the line says so: *the cartridge's mapper is likely not the
  header's* (writes at 6000h-7FFFh, where the MBC5 has no register; a bank
  number with more bits than the MBC1 or MBC3 has; a file longer than its
  header says). Taiwanese and Chinese unlicensed games declare an MBC5 or
  MBC1 and have a mapper of their own (bank numbers scrambled, registers
  at 7000h); some prototypes have a header that is not their cartridge's
  (Zelda no Densetsu - Yume o Miru Shima DX's betas and demos: an MBC1
  header, MBC5 code). The plugin runs only the header's mapper, so it goes
  astray where GbDyn does. *earlier: ROM bank NNh asked for, past the
  header's size*: a bank the ROM has not, which may be a bootleg's mapper
  or only the program already on a wrong path.

From a command line, no window:

    GbDyn.exe -cli <.dyn folder> <game or folder> ... [-frames N] [-passes N] [-max N] [-static] [-noold] [-r]

## On the card

A game finds its `.dyn` next to it (`Game.gbc` and `Game.dyn`), or in
`/NILESWAN/DYN/` by the same name: the files made for SwanShellDX's release
go there. Both are read when both are there (the one beside the game
first); what the game translates new is added to the one beside it. If
either says the work RAM's banks were mapped (`GDYM`), gbcswan maps them
before translating anything.
