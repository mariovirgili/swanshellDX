# The .dyn files that come with SwanShellDX

A `.dyn` file lists the places of a Game Boy or Game Boy Color game's code
that gbswan and gbcswan translate, so that they are translated before the
game runs and not the first time it gets there. It holds addresses and bank
numbers only: nothing of the game itself.

The files here were made without playing, by `tools/gbdyn` (GbDyn), from
games named as in the No-Intro sets. A release packs them as
`SwanShellDX-dyn-<tag>.zip`: its `NILESWAN/DYN` folder goes over the card's.

- The plugins look in `/NILESWAN/DYN` by the game's file name alone
  (`Game (USA).gb` -> `Game (USA).dyn`): a game under another name does not
  find its file. A name longer than 113 characters is not looked for.
- A `.dyn` next to the game, made by playing, is read first and is the
  better one where the two differ: GbDyn finds only the code its own key
  presses reach (most of it for most games, about half for some - Wario
  Land 3, Toki Tori).
- OPTIONS > DYN LOAD in the plugin's menu says when the blocks are
  translated: IN PLAY (a few at the start, the rest while the frames wait)
  or AT START.

To make them again, or for other games: GbDyn's window, the games' folder,
one folder for the `.dyn` files (`tools/gbdyn/README.md`).

## The Z80 plugins' files

ggswan, smsswan, sgswan, cvswan and msxswan have `.dyn` files of their own
kind (the same idea: addresses and bank numbers, nothing of the game), and
since patch 554 they too look for one that comes with SwanShellDX: each
plugin in a folder of its own here and on the card, by the game's file
name.

| Plugin | Games | Folder |
|---|---|---|
| ggswan | `.gg` | `GG` (`/NILESWAN/DYN/GG`) |
| smsswan | `.sms` | `SMS` |
| sgswan | `.sg` | `SG` |
| cvswan | `.col` | `CV` |
| msxswan | `.mx1`, `.rom` | `MSX` |

- They are made without playing by `src/ggswan/host/z80dyn.py`: the
  plugin's own translator run on a PC, the game's keys pressed for it.
  The blocks are the ones the plugin would write after the same keys, in
  the same order.
- A `.dyn` next to the game (played) is read first; the game's new blocks
  go to that one only.
- Every block of a file is translated before the game starts, 3 to 4 ms
  each on the console (6 to 7 in cvswan): a file is cut to the blocks that
  fill half of the plugin's code cache (800 to 1,300 blocks for a big game:
  some 3 to 6 seconds), so that the game has room for what it translates
  in play. With OPTIONS > DYN LOAD set to IN PLAY (patch 556; not
  msxswan) only the first 192 are translated at the start, the others in
  play while the game has time to spare.
- cvswan's and msxswan's files are made with the BIOS built into the
  plugin. With a BIOS of the card's own (`COLECO.ROM`, `MSX.ROM`) the
  blocks of the BIOS are left out, the cartridge's are translated.
- sfswan and zxswan have no `.dyn`: their programs run from RAM.
