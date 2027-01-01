#!/usr/bin/env python3
"""Plays split-screen matches of two, three and four players and checks what is drawn in each view.

These faults came back more than once, as each needs something a quick look at a match does not show: a
sight up, a player out of lives, a death. The game is put in each state by command
(CONKER_SPLIT_SCREEN_TEST, src/runtime/split_screen_test.cpp), its own picture is saved
(tests/split_screen/picture.m) and looked at.

  sight     the rocket launcher's sight is in the middle of every view
  tint      in my view, the green of another player's sight is not drawn
  skull     a player out of lives has a black view with the skull in its middle and nothing around it
  wipe      a death's closing circle is about the middle of that player's view, and no other view darkens
  text      the small HUD text is drawn at whole pixels: white, or the black round it, hardly any grey
  sides     nothing is left beside that black view
  chocolate every piece of chocolate has its whole left edge, no sliver of another one follows a row's last, and
            the pieces are drawn the same with anti-aliasing as without
  heard     a sound right at a player's camera is heard, by everyone still in after each death, but not once
            that player is out of lives
  bottom    the last row shown is the picture's own, and what is below it is black
  depth     the line of depth each camera looks along is the same with anti-aliasing as without (it is what
            makes a camera nobody touches swing round)

my-view is a four-player match drawn as online, one player's view over the whole window.

    tools/split_screen_test.py [2 3 4 my-view] [--sizes 1536x864,2560x1289] [--aspects wide,4:3] [--keep]

macOS only. It needs an RT64 test build (-DCONKER_SCRIPTED_INPUT=ON), your ROM (--rom or CONKER_ROM), a save
with MULTI open (--save or NET_TEST_SAVE) and numpy. The window stays off the screen. A match takes about a
minute and a half, one at a time; results and pictures go to build/split-screen-test/<run>/.
"""
import argparse
import math
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "build/split-screen-test"
GAME = "ConkersBadFurDayRecompiled"
CHOCOLATE = (148, 57, 8)  # a piece's left edge, a pixel of the game's wide
PIECE = 5  # from one piece to the next, in the game's pixels
PICTURE = (2, 0, 290, 216)  # the part of the 292x216 picture the game draws
# CONKER_VIRTUAL_PAD scripts, in VIs: player 1 goes through the title to MULTI, the others join, and one
# computer character keeps the match going when one player is left.
PLAYER_1 = ["450 20 leftx=1", "650 20 a", "800 20 a", "950 20 a", "2700 20 a", "3900 20 a", "4300 30 leftx=1", "4700 30 a"]
JOIN = {2: 3100, 3: 3300, 4: 3500}


class Fault(Exception):
    pass


class Match:
    """A running match, and the folder its commands and pictures go through."""

    def __init__(self, args, name, players, size, wide, my_view):
        self.players = players
        self.my_view = my_view
        self.folder = OUT / name
        shutil.rmtree(self.folder, ignore_errors=True)
        data = self.folder / "conker-recomp-data"
        (data / "saves").mkdir(parents=True)
        shutil.copy(args.save, data / "saves/conker_us.bin")
        multiple = int(size.split("x")[1]) // 216  # drawn at the largest whole multiple that fits
        (data / "display.cfg").write_text(f"mode=windowed\nwindow_scale={multiple}\nwindow_widescreen={int(wide)}\n"
                                          f"widescreen={int(wide)}\nantialiasing=4\nsupersampling=0\n")
        pads = []
        for player in range(1, players + 1):
            pad = self.folder / f"p{player}.pad"
            pad.write_text("\n".join(PLAYER_1 if player == 1 else [f"{JOIN[player]} 20 start"]) + "\n")
            pads.append(str(pad))
        env = {key: value for key, value in os.environ.items() if not key.startswith("CONKER_")}
        env.update(CONKER_AUDIO="0", CONKER_SKIP_INTRO="1", CONKER_VIRTUAL_PAD=",".join(pads),
                   CONKER_SPLIT_SCREEN_TEST=str(self.folder), CONKER_PICTURE_REQUEST=str(self.folder / "want"),
                   WINDOW_SIZE=size, DYLD_INSERT_LIBRARIES=str(OUT / "picture.dylib"),
                   SDL_MAC_BACKGROUND_APP="1", SDL_WINDOW_ACTIVATE_WHEN_SHOWN="0")
        if my_view:
            env["CONKER_MY_VIEW_PORT"] = str(my_view)
            # Online the cameras are given an empty line of depth. Here the view drawn over the others is in it,
            # and the camera turns from a player who dies: the circle closes on them, off the view's middle.
            env["CONKER_TEST_DEPTH"] = "clear"
        env.update(pair.split("=", 1) for pair in args.env)
        self.log_path = self.folder / "run.log"
        with open(self.log_path, "wb") as log:
            self.process = subprocess.Popen([str(args.binary), str(args.rom)], cwd=self.folder, env=env,
                                            stdout=log, stderr=subprocess.STDOUT)
        try:
            self.wait(lambda: "split-screen test: in a match" in self.log(), "a match", 150)
        except BaseException:
            self.stop()  # or it would go on answering the next match's requests
            raise
        time.sleep(4)  # the camera comes in

    def log(self):
        return self.log_path.read_text(errors="replace")

    def wait(self, done, what, seconds):
        end = time.monotonic() + seconds
        while not done():
            if self.process.poll() is not None:
                raise Fault(f"the game ended (status {self.process.returncode}) before {what}")
            if time.monotonic() > end:
                raise Fault(f"no {what} after {seconds} s")
            time.sleep(0.02)

    def ask(self, name, text):
        part = self.folder / f"{name}.part"
        part.write_text(text + "\n")
        part.rename(self.folder / name)
        self.wait(lambda: not (self.folder / name).exists(), f"answer to {name}: {text}", 10)

    def do(self, *commands):
        self.ask("do", "\n".join(commands))

    def numbers(self, what):
        path = self.folder / what
        self.do(f"{what} {path}")
        return [np.array([float(number) for number in line.split()]) for line in path.read_text().splitlines()]

    def picture(self, name):
        path = self.folder / f"{name}.ppm"
        self.ask("want", str(path))
        self.wait(lambda: f"saved {name}.ppm" in self.log(), f"picture {name}", 10)
        width, height, pixels = read_ppm(path)
        return np.frombuffer(pixels, np.uint8).reshape(height, width, 3)

    def stop(self):
        self.process.terminate()
        try:
            self.process.wait(8)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait()


def read_ppm(path):
    data = path.read_bytes()
    header = re.match(rb"P6\n(\d+) (\d+)\n255\n", data)
    return int(header[1]), int(header[2]), data[header.end():]


class Layout:
    """Where the views are in the window: widened about its middle, or 4:3."""

    def __init__(self, match, wide, height, width):
        scale = [float(n) for n in re.findall(r"RT64 renders at ([\d.]+)x", match.log())][-1]
        shown = min(scale, height / 216)
        self.y = shown
        self.x = shown * (width / height) / (288 / 216) if wide else shown
        self.top = (height - 216 * shown) / 2
        self.middle = width / 2
        places = match.numbers("views")
        if match.my_view:  # drawn again over the whole picture, by the one machine that has it
            whole = np.array([PICTURE[0], places[0][1], PICTURE[2], places[-1][3]])
            self.views = {match.my_view: self.box(whole)}
        else:
            self.views = {player + 1: self.box(place) for player, place in enumerate(places)}

    def box(self, place):
        left, top, right, bottom = place
        return (self.middle + (left - 146) * self.x, self.top + top * self.y,
                self.middle + (right - 146) * self.x, self.top + bottom * self.y)


def cut(picture, box, step=1):
    """The pixels of a box, a pixel inside its edges; every `step`th for a quick look."""
    left, top, right, bottom = (round(edge) for edge in box)
    return picture[max(top, 0) + 1:bottom - 1:step, max(left, 0) + 1:right - 1:step].astype(int)


def dark_part(pixels):
    return float((pixels.max(axis=2) < 12).mean())


def below_score(box):
    left, top, right, bottom = box
    return left, top + (bottom - top) * 0.22, right, bottom


class Checks:
    def __init__(self, name):
        self.name = name
        self.failed = {}
        self.measured = {}

    def measure(self, check, view, good, text):
        self.measured.setdefault(check, []).append(f"P{view} {text}" if view else text)
        if not good:
            self.failed.setdefault(check, []).append(f"P{view}: {text}" if view else text)

    def report(self, problem=None):
        for check, texts in self.measured.items():
            verdict = "FAIL" if check in self.failed else "ok"
            print(f"  {verdict:4} {check:7} " + "; ".join(self.failed.get(check, texts)))
        if problem:
            print(f"  FAIL {problem}")


def check_sight(checks, layout, picture):
    for player, box in layout.views.items():
        view = cut(picture, box)
        green = view[..., 1] - np.maximum(view[..., 0], view[..., 2])
        rows = (green > 80).sum(axis=1)
        row = int(rows.argmax())  # the sight's level bars
        columns = np.flatnonzero(green[max(row - 1, 0):row + 2].max(axis=0) > 60)
        if rows[row] < 4 * layout.x:
            checks.measure("sight", player, False, "no sight")
            continue
        across = ((columns[0] + columns[-1]) / 2 - view.shape[1] / 2) / layout.x
        down = (row - view.shape[0] / 2) / layout.y
        checks.measure("sight", player, abs(across) <= 2 and abs(down) <= 3, f"off by {across:+.1f},{down:+.1f}")


def check_no_tint(checks, layout, picture, player):
    """A sight's tint takes all the blue out of what it covers: no column of the view is without any."""
    left, top, right, bottom = layout.views[player]
    view = cut(picture, (left, top + (bottom - top) * 0.3, right, bottom))
    without = (view[..., 2] <= 2).mean(axis=0)
    columns = int((without > 0.9).sum())
    checks.measure("tint", player, columns <= 4, f"{columns} columns tinted")


def check_chocolate(checks, layout, picture):
    """A row is one rectangle of a repeating picture, whose first column a half-covered edge fades."""
    edge = round(layout.y)
    for player, box in layout.views.items():
        view = cut(picture, box)
        view = view[:view.shape[0] // 3, :view.shape[1] // 2]
        brown = np.abs(view - CHOCOLATE).max(axis=2) <= 3
        if not brown.any():
            checks.measure("chocolate", player, False, "no chocolate")
            continue
        row = int(np.flatnonzero(brown.sum(axis=1) >= brown.sum(axis=1).max())[0])
        ends = np.flatnonzero(brown[row, :-1] & ~brown[row, 1:]) + 1
        starts = np.flatnonzero(~brown[row, :-1] & brown[row, 1:]) + 1
        widths = [int(end - start) for start, end in zip(starts, ends)]
        checks.measure("chocolate", player, widths == [edge] * 3, f"edges {widths} of {edge}")


def check_skull(checks, layout, picture, player):
    box = layout.views[player]
    light = cut(picture, below_score(box)).max(axis=2)
    rows, columns = np.nonzero(light > 24)
    if not len(rows):
        checks.measure("skull", player, False, "no skull")
        return
    view_width = box[2] - box[0]
    low, high = columns.min(), columns.max()
    across = ((low + high) / 2 - view_width / 2) / layout.x
    size = (high - low) / (box[3] - box[1])
    # The corners round the skull are black: specks there are what its picture holds where it should be clear.
    skull = light[rows.min():rows.max() + 1, low:high + 1]
    corner = max(min(skull.shape) // 8, 1)
    specks = max(int(part.max()) for part in (skull[:corner, :corner], skull[:corner, -corner:],
                                              skull[-corner:, :corner], skull[-corner:, -corner:]))
    checks.measure("skull", player, abs(across) <= 2 and size < 0.5 and specks <= 24,
                   f"off by {across:+.1f}, {size:.2f} wide, corners {specks}")


def check_sides(checks, layout, picture, player):
    """Nothing is left beside or below a black view: a line of what was there before."""
    left, top, right, bottom = layout.views[player]
    rows = slice(round(top + (bottom - top) * 0.25), round(bottom) - 1)
    brightest = 0
    for edge in (left, right):
        columns = slice(max(round(edge) - 3, 0), max(round(edge) + 3, 0))
        if columns.stop > columns.start:
            brightest = max(brightest, int(picture[rows, columns].max(initial=0)))
    checks.measure("sides", player, brightest <= 24, f"{brightest}")


def check_text(checks, layout, picture, player):
    """Over a black view the small letters after the place (th, nd) are white or black, hardly any grey."""
    left, top, right, bottom = layout.views[player]
    middle = (left + right) / 2
    text = cut(picture, (middle + 14 * layout.y, top + 5 * layout.y, middle + 23.5 * layout.y, top + 13 * layout.y)).min(axis=2)
    lit = int((text > 40).sum())
    grey = float(((text > 40) & (text < 200)).sum()) / max(lit, 1)
    checks.measure("text", player, lit > 0 and grey <= 0.12, f"{grey:.2f} grey")


def check_heard(checks, match, alive):
    """Everyone still in the match hears a sound beside them, and nobody else does."""
    for player, volume in enumerate(match.numbers("heard"), 1):
        heard = int(volume[0])
        if player in alive:
            checks.measure("heard", player, heard > 16000, f"in {heard}")
        else:
            checks.measure("heard", player, heard < 4000, f"out {heard}")


def check_bottom(checks, layout, picture, name):
    """The last row shown is the picture's own, like the one above it, and what is below is black."""
    last = math.floor(layout.top + 215 * layout.y + 0.01) - 1
    step = np.abs(picture[last].astype(int) - picture[last - 1]).max(axis=1)
    step = step[:len(step) // 16 * 16].reshape(-1, 16).mean(axis=1).max()
    below = int(picture[last + 1:].max(initial=0))
    checks.measure("bottom", 0, step <= 12 and below <= 12, f"{name}: step {step:.0f}, {below} below")


def apart_by(one, other):
    return float(np.median(np.abs(one[4:288] - other[4:288])))


def settled_depth(match):
    """The cameras' lines of depth once they no longer change, or as they are after 10 s."""
    lines = match.numbers("depth")
    for _ in range(10):
        time.sleep(1)
        before, lines = lines, match.numbers("depth")
        if all(apart_by(one, other) < 100 for one, other in zip(before, lines)):
            break
    return lines


def check_antialiasing(checks, match, layout):
    """The HUD's pictures and the cameras' lines of depth are the same with anti-aliasing as without."""
    # With a piece of chocolate gone: the lower row's two, moved to the right, are followed by a third in the
    # repeating picture, and a half-covered edge lets a sliver of it in.
    match.do(*[f"health {player} 5" for player in range(1, match.players + 1)])
    smooth = settled_depth(match)
    picture = match.picture("five")
    match.do("antialiasing 1")
    time.sleep(1.5)
    plain = settled_depth(match)
    plain_picture = match.picture("plain")
    match.do("antialiasing 4", *[f"health {player} 6" for player in range(1, match.players + 1)])
    time.sleep(1.5)
    for player, box in layout.views.items():
        one, other = (cut(shown, box) for shown in (picture, plain_picture))
        rows, columns = np.nonzero(np.abs(other - CHOCOLATE).max(axis=2) <= 3)
        if not len(rows):
            continue  # said by check_chocolate
        piece = slice(rows.min(), rows.min() + 2 * round(layout.y)), slice(columns.min(), columns.min() + 14 * round(layout.y))
        pieces = other[piece][..., 0] - other[piece][..., 2] > 100  # not what shows between them
        apart = int(np.abs(one[piece] - other[piece]).max(axis=2)[pieces].max())
        edge = round(layout.y)
        top, left = rows.min() + PIECE * edge, columns.min() + 3 * PIECE * edge
        after = slice(top, top + 4 * edge), slice(left - 1, left + 2)
        redder = (one[after][..., 0] - one[after][..., 2]) - (other[after][..., 0] - other[after][..., 2])
        sliver = int(np.median(redder, axis=0).max())
        checks.measure("chocolate", player, apart <= 2 and sliver < 20, f"{apart} apart, {sliver} past")
    if match.my_view:
        return
    for player, (one, other) in enumerate(zip(smooth, plain), 1):
        apart = apart_by(one, other)
        checks.measure("depth", player, apart <= 1500, f"{apart:.0f} apart")


def check_death(checks, match, layout, player, alive):
    """Kills a player for good and follows the circle closing on their view, to the skull."""
    before = match.picture(f"before-{player}")
    match.do(f"lives {player} 1", f"die {player}")
    end = time.monotonic() + (14 if player in layout.views else 7)
    wipes = 0
    while time.monotonic() < end:
        name = f"death-{player}-{wipes}"
        picture = match.picture(name)
        for other in alive:
            if other != player and other in layout.views:
                seen = layout.views[other]
                darker = dark_part(cut(picture, seen, 4)) - dark_part(cut(before, seen, 4))
                if darker > 0.25:
                    shutil.copy(match.folder / f"{name}.ppm", match.folder / f"darkened-{other}.ppm")
                    checks.measure("wipe", player, False, f"P{other} darkened by {darker:.0%}")
        if player not in layout.views:
            continue
        view = below_score(layout.views[player])
        lit = cut(picture, view, 2).max(axis=2) > 24
        part = lit.mean()
        rows, columns = np.nonzero(lit)
        # A circle well inside the view: its sides are its own, and the skull has not come yet.
        if 0.015 < part < 0.3 and wipes < 8:
            across = (columns.min() + columns.max() - lit.shape[1]) / layout.x
            checks.measure("wipe", player, abs(across) <= 4, f"off by {across:+.1f}")
            wipes += 1
        if part == 0:
            break
    if player in layout.views:
        if not wipes:
            checks.measure("wipe", player, False, "no closing circle seen")
        time.sleep(1.5)  # the skull comes up
        picture = match.picture(f"out-{player}")
        check_skull(checks, layout, picture, player)
        check_sides(checks, layout, picture, player)
        if not match.my_view:  # which leaves the score out over a black view
            check_text(checks, layout, picture, player)


def play(args, players, size, wide, my_view=0):
    name = f"{players}p-{size}-{'wide' if wide else '4x3'}" + (f"-my-view-{my_view}" if my_view else "")
    print(f"{name}", flush=True)
    checks = Checks(name)
    match = None
    problem = None
    try:
        match = Match(args, name, players, size, wide, my_view)
        picture = match.picture("match")
        height, width, _ = picture.shape
        layout = Layout(match, wide, height, width)
        check_bottom(checks, layout, picture, "match")
        check_chocolate(checks, layout, picture)
        check_antialiasing(checks, match, layout)
        check_heard(checks, match, range(1, players + 1))
        if my_view:
            match.do(*[f"sight {player}" for player in range(1, players + 1) if player != my_view])
            time.sleep(1)
            check_no_tint(checks, layout, match.picture("others"), my_view)
        match.do(*[f"sight {player}" for player in range(1, players + 1)])
        time.sleep(1)
        picture = match.picture("sight")
        check_sight(checks, layout, picture)
        check_bottom(checks, layout, picture, "sight")
        # Player 2 first, with every other view still there to be drawn over.
        alive = list(range(1, players + 1))
        order = [player for player in (2, 1, 3, 4) if player <= players][:-1]
        if my_view:
            order = [player for player in order if player != my_view][:1] + [my_view]
        for player in order:
            check_death(checks, match, layout, player, alive)
            alive.remove(player)
            check_heard(checks, match, alive)
        picture = match.picture("out")
        check_bottom(checks, layout, picture, "out")
    except Fault as fault:
        problem = str(fault)
    finally:
        if match:
            match.stop()
    checks.report(problem)
    good = not checks.failed and not problem
    if good and not args.keep and match:
        shutil.rmtree(match.folder)
    return good


def build_picture_library():
    OUT.mkdir(parents=True, exist_ok=True)
    source = ROOT / "tests/split_screen/picture.m"
    library = OUT / "picture.dylib"
    if not library.exists() or library.stat().st_mtime < source.stat().st_mtime:
        subprocess.run(["clang", "-O1", "-dynamiclib", "-fobjc-arc", "-framework", "AppKit", "-framework", "Metal",
                        "-framework", "QuartzCore", "-framework", "IOSurface", "-o", library, source], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("matches", nargs="*", help="2, 3, 4 (players) or my-view (default: all)")
    parser.add_argument("--binary", type=Path, default=ROOT / "build/rt64" / GAME)
    parser.add_argument("--rom", type=Path, default=os.environ.get("CONKER_ROM"))
    parser.add_argument("--save", type=Path, default=os.environ.get("NET_TEST_SAVE"))
    parser.add_argument("--sizes", default="1536x864")
    parser.add_argument("--aspects", default="wide")
    parser.add_argument("--env", action="append", default=[], metavar="NAME=VALUE", help="for the game")
    parser.add_argument("--keep", action="store_true", help="keep the pictures of matches that pass too")
    args = parser.parse_args()
    if sys.platform != "darwin":
        sys.exit("macOS only: the pictures come from the Metal layer")
    for what in ("binary", "rom", "save"):
        path = getattr(args, what)
        if not path or not Path(path).is_file():
            sys.exit(f"--{what}: no such file ({path})")
        setattr(args, what, Path(path).resolve())
    matches = args.matches or ["2", "3", "4", "my-view"]
    if unknown := [match for match in matches if match not in ("2", "3", "4", "my-view")]:
        parser.error(f"unknown match: {', '.join(unknown)}")
    build_picture_library()
    results = []
    for size in args.sizes.split(","):
        for aspect in args.aspects.split(","):
            for match in matches:
                if match == "my-view":
                    results.append(play(args, 4, size, aspect == "wide", my_view=3))
                else:
                    results.append(play(args, int(match), size, aspect == "wide"))
    print(f"{results.count(True)} of {len(results)} matches passed")
    sys.exit(0 if all(results) else 1)


if __name__ == "__main__":
    main()
