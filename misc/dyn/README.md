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
