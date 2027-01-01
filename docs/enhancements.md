# Enhancements

What this port adds to the original game. Each one is on by default unless
it says otherwise, and the `CONKER_*` environment variable it names turns it
off for a run. The summary is in the [README](../README.md#enhancements).

## Display options

The OPTIONS page of the title menu has volume, controls and GRAPHICS rows
under the sound setting. GRAPHICS (A, or left or right) opens a page of nine
rows, from WINDOWED to FRAME INTERPOLATION, drawn the same way in the order
below; B goes back to OPTIONS.

* VOLUME, from OFF to 100% in steps of 10%, stopping at either end. It turns
  down what the game plays (the sound effects, music and speech together),
  so it holds in every mode, multiplayer included. Each step is about the
  same change in loudness (the gain is the square of the setting, so 50% is
  about 6 dB down). It is kept in `conker-recomp-data/audio.cfg`; full
  volume is the default. `CONKER_DUMP_AUDIO` still records the game's own
  output at full volume.

* CONTROLS: A (or left or right) opens the controls page over OPTIONS, the
  same page as the [debug menu's CONTROLS](#debug-menu): each controller's
  buttons and keys, INVERT AIM, CAMERA, SWIMMING and FLYING, STICK AIM,
  MOUSE AIM and INVERT MOUSE AIM. It takes OPTIONS' place and the title
  scene goes on behind it, as behind OPTIONS; B goes back. Not online, where
  only your game would stop reading the pad and drawing OPTIONS while it is
  open.

* WINDOWED, BORDERLESS or FULL SCREEN. Full screen (the default) and
  borderless both cover the screen; borderless is a window the size of the
  screen, which switches to and from other windows more quickly.
* 4:3 or WIDESCREEN. Widescreen widens the view to the shape of the window
  or screen instead of stretching the picture: the window becomes 16:9
  (384x216 for each multiple), and covering the screen the picture takes the
  display's own shape (16:9, 16:10 or ultrawide). The HUD and menus stay in
  the middle, and the circle wipe that opens and closes a scene covers the
  whole width. It is one setting for the window and the full screen,
  widescreen by default (a `display.cfg` from before, with one for each,
  keeps the shape of the mode it was left in). The game decides what to draw
  for the widened view too, so the level, props and characters at the sides are not left
  out as they were past the edges of its 4:3 view
  (`CONKER_WIDESCREEN_CULLING=0` keeps the 4:3 choice); the tiled sky gets
  vertex buffers big enough for the extra tiles. The metal frame of the
  turret's first-person view reaches the sides, its plates carrying on with
  more bolts (in 4:3 too it closes the pixel of scene the game leaves past
  each end). The countdown timer hung on chains (over the bomb in the
  little girl's room, for one) moves out to the right side, so its chain
  runs off the edge as it does in 4:3. Every view of a multiplayer split screen is widened alike
  (tools/patches/rt64-split-screen-wide.patch). A view's own fades, the circle wipe when a player dies and
  the rocket launcher's scope cover its widened width too; the wipe's circle
  stays centred on its player and its black stops at the view's edge. Each
  view's HUD (score, ammo, radar and the aiming reticle) stays centred in its
  widened view, so the reticle is over the view's middle. In the
  intro, Conker is not drawn while he waits for his cue just past the edge of
  the 4:3 view, and after the first death the microphone Gregg throws away is
  not drawn once it lands there. Behind the pause menu the paused scene stays widescreen, but
  sharp: the game blurs only the 4:3 middle of the frame, so that blur is
  skipped in widescreen. Switching between the window and full screen while
  paused keeps the paused picture as it was, fitted to the new size; the new
  resolution and shape apply once you carry on.
* The resolution: how large the game's 292x216 picture is rendered, in whole
  multiples from 292x216 (1x). In a window it is the window's size, up to
  the largest that fits the display, which is also the default (1460x1080,
  5x, on a 2560x1440 display). Covering the screen it goes up to the first
  multiple that covers the screen's height (2044x1512, 7x, on 1440 lines, the
  default). Widescreen widths are shown in widescreen. Sizes are in pixels,
  also on a high-density (scaled) display, where the game draws at the
  screen's full pixel density.
  Covering the screen the picture is scaled to fill it, so a lower
  resolution fills it with larger pixels; a window keeps the picture at its
  own size in the middle, which only shows once it is resized by hand. (An
  earlier FILL SCREEN / CENTERED row is gone; `window_fill` and
  `screen_fill` lines in display.cfg are ignored.)
* ANTIALIASING OFF, 2X, 4X or 8X, or SUPERSAMPLING. The first four are
  multisample anti-aliasing, which softens the stair steps along the edges
  of the level, characters and props at almost no cost; only the sample
  counts the graphics card can draw with are offered (2X and 4X on Apple
  silicon). The samples are spread over the whole pixel in the standard
  pattern (tools/patches/rt64-wide-msaa.patch; RT64 bunched them in one
  quarter of it, which left an edge one blended pixel per step), but with
  four samples an edge still has only three shades between its two sides,
  so it is subtle. SUPERSAMPLING renders at twice the resolution, with 4X
  as well, and averages each 2x2 block down to the chosen size, which
  smooths every edge, and shimmering texture detail too, far more. It costs
  about four times the GPU work: in a 1920x1080 window on an M1 Pro at 60
  fps with frame interpolation, 104 pictures a second were shown instead of 115 and input
  took about 12 ms longer to show; three times the resolution was too much
  (47 game frames a second). RT64 lined a downsampled picture up for its
  native size, which moved a supersampled one up to a few pixels to the left
  with a dark column at the right; tools/patches/rt64-supersampling.patch
  leaves it in place. On Metal the multisample resolve skipped the GPU fences
  the downsample waits on, so the downsample sometimes read the previous
  frame in places (flicker, older pictures in blocks);
  tools/patches/plume-metal-resolve-fence.patch makes it wait. Each choice
  switches at once (a short pause while RT64 remakes its frame buffers).
  Until a choice is made the default is 4X, or 2X on a GPU without 4X, and
  OFF on a software renderer or one without programmable sample positions
  (which RT64 needs for multisampling); display.cfg only gets an
  `antialiasing=` line once one is chosen (a count the graphics card cannot
  draw with becomes the most below it), and the terminal says which is in
  use at the start (`anti-aliasing 4x (default 4x, ...)`).
* SHARP TEXT or ORIGINAL TEXT: the [sharper text](#sharper-text) and
  [menus](#sharper-menus), or the game's own. It switches at once and is on
  by default.
* DISTANT DETAIL ON (the default) or OFF: how the ground and walls look as
  they get further away. OFF is how the console drew it: the game swaps
  their textures for smaller copies Rare made, picked for the N64's 240
  lines, so the ground turns blurry a few steps away. ON picks those copies
  for the window's resolution.

  With a texture pack, ON does not use those smaller copies at all. RT64
  makes smaller levels of the pack's own full-detail PNG in memory and draws
  the world with them, filtered anisotropically, so the ground keeps its
  detail at a shallow angle without flickering as you walk
  (`tools/patches/rt64-png-mipmaps.patch`). This covers PNGs of at least
  16x16 whose sides divide by four; DDS packs keep their own levels. A cutout
  gets two smaller levels only, so it does not thin out far away. The levels
  add about a third to the pack's memory. If the game started with this off,
  turning it on loads the packs again once.

  Saved in display.cfg as `sharp_distance=`, the setting's first name; the
  debug menu's DEBUG VIEW has the same switch.
* TEXTURE PACKS (the default) or N64 TEXTURES: whether the
  [texture packs](#texture-packs) in `conker-recomp-data/texture_packs` are
  used, to compare a pack with the game's own textures in place. The
  sharper text, menus and button pictures stay either way. Each switch loads
  the packs again, so a big pack takes a moment. Saved in display.cfg as
  `texture_packs=`; the debug menu's DEBUG VIEW PACKS row is the same switch.
* FRAME RATE: 30 FPS (the original, and the default, since not every machine
  holds 60) or 60 FPS ([60 fps](#60-fps)). Kept in
  `conker-recomp-data/frame_rate.cfg`. Not online, where the session plays at
  the host's frame rate.
* FRAME INTERPOLATION ON or OFF (the default): pictures drawn between the
  game's frames, up to the display's refresh rate
  ([frame interpolation](#frame-interpolation)). Kept in the same file.

The window and the screen-covering modes each keep their own resolution,
shape and fill. F11, Cmd+Enter, Alt+Enter or Ctrl+Cmd+F switch between the
window and the last screen-covering mode. The choices are kept in
`conker-recomp-data/display.cfg`, not in the game's save, so the OPTIONS
saved to EEPROM are unchanged. `CONKER_DISPLAY=windowed`, `borderless` or
`fullscreen` overrides the mode for one run, `CONKER_DISPLAY_OPTIONS=0`
hides the rows (the volume row too, leaving the volume as it was set), and `CONKER_ORIGINAL_SIZE=1` opens the original 960x720
window (in points) instead.

## Skip to the title menu

L at any point during the boot logos or the intro fades to black and then
into the GAME 1 menu, skipping the title scene's opening (the clock and the
Cock and Plucker) too. On an N64, Start only skips the intro after about
five seconds and after the reset button, and the title scene needs another
press. `CONKER_SKIP_INTRO=1` skips without a press; `CONKER_SKIP_INTRO=0`
keeps the original behaviour, where the intro cannot be skipped after a cold
boot.

## Skip any cutscene

On an N64, L only skips a cutscene already watched, and some, such as the
whole opening of a new game, not at all. Here L skips them all, the first
time too, except the game's ending and the short game over film, which keep
the game's own rules: the ending plays in full, as the credits only follow
once it has run to its end, and L or A as the game over film starts goes to
the title menu. Skipping any part of the opening goes on to where Conker
wakes up, its own skip target in the game's data (about 45 seconds into a
new game instead of 7 minutes). `CONKER_SKIP_CUTSCENES=0` keeps the original
rules.

## SAVE and LOAD in the pause menu

Two signs sit under the lever, LOAD below QUIT and SAVE below CONT.... Push
down from the sign above, or use the stick's down-left and down-right
diagonals, and press A. SAVE saves the game where Conker stands, and LOAD,
or starting that save from the title menu, puts him back on that spot,
facing the same way, with the camera put back where it looked once it has
settled behind him: the same direction, distance and pitch, and the game's
camera kept at that distance. Quitting
from the pause menu keeps the spot too. The spot is kept in
`conker_us.resume` next to the save; a checkpoint reached later takes over
as usual. The game's own save only records finished events, so the spot
also keeps the scene as it was: the game's own tables of characters, scene
objects, triggers and event progress, copied whole (so a gate a conversation
opened stays open, a conversation that plays once does not play again, and a
count a character keeps is kept), the players' records (so the lives count
is kept; loading a save otherwise starts it again), the variables of the
event scripts running, and the swarms of bees in scene 12, where each one
was and what it flew after (so a swarm already led to the sunflower stays
there, and one following Conker goes on following him), what a script has
left B doing for Conker away from any B pad and how long he has left drunk
(so after drinking at Rock Solid he is still drunk: he hiccups and staggers,
and B pees), what he holds (the Uzis, handed back the way the Heist's
script hands them over, so he still carries them into the Vertex elevator),
and which of the Vertex lobby's laser emitters are on (the game makes them
again at a load with only the row by the door lit).
A cutscene the scene starts by itself while a spot saved outside a cutscene
is being put back is not played: the scene's entry cutscene, long seen in
the saved game, would
otherwise play again (in the Vertex lobby, the metal detector and the whole
shootout, leaving Conker back at the door with the lasers off and no B pads).
Each character is
put back over the same character, found by the number the scene gives it,
since a scene does not always fill its character slots in the same order;
characters the game had brought in while playing (scene 6's three wasps) are
brought in again, and ones it had taken away are taken away. Each scene
object is put back over the one with its own index, so a pickup taken before the save, which a fresh load makes again, does not
stop the rest of the table (a gate) from being put back. The checkpoint the
save restarts from is kept too: starting a scene as the game is started
would otherwise take the entrance the spot came in by as the checkpoint's. A
save made during a cutscene (a debug report can be) keeps the scene as the
cutscene found it, and the cutscene plays again from its start.
Words in those tables that hold memory addresses belong to the run of the
game that made them and are left as they are. The file is JSON. Neither
sign is offered when replaying a chapter, where the game does not save. The signs are lettered with Rare's own letters, cut from
the game's other green signs in your ROM. `CONKER_PAUSE_SAVE=0` turns them
off.

Every save made this way is also kept as its own snapshot in
`saves/snapshots/`, named after the scene number and when it was made
(`scene12-20261020-143205.bin` with a matching `.resume`). LOAD still starts
the latest save; to go back to an earlier one, copy its two files over
`conker_us.bin` and `conker_us.resume` while the game is closed, or load it
from the debug menu. `CONKER_SAVE_SNAPSHOTS=0` stops keeping them.

## EXIT GAME

A way to close the game from inside it, for a player with only a pad, or in
full screen, where the window's close button is out of reach. On the title
menu, while the room turns between GAME 1, MULTI, OPTIONS and CHAPTERS,
Start opens a menu instead of the corner (A still opens the corner): RESUME
and EXIT GAME. Up and down choose; A on RESUME, B or Start closes the menu.
A on EXIT GAME asks EXIT GAME? with NO chosen; right picks YES, and A on YES
closes the game (A on NO, B or Start takes the question back). The room does
not turn while the menu is up. From play, the pause menu's QUIT goes back to
the title first.

The game closes exactly as when its window is closed: nothing is saved that
was not saved already, and the next start shows no notice of a crash. It is
not offered online, where the session's window (the debug menu's key) has
LEAVE THE SESSION, or the window can be closed. `CONKER_QUIT_GAME=0` leaves
Start as the game has it; the debug menu's ENHANCEMENTS page can switch it
too.

## Debug menu

Both of a pad's sticks pressed in together (L3 and R3 on a PlayStation pad), or the `` ` `` key, opens
it anywhere: in play, in the pause menu, on the title and the game's other
menus, and in cutscenes. In play it is the game's pause with its own page in
place of the lever, PAUSED and the HUD, so the game stops as it does for the
pause menu. Where the pause cannot open, the menu stops the game itself with
the same pause flag (the world, the cutscene and the sound stop; the screen's
own menu waits underneath). The game reads no buttons while it is open, nor
after it closes until they are let go. It closes with B, Start or the same
button. Up and down choose a row, A or left and right change it, B goes back:

* DEBUG VIEW: a page of what is drawn to look into the game:
  * SHOW FPS: the frames the game draws per second, in the top left corner
    (`CONKER_SHOW_FPS=1` starts with it on).
  * SHOW POSITION: the scene, Conker's X, Y and Z and his facing, and the
    camera's yaw and pitch, under the frame rate during play. Angles are in
    degrees, and facing and yaw share their zero (+Z) and direction (towards
    +X), so walking away from the camera they agree. The first page shows them
    too, and opening the menu prints them in the terminal, with the camera's
    position, the point it looks at and its forward vector.
  * INSPECT: for telling exactly which model or object has a problem. With it
    on (or `CONKER_INSPECT=1` from the start) the mouse cursor shows, and what
    is under it is tinted cyan and named under the other overlay lines: an
    actor with its index, model number and model name (from the decomp's model
    registry), an attachment with its parent actor, a prop with its index in
    the prop table, an object of a layer (grass and other effects) with the
    callback that drew it, a 2D sprite tile by its resource number (and, for
    the menus' signs, which sign and tile: `SPRITE GAME1 1/3 (2011)`), or else
    the game function that drew it
    (LEVEL for the terrain, `FUNC 1515D6D0`, ...), then the display list it came from, its
    triangle count, its texture hash and, for an actor or prop, where it is. A
    left click picks it out: every part of it pulses magenta (for the level,
    every part with the same texture), and the terminal gets a full report
    (scene, tag, display list, the command that drew it and its vertices,
    combiner, texture hash, and for an actor its table address, model, kind and
    position, for a prop its position and record). A right click lets it go.
    Texture transparency is not known, so a cut-out (a grass sprite's clear
    parts) covers what is behind it: the mouse wheel steps through everything
    under the cursor, front to back (shown as 2/3), until the mouse moves. Text
    is never picked. RT64 build only; see
    `src/enhancements/object_inspector/object_inspector.cpp`.
  * AA: the GRAPHICS page's ANTIALIASING row (OFF, 2X, 4X, SUPERSAMPLING), to
    compare them in play. A or left and right step it; the picture changes
    when the menu closes, since the renderer keeps its settings while the
    pause menu shows its copy of the last frame.
  * PACKS: the GRAPHICS page's TEXTURE PACKS row, ON or OFF.
  * DISTANT DETAIL: the GRAPHICS page's row of that name, ON or OFF.
* ENHANCEMENTS: every enhancement that can be switched while the game
  runs, each ON or OFF, starting as its `CONKER_*` variable set it: SHARP
  TEXT (the sharper text and menus), WIDESCREEN,
  WIDESCREEN CULLING, SKIP INTRO, SKIP CUTSCENES, PAUSE SAVE AND LOAD, EXIT
  GAME, SAVE SNAPSHOTS, SURROUND DEFAULT, MP CHARACTERS, MORE BOTS, FULL DETAIL, DRAW
  DISTANCE, HAPTICS, ADAPTIVE TRIGGERS, CONSISTENT CONTROLS, SLOW ZOOM AIM (the
  CONTROLS page's, here only until the game is closed), PAD BUTTONS,
  60 FPS, FRAME INTERPOLATION, MY VIEW (online: only your own
  view and sounds, see docs/online-play.md) and UNCENSORED, in a list like LOAD REPORT's
  (nine rows at a time, scrolling). A or left and right switch the chosen one.
  SHARP TEXT and WIDESCREEN are the OPTIONS rows' settings and are kept in
  `display.cfg` as those rows keep them (a new shape applies once the game
  carries on); the rest last until the game is closed, and a debug
  report records them as they are. Each acts the next time the game comes to
  it: SKIP INTRO only during the boot logos and the intro, PAUSE SAVE AND
  LOAD at the next pause, SURROUND DEFAULT only when the game finds no saved
  options. The tiled sky's
  room is set when a scene starts, so WIDESCREEN CULLING switched on in a
  scene may leave out sky tiles at the sides until the next one. The OPTIONS
  page's own rows (`CONKER_DISPLAY_OPTIONS`) and the debug menu are not
  switched here.
* CONTROLS: for each controller (CONTROLLER 1 PAD, CONTROLLER 1 KEYBOARD,
  then 2 to 4, left and right choose; the line under it says what kind of
  pad holds it):
  * INVERT AIM: the stick aims the N64's way round, pushed up to aim down,
    wherever [consistent controls](#consistent-controls) aim it (R's look,
    the slingshot, the guns, scopes, mounted guns and the tank's gun).
    With CONSISTENT CONTROLS off the stick aims that way anyway.
  * INVERT CAMERA: the right stick turns the view the other way, pushed left
    to turn right. A tank's turret and the mouse keep theirs.
  * INVERT SWIMMING: under water, the stick pushed up dives, as on the N64.
  * INVERT FLYING: as the bat, the stick pushed up dives, as on the N64.
  * STICK AIM, from 25% to 200% in steps of 25, left and right, stopping at
    either end: how fast the stick aims (a sight, a gun, R's look, the
    slingshot, a mounted gun), not how fast it turns the view. 100% is the
    default. The game turns no faster than with the stick all the way over, so
    above 100% it only gets there with less tilt; below, aiming is finer and
    slower. The right stick is scaled as it goes into the record while it aims,
    so online each player keeps their own and the games stay alike.
  * MOUSE AIM, from 25% to 400% (25, 50, 75, 100, 125, 150, 175, 200, 250,
    300, 400), left and right, stopping at either end: how fast the captured
    mouse aims (R, the slingshot, a scope or a mounted gun). Turning the
    camera stays at 0.15 degrees a pixel. 200% is the default.
    `CONKER_MOUSE_SENSITIVITY` (a scale, 2 for 200%) sets it for one run.
  * INVERT MOUSE AIM: the same for controller 1's mouse.
  * SLOW ZOOM AIM, on by default: aiming slows down as a sight zooms in (see
    [consistent controls](#consistent-controls)). One setting for every
    controller. Off, a zoomed sight aims at the N64's speed. Online the
    host's is used, and yours is back after the session.
  * A row for each of the game's buttons (A, B, Z, START, L, R, the D-pad,
    C-UP, C-DOWN, C-LEFT and C-RIGHT, which are the right stick pushed that
    way and turn the view, and GRENADE IN MULTI, Triangle or Y) with the pad's
    controls that press it. A, then a press on that controller's pad (a
    button, a trigger or the right stick pushed one way), or for the
    keyboard a key, maps it, taking it off any other button; R adds another (so B can be both Square and
    Circle again); Z leaves the button unmapped; L puts that button's
    controls back as they were, taking them off any other. The hints name
    these as your pad has them (Cross, R1, R2, L1 on a PlayStation pad).
    Nothing pressed for five seconds, or Back (`` ` `` for the keyboard),
    leaves it as it was. Back and the guide button are never mapped, nor
    `` ` `` (the debug menu), Esc (lets the mouse go), Cmd and Alt, or the
    mouse's buttons.
  * For the keyboard, after the buttons: STICK UP, DOWN, LEFT and RIGHT (W,
    S, A and D), WALK (Shift, the stick half way) and ZOOM IN and OUT (R and
    T), mapped the same way. RESET BUTTONS puts the controller's
    back as in the README's table.
  All are kept in `conker-recomp-data/input.cfg` (`map1=a:a;b:x,b;...`,
  `keys=a:44;...` by SDL scancode, `invert_aim1=1`, `invert_camera1=1`,
  `invert_swimming1=1`, `invert_flying1=1`, `invert_mouse_aim=1`,
  `slow_zoom_aim=0`).
  The debug menu itself reads controller 1 and the keys as the README's
  table has them, so it can always be steered back. The button pictures in the menus and
  speech bubbles show what each button is mapped to (any Xbox or
  PlayStation control: face buttons, shoulders, triggers, stick clicks, the
  D-pad (a PlayStation pad's arrow key, an Xbox pad's whole D-pad), Menu or
  Options, Share or the touchpad, paddles, the right stick, or any key),
  drawn again when the mapping changes; a button left unmapped shows Rare's
  N64 picture. The B pads on the ground show a Square (or E) only while B is
  still Square (or E). Online and in replays the mapped buttons and the
  INVERT rows go with each player's input, so each machine keeps its own.
* MODS: the mods in `conker-recomp-data/mods`, on and off. A new mod starts
  off, and the page says to turn on only mods from people you trust. Mods
  load when the game starts, so after a change RESTART TO APPLY starts it
  again. See [modding.md](modding.md).
* TELEPORT: X, Y, Z, FACING and CAMERA YAW, set to where Conker is and
  changed with left and right by STEP (1, 10, 100 or 1000; held, they keep
  changing). GO puts him there facing that way, and the camera where it
  looks along CAMERA YAW at him, as far away as it was: the same view as the
  numbers on screen, to the hundredth of a degree, for repeating what
  someone saw. The camera's pitch is the game's own for that spot (it keeps
  the camera at the height it wants), so it is shown and recorded but not
  set. RESET TO CURRENT sets the values back to where he is and how he and
  the camera face, REMEMBER keeps the values shown in
  `conker-recomp-data/debug_spots.txt` (one line each: `scene x y z angle
  facing camera-yaw camera-pitch`) and shows what it kept, and SPOTS lists
  those of the scene being played with their facing, yaw and pitch; A on one
  puts him there. Teleports stay within the scene.
* LOAD SNAPSHOT: the snapshots in `saves/snapshots/`, newest first. A makes
  the chosen one the save, as copying its files over `conker_us.bin` and
  `conker_us.resume` would, and starts it where it was saved, as LOAD does.
  Progress since the last snapshot is not kept.
* SAVE DEBUG REPORT: for reporting an issue. Makes a folder in
  `conker-recomp-data/debug_reports/`, named after the scene and the time,
  with `report.json` and a save of the game as it is at that moment
  (`save.bin`, `save.resume`). The JSON has the build (`git describe` of the
  commit it was built from), the scene and entrance, Conker's position and
  facing, the camera (position, look-at point, forward vector, yaw, pitch),
  every enhancement (`id`, `name`, `on`, its `CONKER_*` `variable` and its
  `options` as values), the settings that go with them (display, texture
  packs, controller, frame rate, `display.cfg`), every installed mod (`id`,
  `version` and whether it was `on` as the game started), the computer (operating
  system, CPU, memory, GPU and graphics API, display size; nothing that
  names the computer or its user), the `CONKER_*` variables set (a path
  keeps only its file name), and what save is in the folder. The save is
  made by the game's own save routine into a copy: the player's save is not
  changed, and no snapshot is made. Where the game does not save (a chapter
  replayed from CHAPTERS), there is no save.
* LOAD REPORT: the reports, newest first; A starts a report's save where and
  as it was made, Conker's facing and the camera included. It works from the
  title menu too, so a report is a few seconds from starting the game
  (`CONKER_SKIP_INTRO=1` skips the intro). Reports can come
  from anyone, so one is checked first and refused, with the reason on
  screen and in the log, unless: its files are regular files (no links) of
  the right sizes (`save.bin` exactly 2048 bytes), `report.json` is a
  version 1 report with a scene, entrance and position in range, and
  `save.resume` is a well-formed resume file (the points and their scene
  state, within its limits) that starts with the report's slot and
  matches the JSON's slot, save number, scene and position. A report from
  another build is loaded, and the log says so. The save is played on a
  copy, `saves/debug/<report>.bin`, until the game is closed, so the
  player's own save is not touched (saves made meanwhile go to the copy).
* LOAD SCENE: a SCENE number, 0 to 68, with its chapter beside it, and an
  ENTRANCE; GO has the game change to that scene as one of its own exits
  would (`func_1501C730`), keeping Conker and the game's progress as they
  are. Only in a game of your own (not on the title, in MULTI or online).
  It is for looking around, the slots that hold no scene included (they say
  EMPTY SLOT): seven of those crash the game loaded as they are. LEVEL FROM
  names a real scene to load instead, with the slot's contents in place of
  its own (its entrances, triggers, pickups, characters, props, paths and
  nav graph, and no scripts), to see what a slot without a level still
  holds; CHARACTERS OFF leaves the characters out. What each slot holds and
  which scene suits it is in [scenes.md](scenes.md#empty-slots).

The settings last until the game is closed. `CONKER_DEBUG_MENU=0` turns it off.

## Surround by default

With no saved options (a new save file), the OPTIONS menu's sound setting is
surround instead of stereo. The game keeps its options in EEPROM next to the
saved games, so a sound setting chosen and saved from that menu stays as it
was. `CONKER_SURROUND_DEFAULT=0` keeps the stereo default.

## Uncensored

**UNCENSORED is experimental and off by default.** Some replacement words
may sound different from the surrounding voice, feel rushed or cut off early.
Turn UNCENSORED off to hear the original US audio.

UNCENSORED restores bleeped speech across the US game's story scenes,
in-game character reactions and multiplayer taunts. It also restores the
censored words in subtitles.

* The dialogue pack contains 43 audio edits across 22 streams. The generated
  words fit the original timing so lip-sync stays intact. The game reads the
  rest of each line from your ROM.
* The subtitles are the game's own texts. Each run of censor symbols is
  replaced by its word as the bubble opens (`src/enhancements/uncensored/subtitle_words.inc`).
* The sound bank restores 21 short voice clips, including character
  reactions, combat shouts and multiplayer taunts. The game applies the
  changed frames from `assets/uncensored/samples.cup` as it reads the ROM.
* In Barry + Co, a bat call replaces the looping censor tone. Other sound
  effects continue to play normally.

Online, the host's UNCENSORED setting applies to everyone because subtitles
and sound samples change game memory. If the host enables it, every player
needs the word files. Leaving the session restores your own setting.

The words ship as files beside the game, not inside it, because their AI
models' licenses allow only non-commercial use (`assets/uncensored/NOTICE.md`):
an `uncensored` folder next to the executable, or in the app's
`Contents/Resources` on macOS. The build and the packages put it there;
without it, UNCENSORED stays off and the log says why.

It is off by default: UNCENSORED on the debug menu's ENHANCEMENTS page, or
`CONKER_UNCENSORED=1`. `tools/uncensored/` rebuilds the words and the
subtitle table (docs/diagnostics.md, "Uncensored"); docs/uncensored-audio.md
explains how the words were made.

## Every multiplayer character

MULTI's character choice has every character the cheat codes unlock, without
typing them on the CHEATS page: the Caveman (EATBOX), Conker (WELLYTOP), Neo
Conker (EASTEREGGSRUS), the Sergeant and the Tediz Leader
(RUSTYSHERIFFSBADGE), the Weasel henchmen (CHINDITVICTORY), the Zombies and
Villagers (BEEFCURTAINS) and Gregg (BILLYMILLROUNDABOUT). Those seven cheats
are entered once a frame, so switched on in the debug menu they hold at once;
switched off, the ones it entered go again and the ones typed stay. Online,
the host's setting holds for everyone in the match.
`CONKER_MP_CHARACTERS=0` leaves them to the codes.

## More bots

The bots page after a multiplayer match's join window allows bots up to a
total of characters, players and bots together, that falls as players join:
the game's limits are 10, 8, 4 and 4 characters for 1 to 4 players (8, 4, 4
and 4 in some modes), so three players could add one bot, four none, and
Heist's teams of three players had one player each. The console had to draw
every character once for each view. Here every number of players gets the
one-player total, 10 (or 8). Team modes (Heist) set the team size on that
page instead, and players fill the teams in order; the game allowed teams of
one with three or four players, so they could never share one. Here they get
the two-player limits, and Heist's four teams hold up to four each (16
characters), so up to four players can be on one team. With two teams, C-left
and C-right on that page make one team bigger and the other smaller; the game
allowed that only with one or two players, and here three and four can too.
RACE's join window let only two players in; here it takes four, with the other
modes' four slots. Online the host's setting is used.
`CONKER_MORE_BOTS=0` keeps the game's limits.

## Characters at full detail

The game swaps Conker for a lower-detail model once the camera is more than
500 units away, which in play is often its usual distance (the blockier tail
is the easiest place to see it), and for cruder ones further out. He, and
the few other characters with more than one model, keep their most detailed
model at any distance. `CONKER_MAX_DETAIL=0` keeps the game's choice.

## Everything seen from farther

The game draws a scene out to its far distance, 10000 to 20000 units from
the camera, where its fog closes in, but what stands in the scene had
shorter limits of its own: characters faded out past 3000 units (the
sunflower on the ledge past the stone steps in scene 12 only appeared on
walking up to it), most of the props in scene 12 past 4500 or 5000, the
swarms of bees in scene 12 past 2500, and the grass, flowers and mushrooms
past 1500 units from Conker (the grass across the clearing in scene 57).
Each of those limits is now two and a half times as far, though never
past the scene's own far distance: enough that nothing pops in across the
picture, while what is still left out is small and deep in the fog. Only
their drawing changes: what the characters and props do does not depend on
it, and the little effects the grass and flowers set off stay around Conker
as before. A scene with more grass and flowers than the game builds in a
frame (110) would keep their limit, so that farther ones never take the
place of nearer ones; none has been seen. `CONKER_DRAW_DISTANCE=0`
keeps the game's distances.

## Pad haptics

A pad that can rumble plays taps and buzzes as well as the Rumble Pak's
on and off, and some of the game's sound effects now play one: the
slingshot coming out, each shot in the grip of the trigger that fired it,
the elastic stretched again and the click when it is ready, a hard hit
and a short heavy rumble in both grips for each shotgun blast, zoomed or
not, a thump when Conker lands from a jump, on any ground, and a much heavier one when
he splats after a long fall or is squashed flat. A fall that kills
(flailing on the way down) ends in the deepest hit of all and a long
rumble dying away. More sounds are a line each in
src/enhancements/haptics/haptics.cpp, found with `CONKER_SOUND_LOG=1`
(see [diagnostics](diagnostics.md)).

Each weapon has a feel of its own in the hand: the Uzis, the tommy gun and
the flamethrower pulse from grip to grip as they fire, the chainsaw idles
with a dull rumble and bites harder as it cuts, and the game's own rumble
takes each gun's character. Seated at a mounted machine gun, as in the
wasps' hive, every round it fires kicks a grip, left then right; nothing
shakes while the barrels wind up.

On macOS a DualSense plays them shaped, through Core Haptics, which reaches
the pad over Bluetooth too. Every other pad, and every pad on Windows and
Linux, plays them on its rumble motors: the heavy one in the left grip takes
the soft thumps, the light one in the right the crisp taps. An Xbox One or
Series pad also has a motor in each trigger, and the slingshot is felt in
the trigger that fired it. `CONKER_HAPTICS=0` turns them off, and HAPTICS
on the debug menu's ENHANCEMENTS page switches them;
`CONKER_HAPTICS_MOTORS=1` plays them on the motors on a DualSense on macOS
too.

In a multiplayer match every pad feels its own player: their landings,
splats, shotgun blasts and weapons, and their own Rumble Pak. The
slingshot's sounds are single player's.

## Adaptive triggers

A DualSense's trigger that is Z (the right one by default; the left one aims) resists for what Conker is doing:

- **Peeing, drunk.** Once B starts the stream, the triggers resist
  lightly, then harder as holding Z sends it further, firmest when it
  reaches as far as it goes, and they ease off again as it falls back.
  They go free when he stops.
- **The mounted machine gun**: the triggers pull heavy past the first
  fifth of their travel.
- **Guns in hand**: each gun's own resistance, light for the Uzis and the
  rifles.

The triggers only resist; the shaking is the haptics above.
`CONKER_ADAPTIVE_TRIGGERS=0` turns them off, and ADAPTIVE TRIGGERS on the
debug menu's ENHANCEMENTS page switches them. In a multiplayer match each
player's pad has the triggers of that player's own gun.

## feel.cfg

Every weapon's and event's haptic effects, trigger effect, rumble
character and control numbers are in `conker-recomp-data/feel.cfg`, which
the game writes with its built-in values on first start and reads as it
starts. Each line says what it is, and deleting a line (or the file)
brings back the built-in value. A line the game cannot read is reported in
the log and keeps its built-in value.

Online play keeps the built-in `controls.` numbers whatever the file
says, because they act on the game itself and every machine must stay the
same. Haptics, triggers and rumble only touch your own pad, so they
follow the file online too.

## Consistent controls

The controls stay the same across the game, the way a modern pad's games
have them: the left stick moves Conker, the right stick turns the view or
aims, and pushing up looks or aims up. The N64 game changes them from one
place to the next, and aims like a plane, pushing up to look down.

* The right stick (or the mouse) turns the view the way it is pushed: C-left
  and C-right are swapped (also on J/L), as the N64's C-left swings the view
  right.
* The right stick (or the mouse) aims wherever Conker aims, and pushed up it
  aims up. On the N64 the stick that walks also aims, pushed up to aim down.
  * R's look around in first person, the slingshot and whatever else a B pad
    has him aim that way. The N64 does not let him walk then, so in the story
    the left stick does nothing.
  * Guns with R held (Spooky's shotgun, the Uzis, the matches' guns). The
    left stick walks and steps.
  * Rocket launchers (It's War's from its B pads and the matches'), the
    sniper's scope and everything else with a sight. The left stick walks, or
    zooms the sights that zoom.
  * Mounted machine guns, the story's and the matches', and a tank's gun (R).
  * Peeing: left and right turn him, up and down tilt.
  * Sights that zoom do so with the left stick's up (in) and down (out), or
    the mouse wheel (or R and T). The wheel zooms in turned away from you, or
    towards you where the system has natural scrolling on, as for the camera.
  * Zoomed in through a sight, aiming slows down more than on the N64, the
    further in the slower, with the stick and the mouse alike: about half the
    N64's speed on a mounted gun zoomed all the way in. Without zoom it is the
    N64's. SLOW ZOOM AIM on the CONTROLS page (or `CONKER_SLOW_ZOOM_AIM=0`)
    turns this off, for the N64's speed at every zoom; online the host's
    setting is used for everyone. `controls.sight_zoom_slow` in `feel.cfg`
    sets how much it slows (0 is the N64's; online play always uses the
    built-in 1).
  * The sideways jump off Heist's B pads.
* With a gun out but not aimed, and on foot in a multiplayer match, the right
  stick (or the mouse) turns Conker and the view with him. D-pad left and
  right step sideways, as C-left and C-right do on the N64, and so do A and D
  while the mouse is captured. In a match, C-down (a grenade) is D-pad down or
  Triangle (Y), or K on the keyboard.
* Under water, the left stick pushed up swims up, and as the bat it flies up.
  The N64 dives with both. At the water's surface the stick moves him about,
  as on land.
* In a tank (TANK in MULTI, or the story's), the right stick turns the
  turret, pushed right to turn it right, and so does the captured mouse,
  moved right to turn it right: the turret only turns at its own speed, so
  a quick move turns it on over the next frames until it has caught up.

INVERT AIM, INVERT CAMERA, INVERT SWIMMING and INVERT FLYING on the
[CONTROLS page](#debug-menu) turn each of these the other way, for each
controller. What he rides (the hoverboard, the bull) is steered with the left
stick as on the N64.

The mouse turns the camera itself (0.15 degrees a pixel) and aims at the
CONTROLS page's MOUSE AIM speed (see the controls in the README). With the
keyboard alone, the mouse not captured, W, A, S and D aim, and up is up too.
In a multiplayer match every player's pad gets these controls; only controller
1 has the mouse. Recorded input from before the right stick aimed everything
(`CONKER_FRAME_INPUT_REPLAY`) plays with the controls it was made with.
`CONKER_CONSISTENT_CONTROLS=0` leaves the game's controls, and CONSISTENT
CONTROLS on the debug menu's ENHANCEMENTS page switches it.

## Your pad's buttons

Where the game shows a button to press (in the menus and the tutorial's
speech bubbles), it shows the N64's. With an Xbox or PlayStation pad as
controller 1 they are drawn as that pad's buttons instead, in the style of
Rare's pre-rendered ones, and change when another kind of pad is connected:

| N64 | Xbox | PlayStation |
| --- | --- | --- |
| A | A | Cross |
| B | B | Square |
| START | Menu | Options |
| Z | RT | R2 |
| L, R | LB, RB | L1, R1 |
| C-left, C-right | right stick pushed right, left (left, right without consistent controls) | the same |
| C-up, C-down | right stick pushed up, down | the same |

That is the default mapping; buttons mapped differently on the debug menu's
CONTROLS page show the pad's control they are mapped to.

B is also on the other side face button (X on Xbox, Circle on PlayStation), R is also on the left trigger (LT, L2), which aims as in modern shooters,
and the C pictures point the way to push the stick, which is swapped left to
right by [consistent controls](#consistent-controls); switching those off in the debug menu turns them round. The Xbox buttons are black with coloured letters, the
PlayStation ones black with the DualShock 4's coloured symbols. With a
PlayStation pad the B pads on the ground, wooden (octagonal, hexagonal and
square), stone, teal, grey stone, the rug in Count Batula's house and the round stone plate on a post in the water, have a Square where their B was, made from their textures in your
ROM and shaded as the B is;
an Xbox pad's B is B, and other pads keep the N64's, so they stay as they
are.

With no pad connected (the keyboard and mouse alone) the pictures are the
keys that press each button, dark keycaps with white letters: Space for A, E
for B, Enter for START, C for Z (crouch), Q for L, F for R, and I, K, J and L
for the C buttons (J and L swapped with the camera, as the stick is), and
the B pads on the ground have an E where their B was, drawn as the
PlayStation Square is. With another pad (an N64 pad, a Switch Pro) the
N64's buttons are shown, redrawn the same way, sharper than the game's small
pictures; ORIGINAL TEXT in the OPTIONS menu keeps Rare's. `CONKER_PAD_ICONS=xbox`,
`playstation`, `keyboard` or `n64` picks a set whatever the pad, and `0` keeps Rare's
pictures, as does PAD BUTTONS switched off in the debug menu. The pictures
are drawn when the game starts (about a fifth of a
second, for the connected pad's set only; `src/enhancements/pad_icons`), so
none is stored; `CONKER_DUMP_PAD_ICONS=<dir>` writes the set in use out as a
pack, and a texture pack can replace them.

## Softer lantern glows

RT64 fades the outer edge of the shared lantern sprite. With an HD texture
pack, it also softens the bright ring and rays while preserving the centre.
The game processes matching square images up to 2048 pixels wide listed in
`rt64.json` in memory. Your texture pack files stay unchanged.

In Count Batula's mansion, the two lanterns beside the portrait have a warm
halo around the glass. It fades as you look up at the solid base or down
over the cap.

In the graveyard, the six hanging lanterns cast soft light from their side
panes onto the grass, paths and dock. The solid bases leave the ground
directly underneath in shade. The light follows the slope of the ground and
stays visible when you look down past the lantern.

Set `CONKER_SOFT_GLOWS=0` to compare with the original lighting.

## Sharper text

The game's text font is redrawn 8 times larger from the glyphs in your ROM
when the game starts: the same letters as solid shapes with clean edges,
close to the HD texture pack's font. The grey texels at a letter's edges say
how much of each texel its strokes cover, and the shape is corrected until
it covers the same. The game draws each glyph a little short of its edges,
which its blur hides, so those rectangles are widened over each glyph's empty
border and the sharper letters are not cut off
(`src/platform/font_rects.cpp`). The bubbles'
pictures, such as the "more..." under a thought bubble, are drawn starting
on a whole texel: the game sometimes starts them half a texel into a row,
which blends each row into the next so the word looks doubled.
`CONKER_SHARP_FONT=0` keeps the original font.

## Sharper menus

The menus' lettered signs and headings (GAME1, OPTIONS, PLAY, the chapter
names, the multiplayer modes, PAUSED and the rest) are drawn unfiltered, so
at high resolutions they show as blocks. They are redrawn 4 times
larger from your ROM when the game starts, with their edges straightened and
sharpened (the painted headings most, the green signs and the icons more
gently, to keep their glow and shading) and Rare's shapes and colours kept, each
heading as one picture so no seams show between its tiles, and so are the menus' joystick, the OPTIONS
speakers, the button prompts, the multiplayer heads and player pieces and the
pause menu's coloured digits and dollar sign. The small P1 to P4 badges use the
large badges' artwork. The speech and thought bubbles, and their shadows,
are enlarged with Super-xBR, a pixel-art upscaler. Other pictures such as most of the small
statistics icons, among them the skull over the kills on a match's pause
screen, are left as they are. `CONKER_SHARP_MENUS=0` keeps the original
signs; the OPTIONS row turns the sharper text and menus off together. They
are made in the background while the game starts, so it does not wait for them:
the title's first, then the button pictures and the rest.

## Texture packs

At startup the game loads RT64 packs from two places in `conker-recomp-data`:

1. `mods/` accepts `.rtz` files directly in the folder.
2. `texture_packs/` accepts `.rtz`, `.zip` and unpacked folders with `rt64.json`.

Packs load in filename order within each folder. When two packs replace the
same texture, the last one wins, so `texture_packs/` takes priority over
`mods/`. All user packs take priority over the sharper text and menus and
the redrawn N64 buttons. The Xbox, PlayStation
and keyboard button pictures go after the packs, so they still show which
button to press with an HD pack on. `CONKER_TEXTURE_PACKS=0` loads none;
the GRAPHICS page's TEXTURE PACKS row (and the debug menu's PACKS) turns them
off and on while playing.
`CONKER_DUMP_SHARP_FONT=<dir>` and `CONKER_DUMP_SHARP_MENUS=<dir>` write the
sharper text and menus out as packs to edit; `tools/font_pack.py` writes the
font's glyphs with their hashes as a template for new art.

## 60 fps

Off by default. Choose FRAME RATE on the GRAPHICS page or set `CONKER_60FPS=0`
or `1` for one run. The game starts a frame on every retrace. An online match
always plays at 30 fps ([online-play.md](online-play.md#in-a-match)).

Most game logic already uses elapsed time. The hooks in `config/us.toml` and
`src/enhancements/frame_rate/frame_rate.cpp` correct updates that count frames.
Conker's blinks and idle tail wags, the interval between ambient sounds 108–110,
the grace period for jumping off a ledge, C-button release, menu repeat, camera
cuts, actor timers and expression changes keep their original 30 Hz timing.
The opening storm adds rain and splashes at the original rate. Raindrops
and bees still move every frame.
Input is sampled every frame. Stick aiming, the free camera and the individual
segments of Conker's tail take smaller steps for smooth motion at 60 fps.

Conker's idle fidgets, random sounds in Windy and the Vertex lobby, scene 28's
lightning and ambient events, flickering lights and several particle emitters
get the same number of chances per second as at 30 fps. The exact sounds
and actions can differ because other calls to the shared random number
generator can change the sequence, even if the game discards the result.

The same 30 Hz timing applies to held-fire and launcher speech, Race impulses,
Haybot bursts, the barn animation choice and the First Death effect. Both
expression channels, movement particles, repeating bursts and the boiler
emitter also step at the original rate. Camera shake keeps its horizontal
direction through a phase, and sprites keep their flip flags for each pair
of draws. Multiplayer pickups grow, settle and shrink over the same amount
of time at either rate. Their respawn timer is unchanged.

The MULTI match scripts serve two sides on alternate frames: the two teams' gas
canisters in Total War, the flags in Colors, and half of the bots at a time.
Each side now keeps its turn for two frames, so its waits count at the 30 fps
rate. Without this, one team's canister could stay away for the whole match.
Heist's script counts two waits by frames: how soon the loose money bag may turn
away from a player again, and one for a team's bots. They count at the 30 fps
rate too, and lasted half as long before.

We compared timers, motion and random calls at both rates in saved scenes and
checked random calls in two-player MULTI matches (`CONKER_ROLL_LOG`,
[diagnostics.md](diagnostics.md)).
There may still be differences in situations those runs did not reach.

## Frame interpolation

Off by default (FRAME INTERPOLATION on the GRAPHICS page; `CONKER_SMOOTH=0` or `1` for
one run). RT64 draws pictures between the game's frames, up to the display's
refresh rate: on a 120 Hz display, two pictures for each frame at 60 fps or four
at 30 fps. It matches each frame's draw calls with the last one's and blends
their transforms and the camera; the game itself is unchanged, so it is this
machine's own choice, online too. `CONKER_REFRESH=<hz>` draws at that rate
instead of the display's (no faster).

It costs some delay: a move begins to show about as soon as without it, but is
fully shown one picture later at 60 fps (about 44 ms from the pad being read
instead of 34 ms, measured on a 120 Hz display) and three pictures later at 30
fps (about 79 ms instead of 51 ms). `CONKER_LATENCY_LOG=<file>` writes a line
for every picture presented, and `tools/latency_summary.py` sums it up. SHOW
FPS in the debug menu shows the pictures shown each second as well as the
game's frames.

How it is set up for Conker (`tools/patches/rt64-interpolation.patch`):

* RT64 is given the game's rate (30 or 60) rather than reading it from the VI
  history, so a frame that takes a retrace too many does not switch
  interpolation off.
* A transform is blended unless it moved more than 500 world units in a frame,
  which counts as a teleport (`CONKER_INTERP_TELEPORT` sets the distance).
* Each frame's own picture is presented from a copy, as RT64 does with MSAA,
  since at 60 fps the game draws the next frame into the frame buffer being
  presented (`CONKER_INTERP_PRIVATE=0` presents from the frame buffer).
