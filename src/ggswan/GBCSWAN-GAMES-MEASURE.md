# gbcswan: how much CPU each Game Boy Color game needs

Measured on 136 Color ROMs from Gio's three sets (duplicates of the same
dump merged, DMG-only files and Pokémon Red hacks left out; Kirby Tilt 'n'
Tumble is missing: the measuring emulator has no MBC7).

## Method

A local instrumented copy of Walnut-CGB (not in the repo), real speed, 2400 frames, START
pressed every two seconds and A one second later, figures from frame 600.
Per frame:

- **work**: SM83 machine cycles executed outside HALT, minus wait loops.
  A wait loop is a backward jump of at most 64 bytes whose iteration wrote
  nothing below FF00h (LY/STAT/flag polling, delay loops, DIV-based RNG
  waits). gbswan skips the polling kind (s_wait_*), and any wait loop is
  elastic: with less CPU it just turns fewer times.
- **p90**: the 90th-percentile frame.
- **svbk**: SVBK (FF70) bank changes per frame (blocking issue G).
- **hdma**: HDMA/GDMA starts over the run; **hb** those in HBlank mode.
- **sp**: where the stack sits (C = C000-CFFF, D = D000-DFFF, H = HRAM).

The full-speed threshold is Fable's estimate for gbcswan: about **9,400
SM83 M-cycles of work per 59.7 Hz frame**, whatever the speed bit says
(a normal frame is 17,556, a double-speed one 35,112).

Classes:

- **A**: p90 within 9,400: full speed, even in busy frames.
- **B**: average within 9,400, p90 above: full speed most of the time,
  slowdowns in busy scenes.
- **C**: about 70-100% speed. **D**: 50-70%. **E**: under 50%.

## Limits

- Only the first ~40 seconds with blind input: many games are still in
  their intro, title or first menu. Gameplay can cost more (or less).
- A game that never sleeps and waits with a loop that writes memory or is
  longer than 64 bytes (a main loop that calls a routine while it waits)
  counts as fully busy. Where p90 sits at the frame ceiling (marked `ceil`)
  the work figure is an upper bound, not a measurement.
  Pokémon Gold/Silver/Crystal, Dragon Warrior I&II/Monsters, the River King
  games are in that case: their real cost is probably lower.
- The 9,400 threshold is itself an estimate (DRC cost per SM83 cycle
  measured on DMG games); the classes move with it.

## Summary

| class | games | of which double speed |
|---|---|---|
| A | 36 | 27 |
| B | 36 | 29 |
| C | 29 | 18 |
| D | 18 | 11 |
| E | 17 | 17 |

## A: full speed

| game | speed | work | p90 | svbk/frame | hdma | hb | sp |
|---|---|---|---|---|---|---|---|
| Legend of Zelda, The - Oracle of Ages | 2x | 312 | 317 | 0.0 | 0 | 0 | C |
| Legend of Zelda, The - Oracle of Seasons | 2x | 312 | 317 | 0.0 | 0 | 0 | C |
| uCity | 2x | 820 | 1101 | 0.0 | 0 | 0 | C |
| Conker's Pocket Tales | 2x | 1847 | 2465 | 0.0 | 4362 | 0 | C |
| Warlocked | 2x | 1935 | 2158 | 0.0 | 3668 | 0 | H |
| Toki Tori | 2x | 2320 | 2541 | 0.3 | 378 | 226 | C |
| Animorphs | 2x | 2464 | 5019 | 0.1 | 0 | 0 | C |
| Metal Walker | 1x | 2529 | 2798 | 0.0 | 0 | 0 | D |
| Yu-Gi-Oh! - Dark Duel Stories | 2x | 2566 | 5351 | 0.1 | 22 | 0 | C |
| Super Mario Land DX | 2x | 2713 | 5409 | 0.0 | 0 | 0 | C |
| Project S-11 | 2x | 3081 | 6346 | 0.6 | 555 | 0 | C |
| Bust-A-Move Millennium | 2x | 3174 | 3313 | 1.9 | 12 | 0 | C |
| Game & Watch Gallery 2 | 1x | 3330 | 7553 | 0.0 | 5 | 0 | C |
| Mission - Impossible | 2x | 3574 | 8219 | 2.0 | 0 | 0 | H |
| Rebound | 2x | 3676 | 3435 | 0.0 | 1421 | 0 | D |
| Bomberman Quest | 1x | 3678 | 6175 | 0.0 | 0 | 0 | D |
| Legend of Zelda, The - Link's Awakening DX | 2x | 4390 | 6141 | 2.2 | 0 | 0 | D |
| Pokemon Prism | 2x | 4409 | 6614 | 0.0 | 0 | 0 | C |
| Donkey Kong Land DX | 1x | 4507 | 8880 | 5.4 | 0 | 0 | C |
| Tetris DX | 1x | 4528 | 6086 | 0.0 | 0 | 0 | D |
| Powa! | 2x | 4614 | 5457 | 0.0 | 0 | 0 | D |
| Metroid II - Color (ejrtq) v1.3 | 2x | 4692 | 6286 | 0.0 | 0 | 0 | D |
| Mr. Nutz | 2x | 4896 | 7535 | 3.9 | 0 | 0 | o |
| Marla_and_the_Elemental_Rings | 1x | 4936 | 5210 | 0.0 | 0 | 0 | D |
| Kirby's Dream Land (DX Redone) | 2x | 4942 | 6940 | 0.0 | 0 | 0 | H |
| Monster Rancher Explorer | 2x | 5034 | 5245 | 0.0 | 0 | 0 | D |
| Wario Land II | 2x | 5130 | 6939 | 0.2 | 0 | 0 | C |
| Harvest Moon 2 GBC | 1x | 5467 | 6172 | 0.0 | 0 | 0 | D |
| Dragon Ball Z - Legendary Super Warriors | 2x | 5650 | 8365 | 0.0 | 92 | 0 | H |
| Harvest Moon 3 GBC | 1x | 5770 | 7042 | 0.0 | 1 | 0 | C |
| Super Mario Bros. Deluxe | 2x | 5818 | 8380 | 6.6 | 4382 | 0 | C |
| Harvest Moon GBC | 1x | 5871 | 6546 | 0.0 | 0 | 0 | D |
| Mega Man Xtreme 2 | 2x | 5999 | 7386 | 2.9 | 254 | 0 | C |
| Pokemon Card GB2 - GR Dan Sanjou! | 2x | 6042 | 7002 | 12.7 | 0 | 0 | C |
| Gremlins - Unleashed | 2x | 6066 | 8470 | 3.7 | 110 | 54 | C |
| Super Mario Land 2 DX | 2x | 6763 | 9331 | 2.4 | 0 | 0 | o |

## B: full speed most of the time

| game | speed | work | p90 | svbk/frame | hdma | hb | sp |
|---|---|---|---|---|---|---|---|
| Revelations - The Demon Slayer | 1x | 2314 | 10433 | 0.0 | 0 | 0 | C |
| Hands of Time | 2x | 3742 | 20550 | 0.7 | 341 | 0 | C |
| Toy Story 2 | 2x | 4410 | 20034 | 3.1 | 248 | 248 | C |
| Game & Watch Gallery 3 | 1x | 4478 | 10421 | 0.0 | 6 | 0 | C |
| Magi Nation | 2x | 5197 | 13267 | 4.1 | 0 | 0 | C |
| Survival Kids 2 - Dasshutsu!! Futago-Jima! [T-En by Hattontown & NikcDC v0.9] | 2x | 5879 | 9800 | 0.0 | 0 | 0 | C |
| Asterix & Obelix | 2x | 5997 | 10744 | 0.0 | 0 | 0 | D |
| Classic Bubble Bobble | 2x | 6073 | 13126 | 0.0 | 0 | 0 | H |
| Aliens - Thanatos Encounter | 2x | 6241 | 32948 | 27.4 | 263 | 0 | C |
| Grandia - Parallel Trippers [T-En by Adventurous Translations v1.03] | 1x | 6265 | 17428 ceil | 4.4 | 710 | 0 | C |
| Kirby's Pinball Land DX | 2x | 6425 | 17554 | 0.0 | 0 | 0 | C |
| Turok 2 - Seeds of Evil | 2x | 6439 | 15180 | 0.0 | 0 | 0 | D |
| Wario Land 3 | 2x | 6589 | 11747 | 4.5 | 2 | 0 | C |
| Blaster Master - Enemy Below | 2x | 6678 | 15103 | 0.0 | 0 | 0 | o |
| Dragon Warrior Monsters 2 - Tara's Adventure | 1x | 6718 | 13012 | 0.1 | 1 | 0 | D |
| Dragon Warrior Monsters 2 - Cobi's Journey | 1x | 6718 | 12942 | 0.1 | 1 | 0 | D |
| Pokemon Pinball (Rumble Version) | 1x | 6813 | 13128 | 0.0 | 0 | 0 | D |
| Super Robot Pinball [T-En by Kurenaikurai & Luis16bits & Marc_max v1.0] | 2x | 7071 | 17512 | 19.8 | 1641 | 0 | C |
| Pokemon Trading Card Game | 2x | 7162 | 15917 | 0.0 | 0 | 0 | D |
| Survival Kids | 2x | 7239 | 9918 | 0.3 | 0 | 0 | C |
| Donkey Kong Land 2 DX | 2x | 7318 | 12595 | 1.9 | 0 | 0 | D |
| Mickey's Racing Adventure | 2x | 7332 | 15656 | 1.9 | 782 | 15 | C |
| Shin Megami Tensei Devil Children - Kuro no Sho [T-En by Higsby & SpecialAgentApe v1.2] | 1x | 7377 | 16216 | 0.0 | 0 | 0 | C |
| Resident Evil Gaiden | 2x | 7438 | 11171 | 1.0 | 1384 | 19 | C |
| Spawn | 2x | 7535 | 13124 | 0.0 | 56 | 56 | C |
| Main Blow | 2x | 7553 | 17558 | 0.0 | 0 | 0 | C |
| Batman - Chaos in Gotham | 2x | 7668 | 9698 | 0.9 | 1246 | 0 | H |
| Driver - You Are the Wheelman | 2x | 7819 | 21064 | 0.0 | 0 | 0 | H |
| Hamtaro - Ham-Hams Unite! | 2x | 8183 | 10523 | 4.0 | 1277 | 0 | H |
| Turok 3 - Shadow of Oblivion | 2x | 8292 | 14550 | 5.0 | 12916 | 0 | C |
| Mega Man Xtreme | 2x | 8445 | 11145 | 0.4 | 0 | 0 | D |
| John Romero's Daikatana | 2x | 8892 | 13084 | 6.8 | 2173 | 0 | C |
| Mario Golf | 2x | 8924 | 14740 | 5.0 | 1878 | 0 | C |
| Jungle Book, The - Mowgli's Wild Adventure | 2x | 9075 | 17911 | 19.6 | 209 | 0 | C |
| Mario Tennis | 2x | 9216 | 10000 | 4.1 | 629 | 0 | C |
| Bugs Bunny - Crazy Castle 3 | 2x | 9245 | 21451 | 0.0 | 0 | 0 | D |

## C: about 70-100%

| game | speed | work | p90 | svbk/frame | hdma | hb | sp |
|---|---|---|---|---|---|---|---|
| Pokemon Coral Demo 2.2 | 1x | 10007 | 17564 ceil | 0.4 | 76 | 38 | C |
| Rayman | 2x | 10041 | 17763 | 25.2 | 212 | 0 | C |
| Croc 2 | 2x | 10109 | 19980 | 2.3 | 129 | 0 | H |
| Lufia - The Legend Returns | 2x | 10124 | 19426 | 14.2 | 820 | 0 | C |
| Pokemon Polished-crystal-v2.2.0 | 1x | 10131 | 17587 ceil | 0.2 | 78 | 39 | C |
| Alone in the Dark - The New Nightmare | 2x | 10476 | 17556 | 12.0 | 5 | 0 | C |
| Crystalis | 2x | 10525 | 28006 | 15.4 | 3714 | 0 | C |
| Monkey Puncher | 2x | 10681 | 13570 | 0.0 | 0 | 0 | D |
| Street Fighter Alpha - Warriors' Dreams | 2x | 10698 | 16725 | 2.1 | 3489 | 54 | C |
| R-Type DX | 2x | 10852 | 35092 ceil | 0.0 | 0 | 0 | H |
| Mobile Golf [T-En by ProstatePunch & Darkshade & REON Dev Team & Marc_Max v1.1] [Vanilla Unlock] | 2x | 10998 | 17713 | 5.5 | 980 | 0 | C |
| Donald Duck - Goin' Quackers | 2x | 11218 | 17785 | 21.0 | 151 | 0 | C |
| Donald Duck - Quack Attack | 2x | 11218 | 17785 | 21.0 | 151 | 0 | C |
| Gen the Carpenter [T-En by PentarouZero v1.0] [n] | 2x | 11365 | 18742 | 0.0 | 359 | 0 | D |
| Azure Dreams | 2x | 11611 | 24086 | 0.0 | 0 | 0 | D |
| Pokemon Crystal Clear v2.5.1 Standard Version | 1x | 12201 | 18049 ceil | 0.3 | 72 | 36 | C |
| Rayman 2 | 2x | 12204 | 24839 | 26.4 | 511 | 0 | C |
| Pokemon Bronze (v.1.23) | 1x | 12312 | 17568 ceil | 0.0 | 0 | 0 | D |
| Bugs Bunny in - Crazy Castle 4 | 2x | 12385 | 29906 | 3.7 | 275 | 0 | C |
| Pokemon - Crystal Version | 1x | 12421 | 17575 ceil | 0.1 | 96 | 48 | C |
| Pokemon Perfect-crystal-complete | 1x | 12421 | 17575 ceil | 0.1 | 96 | 48 | C |
| Pokemon Kalos-crystal-2019-04-29 | 1x | 12423 | 17575 ceil | 0.1 | 96 | 48 | C |
| Bionic Commando - Elite Forces | 2x | 12465 | 31510 | 26.8 | 3293 | 0 | H |
| Pokemon Gold-97-v2.03 | 1x | 12467 | 17570 ceil | 0.1 | 84 | 42 | C |
| Power Quest | 1x | 12684 | 16763 | 0.0 | 0 | 0 | C |
| Metal Gear Solid | 2x | 12823 | 20698 | 26.9 | 406 | 0 | C |
| Pokemon - Gold Version | 1x | 12918 | 17570 ceil | 0.0 | 0 | 0 | D |
| Pokemon - Silver Version | 1x | 12918 | 17570 ceil | 0.0 | 0 | 0 | D |
| Donkey Kong Country | 2x | 13130 | 23339 | 9.9 | 2030 | 1598 | H |

## D: about 50-70%

| game | speed | work | p90 | svbk/frame | hdma | hb | sp |
|---|---|---|---|---|---|---|---|
| Elevator Action EX | 2x | 13503 | 24061 | 0.0 | 4168 | 0 | C |
| Mickey's Speedway USA | 2x | 13538 | 28901 | 6.5 | 3542 | 0 | C |
| Batman Beyond - Return of the Joker | 2x | 13895 | 33257 | 5.7 | 1157 | 0 | C |
| Ruby_&_Rusty_Demo | 2x | 14045 | 28388 | 0.0 | 0 | 0 | D |
| Tomb Raider | 2x | 14078 | 20274 | 1.9 | 0 | 0 | C |
| Magical Chase GB - Minarai Mahoutsukai Kenja no Tani e [T-En by Gaijin Productions v1.00] | 2x | 14388 | 19562 | 5.8 | 778 | 0 | C |
| Hungry Are Dead demo 3 | 1x | 14622 | 17519 ceil | 0.0 | 0 | 0 | D |
| Tomb Raider - Curse of the Sword | 2x | 14913 | 20406 | 1.9 | 0 | 0 | C |
| Mr. Driller | 2x | 14926 | 21275 | 0.0 | 59332 | 0 | C |
| Dexter's Laboratory - Robot Rampage | 2x | 14974 | 26705 | 0.0 | 4216 | 0 | C |
| Legend of the River King GBC | 1x | 16129 | 16864 | 0.0 | 0 | 0 | D |
| Dragon Warrior I & II | 1x | 16215 | 16813 | 0.0 | 0 | 0 | D |
| Pokemon Puzzle Challenge | 2x | 16269 | 24160 | 21.8 | 32578 | 0 | C |
| Dragon Warrior Monsters | 1x | 16946 | 17247 ceil | 0.0 | 0 | 0 | D |
| Legend of the River King 2 | 1x | 17069 | 17210 ceil | 0.0 | 0 | 0 | D |
| Legend of the River King 2 | 1x | 17069 | 17210 ceil | 0.0 | 0 | 0 | D |
| Enigma | 1x | 17443 | 17552 ceil | 0.0 | 0 | 0 | D |
| Motocross Maniacs 2 | 2x | 18349 | 24971 | 1.4 | 3208 | 0 | C |

## E: under 50%

| game | speed | work | p90 | svbk/frame | hdma | hb | sp |
|---|---|---|---|---|---|---|---|
| Grand Theft Auto 2 | 2x | 18993 | 35665 ceil | 0.0 | 0 | 0 | C |
| Turok - Rage Wars | 2x | 19384 | 34701 ceil | 3.6 | 3516 | 0 | C |
| Wacky Races | 2x | 19522 | 24917 | 0.6 | 21852 | 21299 | C |
| Toy Story Racer | 2x | 19868 | 34024 | 6.0 | 6327 | 6327 | C |
| Croc | 2x | 22663 | 33675 | 7.8 | 54 | 0 | D |
| Pokemon Red-plus-plus-v3.0.2 | 2x | 25697 | 35223 ceil | 6.9 | 30 | 0 | D |
| GBCspelunky | 2x | 27528 | 27722 | 152.7 | 2188 | 0 | D |
| Harry Potter and the Sorcerer's Stone | 2x | 29226 | 35029 ceil | 32.1 | 388 | 0 | C |
| Harry Potter and the Chamber of Secrets | 2x | 30407 | 34854 ceil | 46.2 | 899 | 0 | C |
| Shantae | 2x | 32271 | 34706 ceil | 71.8 | 3809 | 1216 | C |
| Dragon Warrior III | 2x | 33262 | 34284 ceil | 9.3 | 163 | 0 | C |
| Pocket Bomberman | 2x | 33321 | 35352 ceil | 0.0 | 0 | 0 | H |
| Return of the Ninja | 2x | 33493 | 34960 ceil | 0.0 | 966 | 0 | C |
| Wendy - Every Witch Way | 2x | 33802 | 34390 ceil | 18.8 | 9237 | 1937 | C |
| Bomberman Max - Red Challenger | 2x | 34404 | 35509 ceil | 0.9 | 0 | 0 | H |
| Bomberman Max - Blue Champion | 2x | 34432 | 35509 ceil | 0.8 | 0 | 0 | H |
| Blade | 2x | 34885 | 35323 ceil | 0.0 | 293 | 0 | D |

## Memory notes

- SVBK changes: 77 games change the WRAM bank at all, 56 at least once a frame, 33 five or more times a frame (Shantae 72, GBCspelunky 153, Harry Potter 2 46). A copy-on-switch SVBK (about 20,500 host cycles a switch, some 40% of a frame) only suits the games that switch less than once a frame; the 56 that switch every frame need banks mapped, not copied.
- Stack in D000-DFFF (the switchable bank): 38 games; the stack must follow SVBK there.
- HDMA in HBlank mode: 19 games.
