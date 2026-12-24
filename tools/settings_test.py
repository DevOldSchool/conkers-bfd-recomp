#!/usr/bin/env python3
"""Changes every setting the game has while it runs, and fails on a crash, a freeze or a setting missed.

It needs the RT64 build (most freezes are the renderer's), your ROM and a screen: each run opens a window.

  menus   A scripted pad opens the debug menu and the OPTIONS page and changes every row there, as a
          player would. A row that is not in the lists below, or that changed nothing, fails the run,
          so a new option has to be added here.
  mix     No menus: the game itself (CONKER_SETTINGS_TEST, src/runtime/settings_test.cpp) goes through
          every value of every setting, then changes up to three at a time at random. This is what finds
          settings that only break together. The seed names the sequence; the exact moment of each
          change still differs from run to run, so repeat a seed to look for a rare freeze.

  graphics  The mix with the graphics settings alone, faster, and frame interpolation always on: a freeze
          between the renderer's threads can take a hundred changes to hit.

    tools/settings_test.py [menus mix graphics] [--seeds 1,2] [--seconds 60] [--every 250] [--jobs 2]
                           [--report <debug report folder>] [--modes]

The mix runs on the title and its attract scenes, or with --report in the scene of a debug report (the
debug menu's SAVE DEBUG REPORT). --modes also changes the display mode, which takes over the screen.
Each run has a data folder of its own, so your settings and saves are not touched. Results go to
build/settings-test/<run>/run.log, with every thread's stack in stacks.txt when it froze (macOS).
"""
import argparse
import concurrent.futures
import os
import re
import shutil
import signal
import subprocess
import sys
import time
from pathlib import Path

PARTS = ("menus", "mix", "graphics")
ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "build/settings-test"
FROZEN_AFTER = 10  # seconds without a new alive line, or without a new picture
START_FRAMES = 30  # after which the game counts as started
START_TIME = 40    # seconds without one until then: a first run compiles shaders
FRAME_RATE = 60    # the walks' setting
GRAPHICS_EVERY = 150  # milliseconds between the graphics part's changes
BAD_LINES = re.compile(r"main thread stuck|GPU fault|heap check: .*corrupt|Assertion|terminate called|could not write")

# The DEBUG VIEW page: each row's name in the log, and the presses that take it through its values and back.
DEBUG_VIEW = [("SHOW FPS", 2), ("SHOW POSITION", 2), ("INSPECT", 2), ("FREE CAMERA", 2), ("AA", 5), ("PACKS", 2),
              ("SHARP DISTANCE", 2)]
# The GRAPHICS page's rows after the display mode, and what the log says when one changes.
GRAPHICS = [("4:3 / WIDESCREEN", 2, r"window picture: "), ("resolution", 2, r"window scale: "),
            ("ANTIALIASING", 5, r"supersampling: on"), ("SHARP TEXT", 2, r"sharper text and menus: "),
            ("SHARP DISTANCE", 2, r"sharp distance: "), ("TEXTURE PACKS", 2, r"texture packs: "),
            ("FRAME RATE", 2, r"frame rate: "), ("FRAME INTERPOLATION", 2, r"frame interpolation off")]
# The CONTROLS page's rows before the button mappings, with what the log says ({n} the controller).
CONTROLS = [("INVERT AIM", r"controller {n}: invert aim"), ("INVERT CAMERA", r"controller {n}: invert camera"),
            ("INVERT SWIMMING", r"controller {n}: invert swimming"), ("INVERT FLYING", r"controller {n}: invert flying"),
            ("STICK AIM", r"controller {n}: stick aim"), ("MOUSE AIM", r"mouse aim \d"),
            ("INVERT MOUSE AIM", r"invert mouse aim"), ("SLOW ZOOM AIM", r"slow zoom aim")]
CONTROL_DEVICES = ["1", "keyboard", "2", "3", "4"]  # as the CONTROLLER row steps through them
PAD_BUTTONS = 15    # kMappedButtons (src/platform/input.hpp)
KEYBOARD_ROWS = 22  # kKeyRows


class Pad:
    """A CONKER_VIRTUAL_PAD script: presses one after another, in game frames, so that the stall some
    settings make when they change cannot swallow the next press."""

    def __init__(self, start):
        self.at = start
        self.lines = []

    def press(self, *controls, times=1, hold=6, gap=6):
        for _ in range(times):
            self.lines.append(f"{self.at} {hold} {' '.join(controls)}")
            self.at += hold + gap

    def wait(self, frames):
        self.at += frames

    def seconds(self):
        return self.at / FRAME_RATE


def walk_debug_menu(switches):
    """The debug menu's DEBUG VIEW and ENHANCEMENTS, and what the log must then hold."""
    pad = Pad(600)
    expect = []
    pad.press("leftstick", "rightstick")
    pad.wait(60)
    pad.press("a")
    for name, presses in DEBUG_VIEW:
        pad.press("dpright", times=presses)
        pad.press("dpdown")
        expect.append((f"DEBUG VIEW {name}", rf"debug menu: {re.escape(name)}  ", presses))
    # The page wraps round, so this is SHOW FPS a third time, unless a row was added.
    pad.press("dpright", times=2)
    expect.append(("DEBUG VIEW wraps round to SHOW FPS (else a row is missing from DEBUG_VIEW)",
                   r"debug menu: SHOW FPS  ", DEBUG_VIEW[0][1] + 2))
    pad.press("b")
    pad.press("dpdown")
    pad.press("a")
    for name in switches:
        pad.press("dpright", times=2)
        pad.press("dpdown")
        expect.append((f"ENHANCEMENTS {name}", rf"debug menu: {re.escape(name)} (on|off)", 2))
    pad.press("start")
    pad.wait(180)  # play goes on with everything as it was
    return pad, expect


def walk_controls(devices):
    """The debug menu's CONTROLS page, for some of CONTROL_DEVICES."""
    pad = Pad(600)
    expect = []
    pad.press("leftstick", "rightstick")
    pad.wait(60)
    pad.press("dpdown", times=2)
    device = 0
    for label in devices:
        pad.press("a")  # the page opens on its first row, CONTROLLER, which keeps its choice
        pad.press("dpright", times=CONTROL_DEVICES.index(label) - device)
        device = CONTROL_DEVICES.index(label)
        number = label if label != "keyboard" else "1"
        for name, line in CONTROLS:
            pad.press("dpdown")
            pad.press("dpright")
            pad.press("dpleft")
            expect.append((f"CONTROLS {label}: {name}", line.format(n=number), 2))
        if label == "1":
            for _ in range(PAD_BUTTONS):
                pad.press("dpdown")
                pad.press("righttrigger=1")  # clears it
                pad.press("leftshoulder")    # puts it back
            pad.press("a")                   # the last one: a press maps it
            pad.wait(20)
            pad.press("y")
            pad.wait(20)
            pad.press("dpdown")
            pad.press("a")
            expect.append(("CONTROLS 1: each button cleared and put back", r"controller 1: .* is ", 2 * PAD_BUTTONS))
            expect.append(("CONTROLS 1: RESET BUTTONS", r"controller 1: buttons as they were", 1))
        elif label == "keyboard":
            for _ in range(KEYBOARD_ROWS):
                pad.press("dpdown")
                pad.press("righttrigger=1")
                pad.press("leftshoulder")
            pad.press("a")
            pad.wait(20)
            pad.press("key=K")
            pad.wait(20)
            pad.press("dpdown")
            pad.press("a")
            expect.append(("CONTROLS keyboard: each row cleared and put back", r"keyboard: .* is ", 2 * KEYBOARD_ROWS))
            expect.append(("CONTROLS keyboard: RESET BUTTONS", r"keyboard: keys as they were", 1))
        pad.press("b")
    pad.press("start")
    pad.wait(180)
    return pad, expect


def walk_options(modes):
    """The title's OPTIONS page: VOLUME, then every row of GRAPHICS."""
    pad = Pad(400)
    expect = []
    pad.press("leftx=1", hold=8, gap=232)
    pad.press("leftx=1", hold=8, gap=252)
    pad.press("a", hold=8, gap=112)

    def row(control, times=1):
        pad.press(control, times=times, hold=8, gap=32)  # the page's joysticks take a moment to move

    row("leftx=-1")
    row("leftx=1")
    expect.append(("OPTIONS VOLUME", r"\] volume \d", 2))
    row("lefty=1", 2)
    pad.press("a", hold=8, gap=52)
    if modes:
        for _ in range(3):
            pad.press("leftx=1", hold=8, gap=172)
        expect.append(("GRAPHICS display mode", r"display mode: ", 4))
    for name, presses, line in GRAPHICS:
        row("lefty=1")
        row("leftx=1", presses)
        expect.append((f"GRAPHICS {name}", line, 1))
    # The page wraps round to the display mode, and then to the shape again.
    row("lefty=1", 2)
    row("leftx=1")
    expect.append(("GRAPHICS wraps round (else a row is missing from GRAPHICS)", GRAPHICS[0][2], GRAPHICS[0][1] + 1))
    row("b")
    pad.wait(180)
    return pad, expect


class Run:
    """One run of the game, watched until it ends, freezes or has run its time."""

    def __init__(self, args, name, env, seconds, smooth=False, exits=False):
        self.name = name
        self.seconds = seconds
        self.exits = exits  # it is to end by itself (CONKER_TEST_EXIT_AT) within that time
        self.folder = OUT / name
        shutil.rmtree(self.folder, ignore_errors=True)
        data = self.folder / "conker-recomp-data"
        data.mkdir(parents=True)
        # A window at half size, whatever the default mode, and frame interpolation from the start if asked.
        (data / "display.cfg").write_text("mode=windowed\nwindow_scale=2\n")
        (data / "frame_rate.cfg").write_text(f"fps={60 if smooth else 30}\nsmooth={int(smooth)}\n")
        self.log_path = self.folder / "run.log"
        clean = {key: value for key, value in os.environ.items() if not key.startswith("CONKER_")}
        self.env = {**clean, "CONKER_AUDIO": "0", "CONKER_SKIP_INTRO": "1", **env}
        self.command = [str(args.binary), str(args.rom)]
        self.problems = []

    def log(self):
        return self.log_path.read_text(errors="replace")

    def sample(self, process):
        if sys.platform == "darwin":
            subprocess.run(["/usr/bin/sample", str(process.pid), "1", "-file", str(self.folder / "stacks.txt")],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False)

    def frozen(self, process, what):
        self.sample(process)
        changes = re.findall(r"settings test: (\d+: .*)", self.log())[-6:]
        self.problems.append(f"FROZE: {what}" + (f"; last changes: {', '.join(changes)}" if changes else ""))

    def watch(self, process):
        started = time.monotonic()
        last_alive = last_shown = started
        frame = shown = None
        while time.monotonic() - started < self.seconds:
            time.sleep(0.5)
            now = time.monotonic()
            if process.poll() is not None:
                if self.exits and process.returncode == 0:
                    return
                self.problems.append(f"the game ended by itself (status {process.returncode})")
                return
            alive = re.findall(r"settings test: alive, frame (\d+), (\d+) shown", self.log())
            if alive and alive[-1][0] != frame:
                frame, last_alive = alive[-1][0], now
            if alive and alive[-1][1] != shown:
                shown, last_shown = alive[-1][1], now
            # The first frames wait for the button pictures to be drawn, long on a busy computer.
            limit = FROZEN_AFTER if frame is not None and int(frame) > START_FRAMES else START_TIME
            if now - last_alive > limit:
                return self.frozen(process, f"no game frame for {limit} s after frame {frame}")
            if now - last_shown > limit:
                return self.frozen(process, f"no picture shown for {limit} s")
        if self.exits:
            self.frozen(process, f"it had not finished after {self.seconds:.0f} s")

    def run(self):
        with open(self.log_path, "wb") as log:
            process = subprocess.Popen(self.command, cwd=self.folder, env=self.env, stdout=log, stderr=subprocess.STDOUT)
            try:
                self.watch(process)
                if process.poll() is None:
                    process.send_signal(signal.SIGTERM)
                    try:
                        process.wait(10)
                    except subprocess.TimeoutExpired:
                        if not self.problems:
                            self.sample(process)
                            self.problems.append("FROZE: it did not quit within 10 s")
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait()
        if not self.problems and process.returncode not in (0, -signal.SIGTERM):
            self.problems.append(f"it crashed quitting (status {process.returncode})")
        self.problems += sorted(set(line.strip() for line in self.log().splitlines() if BAD_LINES.search(line)))
        return self


def run_walk(args, name, pad, expect):
    script = OUT / f"{name}.pad"
    script.write_text("\n".join(pad.lines) + "\n")
    env = {"CONKER_VIRTUAL_PAD": str(script), "CONKER_VIRTUAL_PAD_FRAMES": "1", "CONKER_SETTINGS_TEST": "alive"}
    # The game quits by itself at the script's end, however long its stalls made that take.
    env["CONKER_TEST_EXIT_AT"] = str(pad.at)
    run = Run(args, name, env, pad.seconds() * 3 + START_TIME, smooth=True, exits=True).run()
    log = run.log()
    for what, line, times in expect:
        found = len(re.findall(line, log))
        if found < times:
            run.problems.append(f"{what}: changed {found} times, not {times}")
    return run


def run_mix(args, seed, graphics=False):
    every = min(args.every, GRAPHICS_EVERY) if graphics else args.every
    env = {"CONKER_SETTINGS_TEST": f"{seed}:{every}" + (":graphics" if graphics else "") + (":modes" if args.modes else "")}
    if args.report:
        env.update(CONKER_SAVE_CHECK=str(args.report), CONKER_SAVE_CHECK_PLAY="1")
    # Odd seeds start with frame interpolation on, which adds the renderer's waits between its threads.
    run = Run(args, f"{'graphics' if graphics else 'mix'}-{seed}", env, args.seconds, smooth=graphics or seed % 2 == 1).run()
    if not run.problems and "every value of every setting tried" not in run.log():
        run.problems.append("it ended before every setting was tried: give it more --seconds")
    if args.report and "restored at frame" not in run.log():
        run.problems.append("the debug report was not restored")
    return run


def switch_labels(args):
    """The ENHANCEMENTS page's rows, asked of the build itself."""
    run = Run(args, "switches", {"CONKER_SETTINGS_TEST": "alive"}, 6).run()
    labels = re.findall(r"settings test: switch (.*)", run.log())
    if not labels:
        sys.exit(f"the game did not start: {run.problems}\n{run.log()[-2000:]}")
    return labels


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("parts", nargs="*", metavar="menus|mix|graphics", help="what to run (all three)")
    parser.add_argument("--binary", type=Path, default=ROOT / "build/rt64/ConkersBadFurDayRecompiled")
    parser.add_argument("--rom", type=Path, default=os.environ.get("CONKER_ROM"), help="or CONKER_ROM")
    parser.add_argument("--seeds", default="1,2")
    parser.add_argument("--seconds", type=int, default=60, help="length of each mix")
    parser.add_argument("--every", type=int, default=250, help="milliseconds between changes")
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--report", type=Path, help="play the mix in this debug report's scene")
    parser.add_argument("--modes", action="store_true", help="change the display mode too (takes over the screen)")
    args = parser.parse_args()
    parts = args.parts or list(PARTS)
    if set(parts) - set(PARTS):
        parser.error(f"the parts are {', '.join(PARTS)}")
    if args.rom is None:
        parser.error("give your ROM with --rom or CONKER_ROM")
    args.binary, args.rom = args.binary.resolve(), args.rom.resolve()
    if args.report:
        args.report = args.report.resolve()
    for path in (args.binary, args.rom, args.report):
        if path is not None and not path.exists():
            parser.error(f"{path} does not exist")
    OUT.mkdir(parents=True, exist_ok=True)

    work = []
    if "menus" in parts:
        switches = switch_labels(args)
        work.append(lambda: run_walk(args, "debug-menu", *walk_debug_menu(switches)))
        work.append(lambda: run_walk(args, "controls-pads", *walk_controls(["1", "2", "3", "4"])))
        work.append(lambda: run_walk(args, "controls-keyboard", *walk_controls(["keyboard"])))
        work.append(lambda: run_walk(args, "options", *walk_options(args.modes)))
    for part in ("graphics", "mix"):
        if part in parts:
            for seed in args.seeds.split(","):
                work.append(lambda seed=int(seed), part=part: run_mix(args, seed, graphics=part == "graphics"))

    failed = False
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        for done in concurrent.futures.as_completed([pool.submit(job) for job in work]):
            run = done.result()
            failed |= bool(run.problems)
            print(f"{'FAIL' if run.problems else 'ok  '} {run.name}", flush=True)
            for problem in run.problems:
                print(f"       {problem}")
            if run.problems:
                print(f"       {run.log_path}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
