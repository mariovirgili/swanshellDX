# IPSTEST

A test for the console: what the screen shows when the frame is made
longer than the WonderSwan's own 159 lines, as the plugins' REFRESH
setting does (`src/ggswan/ws/refresh.h`) - and whether a frame of 60 or
50 Hz can be had on a console with an IPS screen kit, where the plugins'
way moves the picture down.

`IPSTEST.wsc` (made by `make`): start it from the menu like a game. Power off to leave.

The picture is a grid with each row's number (00 to 17) at both sides, a
dark line along the very top and the very bottom, four black squares
moving across it, and in the middle three numbers: the mode, its frames
a second, the wait (see mode 3).

| key | does |
|---|---|
| X2 (X right) / X4 (X left) | next / previous mode |
| Y1 (Y up) / Y3 (Y down) | the wait, one more / one less |

| mode | frame | what it is |
|---|---|---|
| 0 | 75 Hz | the console's own 159 lines |
| 1 | 60 Hz | 201 lines, port 17h at 197: the plugins' 60 Hz |
| 2 | 50 Hz | 239 lines, port 17h at 235: the plugins' 50 Hz |
| 3 | 60 Hz | split: 159 + 41 lines |
| 4 | 50 Hz | split: 159 + 81 lines |
| 5 | 60 Hz | 201 lines, port 17h left at 155 |

What to look at in each mode: whether rows 00 to 17 are all there and in
their place, with the dark lines at the top and the bottom; whether the
squares cross the whole picture in one piece and move evenly; whether
anything flickers.

The split modes (`src/main.c` says how): the frame is the console's own
159 lines and a short run of 41 or 81 more, so that the line the screen
takes for a frame's start is still four lines before a first line. The
picture's first 41 (81) lines are drawn in the short run and the rest
after it, and the squares (sprites) are drawn twice, each copy shown in
its own run only. The wait moves the moment the change between the runs
is written, should a line be torn where they meet - under row 05's first
line in mode 3, row 10's in mode 4; at 0, the default, none was seen.

Seen on a SwanCrystal with a HiSpeedido IPS kit: modes 1, 2 and 5 show
the picture moved down by the lines added, 3 and 4 show it whole and in
its place. gbswan's VIDEO > SCREEN: IPS is modes 3 and 4.

Use modes 3 and 4 on a console with an IPS kit. On an original screen
they are not meant to work, and a frame with an even count of lines is
said not to be good for an LCD: a look, not minutes.

## Building

    make

with the Wonderful toolchain (`/opt/wonderful`), as the menu.
