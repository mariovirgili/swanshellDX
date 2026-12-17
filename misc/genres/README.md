# GENRES.DB

The categories of the file list's filter (START + Y1 in SwanShellDX's file
list): copy `GENRES.DB` to `/NILESWAN/` on the card (the release's zip has it
there already).

Made by `tools/genre_db.py` from the genre metadata of
[libretro-database](https://github.com/libretro/libretro-database)
(`metadat/genre/`), for Bandai WonderSwan, WonderSwan Color, Nintendo Game
Boy, Game Boy Color, Sega Game Gear, Master System, SG-1000, ColecoVision and
MSX. That data is licensed under the
[Creative Commons Attribution-ShareAlike 4.0](https://creativecommons.org/licenses/by-sa/4.0/)
licence, and so is `GENRES.DB`: its genres are grouped into 13 categories
(the tool's table) and its titles are kept as hashes only.

To make it again:

    tools/genre_db.py misc/genres/GENRES.DB "Bandai - WonderSwan.dat" ...

with the .dat files from libretro-database's `metadat/genre/` folder.

A game is found by its file name: without the extension and a leading number
("02. "), up to the first " (" or " [". A file renamed away from its No-Intro
title (a translation with another title, say) has no category.
