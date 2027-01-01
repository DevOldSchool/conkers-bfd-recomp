# Recompilation setup

* Conker links its main executable for a TLB alias at `0x10000000` and its
  game overlay for `0x15000000`, demand-paged 4 KiB at a time from RZIP
  chunks. Sections are described at those runtime addresses so every call,
  address constant and jump table resolves. Details in
  [memory-layout.md](memory-layout.md).
* Function boundaries come from the decomp's `progress/functions.json`, its
  ELF for main's SDK code, `config/game/us-sdk.ld` for SDK code in the game
  overlay, and direct-call targets for anything left uncovered.
* The runtime makes the `0x10000000` window a shared-memory alias of RDRAM,
  inflates the game overlay into the `0x15000000` window, copies the debugger
  overlay to `0x16000000`, and registers every function at its runtime
  address so function-pointer calls resolve.
* The 13 stubbed functions are listed with reasons in `config/us.toml`.
* libultra internals Rare calls directly (SI/PIF access, SP task submission by
  raw DMA, VI/timer internals, controller-pak code, libc helpers) are
  implemented natively in `src/runtime/ultra_extras.cpp`;
  `tools/gen_extras_decl.py` keeps the list of required ones in sync.
* `[[patches.hook]]` snippets in `config/us.toml` call helpers in
  `src/fixes/` and `src/enhancements/`, for example to keep the music manager
  from dropping a sequence the audio thread has not started yet
  (`src/fixes/music_start.cpp`), and to carry out the geometry code's
  escape from `func_150AE280` back to `func_150ADAF0`'s caller with
  `setjmp`/`longjmp` (`src/fixes/geometry_escape.h`). Hooks inside a shared
  code region go on the region's first function (`func_150A3A70`), because
  the region's single body is emitted with it.

## Source layout

* `src/runtime/`: boot, the address-space windows, overlay registration,
  RZIP, RSP task dispatch, the function-entry trace and the libultra
  internals above.
* `src/platform/`: host backends for audio, input, the window and the
  renderer, with a null/headless and an SDL/RT64 version of each.
* `src/net/`: online play (see [online-play.md](online-play.md)): the
  input-lockstep session, the ONLINE lobby and its window, join codes and
  opening the host's port on the router.
* `src/fixes/`: hooks that make the recompiled game behave as it does on
  hardware, or mend Rare's own slips (`level_seams.cpp`: cracks in the level
  geometry). These have no switch.
* `src/enhancements/<feature>/`: one folder per feature the console does not
  have (see the README), each with its own `CONKER_*` switch. A new
  enhancement gets a folder here, its source in `CMakeLists.txt`, and its
  hooks in `config/us.toml` under a comment naming the folder.

Includes are written from `src/`, as in `#include "runtime/memory.hpp"`.

## Patches to the submodules

`tools/patches/n64recomp.patch` (apply in `lib/N64Recomp`):

* jump tables may live in a different section from their function (IDO puts
  main's tables in rodata at a KSEG0 address while the code runs through the
  TLB alias);
* one run reports every failing function instead of stopping at the first;
* **shared code regions**: a section may declare `regions = [{ start, end }]`.
  Every function inside is emitted as a thin wrapper around one body per
  region, which begins with a `switch` over every instruction address. Entries,
  computed jumps (`jr $reg`) and `jr $ra` with an explicitly loaded `$ra`
  resolve to labels; the wrapper seeds `$ra` with a sentinel so routines that
  return through another register (`or $t7, $ra` ... `jr $t7`) still return.
  Calls inside a region to targets in the same region link `$ra` and jump to
  the label (hardware semantics, since the callee may return through a
  continuation register), `jalr` links and dispatches, and the jump register
  of `jr`/`jalr` is read before the delay slot runs. This is how Rare's
  handwritten geometry code (0x150A3A70:0x150AE35C) and the handwritten
  prefix-code tree builder `func_15018500` (0x15018500:0x150186D0, returns
  through `$s4`) are recompiled;
* stack accesses with negative or unaligned offsets, tables without in-function
  entries and undecodable words no longer fail a function; writes to `$zero`
  are discarded;
* `div`, `divu`, `ddiv` and `ddivu` by zero give the VR4300's results (a
  quotient of -1, or 1 for a negative signed dividend, and the dividend as the
  remainder) instead of dividing on the host. Rare's hand-written geometry code
  divides by zero without a check (`div $s3, $fp` at `0x150A3EE4`, during
  boot), and a plain C division traps there on x86.

`tools/patches/n64modernruntime-running-thread.patch` (apply in
`lib/N64ModernRuntime`) adds `ultramodern::set_running_thread_address`, a
libultra-style `__osRunningThread` mirror that Rare's code reads directly.

`tools/patches/n64modernruntime-pi-dma-message.patch` (apply in
`lib/N64ModernRuntime`) makes `osPiStartDma` fill in the `OSIoMesg` (type,
priority, return queue, addresses, size) and makes PI DMA completion send that
`OSIoMesg` pointer to the return queue, as libultra's PI manager does, instead
of a null message.

`tools/patches/n64modernruntime-keep-rdram.patch` (apply in
`lib/N64ModernRuntime`) stops `recomp::start` from unmapping the game's memory
on quit. The game's own threads are never stopped, so one still running after
that faulted on freed memory (`fatal signal 11` at a valid N64 address as the
window closed). The process is exiting, so the OS frees it.

`tools/patches/n64modernruntime-mods.patch` (apply in `lib/N64ModernRuntime`)
records a mod's function replacements and hooks in a table that the
recompiled functions check on entry, instead of writing a jump over the
function (macOS on Apple silicon refuses writes to code), and refuses to let a
mod replace a function whose ROM size is 0 in the section table, which the port
uses to lock the functions it changes. It also lets a mod be turned on or off
while the game runs, for the next start (the debug menu's MODS page), keeps
new mods off, and refuses mods with native code or 64-bit instructions. Details
in [modding.md](modding.md).

`tools/patches/n64modernruntime-mod-errors.patch` (apply in
`lib/N64ModernRuntime` after the mod patches) starts the game without mods when
one of them cannot be loaded. librecomp showed the error and waited for the
player to start the game again, which this port has no menu for, so the window
stayed empty. Every error in `load_mods` now undoes what was loaded: the
redirected functions (also those regenerated for hooks), the memory counted
for mods, and a mod's ROM patch. It also names the mod in an error about a hook, and
`get_mod_load_errors` lets the MODS page say what failed.

`tools/patches/n64modernruntime-n64recomp-jump-tables.patch` (apply in
`lib/N64ModernRuntime/N64Recomp`, librecomp's own copy of N64Recomp) lets the
live recompiler find a jump table in a data section the game names, as
`n64recomp.patch` does for the static recompiler, so a mod can hook a
function with a `switch`.

`tools/patches/n64modernruntime-n64recomp-address-window.patch` (apply in
`lib/N64ModernRuntime/N64Recomp`) and `n64modernruntime-mod-sandbox.patch`
(apply in `lib/N64ModernRuntime`) keep every memory access inside the game's
4 GiB: the `MEM_*` macros, the live recompiler's loads and stores and
ultramodern's `TO_PTR` use only an address's low 32 bits. Without that, game
code such as `func_150B1DB0` (which loads 64-bit words into registers) let a
mod reach any address in the process. For the sign-extended addresses the game
itself makes nothing changes. The second patch also limits the save file name
a mod may pick with `recomp_change_save_file`, which was joined to the saves
folder as given (`../` or an absolute path wrote a file anywhere).
`tests/mod_sandbox` checks both without a ROM, and CI runs it: each kind of
load and store, through the macros, live-recompiled code and `TO_PTR`, with
sign-extended, zero-extended and junk-high-word addresses, and a list of save
names to allow and refuse. It fails if a submodule update leaves a patch
applying but no longer doing its job:

```sh
cmake -S tests/mod_sandbox -B build/mod_sandbox -G Ninja
cmake --build build/mod_sandbox && build/mod_sandbox/mod_sandbox_test
```

`tools/patches/rt64-f3dex2cbfd.patch` (apply in `lib/rt64`) adds Rare's
F3DEX2CBFD microcode: GBI database entries for the eight variants, a
`GBI_F3DEX2CBFD` command table on top of F3DEX2 and the RSP state for its
vertex normals, 48-byte lights, coordinate modifiers and TRI4. Details in
[rsp-microcode.md](rsp-microcode.md).

`tools/patches/rt64-native-size.patch` (apply in `lib/rt64`) adds
`presentation.nativeSize` to RT64's enhancement configuration: the rendered
picture is presented at its own size, centred, instead of being scaled to fill
the window. With a manual resolution multiplier it draws an exact multiple of
the picture in a window or on a screen whose size is not one (the OPTIONS
CENTERED setting, `src/platform/renderer_rt64.cpp`).
`tools/patches/rt64-whole-pixels.patch` keeps that picture on whole window
pixels. In a window an odd number of pixels larger than it, it sat half a pixel
in: every row was a mix of two, and the last one showed half of the row below
the picture, which the VI never shows and the game leaves as it was. The same
happened where the widened picture's rounded width came out a fraction of a pixel
wider than the window: it was shrunk to fit by that fraction. A picture that does
have to be shrunk shows only the window rows that are wholly its own.

`tools/patches/rt64-edge-rects.patch` (apply in `lib/rt64` after
`rt64-native-size.patch`) adds `rect.extendEdgeRects`. With a widened aspect
ratio (the OPTIONS WIDESCREEN setting), RT64 keeps 2D rectangles in the
original 4:3 area unless one spans the whole scissor. Conker's circle wipe
masks the picture with black fill rectangles on each side of four textured
quarter-circle tiles, all clipped to the 4:3 screen, so the scene showed at
both edges. With the option, a rectangle that reaches one side of the scissor
but not the other carries on to that side of the frame buffer:

* An untextured one has that edge, and its scissor's, moved to the frame
  buffer's edge, so it meets it exactly rather than leaving a sliver where
  RT64's rounding of the 3D scissor differs.
* A textured one (not copy mode or a frame buffer copy) that the game cut off
  at the screen's edge (its texture coordinate there is not at the tile's
  edge), such as a speech bubble or a cloud partly off screen, is drawn on in
  `RDP::drawTexRect` to the tile's edge, with its texture coordinates carried
  on at the same rate, so the rest of it shows. It carries on further, up to
  512 pixels, only when the tile's column on that side is at least two thirds
  opaque (read from the RDRAM its queued load comes from): clamping to it then
  continues a solid edge, like the black outside the wipe's quarter circles
  once the circle is wider than 4:3 and the game stops drawing the side
  rectangles. Clamping a sprite's edge would smear it into a streak. In 4:3
  the scissor clips them as before.
* Any textured rectangle that reaches past a side of the scissor, like a
  speech bubble near the edge of the screen, gets that side of its scissor
  opened, so it is not cut off at the edge of the 4:3 area.

`presentation.expandCropSides` leaves columns out at each side of the frame
buffer when it is presented with a widened aspect ratio, and Expand widens the
aspect ratio to make up for them. Conker never draws the two columns at each
side (in 4:3 they are the picture's black edges); widened, nothing draws there
either, so they showed as thin bars, black or holding stale pixels.

The patch also keeps RT64's render targets and frame copies when the window
changes size while the resolution is manual and the aspect ratio does not
follow the window. RT64 dropped them on every resize, which lost the pause
menu's copy of the last frame; the renderer holds a manual resolution and a
fixed aspect ratio while that menu is open (`src/platform/renderer_rt64.cpp`).

All of these are candidates for upstreaming.

`tools/patches/rt64-memory-packs.patch` (apply in `lib/rt64`) lets a
`ReplacementDirectory` carry a `FileSystem` the application made, used in place
of a folder or zip. The sharper text (`src/enhancements/sharp_font/sharp_font.cpp`)
is such a pack, made in memory from the ROM's glyphs, so it needs no files and
loads before the packs in `conker-recomp-data/texture_packs`.

`tools/patches/plume-gpu-errors.patch` (apply in `lib/rt64/src/contrib/plume`) and `tools/patches/rt64-queue-names.patch`
(apply in `lib/rt64`) report command buffers the GPU fails. RT64 never looked
at whether one succeeded, so on macOS a GPU fault only showed in the system
log. plume's command queues get a name (`setName`, Metal only), which RT64 sets
to the worker's ("Workload Graphics", "Present Graphics", ...), and while
`plume::renderCommandErrorCallback()` is set, Metal command buffers keep their
encoders' execution status and call it with the queue, the error and the
encoders that faulted (`src/platform/gpu_faults.cpp`).

`tools/patches/rt64-metal-float-to-int.patch` (apply in `lib/rt64`) keeps
RT64's shaders from converting an infinite or NaN float to an int, which is
undefined on Metal. The LOD tile choice, `int(floor(log2(maxDst)))`, is -inf
when the texture coordinates do not change across a pixel, and some pipelines
then indexed `RDPTiles` far out of bounds: GPU address faults, and after a few
of them a black window (see [diagnostics.md](diagnostics.md#gpu-faults-black-screen-game-still-running)).
The mip level of replacement textures is kept finite the same way. RT64's build
does not track the shaders' `.hlsli` includes, so an existing build needs
`touch lib/rt64/src/shaders/RasterPS.hlsl` to rebuild them. A candidate for
upstreaming.

`tools/patches/rt64-dl-command-limit.patch` (apply in `lib/rt64`) keeps a
broken display list from hanging the game. If the game rewrites the display-list
buffer RT64 is still reading, RT64 runs on into vertex and matrix data, where a
G_POPMTX count can be millions and a G_DL can branch back on itself, so the task
never ends, no DP-done reaches the scheduler, and the game waits for that frame
for ever while VIs and audio go on. The patch stops a task after 4M commands (a
frame is tens of thousands) with `RT64: display list at ... stopped after ...`
on stderr, and pops at most the matrices on the stack. The game then loses that
one frame and runs on.

The known cause of such a rewrite, Rare's scheduler (func_800049E0) completing
a frame twice under CPU load, is fixed by `src/fixes/scheduler_yield.cpp`,
whose comment explains the race.

`tools/patches/rt64-thread-exit.patch` (apply in `lib/rt64` after the others)
keeps quitting from hanging. RT64 stopped its worker threads by clearing a
"running" flag without holding the mutex of the condition they wait on, so a
thread could miss the wakeup and `RT64::Application::end` waited on it for
ever. The patch clears each flag under its mutex, and sets the shader and
upload flags before their threads start, so an early stop is not overwritten.

`tools/patches/rt64-object-picking.patch` (apply in `lib/rt64` after the
others) is for the debug menu's INSPECT (`src/enhancements/object_inspector`).
While `RT64::SetDrawTagging` is on, a G_SPNOOP whose low 24 bits are
`RT64_DRAW_TAG_PUSH` or `RT64_DRAW_TAG_POP` pushes or pops a draw tag (its
second word), and each draw call records the innermost tag and the addresses
of the display list its triangles came from, of the command that drew the
first of them and of that command's vertices (`DrawCall::drawTag`, `drawList`,
`drawCommand`, `drawVertices`); a change of tag or display list ends the draw
call. `RT64::SetWorkloadHook` sees each workload
with its draw calls complete, before it is handed to the renderer, so a hook
can set their highlight colours (RT64's debugger tint), and
`RT64::GetPresentedPicture` gives the window rectangle the last frame was
presented in and its widening, to take the mouse to frame buffer pixels.

`tools/patches/rt64-wide-draw-rect.patch` (apply in `lib/rt64` after the
patches above) fixes objects that vanish beside the original picture when it is
widened. RT64 sizes each framebuffer pair's render target from the pair's draw
rect, which only counts what lands inside the game's 4:3 scissor. Conker splits
its frame into many pairs (each switch to a small off-screen image starts a new
one), so a pair whose triangles inside the scissor all lie near the top got a
target that ended above an object drawn wholly beside the scissor further down,
and that object was clipped away: the plank bridge on the left pillar in scene
41 disappeared once all of it was left of the 4:3 picture. With a widened
aspect ratio such a triangle now counts its rows at the scissor's nearest
column.

`tools/patches/rt64-near-draw-rect.patch` (apply in `lib/rt64` after the
patches above) fixes the bottom of the picture going missing when the camera
stands over level geometry, as in the Uga Buga tunnel (scene 2). The same draw
rect counted each triangle by its vertices' screen positions, but a vertex
behind the camera (w <= 0) divides to the wrong side of the screen, so a floor
triangle running from under the camera to in front of it seemed to end well
above the bottom edge. When no other triangle in the pair reached lower, the
target ended there (row 167-186 of 216) and the rows below kept whatever the
frame buffer held before: black after a load, older frames otherwise. The
triangles themselves were drawn; only the target was too short. A triangle with
a vertex behind the camera now counts the screen bounds of the part in front of
it (clipped at a small positive w), and the backface test, which the flipped
positions make meaningless, no longer leaves it out of the rect.

`tools/patches/rt64-pack-reload.patch` (apply in `lib/rt64` after
`rt64-sprite-rects.patch`) keeps texture packs loading again and again. Each
load begins a command list on the copy queue, but RT64 submitted it only when
the packs had a low mip cache. On Metal an unsubmitted list keeps its command
buffer and a queue has only 64, so after 64 loads of a pack without one (the
GRAPHICS page's TEXTURE PACKS row, a pad connected or changed, ORIGINAL TEXT)
the copy queue stalled for good. The list is now always submitted and waited
for.

`tools/patches/rt64-sprite-rects.patch` (apply in `lib/rt64` after all the
others) fixes two things on the sprites Rare projects from the world and draws as
texture rectangles (`func_15130A9C`), seen on the karaoke ball that bounces over
the Great Mighty Poo's subtitles (scene 53):

* The sprites land between pixels, and RT64 drew their edges at those
  fractional positions. At a higher resolution the edge pixels then showed only
  a sliver of the texture's outer rows and columns, so the ball looked cut flat
  on top and on its sides. The RDP draws every pixel a rectangle touches, whole
  (Angrylion's `edgewalker_for_prims`): rows start at the top of the row the top
  edge is in (`uly & ~3`), with T as given there, and S runs along the row from
  where the left edge really is. `RDP::drawTexRect` now moves a regular 1- or
  2-cycle rectangle's edges out to whole pixels that way, for 32-bit RGBA tiles
  only, which the world sprites all are. Speech bubbles (64x64 IA8) keep their
  exact edges, as before. The left, right and bottom edges go out only while the
  texture coordinate stays on the tile: the console samples each pixel once, but
  here the part of a pixel past the tile would clamp the edge texels into
  spikes. Extended GBI rectangles keep their edges. Text, HUD and menu rectangles are already on whole pixels;
  the pause menu's signs come out unchanged.
* `rect.extendEdgeRects` drew a bar from off the left of the screen to the
  4:3 edge before the ball flew in. Wholly left of the screen, the sprite comes
  as an empty rectangle with both sides clamped to x = 0 (the console draws
  nothing). Drawn on, it showed the ball far off screen and then the tile's last
  column clamped all the way to the scissor. Such a rectangle now ends where its
  texture does, unless that column is solid. The ball now flies in from the
  widened picture's edge. The patch also corrects the "column is solid" test for
  32-bit tiles: their TMEM line is half a row in RDRAM, so it read the wrong
  texels and called the ball's edge columns solid.

`tools/patches/rt64-grey-from-green.patch` (apply in `lib/rt64` after the
patches above) brings back the black and white of cutscenes such as the Tediz
war briefing in scene 6. The game greys those frames on the CPU after the RDP
has drawn them: at the swap, the scheduler (`func_80005020`) runs the
colour-framebuffer effects (`func_1515FDA0`) when the frame's scheduler task
has flag `0x40`, and effect type 2 (`func_150AF790`) has `func_150B1DB0` copy
each RGBA5551 pixel's green bits into red and blue. RT64 shows the frame it drew
on the GPU, so the CPU's change in RDRAM never reached the screen and the
cutscene stayed in colour; the pause menu's copy of the frame read the CPU's
grey back at the N64's resolution instead. The patch adds a `GreyFromGreen`
framebuffer operation, which draws a copy of a colour target back over it with
green in all three channels (`GreyFromGreenPS.hlsl`), and
`State::requestGreyFromGreen`, which queues it after the last pair that draws
to an image in the display lists about to be processed.
`src/fixes/frame_effects.cpp` asks for it when a task is handed to RT64, by the
same rules `func_1515FDA0` applies at the swap, and skips the CPU pass.

`tools/patches/rt64-frame-effects.patch` (apply after
`rt64-grey-from-green.patch`) does the same for the other two
colour-framebuffer effects, which were lost the same way. Effect type 0
(`func_150CE450`) is the mosaic that censors the caveman in scene 20's
cutscene 21 (script opcode 5, selector `0x60`, the only use in the game's
scripts): `func_150CE200` keeps a rectangle on the character each frame, and
inside it each pixel takes a source pixel that steps on once every
`0x10000 / step` pixels across and down (step 10000, blocks of about 6.5
pixels). Effect type 1 (`func_151CB110`) is the lens in the middle of the
sight that `func_151CAD28` makes for the aiming modes `0x0C`, `0x16`, `0x1F`
and `0x29` (`func_151C9BA0`; the mounted guns use `0x1B`, which has none):
within 12 pixels of the view's middle, a point `d` radii out shows the point
`d * (1 - 0.67 * sqrt(1 - d.y^2) * sqrt(1 - |d|^2))` from a copy of the 24x24
square around it, magnifying up to 3x. The patch adds `FrameMosaic` and
`FrameLens` framebuffer operations (`FrameMosaicPS.hlsl`, `FrameLensPS.hlsl`)
and `State::requestFrameEffect`, which queues each after the last pair that
draws to its image. Positions are the frame's own pixels, placed in the middle
of a target widened for the aspect ratio. The mosaic computes the N64's
source pixel for each block, in closed form, and fills the block with the
middle of that source pixel, so its blocks are the N64's at any resolution.
The lens is computed for every target pixel rather than for whole N64
pixels, so it magnifies smoothly; the N64's loop also never writes the lens's
middle row, a quirk left out here. `src/fixes/frame_effects.cpp` reads the
rectangle and step, or the view's middle and where the copy was taken, from
each effect when its task is handed to RT64, and skips the CPU passes.

### The other patches

`tools/apply_patches.sh` applies these too, in the order it lists. Each
patch's own comments say more.

Game memory is not trusted. A save snapshot, a debug report or an online
host's game replaces RDRAM whole, so anything native that game memory steers
is checked before use:

* `n64modernruntime-untrusted-rdram.patch`: a thread's context and a message
  queue's fields, read from RDRAM, are believed only when they are what this
  run made; anything else stops the game.
* `n64modernruntime-rdram-guard.patch`: inaccessible guard pages either side
  of the 4 GiB reservation, so an access that runs past it faults.
* `n64modernruntime-pi-bounds.patch`: a ROM or save transfer outside the ROM
  or the save stops the game instead of reading host memory.
* `n64modernruntime-audio-buffer.patch`: an audio buffer must lie inside RDRAM
  and be a sane size.
* `rt64-extended-gbi.patch`, `rt64-rsp-indices.patch`, `rt64-vertex-slots.patch`,
  `rt64-texture-loads.patch`, `rt64-dl-stack.patch` and `rt64-vi-copy.patch`:
  RT64 ignores display-list commands whose addresses, indices, vertex slots
  or sizes fall outside what they may touch, budgets texture loads, limits the
  call stack, and copies only the VI picture that fits game memory, where it
  used to assert or read past the end.

Repeatable runs and online play:

* `n64modernruntime-n64recomp-float-determinism.patch` (in
  `lib/N64ModernRuntime/N64Recomp`): float-to-integer conversions and the NaN
  of a negative square root come out the same on arm64 and x86-64.
* `n64modernruntime-count-override.patch`: the game may supply `osGetCount`
  itself.
* `n64modernruntime-game-speed.patch`: the game's time (VIs, the count,
  timers) can run faster than real time, for catching up after a rejoin.
* `n64modernruntime-timer-snapshot.patch`: the timers the game has set can be
  read and put back, for snapshots.
* `n64modernruntime-isolated-pass.patch`: a stretch of game code can run with
  no other thread run and no message from outside delivered, so nothing else
  writes memory meanwhile.
* `rt64-online-writeback.patch`: images the GPU draws are not written back to
  game memory below a set address, since what the GPU draws differs between
  machines.
* `rt64-forget-framebuffers.patch`: RT64 forgets every framebuffer, for a game
  whose memory was replaced.
* `rt64-present-focus.patch`: one part of the frame buffer presented alone,
  scaled to the window (an online player's own view in a split screen).

Picture:

* `rt64-hidden-rows.patch`: frame-buffer rows the VI never shows, which the
  game leaves undrawn, are shown black.
* `rt64-split-screen-wide.patch`: each view of a split screen is widened for
  widescreen the same way, with the bars between them.
* `rt64-split-view-overlays.patch`: a rect laid over most of one view of a
  split screen (that view's fade to black, the red flash of a hit, the death
  wipe's black) covers the whole widened view, rather than its 4:3 middle.
* `rt64-split-view-out-of-lives.patch`: the black over a player out of lives,
  which `widescreen_out.cpp` stretches, also covers their whole widened view;
  stretched alone it left a line of the scene at the 4:3 edges.
* `rt64-fill-to-scissor.patch`: an untextured rect that reaches a side of its
  scissor covers it to the last pixel. RT64 places rects half a pixel right and
  down, so with MSAA the black around the death circle left a faint line of the
  scene down the left side of the view, and along its top in a split screen.
* `rt64-copy-rects.patch`: a copy mode rect covers every sample of its pixels.
  With MSAA the same half pixel left a one pixel high copy half written and
  mixed with what was there before. The game reads such a copy back, a line of
  the picture's depth, to swing the camera round what hides the player, so the
  cameras of players standing still in a split screen swung from side to side.
  In one player the line read everything as farther away, and the camera could
  miss what came between it and Conker.
  The line comes out wrong at every anti-aliasing setting but off, whatever the
  resolution, and is the same as with it off with the patch.
* `rt64-view-hud-grid.patch`: a player's HUD moves to the middle of their
  widened view by whole N64 pixels. RT64 samples a picture drawn one texel to a
  pixel once for each of those, and the lives digit and the "st", "nd" and "th"
  after a place came out with every upright stroke faded across two of them, by
  an amount that depended on the window's shape.
* `rt64-earlier-views.patch`: rects over a split screen's widened views find them
  when the views were drawn in an earlier framebuffer pair. Reading the picture
  back (a camera's line of depth, the tint of a weapon's sight) starts a new pair,
  and everything over the views after that kept its 4:3 place: a sight and the
  skull of a player out of lives off the middle of their view, and the black round
  one player's death circle over another player's view. The tint's strips also end
  at their own view's edges; half a pixel past them they left a green line that
  nothing cleared.
* `rt64-black-targets.patch`: a render target just made is cleared to black. What
  a game never draws (the sides of a two-player match, the row below the picture)
  showed what the memory held: bright magenta on Metal after a change of
  anti-aliasing.
* `rt64-whole-rects.patch`: with MSAA a rect at whole pixels covers every sample of
  them, like a copy mode one. RT64 puts rects half a pixel right and down, so that
  pixel centers fall on whole texels; with MSAA that left the first column and row
  faint and added a faint column and row past the last, with the texture's next
  texel. A player's chocolate, a repeating picture, showed the start of another
  piece at its right. The texture is moved instead of the rect, so each pixel keeps
  its texel and a rect is drawn the same with anti-aliasing as without.
* `rt64-filtered-rects.patch`: a third mode for `rt64-exact-rects.patch`, which
  draws rects at their exact edges, also smooths a texture pack's picture when
  it is drawn smaller than its own size. The new-game credit cards use it
  (`src/fixes/opening_zoom.cpp`), whose thin gold lines shimmered as they grew.
* `rt64-config-wait.patch`: changing the anti-aliasing, resolution or another setting that remakes the
  frame buffers could freeze the game for good with frame interpolation on. The workload thread waited
  for the previous workload's interpolated pictures to be shown while holding the configuration lock;
  when two workloads came with no present between them, the only present left was itself waiting for the
  new workload. It then waits for the pictures of the present before, the only ones that can still be in
  use. `tools/settings_test.py graphics` finds it.

Building and platforms:

* `n64modernruntime-function-exit.patch`: the game quits without running
  static destructors while its threads still run.
* `plume-moltenvk-robustness.patch` (in `lib/rt64/src/contrib/plume`): leaves
  `robustBufferAccess2` off, whose MoltenVK output does not compile (Apple's
  GPUs, and Linux VMs on them).
* `rt64-metal-version.patch`: compiles the Metal shaders for the macOS version
  the build targets.
* `rt64-cross-dxc.patch` and `rt64-windows-arm64.patch`: the Windows cross
  build, for x64 and ARM64, with shaders signed by the DXC whose DLLs the game
  ships (see [building-windows.md](building-windows.md)).

RT64's CMake turns plume's Retina support off, which would size the Metal
swap chain in points and leave macOS to upscale it 2x on a Retina screen. Our
`CMakeLists.txt` defines `PLUME_APPLE_RETINA_ENABLED` for the `plume` target
again, so the swap chain is in pixels; the SDL window is sized in pixels to
match (`src/platform/window_sdl.cpp`).
