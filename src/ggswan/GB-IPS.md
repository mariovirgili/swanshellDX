# gbswan: the refresh on an IPS screen (VIDEO > SCREEN: IPS)

The REFRESH setting (`ws/refresh.h`) makes the WonderSwan's frame longer
than its own 159 lines: 201 lines are 59.70 frames a second, 239 are
50.21. An original screen follows it. A SwanCrystal with an IPS screen
kit does not: the picture comes out lower by the lines added, 42 or 80.

## What the kit does

Found with `tools/ipstest` on a SwanCrystal with a HiSpeedido kit:

- the SwanCrystal has no port 17h (the line of the pulse that starts a
  frame for the screen, on the WonderSwan and the WonderSwan Color): the
  pulse stays at line 155 whatever the frame's last line (port 16h);
- the kit takes as the picture the 144 lines that start 4 lines after
  the pulse, whatever the line counter says they are. With 159 lines
  they are lines 0 to 143. With 201 they are lines 159 to 200 and then
  0 to 101.

## The frame in two runs

The line counter goes back to 0 after the line in port 16h, and the port
can be written while the frame is drawn. With SCREEN: IPS the frame is
two runs of the counter:

| run | lines | port 16h | pulse |
|---|---|---|---|
| A | 159 (0 to 158) | 158 | at 155 |
| B | N (0 to N-1) | N-1 | none: it ends before line 155 |

N is 41 for 60 Hz (200 lines, 60.00 frames a second) and 81 for 50 Hz
(240 lines, 50.00). The first line the kit takes is B's first, so the
picture's rows 0 to N-1 are B's lines 0 to N-1 and rows N to 143 are A's
lines 0 to 143-N. A's lines from 144-N on are not seen. The interrupt at
line 144 (the vertical blank) comes once a frame, in A; B never gets
there.

The plugin draws the picture that way (`gb/ws/gb_video.c`,
`gb/ws/gb_asm.s`):

- **the list** (`ips_list`): the frame's list of line entries (an entry
  is done at line L and shows from row L+1) is made as always for the
  picture's rows, then turned around: the entries up to line N-2 stay
  (B's lines); the one for row N is done at B's last line, N-1, and
  those after it at A's lines, their line less N - all of these with N
  more in the screens' Y scroll, since A's line c shows row c+N. Two
  entries are always there and marked (bit 7 of the line). The line
  interrupt (`gb_line_entry_ips`) does at them what the two runs want:

  | entry at | does |
  |---|---|
  | B's line 1 | port 16h = N-1: this run ends there |
  | B's line N-1 | the sprite window opened, for A's sprites; then it waits for A's line 1 and writes port 16h = 158: that run is the console's own |

  The vertical blank (A's line 144) empties the sprite window for B and
  applies the first entry, row 0's.

  Patch 453 wrote port 16h = 158 from a third entry at A's line 0, the
  line after B's last. On the console that interrupt was lost (the one
  before it, a whole entry, takes most of a line; the simulator serves
  an interrupt at once): port 16h stayed at N-1, no line 144 came and so
  no vertical blank - the picture rolled, faster with the shorter run,
  and the plugin, which waits for the vertical blank, stopped. Since
  patch 454 nothing the frame's length needs is left to an interrupt
  that may be lost after B's line 1, and the line interrupt asks for
  the next entry's before it does its own work.
- **the sprites** (`ips_sprites`): the sprite table is read once a frame,
  so each sprite is there for both runs: one copy at its row for B, shown
  outside the sprite window only, and one N lines higher for A, shown
  inside it only. The sprite window is the Game Boy's picture while A is
  drawn and empty (X1 = X2 = FFh) while B is, so each copy is seen in
  its run alone. A sprite all above row N has only the first copy, one
  all under it only the second. B's copies are not cut at the picture's
  sides by the window: two columns of black sprites are put over them
  there (not when a bezel is shown - then a sprite half out of the
  picture is seen over the bezel in rows 0 to N-1).
- **the time** (`gbv_now_lines`): the lines since the start count both
  runs.

`host/gbrun.py`: `GBRUN_CFG=refresh,screen` starts the plugin with the
two settings, `GBRUN_KIT=1` writes the picture as the kit takes it
(`<out>-kit.ppm`).

## A list made before a change (patch 456)

A list is made for the frame as REFRESH and SCREEN are when it is made:
its marks' lines are that frame's. Patch 455 on the console: 50 HZ,
then 60 HZ in the menu with SCREEN: IPS - the picture stopped, half the
menu's and half the game's. A list made for 81 lines was waiting to be
shown; with it the short run was ended at line 40 and the entry that
puts port 16h back was at line 80, never met: no line 144, no vertical
blank. Each list now carries what it was made for (`made_split`,
`shown_split`), and one that is not the frame's of now is used for its
first entry only.

## gbcswan (patch 456)

The same, with what is its own: the lists are in the linear area's
segment D000h (`ips_list` works through the window `make_list` has
open; the interrupt reads them there); the sprites' table is the one
being made of its two (`ips_sprites` on `gbv_spr_back`, before it is
swapped in). No black
sprites at the picture's sides: the Color uses all eight sprite
palettes, none is left to make black - in the short run's rows a sprite
half out of the picture is seen over the border. The setting is pad[3]
of its settings' file (pad[2] is COLOR FIX there).

## Not done

- The other plugins (ggswan and its kin): SCREEN is gbswan's and gbcswan's.
- More than 128 sprites after the copies: the last ones are left out
  (the Game Boy has 40, the copies and the covers are 122 at most).
- An original screen with SCREEN: IPS shows the picture's two parts
  exchanged: the setting is for the kit.
