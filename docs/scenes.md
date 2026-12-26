# Scenes, chapters and sub-chapters

The game is cut into scenes: one level's ground, props, characters and scripts,
loaded together. A scene has a number, which is what the debug menu, the debug
reports (`scene12-...`) and most comments in this project go by. The CHAPTERS
menu goes by chapter and sub-chapter instead. This page ties the two together
for the US release (SHA-1 `4cbadd3c4e0729dec46af64ad018050eada4f47a`).

There are 69 scene slots, 0 to 68. 56 hold a scene and 13 are empty.

## Where this comes from

* **Chapters and sub-chapters** are the CHAPTERS menu's own, in its order. A
  chapter's record (bank 8) names one event for each sub-chapter, the event that
  unlocks it and where a replay starts.
* **The event table** at `D_80087430` has 204 records of 0x14 bytes: a name
  pointer at +0 and the scene at +8. It gives each of those events its scene,
  and Rare's own names for 116 of the events, which is where
  the "Rare's event names" column comes from. They are development names and do
  not always match the menu.
* **Exits** are the scene's trigger volumes of kind 8 (bank 0C, child 5 of the
  scene's entry), whose mode byte is the scene they lead to. A scene that no
  sub-chapter starts in is given the chapter of the scenes it leads to and from.
* **Empty slots** have no level bundle (bank 04), or only a stub of one.

`scene_label` and `kSubChapters` in
[debug_menu.cpp](../src/enhancements/debug_menu/debug_menu.cpp) hold the same
chapter and sub-chapter data for the debug menu and the save list. Six scenes
(25, 39, 46, 61, 66 and 68) are placed by their exits and events alone, marked
\* below.

## Scene list

A sub-chapter is listed against the scene it starts in. Most carry on into
other scenes of the chapter, so a scene with none listed is still part of the
sub-chapters played through it.

| Scene | Chapter | Sub-chapters starting here | What it is | Rare's event names | Exits to |
| --- | --- | --- | --- | --- | --- |
| 0 (0x00) | WINDY | PRUNED, YEE HAA! | The bull field reached from the Poo Cabin | Bull Shitters | 44 |
| 1 (0x01) | BARN BOYS | MAD PITCHFORK, BARRY + CO, BUFF YOU | Inside the barn | Frankie Wants to Poke You!, Burn The Bats, Free Frankie ? ! !, Giant Haystack, Barn Flipper Cash | 12, 16 |
| 2 (0x02) | UGA BUGA | DRUNKEN GITS, PHLEGM, WORSHIP, BOMB RUN | Uga Buga's main cavern | Rock Rollin' Cavern, Sacrifice a Baby, Bronto Snot Head, Worship Me, BLOW UP THE CAVERN | 25, 49, 66, 67 |
| 4 (0x04) | IT'S WAR | THE ASSAULT, SOLE SURVIVOR, PEACE AT LAST! | The beach | Beach Assault Bloodbath, Beach Sail Away | 27 |
| 6 (0x06) | WINDY | MRS BEE, GREAT BALLS OF POO, WASPS' REVENGE, MR BARREL, IT'S WAR | Windy itself: the hill, the windmill and the paths to most other chapters. The Tediz briefing that opens IT'S WAR plays here | The Queen's lost her Home!, The Queen's lost her Home (again)!, Shoot The Beetles?, Open Poo Cabin, Poo Mountain Big Beetle, Roll And Rat Start, Roll And Rat?, The Experiment, A Red Squirrel | 7, 12, 19, 39, 41, 44, 53, 57, 65 |
| 7 (0x07) | BATS TOWER | MRS CATFISH, THE COMBINATION, BULLFISH'S REVENGE | The lake outside Bats Tower | Meet the Toff Catfish, Open The Safe, Crazy Dogfish Escapes | 6, 11, 18, 59 |
| 10 (0x0A) | BATS TOWER | PISSTASTIC, BRASS MONKEYS | The boiler room | Fire Imp Frenzy, Boiler Big Nuts Boss, Bowling Bollocks | 18 |
| 11 (0x0B) | BATS TOWER | BARRY'S MATE, COGS' REVENGE | Inside the tower | Cog Needs His Women, Pull The Dogfish In, The Vampire Bats Tower | 7 |
| 12 (0x0C) | BARN BOYS | MARVIN, SUNNY DAYS, SLAM DUNK | The farmyard | Feed Marvin, Meet King Bee, Sunflower Babe, Sunflower Babe Bounceable, Leap Of Faith | 1, 6, 59 |
| 14 (0x0E) | IT'S WAR | CHEMICAL WARFARE, THE TOWER | The tank's yard | Tank Blow Tunnel Door, A Tank Too Far | 28, 35, 40 |
| 16 (0x10) | BARN BOYS | HAYBOT WARS, FRYING TONIGHT | The arena under the barn | Terminator Haystack, Barn Arena Escape | 1 |
| 18 (0x12) | BATS TOWER | BLAST DOORS, CLANG'S LAIR | Inside the safe | Second Safe Lock Intro, Open The Blast Doors, Miners helmet, Inside Safe Cash | 7, 10, 23 |
| 19 (0x13) | IT'S WAR | POWER'S OFF, TNT | The dock where IT'S WAR opens | Electric Eel, Blast the wreckage | 6, 59 |
| 20 (0x14) | UGA BUGA | RAPTOR FOOD, BUGA THE KNUT | The arena | Dining Dino, Bugga the Knut, Meet The Ugga Babe | 25 |
| 23 (0x17) | BATS TOWER |  | Clang's lair | Through The Clang's Domain | 10, 18 |
| 24 (0x18) | none |  | The Panther King's throne room: the opening cutscenes and the game over | Introduction, Ha Ha Ha Your Dead |  |
| 25 (0x19) | UGA BUGA \* |  | Stone Faced Island, between The Bluff, the cavern and the arena | Stone Faced Island | 2, 20, 55 |
| 26 (0x1A) | MULTIPLAYER |  | MULTI: HEIST, and the deathmatch map THE VAULT | MP Heist |  |
| 27 (0x1B) | IT'S WAR |  | The lift tunnel off the beach | Lift Tunnel | 4, 30 |
| 28 (0x1C) | IT'S WAR | SAVING PRIVATE RODENT | The canyon | Execute Private Rodent?, Saved Private Rodent, Parachute Lock, Canyon End Tediz | 14, 38 |
| 29 (0x1D) | none |  | The title: the Cock and Plucker and its menus |  |  |
| 30 (0x1E) | IT'S WAR |  | The flame tunnel | Flame Tunnel | 27, 47 |
| 33 (0x21) | none |  | The intro after the boot logos (the N64 logo) | LogoScreen |  |
| 34 (0x22) | none |  | Gregg's lesson after the first death | First Death |  |
| 35 (0x23) | IT'S WAR | LITTLE GIRL, THE EXPERIMENT, COUNTDOWN | The Tower: the periscope, the Little Girl and the countdown | Up Periscope, War Boss, War Boss Countdown | 27 |
| 36 (0x24) | MULTIPLAYER |  | MULTI: TANK | MP Tank Battle |  |
| 37 (0x25) | none |  | The boot logos |  |  |
| 38 (0x26) | IT'S WAR |  | The machine gun nest | Machine Gun Nest, Annihilation | 28, 47 |
| 39 (0x27) | WINDY \* |  | Inside the wasps' hive | Bee Cavern Deep Strike, Bee Cavern Deep Strike Return | 6 |
| 40 (0x28) | IT'S WAR |  | The tank's acid tunnel | Tank Acid Tunnel | 14 |
| 41 (0x29) | HUNGOVER | SCAREDY BIRDY, PAN HANDLED, GARGOYLE | Where Conker wakes: the scarecrow and the training | Training - Scarecrow, Training - Jumping, Training - Frying Pan, Training - The Baddie, Training - Waterfall Cash, The Table Problem | 6, 46, 59, 65 |
| 43 (0x2B) | MULTIPLAYER |  | MULTI: BEACH | MP Beach |  |
| 44 (0x2C) | WINDY | POO CABIN, SEWAGE SUCKS | The Poo Cabin | Enter Poo Cabin, Leave Poo Cabin | 0, 6 |
| 45 (0x2D) | MULTIPLAYER |  | MULTI: TOTAL WAR (WAR and deathmatch) | MP War |  |
| 46 (0x2E) | HUNGOVER \* |  | The Pan Handled key room, where Conker learns to use the frying pan |  | 41 |
| 47 (0x2F) | IT'S WAR | CASUALTY DEPT. | The casualty department | Medical Mayhem | 38 |
| 48 (0x30) | MULTIPLAYER |  | MULTI: COLORS (WAR and deathmatch) | MP Beach War |  |
| 49 (0x31) | UGA BUGA | ROCK SOLID | The Rock Solid club | Rock Solid, Rock Solid Roll Rock, Rock Solid Cash, MEET WEASEL BOSS | 2 |
| 50 (0x32) | UGA BUGA | MUGGED | The lava race | Ugga Lava Race Start, Ugga Lava Race | 20, 68 |
| 51 (0x33) | MULTIPLAYER |  | MULTI: RACE | MP Volcano |  |
| 52 (0x34) | MULTIPLAYER |  | MULTI: the deathmatch map BUNKER | MP Tunnels |  |
| 53 (0x35) | SLOPRANO | CORN OFF THE COB, SWEET MELODY, U-BEND BLUES | Inside Poo Mountain | Poo Sweetcorn Teeth, Poovarotti Sings, Poovarotti Flush, Rocky Gets Berri | 6, 44, 55, 59 |
| 54 (0x36) | HEIST | ENTER THE VERTEX | The bank's lobby | The Vertex (TM) | 57 |
| 55 (0x37) | SLOPRANO | THE BLUFF | The way out of Poo Mountain, guarded by the weasels | WEASEL POO SCAM | 25, 53 |
| 56 (0x38) | HEIST |  | A cutscene room (Rare's "Blade Boardroom") | Blade Boardroom |  |
| 57 (0x39) | HEIST |  | The bridge and the bank's entrance | Bank Entrance, Is That Bridge Safe | 6, 54, 59 |
| 58 (0x3A) | HEIST |  | The bank vault | Bank Vault | 64 |
| 59 (0x3B) | HEIST | THE WINDMILL'S DEAD | Windy after the windmill is destroyed | Windmill Exploded | 7, 12, 41, 44, 53, 57 |
| 60 (0x3C) | SPOOKY | COUNT BATULA, ZOMBIES, MR BARREL | Count Batula's house | Count Batula, Zombie Fest, Haunted Barrel Roll | 61 |
| 61 (0x3D) | SPOOKY \* |  | Between the graveyard and Count Batula's house |  | 60, 65 |
| 63 (0x3F) | MULTIPLAYER |  | MULTI: RAPTOR, and the deathmatch map TEMPLE | MP Raptor |  |
| 64 (0x40) | HEIST | THE VAULT, END CUTSCENE | The last room: the alien fight and the ending | End Arena, Fight The Alien (no suit), Fight The Alien, End of Game Cutscene and Credits | 58 |
| 65 (0x41) | SPOOKY | MR DEATH | The graveyard | Horror Intro, Zombie Grave Shoot | 41, 61 |
| 66 (0x42) | UGA BUGA \* |  | A small link between the cavern, scene 67 and scene 68 |  | 2, 67, 68 |
| 67 (0x43) | UGA BUGA | SACRIFICE | The egg chamber | HATCH THE EGG, GET BABY DINO TO CAVERN, FIND UGGA HAT, THROW BOMB IN NEST | 2, 66 |
| 68 (0x44) | UGA BUGA \* |  | A link between scene 66 and the lava race |  | 50, 66 |

## Chapters and their sub-chapters

In the CHAPTERS menu's order. The event is the bit in the event flags that
unlocks the sub-chapter (`func_1509D08C` tests it), and the scene is where a
replay of it starts.

| Chapter | Sub-chapter | Event | Rare's event name | Starts in scene |
| --- | --- | --- | --- | --- |
| HUNGOVER | SCAREDY BIRDY | 0 | Training - Scarecrow | 41 |
|  | PAN HANDLED | 4 | Training - Jumping | 41 |
|  | GARGOYLE | 6 | Training - The Baddie | 41 |
| WINDY | MRS BEE | 10 | The Queen's lost her Home! | 6 |
|  | POO CABIN | 117 | Enter Poo Cabin | 44 |
|  | PRUNED | 132 | Bull Shitters | 0 |
|  | YEE HAA! | 133 | (unnamed) | 0 |
|  | SEWAGE SUCKS | 120 | Leave Poo Cabin | 44 |
|  | GREAT BALLS OF POO | 28 | Poo Mountain Big Beetle | 6 |
|  | WASPS' REVENGE | 11 | The Queen's lost her Home (again)! | 6 |
|  | MR BARREL | 39 | Roll And Rat? | 6 |
| BATS TOWER | MRS CATFISH | 69 | Meet the Toff Catfish | 7 |
|  | BARRY'S MATE | 85 | The Vampire Bats Tower | 11 |
|  | COGS' REVENGE | 81 | Cog Needs His Women | 11 |
|  | THE COMBINATION | 70 | Open The Safe | 7 |
|  | BLAST DOORS | 75 | Second Safe Lock Intro | 18 |
|  | CLANG'S LAIR | 77 | Miners helmet | 18 |
|  | PISSTASTIC | 134 | Fire Imp Frenzy | 10 |
|  | BRASS MONKEYS | 135 | Boiler Big Nuts Boss | 10 |
|  | BULLFISH'S REVENGE | 73 | (unnamed) | 7 |
| BARN BOYS | MARVIN | 45 | Feed Marvin | 12 |
|  | MAD PITCHFORK | 60 | Frankie Wants to Poke You! | 1 |
|  | SUNNY DAYS | 54 | Meet King Bee | 12 |
|  | BARRY + CO | 61 | Burn The Bats | 1 |
|  | BUFF YOU | 65 | Giant Haystack | 1 |
|  | HAYBOT WARS | 67 | Terminator Haystack | 16 |
|  | FRYING TONIGHT | 68 | Barn Arena Escape | 16 |
|  | SLAM DUNK | 59 | Leap Of Faith | 12 |
| SLOPRANO | CORN OFF THE COB | 122 | Poo Sweetcorn Teeth | 53 |
|  | SWEET MELODY | 123 | Poovarotti Sings | 53 |
|  | U-BEND BLUES | 124 | Poovarotti Flush | 53 |
|  | THE BLUFF | 126 | WEASEL POO SCAM | 55 |
| UGA BUGA | DRUNKEN GITS | 87 | Rock Rollin' Cavern | 2 |
|  | SACRIFICE | 102 | HATCH THE EGG | 67 |
|  | PHLEGM | 94 | Bronto Snot Head | 2 |
|  | WORSHIP | 96 | Worship Me | 2 |
|  | ROCK SOLID | 107 | Rock Solid | 49 |
|  | BOMB RUN | 98 | BLOW UP THE CAVERN | 2 |
|  | MUGGED | 130 | Ugga Lava Race Start | 50 |
|  | RAPTOR FOOD | 113 | Dining Dino | 20 |
|  | BUGA THE KNUT | 114 | Bugga the Knut | 20 |
| SPOOKY | MR DEATH | 166 | Horror Intro | 65 |
|  | COUNT BATULA | 169 | Count Batula | 60 |
|  | ZOMBIES | 171 | Zombie Fest | 60 |
|  | MR BARREL | 173 | Haunted Barrel Roll | 60 |
| IT'S WAR | IT'S WAR | 197 | (unnamed) | 6 |
|  | POWER'S OFF | 158 | Electric Eel | 19 |
|  | TNT | 159 | Blast the wreckage | 19 |
|  | THE ASSAULT | 138 | Beach Assault Bloodbath | 4 |
|  | SOLE SURVIVOR | 139 | (unnamed) | 4 |
|  | CASUALTY DEPT. | 164 | Medical Mayhem | 47 |
|  | SAVING PRIVATE RODENT | 147 | Execute Private Rodent? | 28 |
|  | CHEMICAL WARFARE | 154 | Tank Blow Tunnel Door | 14 |
|  | THE TOWER | 155 | A Tank Too Far | 14 |
|  | LITTLE GIRL | 161 | Up Periscope | 35 |
|  | THE EXPERIMENT | 162 | War Boss | 35 |
|  | COUNTDOWN | 163 | War Boss Countdown | 35 |
|  | PEACE AT LAST! | 141 | Beach Sail Away | 4 |
| HEIST | THE WINDMILL'S DEAD | 42 | Windmill Exploded | 59 |
|  | ENTER THE VERTEX | 177 | The Vertex (TM) | 54 |
|  | THE VAULT | 182 | Fight The Alien | 64 |
|  | END CUTSCENE | 199 | End of Game Cutscene and Credits | 64 |

The chapters are not played one after another: WINDY's sub-chapters are played
in between the other chapters', so a chapter in the menu is a place more than a
stretch of the game. Three things to keep in mind:

* IT'S WAR's first sub-chapter starts in scene 6, which is WINDY's.
* HEIST's first, THE WINDMILL'S DEAD, starts in scene 59, a second copy of
  Windy for after the windmill is destroyed. It leads to six of the scenes
  that scene 6 does (7, 12, 41, 44, 53 and 57).
* SPOOKY's graveyard (scene 65) is entered from scene 41, which is HUNGOVER's,
  and from scene 6.

## Scenes outside the chapters

| Scenes | What they are |
| --- | --- |
| 37, 33, 29 | The boot logos, the intro and the title, in that order |
| 24, 34 | Cutscene scenes: the throne room, and Gregg's lesson after the first death |
| 56 | A cutscene room with no exits, which the debug menu files under HEIST |
| 26, 36, 43, 45, 48, 51, 52, 63 | The MULTI maps |

The MULTI maps come from the game's map table, 13 records of 10 bytes at
`0x800AB68E` (just before the team records at `D_800AB710`), each starting with
its scene:

| Records | Scenes | Rare's event names | Menu |
| --- | --- | --- | --- |
| 0 to 2 | 26, 36, 63 | MP Heist, MP Tank Battle, MP Raptor | HEIST, TANK, RAPTOR |
| 3 to 7 | 45, 52, 48, 26, 63 | MP War, MP Tunnels, MP Beach War, MP Heist, MP Raptor | The deathmatch maps in the skull's order: TOTAL WAR, BUNKER, COLORS, THE VAULT, TEMPLE |
| 8 | 43 | MP Beach | BEACH |
| 9, 10 | 45, 48 | MP War, MP Beach War | WAR: TOTAL WAR and COLORS |
| 11, 12 | 51, 51 | MP Volcano | RACE, one record for each of its two races |

Scenes 26, 36, 43, 45, 48 and 63 have been seen in play under those menu
names. BUNKER (52) and RACE (51) are from the table: 52 sits second in the
deathmatch run, where the skull has BUNKER, and 51 is the only map left for
RACE and has two records, as RACE has two entries in its menu.

## Empty slots

None of the 13 has a level (bank 04 holds nothing for it, or the 374-byte stub
that the boot logos, scene 37, use) or a script, but several keep other data:
a scene header (bank 15), scene records (bank 0C: entrances, trigger volumes,
pickups), character placements (0E), props (0B), actor paths (10) and a nav
graph (19). What each was is read from that. Characters are named as the
object inspector names their models.

| Slot | What the ROM still has | What it was |
| --- | --- | --- |
| 62 | 12 entrances, 30 pickups of the kinds the MULTI maps 45, 48 and 52 have, a 186-node nav graph (only scenes 50 and 63 have a larger one), 9 props, 8 of them exactly where scene 60's are. No header | A MULTI map set in Count Batula's house (scene 60's level), cut. Its entrances stand on that level's floors: the hall, a corridor, the garden, an upstairs room |
| 17 | Four brutes (model 8), a model 60, two props, two entrances, an 18-node nav graph, and an exit to scene 18 by its entrance 1. No header | An earlier Clang's lair. Scene 23 is the only real scene that leads to scene 18's entrance 1, and it does so just past its own entrance 0, as slot 17 does |
| 15 | Ten brutes in a cluster, two raptors and Buga the Knut, a raptor and Buga exactly where scene 20 has them, and a model 46, which no real scene places | A test copy of the Uga Buga arena (scene 20) |
| 42 | Eight Uga Bugas (six of them about 900 above the other two), four entrances at the corners of a floor some 3,300 across, a 9-node nav graph, area triggers over the whole of it | An arena with cavemen, for four players by its entrances. No real level fits its positions |
| 22 | The tank (model 40), an entrance behind it and four small triggers | A tank test |
| 3 | A TNT imp, two brutes and three catfish at different heights, one entrance, a path | A small test with Bats Tower's fish. No real level fits its positions |
| 13 | One character (model 32, which the farmyard has 16 of), an entrance and a path | Not worked out |
| 21 | One entrance, 3,449 up | Not worked out. Scene 28's canyon is the only real level that reaches that high there |
| 8 | The stub level, an entrance at the origin and one trigger | Nothing |
| 5, 32 | The stub level and a default header | Nothing |
| 9, 31 | A default header | Nothing |

Bank 00 also has 69 entries, but it is not scene data: its entries are sprite
art (flowers, reeds, a tree stump).

### Loading them

LOAD SCENE in the debug menu ([enhancements.md](enhancements.md#debug-menu))
changes to any slot. A slot loaded as itself has no level, and seven of them
crash the game: slots 13, 15, 17, 42 and 62 while loading, 3 and 9 just
after. Slots 5, 8 and 32 show Conker alone at the origin, 21 shows him in
pieces, 22 shows nothing, and 31 goes straight on to scene 34.

LEVEL FROM loads a real scene with the slot's contents in place of its own,
which is how the slots above were looked at:

| Slot | LEVEL FROM | What shows |
| --- | --- | --- |
| 62 | 60 | Conker at the slot's entrance in Count Batula's house (entrances 0, 3, 6 and 9 were tried) |
| 15 | 20 | The arena, with a raptor beside Conker |
| 17 | 23 | Conker in the water of Clang's lair. The level is the later one, so the slot's positions do not line up with it, and entrance 1 drops him out of it (to scene 34) |
| 22 | 14 | Loads, but the slot's entrance is not on that level's ground |
| 42 | 20 | Loads, with nothing of the arena in view |
| 21 | 28 | Crashes while loading |
| 13 | 12 | Crashes while loading |
| 3 | 7 | Crashes while loading |

Each of these was run once, entered from scene 12.

The level loader (`func_150031EC`) loads scene 0's bundle for a scene number
of 69 or more.
