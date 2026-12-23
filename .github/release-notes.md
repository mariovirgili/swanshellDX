SwanShellDX @TAG@: an extended build of [swanshell](https://github.com/asiekierka/swanshell), the menu of the [nileswan](https://49bitcat.com/docs/nileswan/) cartridge for the WonderSwan, WonderSwan Color and SwanCrystal. It is **not** the official swanshell: please do not report its problems to the swanshell project.

The plugins show their patch number (`PATCH` at the top right of the start screen, and in their menu's ABOUT page): it is the number in this release's name.

@CHANGES@
## Files

- **SwanShellDX-@TAG@.zip**: copy its contents to the root of the microSD card (FAT32). It holds the menu (`/NILESWAN/MENU.WS`), the BIOS files, the fonts, the licences and the plugins.
- **SwanShellDX-extras-@TAG@.zip** (optional): copy its `NILESWAN` folder over the card's.
  - `PATCHES`: the START+Y1 patch files of [SwanShell_RebootPatcher](https://github.com/mariovirgili/SwanShell_RebootPatcher);
  - `ICONS`: icon sets made with [SwanShell_IconEditor](https://github.com/mariovirgili/SwanShell_IconEditor) (Theme > Icons);
  - `WALLPAPERS`: wallpapers (Theme > Wallpaper).
- **SwanShellDX-dyn-@TAG@.zip** (optional): copy its `NILESWAN` folder over the card's. `DYN` holds a `.dyn` file for each Game Boy and Game Boy Color game of the No-Intro sets, made without playing: the plugins translate the listed code before the game runs, so it stops less to translate while playing. A file is found by the game's file name (`Game (USA).gb` finds `Game (USA).dyn`); they hold addresses only, nothing of the games.
- **SwanShellDX-tools-@TAG@.zip** (optional, for a Windows PC): GbDyn (`.dyn` files for the Game Boy plugins without playing) and Gb2Wsc (Game Boy and Game Boy Color games compiled ahead of time into `.wsc` files, **a work in progress**), as sources with their build scripts (`build.cmd`, `build.bat`: the C# compiler that Windows has) and `unicorn.dll`, and in `plugin` the files Gb2Wsc asks for, of this release's build: `gbswan.elf` with `PLUG_GB.BIN`, `gbcswan.elf` with `PLUG_GBC.BIN`.

## What it adds to swanshell

- Nine emulator plugins, each with a dynamic recompiler to the console's V30MZ: Game Gear (`.gg`), Master System (`.sms`), SG-1000 (`.sg`), Game Boy (`.gb`), Game Boy Color (`.gbc`), ColecoVision (`.col`, with an on-screen keypad: START + Y2 (Y right), and a BIOS written from scratch), MSX1 (`.rom`, `.mx1`, with C-BIOS), and two experimental: ZX Spectrum 48K (`.sna`, `.z80`, `.tap`) and SC-3000 with the SF-7000 disk unit (`.sf`, alpha). Battery saves, save states (START + A / START + B held), an on-screen menu (START + Y3 (Y down)), back to the menu with START + Y1 (Y up). Each plugin's manual: [src/ggswan/README.md](https://github.com/mariovirgili/swanshellDX/blob/SwanShellDX/src/ggswan/README.md).
- Game Boy and Game Boy Color games compiled ahead of time into `.wsc` files by a PC tool (Gb2Wsc, in the tools zip): a work in progress, for the nileswan only.
- START + Y1 (Y up) back to the menu from WonderSwan games (Settings > System > Advanced).
- Game pictures (viewer and thumbnails), icon sets, wallpapers, menu music, VGM player improvements, favorites, recent and most played lists, IPS/BPS patches applied at launch, ROM info, save backups, a Help page.

See the [README](https://github.com/mariovirgili/swanshellDX/blob/SwanShellDX/README.md) and the plugins' [README](https://github.com/mariovirgili/swanshellDX/blob/SwanShellDX/src/ggswan/README.md).

## Known limits

- The SF-7000 plugin needs a disk with Disk BASIC on it, copied as `/NILESWAN/SF7000.SF` (not included).
- The ZX Spectrum plugin needs the Spectrum 48K ROM, copied as `/NILESWAN/SPEC48.ROM` (not included).
- The MSX plugin runs C-BIOS (included); an MSX1 BIOS copied as `/NILESWAN/MSX.ROM` is used instead when present.
- The ColecoVision plugin uses the ColecoVision BIOS (8 KB) copied as `/NILESWAN/COLECO.ROM` (not included); without it, a built-in BIOS written from scratch (its title screen says CUSTOM BIOS). No Super Game Module games yet.
- Master System: while the plugin's numbers (FPS, profiler) are shown, every sprite is drawn in front of the background; the FPS can be read in the on-screen menu's VIDEO page instead (GAME FPS).
- Some games run below full speed in their heaviest scenes; the Game Boy Color plugin is new and its heaviest games (Donkey Kong Country, Mario Tennis, Shantae, Wario Land 3) are well below it.
- A save state (`.st0`) belongs to the plugin's build that made it: a state of an older release is passed over.
- Games compiled ahead of time: an image is 4 MiB with its ROM (6 or 8 MiB for a Color game that needs the room), holds the plugin it was made with (make it again after an update, with the `plugin` files of the tools zip) and has no on-card settings yet. An image of 6 MiB needs this release's menu, or one from patch 505 on, to start.

## Tools

- [SwanShell_ImageBuilder](https://github.com/mariovirgili/SwanShell_ImageBuilder): the game pictures.
- [SwanShell_RebootPatcher](https://github.com/mariovirgili/SwanShell_RebootPatcher): the START+Y1 patches.
- [SwanShell_IconEditor](https://github.com/mariovirgili/SwanShell_IconEditor): the icon sets.
- To try it on a PC: [nileswan-medem](https://github.com/49bitcat/nileswan-medem), the nileswan's emulator.

## Credits

swanshell, AthenaOS, libnile and the Wonderful toolchain: Adrian "asie" Siekierka and 49bitcat. SwanShellDX, the plugins and the tools: Gio-74, made with Claude (Anthropic). Full credits and licences in the README and in `/NILESWAN/license`.
