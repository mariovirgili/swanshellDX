# GB2WSC: a Game Boy game as a .wsc of its own

`Gb2Wsc.exe` turns `.gb` games into `.wsc` files for the nileswan with the
whole game translated before it runs (`src/ggswan/GB-AOT.md`): no plugin
file, no `.dyn`, nothing translated while playing. A window, or a command
line; no Python (`tools/gb2wsc.py` is the script it follows: the same
image, byte for byte, from the same lists).

What it does for each game:

1. finds the code: the game run by GbDyn's Game Boy with its keys pressed
   (`../gbdyn`), a played `.dyn` beside the game, and the static walk of
   the ROM (`tools/gb_scan.py`'s three tiers);
2. runs the plugin's own build (`gbswan.elf`) in Unicorn, as
   `src/ggswan/host/gbrun.py` does, to translate all of it - twice, the
   second time with the blocks' exits to each other already joined (a
   plugin of patch 449 or later; an older one translates once) - and
   keep a state before the game's first instruction;
3. writes the image: the game, the translation's banks (up to four
   regions), the plugin (`PLUG_GB.BIN`) with its tag set.

**Game Boy Color games** (`.gbc`, patch 474): give gbcswan's build -
`build/gbcswan.elf` and `dist/NILESWAN/PLUG_GBC.BIN` - in place of
gbswan's. The run then also sees how the game uses the Color (most
frames at the double speed, the work RAM's banks changed often, the
stack in them) and tells the builder, which runs nothing and cannot find
out (`GB-AOT.md`, "The Color"). With gbswan's build a Color-only game is
refused, as before.

The image is the plugin's work: build the repository's gbswan again and
make the images again to have a newer plugin in them. The `.elf` and the
`.BIN` must be of one build (`build/gbswan.elf`,
`dist/NILESWAN/PLUG_GB.BIN`).

## Building

    build.bat

(the 64-bit `csc.exe` of Windows' .NET Framework 4; `unicorn.dll` -
Unicorn Engine 2.1.4, Windows x64, unmodified, GPL-2.0 - stays beside
`Gb2Wsc.exe`). With Mono: the same files with `mcs -platform:x64`, and
`libunicorn.so` in the library path.

## The window

- **Plugin gbswan.elf / PLUG_GB.BIN**: the plugin's build.
- **Games' folder**, **.wsc folder**; the games listed are checked one by
  one, several at once (select them, space bar) or all.
  **Filter**: the list shows the games whose name has every word typed
  there (**Check all** and **Check none** then act on those shown); a
  game checked stays checked while it is not shown and when the filter
  is cleared, and every checked game is built, shown or not.
- **Code found by**: the run's frames and passes (as GbDyn's), the static
  walk (all of it by default: in an image a block not translated is run
  by the interpreter, far slower), the played `.dyn` beside the game.
  When there is more code than the image holds (up to seven regions,
  `src/ggswan/GB-AOT.md`), the first ROM area's blocks go in first, then
  the run's and the played ones. An image is 4 MiB; for a Color
  game of 4 MiB (Donkey Kong Country, Shantae) it is 6 MiB, or 8 MiB
  when the blocks that count need more regions than 6 MiB keep. With
  **image** on auto (the default, 1.p502) a Color game whose image of
  4 MiB leaves out more than one in fifty of the blocks seen is built
  again as one of 6 MiB, which has more regions, and that one is kept if
  it leaves out fewer (the log says so; the build takes twice the time).
  **jobs**: that many games built at a time. The run also says whether the game
  keeps its stack or its variables in the cartridge's RAM, and the image
  is built for that.
- **Settings at the start**: the plugin's menu settings the image starts
  with - frameskip, volume, sound, palette, refresh (60 Hz IPS and 50 Hz
  IPS: the plugin's SCREEN: IPS, for a SwanCrystal with an IPS screen
  kit), black border - and a
  bezel file (`GBBEZEL.BIN`). An image reads no file: these are given to
  the plugin while it builds, and are in the state the image starts from.
  The menu (START + Y3 (Y down)) still changes them while playing.
- **at once**: how many games are built side by side.

The files, the folders and every choice of the window are kept in
`Gb2Wsc.cfg` beside the program (a text file, name=value a line) when
the window closes or a build starts, and read back at the next start.
Delete it for the defaults.

## The command line

    Gb2Wsc.exe -cli <gbswan.elf> <PLUG_GB.BIN> <out folder> <game or folder> ...
        [-frames N] [-passes N] [-tiers -1..2] [-noold] [-regions N] [-fill F]
        [-hints -1..31] [-bigsize 64|96|128] [-jobs N]
        [-dyn file]... [-lists folder] [-bezel file]
        [-cfg frameskip,volume,mute,palette,border,refresh[,ips]]

`-bigsize` (the window's **image**): a Color game's image made of 96
banks (6 MiB) or 128 (8 MiB), in the layout of the games of 4 MiB - up
to eight regions, where an image of 4 MiB has room for five or six. For
a game whose blocks seen in the run do not fit (the log says how many
were left out): what the image has not is translated as the game runs.
Without the option the tool chooses (auto, above); 64 is 4 MiB and no
second build.

`-jobs`: that many games at a time (the window's **jobs**; 1 without it).

`-hints`: the cartridge's RAM - 1 the stack is there, 2 the game goes
there through pointers all the time, 3 both, 0 neither; -1 (the default)
as the run saw. For gbcswan add 4 (the work RAM's banks mapped), 8 (the
double speed), 16 (the stack in the mapped banks).

`-dyn`: the lists to use in place of the run and the walk (the first
one's blocks go in first); `-lists`: the lists it made, written as `.dyn`
files (for `tools/gb2wsc.py`, to compare).

## Version

`1.pNNN`: NNN is the patch of the gbswan series the tool is of.
