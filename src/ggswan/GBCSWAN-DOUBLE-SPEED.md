# gbcswan: which Color games switch to double speed

Measured 2026-12-08 on Gio's Color ROMs (136 with a Color header, from
three sets; duplicates counted once): each one run for 2,400 frames
(40 seconds) in PyBoy as a Game Boy Color, START and A pressed every two
seconds, and KEY1 (FF4Dh) bit 7 - the speed the CPU is at - read after
every frame. "First frame" counts the Color's boot animation (about 60
frames), so 60-90 means at once.

**101 of 136 switch to double speed, almost all at once and for good;
35 stay at normal speed** in those 40 seconds. A game listed as normal
could still switch later in play (not seen here); one listed as double
may not need the speed everywhere, but runs at it.

So double speed is not a corner case for this plugin: three games in
four run at 8 MHz from their first frame.

## Normal speed (35)

| game | header |
|---|---|
| Bomberman Quest (USA) (SGB Enhanced) (GB Compatible) | dual |
| Donkey Kong Land DX | CGB-only |
| Dragon Warrior I & II (USA) (SGB Enhanced) (GB Compatible) | dual |
| Dragon Warrior Monsters (USA, Europe) (SGB Enhanced) (GB Compatible) | dual |
| Dragon Warrior Monsters 2 - Cobi's Journey (USA) (SGB Enhanced) (GB Compatible) | dual |
| Dragon Warrior Monsters 2 - Tara's Adventure (USA) (SGB Enhanced) (GB Compatible) | dual |
| Enigma | CGB-only |
| Game & Watch Gallery 2 (USA, Europe) (SGB Enhanced) (GB Compatible) | dual |
| Game & Watch Gallery 3 (USA, Europe) (SGB Enhanced) (GB Compatible) | dual |
| Grandia - Parallel Trippers (Japan) [T-En by Adventurous Translations v1.03] | CGB-only |
| Harvest Moon 2 GBC (USA) (SGB Enhanced) (GB Compatible) | dual |
| Harvest Moon 3 GBC (USA) | CGB-only |
| Harvest Moon GBC (USA) (SGB Enhanced) (GB Compatible) | dual |
| Hungry Are Dead demo 3 | dual |
| Legend of the River King 2 (USA) | dual |
| Legend of the River King 2 (USA) (SGB Enhanced) (GB Compatible) | dual |
| Legend of the River King GBC (USA) (SGB Enhanced) (GB Compatible) | dual |
| Main Blow | CGB-only |
| Metal Walker (USA) (GB Compatible) | dual |
| Pokemon - Crystal Version (USA, Europe) (Rev 1) | CGB-only |
| Pokemon - Gold Version (USA, Europe) (SGB Enhanced) (GB Compatible) | dual |
| Pokemon - Silver Version (USA, Europe) (SGB Enhanced) (GB Compatible) | dual |
| Pokemon Bronze (v.1.23) | dual |
| Pokemon Coral Demo 2.2 | CGB-only |
| Pokemon Gold-97-v2.03 | CGB-only |
| Pokemon Kalos-crystal-2019-04-29 | CGB-only |
| Pokemon Perfect-crystal-complete | CGB-only |
| Pokemon Pinball (USA, Australia) (Rumble Version) (SGB Enhanced) (GB Compatible) | dual |
| Pokemon Polished-crystal-v2.2.0 | CGB-only |
| Power Quest (USA) (En,Fr,De,Es,It) (SGB Enhanced) (GB Compatible) | dual |
| Project S-11 (USA) | CGB-only |
| Revelations - The Demon Slayer (USA) (SGB Enhanced) (GB Compatible) | dual |
| Shin Megami Tensei Devil Children - Kuro no Sho (Japan) (SGB Enhanced) (GB Compatible) [T-En by Higsby & SpecialAgentApe v1.2] | dual |
| Super Mario Bros. Deluxe (USA, Europe) (Rev 2) | CGB-only |
| Tetris DX (World) (SGB Enhanced) (GB Compatible) | dual |

## Double speed (101)

| game | first frame | frames at double speed | header |
|---|---:|---:|---|
| Aliens - Thanatos Encounter (USA, Europe) | 75 | 96% | CGB-only |
| Alone in the Dark - The New Nightmare (USA) (En,Fr,Es) | 65 | 97% | CGB-only |
| Animorphs (USA) | 64 | 97% | CGB-only |
| Asterix & Obelix (Europe) (En,Fr,De,Es) | 72 | 97% | CGB-only |
| Azure Dreams (USA) (SGB Enhanced) (GB Compatible) | 828 | 65% | dual |
| Batman - Chaos in Gotham (USA) | 92 | 96% | CGB-only |
| Batman Beyond - Return of the Joker (USA) | 70 | 97% | CGB-only |
| Bionic Commando - Elite Forces (USA, Australia) | 75 | 96% | CGB-only |
| Blade (USA, Europe) | 73 | 96% | CGB-only |
| Blaster Master - Enemy Below (USA, Europe) (SGB Enhanced) (GB Compatible) | 64 | 97% | dual |
| Bomberman Max - Blue Champion (USA) | 359 | 85% | CGB-only |
| Bomberman Max - Red Challenger (USA) | 359 | 85% | CGB-only |
| Bugs Bunny - Crazy Castle 3 (USA, Europe) (GB Compatible) | 70 | 97% | dual |
| Bugs Bunny in - Crazy Castle 4 (USA) | 70 | 97% | CGB-only |
| Bust-A-Move Millennium (USA, Europe) | 81 | 96% | CGB-only |
| Classic Bubble Bobble (USA) (SGB Enhanced) (GB Compatible) | 69 | 97% | dual |
| Conker's Pocket Tales (USA, Europe) (En,Fr,De) (SGB Enhanced) (GB Compatible) | 64 | 97% | dual |
| Croc (USA, Europe) | 64 | 97% | CGB-only |
| Croc 2 (USA, Europe) | 72 | 97% | CGB-only |
| Crystalis (USA) | 90 | 96% | CGB-only |
| Dexter's Laboratory - Robot Rampage (USA, Europe) | 89 | 96% | CGB-only |
| Donald Duck - Goin' Quackers (USA) | 64 | 97% | CGB-only |
| Donald Duck - Quack Attack (Europe) (En,Fr,De,Es,It) | 64 | 97% | CGB-only |
| Donkey Kong Country (USA, Europe) (En,Fr,De,Es,It) | 99 | 95% | CGB-only |
| Donkey Kong Land 2 DX | 81 | 96% | CGB-only |
| Dragon Ball Z - Legendary Super Warriors (USA) | 64 | 97% | CGB-only |
| Dragon Warrior III (USA) | 83 | 96% | CGB-only |
| Driver - You Are the Wheelman (USA) (En,Fr,De,Es,It) | 81 | 96% | CGB-only |
| Elevator Action EX (Europe) (En,Fr,De,Es,It) | 89 | 96% | CGB-only |
| GBCspelunky | 184 | 92% | CGB-only |
| Gen the Carpenter (Japan) (SGB Enhanced) (GB Compatible) [T-En by PentarouZero v1.0] [n] | 64 | 97% | dual |
| Grand Theft Auto 2 (USA) | 68 | 97% | CGB-only |
| Gremlins - Unleashed (Europe) (En,Fr,De,Es,It,Pt) | 76 | 96% | CGB-only |
| Hamtaro - Ham-Hams Unite! (USA) | 65 | 97% | CGB-only |
| Hands of Time (USA, Europe) (En,Fr,De,Es,It,Nl) | 64 | 97% | CGB-only |
| Harry Potter and the Chamber of Secrets (USA, Europe) (En,Fr,De,Es,It,Nl,Pt,Sv,Da) | 80 | 96% | CGB-only |
| Harry Potter and the Sorcerer's Stone (USA, Europe) (En,Fr,De,Es,It,Nl,Pt,Sv,No,Da,Fi) | 80 | 96% | CGB-only |
| John Romero's Daikatana (Europe) (En,Fr,It) | 64 | 97% | CGB-only |
| Jungle Book, The - Mowgli's Wild Adventure (USA) (En,Fr,De,Es,It) | 64 | 97% | CGB-only |
| Kirby's Dream Land (DX Redone) | 69 | 97% | CGB-only |
| Kirby's Pinball Land DX | 64 | 97% | CGB-only |
| Legend of Zelda, The - Link's Awakening DX (USA, Europe) (Rev 2) (SGB Enhanced) (GB Compatible) | 64 | 97% | dual |
| Legend of Zelda, The - Oracle of Ages (USA, Australia) | 65 | 97% | CGB-only |
| Legend of Zelda, The - Oracle of Seasons (USA, Australia) | 65 | 97% | CGB-only |
| Lufia - The Legend Returns (USA) | 82 | 96% | CGB-only |
| Magi Nation (USA) | 65 | 97% | CGB-only |
| Magical Chase GB - Minarai Mahoutsukai Kenja no Tani e (Japan) [T-En by Gaijin Productions v1.00] | 67 | 97% | CGB-only |
| Mario Golf (USA) | 67 | 97% | CGB-only |
| Mario Tennis (USA) | 67 | 97% | CGB-only |
| Marla_and_the_Elemental_Rings | 67 | 97% | CGB-only |
| Mega Man Xtreme (USA, Europe) (GB Compatible) | 85 | 96% | dual |
| Mega Man Xtreme 2 (USA, Europe) | 66 | 97% | CGB-only |
| Metal Gear Solid (USA) | 64 | 97% | CGB-only |
| Metroid II - Color (ejrtq) v1.3 | 67 | 97% | CGB-only |
| Mickey's Racing Adventure (USA, Europe) (En,Fr,De,Es,It) | 64 | 97% | CGB-only |
| Mickey's Speedway USA (USA, Europe) (En,Fr,De,Es) | 64 | 97% | CGB-only |
| Mission - Impossible (USA) (En,Fr,Es) | 64 | 97% | CGB-only |
| Mobile Golf (Japan) [T-En by ProstatePunch & Darkshade & REON Dev Team & Marc_Max v1.1] [Vanilla Unlock] | 67 | 97% | CGB-only |
| Monkey Puncher (Europe) (SGB Enhanced) (GB Compatible) | 114 | 95% | dual |
| Monster Rancher Explorer (USA) | 64 | 97% | CGB-only |
| Motocross Maniacs 2 (USA) | 64 | 97% | CGB-only |
| Mr. Driller (USA) | 78 | 96% | CGB-only |
| Mr. Nutz (USA) (En,Fr,Es) | 64 | 97% | CGB-only |
| Pocket Bomberman (USA, Europe) (SGB Enhanced) (GB Compatible) | 194 | 91% | dual |
| Pokemon Card GB2 - GR Dan Sanjou! (Japan) | 70 | 97% | CGB-only |
| Pokemon Crystal Clear v2.5.1 Standard Version | 102 | 95% | CGB-only |
| Pokemon Prism | 83 | 96% | CGB-only |
| Pokemon Puzzle Challenge (USA, Australia) | 87 | 96% | CGB-only |
| Pokemon Red-plus-plus-v3.0.2 | 64 | 97% | CGB-only |
| Pokemon Trading Card Game (USA, Australia) (SGB Enhanced) (GB Compatible) | 70 | 97% | dual |
| Powa! | 69 | 97% | CGB-only |
| R-Type DX (USA, Europe) (GB Compatible) | 1488 | 38% | dual |
| Rayman (USA) (En,Fr,De,Es,It,Nl) | 64 | 97% | CGB-only |
| Rayman 2 (USA) (En,Fr,De,Es,It) | 66 | 97% | CGB-only |
| Rebound | 76 | 96% | CGB-only |
| Resident Evil Gaiden (USA) | 83 | 96% | CGB-only |
| Return of the Ninja (USA) | 69 | 97% | CGB-only |
| Ruby_&_Rusty_Demo | 67 | 97% | CGB-only |
| Shantae (USA) | 66 | 97% | CGB-only |
| Spawn (USA) | 64 | 97% | CGB-only |
| Street Fighter Alpha - Warriors' Dreams (USA) | 69 | 97% | CGB-only |
| Super Mario Land 2 DX | 73 | 96% | CGB-only |
| Super Mario Land DX | 73 | 96% | CGB-only |
| Super Robot Pinball (Japan) [T-En by Kurenaikurai & Luis16bits & Marc_max v1.0] | 98 | 95% | CGB-only |
| Survival Kids (USA) (SGB Enhanced) (GB Compatible) | 64 | 97% | dual |
| Survival Kids 2 - Dasshutsu!! Futago-Jima! (Japan) (SGB Enhanced) (GB Compatible) [T-En by Hattontown & NikcDC v0.9] | 64 | 97% | dual |
| Toki Tori (USA, Europe) (En,Ja,Fr,De,Es) | 683 | 71% | CGB-only |
| Tomb Raider (USA, Europe) (En,Fr,De,Es,It) | 65 | 97% | CGB-only |
| Tomb Raider - Curse of the Sword (USA, Europe) | 65 | 97% | CGB-only |
| Toy Story 2 (USA, Europe) | 71 | 97% | dual |
| Toy Story Racer (USA) | 74 | 96% | CGB-only |
| Turok - Rage Wars (USA, Europe) (En,Fr,De,Es) | 69 | 97% | CGB-only |
| Turok 2 - Seeds of Evil (USA, Europe) (En,Fr,De,Es) (GB Compatible) | 64 | 97% | dual |
| Turok 3 - Shadow of Oblivion (USA, Europe) (En,Fr,De,Es) | 66 | 97% | CGB-only |
| Wacky Races (USA) (En,Fr,Es) | 65 | 97% | CGB-only |
| Wario Land 3 (World) (En,Ja) | 71 | 97% | CGB-only |
| Wario Land II (USA, Europe) (SGB Enhanced) (GB Compatible) | 71 | 97% | dual |
| Warlocked (USA) | 65 | 97% | CGB-only |
| Wendy - Every Witch Way (USA, Europe) | 66 | 97% | CGB-only |
| Yu-Gi-Oh! - Dark Duel Stories (USA) | 69 | 97% | CGB-only |
| uCity | 80 | 96% | CGB-only |

The tool:  (PyBoy; not part of the build).
