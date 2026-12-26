#!/usr/bin/env python3
"""US playthrough checks. See tests/playthrough/README.md."""
import argparse
import concurrent.futures
import csv
from copy import copy
from contextlib import contextmanager
from dataclasses import asdict, dataclass, replace
from functools import partial
import hashlib
import itertools
import json
import math
import os
from pathlib import Path
import re
import secrets
import socket
import subprocess
import tempfile
import time

import regress
import whole_game

DATA = regress.ROOT / "tests/playthrough"
OUT = regress.ROOT / "build/playthrough"
MATCH_FRAMES = 4500
# Right turns in MULTI, mode byte (+0x2c of the menu state), scene. Deathmatch
# shares maps with other modes, so a scene number alone cannot identify a match.
MODES = {
    "deathmatch": (0, 4, 48), "war": (1, 6, 45), "tank": (2, 2, 36),
    "race": (3, 7, 51), "beach": (5, 5, 43), "raptor": (6, 3, 63), "heist": (7, 1, 26),
}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def script(presses, end):
    return regress.replay_text({"input": presses}, 0, end, {})


def multi_inputs(mode):
    turns, _, _ = MODES[mode]
    menu = json.loads((regress.CASES / "multi-controls.json").read_text())["start"]["input"]
    if turns:
        menu = [p for p in menu if p["at"] <= 400 or p["at"] >= 1650]
        menu.extend({"at": 550 + 100 * i, "stick": [80, 0], "hold": 4} for i in range(turns))
        menu.append({"at": 1250, "buttons": "A", "hold": 7})
        menu.append({"at": 2850, "buttons": "A", "hold": 5})
    start = 3000 if mode == "race" else 3900
    one = menu + [{"at": start, "stick": [0, 80], "hold": 120},
                  {"at": 4150, "buttons": "R", "hold": 50}]
    two = [{"at": 1900, "buttons": "START", "hold": 10},
           {"at": 2400, "buttons": "A", "hold": 10},
           {"at": start, "stick": [45, 75], "hold": 120},
           {"at": 4250, "buttons": "R", "hold": 50}]
    return script(one, MATCH_FRAMES), script(two, MATCH_FRAMES)


def together(host, guest):
    lines = []
    for a, b in zip(host.splitlines(), guest.splitlines()):
        if a.startswith("#"):
            lines.append(a)
        else:
            fields = a.split()
            fields[3] = b.split()[2]
            lines.append(" ".join(fields))
    return "\n".join(lines) + "\n"


def environment(folder):
    env = {k: v for k, v in os.environ.items() if not k.startswith(("CONKER_", "RECOMPLAUNCHER_"))}
    env.update(CONKER_AUDIO="0", CONKER_SKIP_INTRO="1", CONKER_SAVE_SNAPSHOTS="0",
               CONKER_FIXED_STEP="1", CONKER_60FPS="0", CONKER_EVENT_LOG="1",
               CONKER_FRAME_LOG=str(folder / "frames.log"))
    return env


def launch(args, folder, replay, end, dumps=(), network=(), token=None, *,
           cutscenes=None, teleports=(), key_at=None, walk=(), beetles_at=None, marvin_at=None, pitchfork_at=None,
           barry_at=None, buff_at=None, haybot_at=None, wires_at=None, pauses=(), clear_depth=False, speed=16,
           controls=None):
    (folder / "conker-recomp-data/saves").mkdir(parents=True, exist_ok=True)
    (folder / "pad.log").write_text(replay)
    env = environment(folder)
    env.update(CONKER_TEST_SPEED=str(speed), CONKER_TEST_EXIT_AT=str(end))
    if getattr(args, "watch", False):
        env.update(CONKER_TEST_SPEED="1", CONKER_AUDIO="1", CONKER_AUDIO_STATS="1")
    if getattr(args, "watch", False) or getattr(args, "windowed", False):
        env.update(CONKER_DISPLAY="windowed", CONKER_TEST_ASPECT="292:216")
    if clear_depth:
        env["CONKER_TEST_DEPTH"] = "clear"
    if controls:
        env["CONKER_REPLAY_CONTROLS"] = str(controls)
        if getattr(args, "keys", None):
            env["CONKER_REPLAY_KEYS"] = args.keys
    if haybot_at:
        env["CONKER_TEST_HAYBOT_AT"] = str(haybot_at)
    if wires_at:
        env["CONKER_TEST_WIRES_AT"] = ",".join(map(str, wires_at))
    if buff_at:
        env["CONKER_TEST_BUFF_AT"] = str(buff_at)
    if barry_at:
        env["CONKER_TEST_BARRY_AT"] = str(barry_at)
    if pitchfork_at:
        env["CONKER_TEST_PITCHFORK_AT"] = str(pitchfork_at)
    if marvin_at:
        env["CONKER_TEST_MARVIN_AT"] = str(marvin_at)
    if beetles_at:
        env["CONKER_TEST_BEETLES_AT"] = str(beetles_at)
    if key_at:
        env["CONKER_TEST_KEY_AT"] = str(key_at)
    if walk:
        require(not any(lo <= t <= hi for lo, hi, *_ in walk for t, *_ in teleports),
                "cannot teleport during a steering interval")
        path = folder / "walk.log"
        path.write_text("".join(" ".join(map(str, row)) + "\n" for row in walk))
        env["CONKER_TEST_WALK"] = str(path)
    if cutscenes:
        env["CONKER_TEST_CUTSCENES"] = cutscenes
    if pauses:
        path = folder / "cuts.log"
        path.write_text("".join(" ".join(map(str, row)) + "\n" for row in pauses))
        env["CONKER_TEST_CUTS"] = str(path)
    if teleports:
        path = folder / "teleports.log"
        path.write_text("".join(" ".join(map(str, row)) + "\n" for row in teleports))
        env["CONKER_TEST_TELEPORTS"] = str(path)
    if dumps:
        env.update(CONKER_STATE_DUMP_FRAMES=",".join(map(str, dumps)), CONKER_STATE_DUMP_DIR=str(folder))
    if network:
        env.update(CONKER_NET_TEST_INPUT=str(folder / "pad.log"), CONKER_NET_TOKEN=token,
                   CONKER_NET_PORTMAP="0", CONKER_NET_NO_REJOIN="1",
                   CONKER_FRAME_INPUT_LOG=str(folder / "input.log"),
                   CONKER_STATE_HASH_LOG=str(folder / "hash.log"), CONKER_STATE_HASH_EVERY="30")
    else:
        env["CONKER_FRAME_INPUT_REPLAY"] = str(folder / "pad.log")
    with (folder / "run.log").open("w") as log:
        return subprocess.Popen([args.binary, args.rom, *network], cwd=folder, env=env,
                                stdout=log, stderr=subprocess.STDOUT)


def finish(process, folder, end, timeout):
    try:
        code = process.wait(timeout=timeout)
    except subprocess.TimeoutExpired:
        raise ValueError(f"timeout after {timeout}s") from None
    log = (folder / "run.log").read_text(errors="replace")
    require("[conker] heap damaged" not in log, "heap damage reported")
    # With variable-length cutscenes the caller checks the gameplay input count.
    exit_at = re.search(r"\[conker\] test exit at frame (\d+)\n", log)
    if code or not exit_at:
        error = re.search(r"\[conker\] ((?:(?:refused|invalid) test (?:teleport|walking|cut)|test key failed)[^\n]*)", log)
        raise ValueError(error[1] if error else f"early exit ({code})")
    if end is None:
        end = int(exit_at[1])
    require(int(exit_at[1]) == end, f"expected exit at frame {end}, got {exit_at[1]}")
    require(not re.search(r"net: .*?(?:OUT OF SYNC|DROPPED|dropped from frame|rejoining the session)", log),
            "peer lost or out of sync")
    rows = [line.split() for line in (folder / "frames.log").read_text().splitlines()]
    require(len(rows) == end - 1, f"got {len(rows)} rendered frames, expected {end - 1}")
    require(all(len(r) == 10 and all(math.isfinite(float(v)) for v in r[3:]) for r in rows),
            "malformed or non-finite frame")
    return log, [int(r[2], 16) for r in rows], rows


def multi(args, folder, mode, online):
    one, two = multi_inputs(mode)
    peers = []
    dumps = [2980, 3150] if mode == "race" else [3880, 4050, 4170, 4270]
    try:
        if online:
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
                sock.bind(("127.0.0.1", 0))
                port = sock.getsockname()[1]
            token = secrets.token_hex(8)
            for role, pad, options in [
                ("host", one, ["--net-host", str(port), "--net-players", "2"]),
                ("guest", two, ["--net-join", f"127.0.0.1:{port}"]),
            ]:
                path = folder / role
                peers.append((launch(args, path, pad, MATCH_FRAMES, dumps, options + ["--net-lan-only"], token), path))
        else:
            peers.append((launch(args, folder, together(one, two), MATCH_FRAMES, dumps), folder))
        deadline = time.monotonic() + (240 if online else 120)
        while any(proc.poll() is None for proc, _ in peers):
            for proc, path in peers:
                require(proc.returncode in (0, None), f"{path.name} exited with {proc.returncode}")
            require(time.monotonic() < deadline, "match timed out")
            time.sleep(0.2)
        for proc, path in peers:
            finish(proc, path, MATCH_FRAMES, 1)
    finally:
        for proc, _ in peers:
            if proc.poll() is None:
                proc.kill()
            proc.wait()
    for _, path in peers:
        check_match(mode, path, dumps)
    if online:
        compare_peers(folder / "host", folder / "guest")


def check_match(mode, folder, frames):
    _, kind, scene = MODES[mode]
    positions = []
    for i, frame in enumerate(frames):
        dump = regress.Dump(folder / f"frame{frame}.bin")
        require(dump.read("scene") == scene and dump.read("u8:0x800BE616") == 1 and
                dump.read("u8:[0x8008FDD4]+0x2c") == kind, f"not in {mode} at frame {frame}")
        # my_view.cpp: the last view index is zero in a one-player match with bots.
        require(dump.read("u32:0x80082FA0") == 1, f"expected two player views at {frame}")
        # players.hpp: player n is actor n. Only one controller holds R at a time.
        pair = []
        for port in range(2):
            actor = 0x800CC2D0 + 0x32C * port
            aim = dump.read(f"u8:[{actor + 0x31C:#x}]+0x198")
            require(aim is not None, f"missing player {port + 1} at {frame}")
            if mode == "deathmatch":
                require(aim == int(i == port + 2), f"player {port + 1} aim {aim} at {frame}")
            pair.append([dump.read(f"f32:{actor + offset:#x}") for offset in (0x14, 0x18, 0x1C)])
        positions.append(pair)
    for port in range(2):
        moved = math.dist(positions[0][port], positions[1][port])
        require(math.isfinite(moved) and moved > 10, f"player {port + 1} moved {moved:.1f} units")


def peer_rows(path, hashes):
    width = 257 if hashes else 10
    with path.open() as log:
        for line in log:
            if not line.startswith("#"):
                fields = line.split()
                require(len(fields) == width, f"malformed {path.name}")
                # Same game blocks as tools/net-test/check.py. VI is local to each peer.
                yield int(fields[0]), fields[1 + 0x21:1 + 0xEC] if hashes else fields[2:]


def compare_peers(host, guest):
    for name, step in (("input.log", 1), ("hash.log", 30)):
        a, b = (peer_rows(path / name, step == 30) for path in (host, guest))
        started = False
        for frame in range(step, MATCH_FRAMES + 1, step):
            left, right = next(a, None), next(b, None)
            require(left and right and left[0] == right[0] == frame, f"{name} gap at {frame}")
            require(left == right, f"{name} divergence at {frame}")
            if step == 1 and 1900 <= frame <= 1930:
                # A joined peer with no input can still agree on every hash.
                require(all(int(port.split(":")[0], 16) & 1 for port in left[1][:2]), "missing pad")
                started |= left[1][1].split(",")[0].endswith(":1000")
        require(step != 1 or started, "no guest Start press in merged input")
        require(next(a, None) is None and next(b, None) is None, f"extra {name} records")


@dataclass(frozen=True)
class Chapter:
    column: int
    row: int
    route: int
    chapter: str
    name: str
    page: int
    scene: int
    event: int
    status: int
    objective: str
    probe: str
    exits: str

    @property
    def key(self):
        return re.sub("[^a-z0-9]+", "-", (self.chapter + "-" + self.name).lower().replace("'", "")).strip("-")


def chapters():
    entries = []
    with (DATA / "story.csv").open(newline="") as file:
        for column, (_, group) in enumerate(itertools.groupby(csv.DictReader(file), key=lambda r: r["chapter"])):
            for row, item in enumerate(group):
                for key in ("route", "page", "scene", "event", "status"):
                    item[key] = int(item[key])
                entries.append(Chapter(column, row, **item))
    require(all(c.probe in ("skip", "swim", "walk", "watch", "vault") for c in entries), "unknown probe")
    require(sorted(c.route for c in entries) == list(range(1, 63)), "incomplete story route")
    require(len({c.key for c in entries}) == len({c.page for c in entries}) == 62, "duplicate story entry")
    return sorted(entries, key=lambda c: c.route)


def unlock(entries):
    # One synthetic EEPROM record for GAME 1. See resume_point.cpp (note_records).
    # Only CHAPTERS visibility is seeded. The game's replay sets up each level.
    image = bytearray(2048)
    record = memoryview(image)[32:160]
    record[6] = 1
    for entry in entries:
        record[7 + entry.page // 8] |= 1 << (entry.page % 8)
    checksum = 0xCC + sum(record[i] << (i & 3) for i in range(2, 128))
    record[:2] = (checksum & 0xFFFF).to_bytes(2, "big")
    return image


def press(at, control, hold=4):
    return {"at": at, "hold": hold, "buttons" if isinstance(control, str) else "stick": control}


def select(entry):
    right = [80, 0]
    inputs = [press(at, right) for at in (200, 300, 400)] + [press(520, "A")]
    inputs.extend(press(640 + 40 * i, right) for i in range(entry.column))
    inputs.extend(press(690 + 40 * (entry.column + i), [0, -80]) for i in range(entry.row))
    inputs.append(press(760 + 40 * (entry.column + entry.row), "A"))
    return inputs


def event_after(log, scene, event, status, after):
    pattern = rf"\[conker\] event {event} status \d+ -> {status}.*?\(scene {scene}, frame (\d+)\)"
    for match in re.finditer(pattern, log):
        if int(match[1]) > after:
            return int(match[1])
    raise ValueError(f"missing event {event} status {status} in scene {scene} after frame {after}")


def check_entry(entry, folder, at, log, scenes):
    dump = regress.Dump(folder / f"frame{at - 2}.bin")
    cursor = tuple(dump.read(f"u8:{addr:#x}") for addr in (0x8008FF00, 0x8008FF04))
    require(dump.read("scene") == 29 and dump.read("u8:0x800E0B1B") == 2 and
            dump.read("u8:0x800E0A94") == 255 and cursor == (entry.column, entry.row),
            f"wrong CHAPTERS selection {cursor} before frame {at}")
    path = [s for s, _ in itertools.groupby(scenes[at - 1:])]
    require(path[:2] == [29, entry.scene], f"expected scene {entry.scene} after title, saw {path}")
    started = event_after(log, entry.scene, entry.event, entry.status, at)
    require(started < at + 180, f"late entry at frame {started}")
    return path


@contextmanager
def running(*args, **kwargs):
    process = launch(*args, **kwargs)
    try:
        yield process
    finally:
        if process.poll() is None:
            process.kill()
        process.wait()


def story(args, folder, entry, image, ending=False):
    saves = folder / "conker-recomp-data/saves"
    saves.mkdir(parents=True)
    (saves / "conker_us.bin").write_bytes(image)
    inputs = select(entry)
    at = inputs[-1]["at"]
    end = at + (24000 if ending else 600)
    if entry.probe in ("skip", "swim", "vault"):
        inputs.extend(press(i, "L") for i in range(at + 60, at + 400, 40))
    if entry.probe == "swim":
        inputs.append(press(at + 420, "B"))
    moves = entry.probe in ("walk", "skip", "swim")
    if moves:
        inputs.extend([press(at + 430, [0, 80], 70), press(at + 444, "A", 50 if entry.probe == "swim" else 8)])
    with running(args, folder, script(inputs, end), end, [at - 2]) as proc:
        log, scenes, rows = finish(proc, folder, end, 60 + end // 60)
    path = check_entry(entry, folder, at, log, scenes)
    if ending:
        require(path == [29, 64, 24, 29, 33, 29], f"ending route {path}")
        returned = next(i for i, scene in enumerate(scenes[at:], at) if scene == 33)
        require(any(int(frame) > returned for frame in re.findall(r"event 199 set .*\(scene 29, frame (\d+)\)", log)),
                "no return to title after credits")
    else:
        # Some probes walk through a doorway. Check the destination as well.
        exits = [int(scene) for scene in entry.exits.split()]
        require(path[2:] == exits, f"unexpected route {path}")
        if not exits and moves:
            # Detect a frozen player even when frames are still being queued.
            start = position(rows[at + 410])
            distance = max(math.dist(start, position(row)) for row in rows[at + 430:])
            require(distance > 30, f"only {distance:.1f} units of motion after the input")
        if entry.probe == "vault":
            require("cutscene slot 0 1 -> 0 (scene 64," in log, "vault intro never ended")


def opening_pad():
    inputs = [press(i, "A") for i in range(261, 742, 60)]
    # Let the whole New Game intro play. At 12320 the wake-up has finished
    # and the camera has settled. Follow the fence around to Birdy's garden.
    up = [0, 80]
    inputs.extend([
        press(12320, up, 360), press(12680, [-80, 40], 200), press(12880, up, 160),
        press(13040, [-80, 30], 95), press(13135, up, 145), press(13280, [-80, 30], 100),
        press(13380, up, 80), press(13460, [-80, 0], 100), press(13560, up, 88),
        # Skip Birdy's dialogue. Walk past him to the first pad.
        press(13650, "L"), press(13750, up, 110), press(13860, [-40, 80], 55),
        # Leave through the fence opening and stop on the second pad.
        press(14600, [80, 35], 105), press(14705, up, 120),
    ])
    for first, stop, step, button in [(13920, 14570, 70, "B"), (13930, 14550, 30, "L"),
                                      (14830, 15300, 75, "B"), (14840, 15320, 30, "L")]:
        inputs.extend(press(i, button) for i in range(first, stop, step))
    return inputs


def opening(args, folder):
    end = 15500
    with running(args, folder, script(opening_pad(), end), end) as proc:
        log, scenes, rows = finish(proc, folder, end, 360)
    path = [s for s, _ in itertools.groupby(scenes)]
    require(path == [37, 33, 29, 24, 29, 6, 24, 41], f"opening route {path}")
    after = 0
    for event, status in [(0, 1), (0, 3), (2, 3), (3, 3), (1, 3)]:
        after = event_after(log, 41, event, status, after)
    require(math.dist(position(rows[-1]), (1739, 19, 1308)) < 50, "missed second pad")

    # Cold start with only the EEPROM that the game actually wrote. A pause
    # save, backup, or the all-chapters fixture would mask lost progress.
    restart = folder / "restart"
    save = Path("conker-recomp-data/saves/conker_us.bin")
    (restart / save).parent.mkdir(parents=True)
    (restart / save).write_bytes((folder / save).read_bytes())
    menu = [press(i, "A") for i in range(261, 742, 60)]
    with running(args, restart, script(menu, 1200), 1200, [1100]) as proc:
        log, scenes, _ = finish(proc, restart, 1200, 90)
    path = [s for s, _ in itertools.groupby(scenes)]
    require(path == [37, 33, 29, 41], f"resume did not return directly to Hungover: {path}")
    event_after(log, 41, 4, 1, 0)
    dump = regress.Dump(restart / "frame1100.bin")
    flags = dump.read("u8:[0x800D2E4C]")
    require(flags is not None and flags & 0x0F == 0x0F and dump.read("u8:0x800D2E71") == 3,
            "training events lost after cold restart")


def position(row):
    return tuple(map(float, row[4:7]))


def waypoints(rows):
    return [[frame, *position(row)] for frame, row in enumerate(rows, 1)
            if frame % 300 == 0 or frame == len(rows)]


def trace(log, rows):
    # Ignore VI (wall time), camera and volatile memory. Save the first differing
    # scene, finished event or player waypoint as the place to start investigating.
    transitions = []
    for frame, row in enumerate(rows, 1):
        scene = int(row[2], 16)
        if not transitions or scene != transitions[-1][1]:
            transitions.append([frame, scene])
    completed = [[int(frame), int(scene), int(event)] for event, scene, frame in re.findall(
        r"event (\d+) status [12] -> 3.*?\(scene (\d+), frame (\d+)\)", log)
        if int(frame) < len(rows)]
    require(any(scene not in (37, 33, 29) for _, scene in transitions), "recording never left the title")
    return {"scenes": transitions, "completed": completed, "positions": waypoints(rows)}


def check_positions(expected, actual):
    for ref, got in itertools.zip_longest(expected, actual):
        require(ref and got and ref[0] == got[0] and math.dist(ref[1:], got[1:]) < 25,
                f"positions diverged, expected {ref}, got {got}")


def check_trace(expected, actual):
    for field in ("scenes", "completed"):
        for ref, got in itertools.zip_longest(expected[field], actual[field]):
            require(ref == got, f"{field} diverged, expected {ref}, got {got}")
    check_positions(expected["positions"], actual["positions"])


@dataclass(frozen=True)
class Cutscene:
    # One-based input frames. end is the first input after the script.
    start: int
    end: int
    scene: int
    script: int
    skipped: bool


def read_cutscenes(log, mode, end):
    require(f"[conker] test cutscenes {mode}\n" in log, "rebuild the game for cutscene controls")
    cuts = []
    pending = None
    for line in log.splitlines():
        if not line.startswith("[conker] test cutscene "):
            continue
        begin = re.fullmatch(r"\[conker\] test cutscene begin at frame (\d+) scene (\d+) script (\d+)", line)
        if begin:
            require(pending is None, f"missing cutscene end before {begin[1]}")
            pending = tuple(map(int, begin.groups()))
            continue
        stop = re.fullmatch(r"\[conker\] test cutscene end at frame (\d+) skipped ([01])", line)
        require(stop and pending, f"unexpected cutscene marker {line}")
        start, scene, script_id = pending
        cuts.append(Cutscene(start, int(stop[1]), scene, script_id, stop[2] == "1"))
        pending = None
    require(pending is None, "recording ends during a cutscene. Finish the scene before closing")
    validate_cuts(cuts, end)
    require(mode != "keep" or not any(c.skipped for c in cuts), "game skipped a cutscene in keep mode")
    return cuts


def validate_cuts(cuts, end):
    previous = 1
    for c in cuts:
        require(previous <= c.start < c.end <= end, f"invalid cutscene range {c.start}..{c.end}")
        previous = c.end


def gameplay(rows, cuts):
    result = []
    first = 0
    for c in cuts:
        result.extend(rows[first:c.start - 1])
        first = c.end - 1
    result.extend(rows[first:])
    return result


def gameplay_pad(text, cuts, end, mode):
    # Preserve every port and header setting except the skip permission in skip mode.
    validate_cuts(cuts, end)
    headers, inputs = [], []
    for line in text.splitlines():
        if line.startswith("#"):
            if mode == "skip" and line == "# switch SKIP CUTSCENES=0":
                line = "# switch SKIP CUTSCENES=1"
            headers.append(line)
        else:
            inputs.append(line.split(maxsplit=1)[1])
    inputs = gameplay(inputs[:end], cuts)
    require(len(inputs) > 1, "no gameplay in recording")
    return "\n".join(headers + [f"{i} {row}" for i, row in enumerate(inputs, 1)]) + "\n", len(inputs)


def index_recording(expected, rows, cuts):
    expected.update(cutscenes=[asdict(c) for c in cuts], gameplay_positions=waypoints(gameplay(rows, cuts)))


def opening_branch(route, cuts, mode=None, log=""):
    # New Game's normal skip handler goes straight from the throne to Hungover,
    # bypassing the pub and walk home. Check that fork before comparing gameplay.
    path = [scene for _, scene in route["scenes"]]
    if path[:4] != [37, 33, 29, 24]:
        return route, cuts
    wake = next((i for i, c in enumerate(cuts) if (c.scene, c.script) == (41, 1)), None)
    require(wake and 41 in path and cuts[0].scene == 24 and cuts[0].script == 1,
            "missing New Game opening or wake-up")
    require(all(cuts[i].end == cuts[i + 1].start for i in range(wake)), "input gap during New Game")
    intro = [(c.scene, c.script) for c in cuts[:wake]]
    if mode == "keep":
        require(path[:8] == [37, 33, 29, 24, 29, 6, 24, 41] and
                intro == [(24, 1), (29, 3), (29, 4), (29, 2), (6, 20), (24, 2), (24, 4)],
                f"incomplete New Game opening {intro}")
    if mode == "skip":
        require(path[4:5] == [41] and intro == [(24, 1)] and cuts[0].skipped, "opening skip failed")
        require(re.search(r"event 191 set .*?\(scene 24, frame \d+\)", log), "opening skip lost event 191")
    if mode:
        # Event 191's completion is not always logged across the load. Check
        # the start of the introduction and the handover to training.
        require(event_after(log, 24, 191, 1, cuts[0].start) < cuts[0].end, "introduction never started")
        require(event_after(log, 41, 0, 1, cuts[wake].start) < cuts[wake].end, "training never started at wake-up")
    # Only fold the non-interactive sequence. Keep the first playable scene and
    # every subsequent script, event and player waypoint under the usual checks.
    scenes = route["scenes"][:4] + route["scenes"][path.index(41):]
    completed = [e for e in route["completed"] if not (e[1:] == [41, 191] and e[0] < cuts[wake].end)]
    opening_cut = Cutscene(cuts[0].start, cuts[wake].start, 24, 1, cuts[0].skipped)
    return dict(route, scenes=scenes, completed=completed), [opening_cut, *cuts[wake:]]


def story_sequences(cuts, mode=None):
    # The pan hit, The Table Problem and hive delivery start sequences. L can end
    # the whole sequence early. Otherwise every follow-up must start on
    # the same input frame as the previous script ends, with no gameplay.
    followups = {(41, 11): (9,), (24, 22): (8, 9, 10), (6, 8): (3, 1), (6, 21): (22,), (24, 21): (12,),
                 (12, 4): (7, 5), (12, 1): (2, 8, 6), (1, 2): (3,), (1, 4): (5,),
                 (12, 11): (12,), (12, 16): (17,), (1, 15): (16,), (1, 10): (11,), (16, 1): (2,),
                 (16, 10): (13, 14)}
    sequences = []
    pending = iter(cuts)
    for first in pending:
        tail = followups.get((first.scene, first.script))
        if not tail:
            sequences.append(first)
            continue
        # At the Barn Boys transition, skipping the setup instead of the
        # following throne scene can bypass completion of event 193.
        setup = (first.scene, first.script) == (24, 21)
        if mode and not setup:
            require(first.skipped == (mode == "skip"), f"wrong cutscene skip behavior for {first}")
        last = first
        for script_id in tail:
            if last.skipped:
                break
            part = next(pending, None)
            require(part and (part.scene, part.script, part.start) == (first.scene, script_id, last.end),
                    f"expected cutscene {first.scene}/{script_id} at frame {last.end}, got {part}")
            last = part
        if setup and mode:
            require(not first.skipped and last.skipped == (mode == "skip"), "wrong Barn Boys transition")
        sequences.append(Cutscene(first.start, last.end, first.scene, first.script, last.skipped))
    return sequences


def check_retimed(expected, original, actual, cuts, rows, mode=None, log=""):
    expected, original = opening_branch(expected, original)
    actual, cuts = opening_branch(actual, cuts, mode, log)
    original = story_sequences(original)
    cuts = story_sequences(cuts, mode)
    # Script starts must line up on the gameplay clock. The frame on which a
    # cutscene completes an event can change when the game's skip handler runs.
    elapsed = actual_elapsed = 0
    for ref, got in itertools.zip_longest(original, cuts):
        # During the walk from the hive to the pad and out to the farm,
        # the trigger can move one input across the script boundary. Keep
        # the waypoint, script order and event checks for the whole journey.
        tolerance = int(ref is not None and (ref.scene, ref.script) in ((6, 5), (6, 21), (24, 21)))
        require(ref and got and (ref.scene, ref.script) == (got.scene, got.script) and
                abs((ref.start - elapsed) - (got.start - actual_elapsed)) <= tolerance,
                f"cutscene diverged, expected {ref}, got {got}")
        if mode == "skip" and ref.skipped:
            require(got.skipped, f"lost a working skip in scene {got.scene}, script {got.script}")
        elapsed += ref.end - ref.start
        actual_elapsed += got.end - got.start
    for field in ("scenes", "completed"):
        require([item[1:] for item in expected[field]] == [item[1:] for item in actual[field]],
                f"{field} changed, got {actual[field]}")
    check_positions(expected["gameplay_positions"], waypoints(gameplay(rows, cuts)))


def record(args, image):
    # A new directory only. The game's working directory and all save data die on exit.
    source = args.continue_from
    if source:
        previous = json.loads((source / "expected.json").read_text())
        prefix = (source / "pad.log").resolve()
        length = input_length(prefix)
        require(1 < previous["end"] <= length <= previous["end"] + 1, "invalid continuation length")
        args.unlocked = previous["unlocked"]
    target = args.record.resolve()
    target.mkdir(parents=True, mode=0o700)
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        saves = folder / "conker-recomp-data/saves"
        saves.mkdir(parents=True)
        if args.unlocked:
            (saves / "conker_us.bin").write_bytes(image)
        env = environment(folder)
        mode = args.cutscenes or "trace"
        env.update(CONKER_FRAME_INPUT_LOG=str(target / "pad.log"), CONKER_DISPLAY="windowed",
                   CONKER_TEST_CUTSCENES=mode, CONKER_AUDIO="1", CONKER_AUDIO_STATS="1")
        if source:
            env.update(CONKER_TEST_CONTINUE="1", CONKER_FRAME_INPUT_REPLAY=str(prefix))
            print(f"Replaying {length} frames before live input. The new take includes both parts.", flush=True)
        print("Play the route, then close the game normally. The test profile is disposable.", flush=True)
        with (folder / "run.log").open("w") as log:
            subprocess.run([args.binary, args.rom], env=env, cwd=folder, stdout=log,
                           stderr=subprocess.STDOUT, check=True)
        output = (folder / "run.log").read_text(errors="replace")
        require("[conker] heap damaged" not in output, "heap damage during recording")
        rows = [line.split() for line in (folder / "frames.log").read_text().splitlines()]
        # On window close there can be a final queued frame without another input.
        count = input_length(target / "pad.log")
        require(abs(len(rows) - count) <= 1, "input and scene logs ended at different frames")
        end = min(len(rows) + 1, count)
        expected = trace(output, rows[:end - 1])
        expected.update(unlocked=args.unlocked, end=end)
        if source:
            expected["live_start"] = length + 1
        try:
            cuts = read_cutscenes(output, mode, end)
            index_recording(expected, rows[:end - 1], cuts)
        except ValueError as exc:
            print(f"Saved original timing without cutscene markers ({exc}).")
        (target / "expected.json").write_text(json.dumps(expected, indent=2) + "\n")
        if source:
            require(f"[conker] live input at frame {length + 1}\n" in output and end > length + 1,
                    "recording closed before live input")
            check_trace(previous, trace(output, rows[:previous["end"] - 1]))
        print(f"Recorded {end} frames and {len(expected['completed'])} event completions in {target}")
        if args.cutscenes:
            require("cutscenes" in expected, "could not verify the requested cutscene mode. Your take is saved")


def input_length(path):
    count = 0
    with path.open() as file:
        require("fixed_step=1" in file.readline(), "expected a fixed-step recording")
        for line in file:
            if not line.startswith("#"):
                count += 1
                fields = line.split()
                require(len(fields) == 10 and fields[0] == str(count), f"bad input at frame {count}")
    return count


def play_inputs(args, folder, pad, end, unlocked, mode=None, dumps=(), teleports=(), *, key_at=None,
                walk=(), beetles_at=None, marvin_at=None, pitchfork_at=None, barry_at=None, buff_at=None, haybot_at=None,
                wires_at=None, pauses=()):
    if unlocked:
        saves = folder / "conker-recomp-data/saves"
        saves.mkdir(parents=True, exist_ok=True)
        (saves / "conker_us.bin").write_bytes(unlock(chapters()))
    timed = mode in ("skip", "keep")
    timeout = 900 if getattr(args, "watch", False) else (300 if timed else 90)
    with running(args, folder, pad, end, dumps, cutscenes=mode,
                 teleports=teleports, key_at=key_at, walk=walk, beetles_at=beetles_at, marvin_at=marvin_at,
                 pitchfork_at=pitchfork_at, barry_at=barry_at, buff_at=buff_at,
                 haybot_at=haybot_at, wires_at=wires_at, pauses=pauses) as proc:
        log, scenes, rows = finish(proc, folder, None if timed else end, timeout + end // 30)
    loaded = re.search(r"replaying (\d+) frames", log)
    require(loaded and int(loaded[1]) >= end, "incomplete input replay")
    cuts = read_cutscenes(log, mode, len(rows) + 1) if mode else []
    if timed:
        count = len(rows) + 1 - sum(c.end - c.start for c in cuts)
        if key_at:
            count -= key_inputs(log)
        if marvin_at:
            count -= marvin_inputs(log)
        if pitchfork_at:
            count -= pitchfork_inputs(log)
        if buff_at:
            count -= buff_inputs(log)
        if haybot_at:
            count -= haybot_inputs(log)
        require(count == end, f"expected {end} gameplay inputs, got {count}")
    return log, scenes, rows, cuts


def replay_cases(args):
    if args.cutscenes != "all":
        return [("recording", "recording", replay_recording)]

    def variant(args, folder, mode):
        local = copy(args)
        local.cutscenes = mode
        return replay_recording(local, folder)

    return [("recording-" + (mode or "recorded"), "recording", partial(variant, mode=mode))
            for mode in (None, "skip", "keep")]


def route_summary(route, rows, cuts, start, pad):
    """Summarise the verified replay without printing raw pad or frame logs."""
    completed = [event for event in route["completed"] if event[0] >= start]
    scripts = [[c.start, c.scene, c.script] for c in cuts if c.start >= start]
    scenes = [entry for entry in route["scenes"] if entry[0] >= start]
    points = [[t, *map(round, position(rows[t - 1]))] for t in range(start, len(rows) + 1, 60)]
    actions = []
    inputs = (line.split()[2] for line in pad.splitlines() if not line.startswith("#"))
    buttons = (int(port.split(":")[1].split(",")[0], 16) for port in inputs)
    t = start
    for mask, group in itertools.groupby(itertools.islice(buttons, start - 1, len(rows))):
        duration = sum(1 for _ in group)
        if mask:
            actions.append([t, duration, [name for name, bit in regress.BUTTONS.items() if mask & bit]])
        t += duration
    return dict(start=start, end=len(rows) + 1, scenes=scenes, completed=completed,
                scripts=scripts, path=points, actions=actions)


def replay_recording(args, folder):
    expected = json.loads((args.replay / "expected.json").read_text())
    end = expected["end"]
    path = args.replay / "pad.log"
    require(1 < end <= input_length(path), "truncated recording")
    pad = path.read_text()
    indexed = "cutscenes" in expected
    if not args.cutscenes or not indexed:
        # Discover markers for older takes only after an exact replay passes.
        # Leave the original files untouched.
        baseline = folder / "baseline" if args.cutscenes else folder
        mode = "trace" if args.cutscenes or indexed else None
        log, _, rows, cuts = play_inputs(args, baseline, pad, end, expected["unlocked"], mode)
        actual = trace(log, rows)
        check_trace(expected, actual)
        if indexed:
            require(expected["cutscenes"] == [asdict(c) for c in cuts], "recorded cutscene timing changed")
        if not args.cutscenes:
            if args.keep:
                summary = route_summary(actual, rows, cuts, expected.get("live_start", 1), pad)
                (folder / "route.log").write_text(json.dumps(summary) + "\n")
            if not indexed:
                return
            return dict(cutscenes="recorded", scripts=len(cuts), skipped=sum(c.skipped for c in cuts), frames=end)
        index_recording(expected, rows, cuts)
    original = [Cutscene(**item) for item in expected["cutscenes"]]
    # In Windy, the last frame of the wasp skip fade accepts movement.
    # The full script releases the player one frame later. Replay that
    # recorded transition input on release and align the position samples.
    transitions = [i for i, c in enumerate(original) if args.cutscenes == "keep" and
                   (c.scene, c.script) == (6, 7) and c.skipped]
    source = original.copy()
    for i in transitions:
        source[i] = replace(source[i], end=source[i].end - 1)
    pad, count = gameplay_pad(pad, source, end, args.cutscenes)
    log, _, rows, cuts = play_inputs(args, folder, pad, count, expected["unlocked"], args.cutscenes)
    for i in transitions:
        require(i < len(cuts) and (cuts[i].scene, cuts[i].script) == (6, 7), "missing wasp introduction")
        cuts[i] = replace(cuts[i], end=cuts[i].end + 1)
    check_retimed(expected, original, trace(log, rows), cuts, rows, args.cutscenes, log)
    return dict(cutscenes=args.cutscenes, scripts=len(cuts), skipped=sum(c.skipped for c in cuts),
                frames=len(rows) + 1, recorded_frames=end)


def scaredy_birdy(args, folder, entry, mode):
    # Scaredy Birdy. Land just outside Birdy's trigger and the first B pad.
    # Dropping directly on them misses the conversation or the pad tutorial.
    inputs = select(entry)
    at = inputs[-1]["at"]
    points = [(860, 41, 690, 45, 1493), (930, 41, 898, 51, 1020), (1060, 41, 1739, 20, 1308)]
    inputs.extend([press(885, [0, -80], 21), press(950, [0, 80], 17)])
    inputs.extend(press(i, "B") for i in (985, 1005, 1025, 1045, 1085, 1110))
    end = 1150
    log, scenes, rows, cuts = play_inputs(args, folder, script(inputs, end), end, True, mode, [at - 2], points)
    path = check_entry(entry, folder, at, log, scenes)
    require(path == [29, 41], f"unexpected route {path}")
    require(log.count("[conker] teleport: scene 41 to ") == len(points), "missed a teleport")
    scripts = [(c.scene, c.script) for c in cuts]
    require(scripts == [(41, i) for i in range(1, 8)], f"unexpected Scaredy Birdy scripts {scripts}")
    require(all(c.skipped == (mode == "skip") for c in cuts), "wrong cutscene skip behavior")
    completed = [e for f, scene, e in trace(log, rows)["completed"] if scene == 41 and f > at]
    require(completed == [0, 2, 3, 1], f"unexpected training events {completed}")
    require(math.dist(position(rows[-1]), (1739, 19, 1308)) < 25, "missed second pad")
    return dict(cutscenes=mode, scripts=len(cuts), skipped=sum(c.skipped for c in cuts), frames=len(rows) + 1)


def key_inputs(log):
    markers = re.findall(r"\[conker\] test key (swing|hit|picked up|returned) at frame (\d+)", log)
    require([name for name, _ in markers if name != "swing"] == ["hit", "picked up", "returned"]
            and markers[0][0] == "swing" and markers[-1][0] == "returned"
            and all(int(a[1]) < int(b[1]) for a, b in zip(markers, markers[1:])),
            "expected a pan swing, key hit, pickup and return")
    result = re.search(r"test key returned at frame \d+ after (\d+) inputs", log)
    require(result and 0 < int(result[1]) <= 900, "missing key pursuit duration")
    return int(result[1])


def check_pan_interactions(folder, samples):
    jump, closed, pulling, opened, pan, ready = [
        regress.Dump(folder / f"frame{frame}.bin") for frame in samples]
    for name, start, end in (("jump", jump, closed), ("pan", pan, ready)):
        require(start.read("player.item") == 42 and end.read("player.item") == 0,
                f"missing or unfinished {name} tutorial")

    def prop(dump, index, field="u8", offset=0x73):
        require(dump.read("scene") == 41 and dump.read("u32:0x800DBEF0") > 10, "missing lever props")
        addr = dump.read("u32:0x800DBEF4") + index * 160 + offset
        return dump.read(f"{field}:{addr:#x}")

    require([prop(d, 10) for d in (closed, pulling, opened)] == [0, 2, 4], "lever was not pulled")
    for door, angle in ((8, 85), (9, -85)):
        require(prop(closed, door) == 4 and prop(opened, door) == 3 and
                abs(prop(opened, door, "f32", 4) - angle) < 0.1, f"door {door} did not open")


def quick_pan(inputs, points):
    # Walk across the lesson trigger, high jump onto the lever, then
    # approach the opened door from outside. No placements in the key room.
    points.extend([(500, 41, 760, 10, -2400), (735, 41, 2078, 1724, -2764),
                   (990, 41, -48, 736, -5610)])
    inputs.append(press(521, [0, 80], 31))
    inputs.extend(press(t, "A") for t in range(565, 716, 17))
    inputs.extend([press(763, "Z", 20), press(773, "A", 9), press(1074, [-60, 60], 60)])


def walk_hungover(inputs):
    walk = []

    def aim(start, *targets):
        for end, x, z in targets:
            walk.append((start, end, x, z))
            start = end + 1

    # Follow the path around the hollow, talk to Birdy and use both pads.
    aim(170, (390, 1710, 1080), (530, 1400, 490), (700, 700, 440), (785, 370, 555),
        (890, 90, 885), (1010, 90, 1400), (1090, 330, 1550), (1210, 860, 1530), (1360, 898, 972))
    aim(1460, (1690, 1739, 1308))
    inputs.extend(press(t, "B") for t in (1365, 1385, 1405, 1425, 1445, 1695, 1715))

    # Swim across, answer the lesson, climb the spiral and pull the lever.
    aim(1760, (1830, 1598, 220), (1950, 1246, -1156), (2240, 650, -2670))
    inputs.extend(press(t, "A") for t in range(2250, 2410, 17))
    aim(2410, (2468, 295, -2887), (2523, -191, -3340), (2578, -542, -4186),
        (2633, -306, -5075), (2688, 347, -5690), (2743, 1070, -5780),
        (2798, 1968, -5557), (2853, 2595, -4961), (2908, 2445, -4184),
        (2963, 2141, -3391), (3020, 2078, -2764), (3047, 2050, -2687))
    inputs.append(press(3022, "Z", 23))
    # Return downhill to the key room.
    aim(3200, (3238, 2158, -2889), (3293, 2340, -3795), (3348, 2348, -4563),
        (3403, 2313, -5164), (3458, 1809, -5591), (3513, 1209, -5752),
        (3568, 478, -5688), (3623, -117, -5626), (3646, -363, -5917))
    # Climb back to the bridge. A second A press holds the hover.
    aim(4130, (4215, 960, -5790), (4270, 1968, -5557), (4337, 2595, -4961),
        (4392, 2445, -4184), (4447, 2141, -3391), (4487, 2060, -2940), (4537, 1300, -2930))
    jumps = [(1830, 4), (1845, 18), (1882, 4), (1895, 20), (2001, 6), (2012, 17),
             (2452, 11), (2467, 48), (2519, 4), (2593, 4), (2685, 8), (2697, 40),
             (2759, 4), (2877, 10), (2892, 27), (3032, 12), (3303, 10), (3320, 63),
             (3419, 10), (3434, 57), (3536, 6), (3549, 47), (4178, 8), (4190, 40),
             (4255, 4), (4361, 10), (4376, 27)]
    inputs.extend(press(t, "A", duration) for t, duration in jumps)
    # After the conversation the camera resets. Run across the bridge,
    # high jump onto the ledge, hover to the switch and drop to the exit.
    for start, end, x, y in (
        (4551, 4576, -75, 27), (4616, 4629, -67, 43), (4629, 4646, -33, 72),
        (4646, 4685, -10, 79), (4685, 4741, 4, 79), (4741, 4750, 37, 70),
        (4750, 4774, 60, 51), (4774, 4799, 40, 69), (4799, 4817, 23, 76),
        (4817, 4842, 4, 79), (4864, 4900, -46, 64), (4900, 4938, -24, 76),
        (4938, 4948, 0, 79), (4948, 5002, 27, 75),
    ):
        inputs.append(press(start, [x, y], end - start))
    inputs.extend([press(4578, "B", 3), press(4672, "Z", 22), press(4845, "B", 2)])
    inputs.extend(press(t, "A", duration) for t, duration in
                  [(4680, 13), (4706, 29), (4753, 8), (4773, 57), (4904, 7), (4928, 19)])
    return walk


def pan_handled(args, folder, entry, mode):
    return hungover(args, folder, entry, mode, pan_only=True)


def hungover(args, folder, entry, mode, route="quick", pan_only=False):
    long_route = route == "long"
    inputs = [press(t, [80, 0], 3) for t in (16, 28, 40)] + [press(52, "A", 3)]
    if pan_only:
        inputs.append(press(78, [0, -80], 3))
    at = 98 if pan_only else 88
    inputs.append(press(at, "A", 3))
    points, walk = [], []
    if long_route:
        walk = walk_hungover(inputs)
        key, end = 4050, 5110
        samples = [2300, 2980, 3075, 3240, 3978, 4043]
    else:
        if not pan_only:
            points.extend([(188, 41, 690, 45, 1493), (258, 41, 898, 51, 1020), (388, 41, 1739, 20, 1308)])
            inputs.extend([press(213, [0, -80], 21), press(278, [0, 80], 17)])
            inputs.extend(press(t, "B") for t in (313, 333, 353, 373, 413, 438))
        quick_pan(inputs, points)
        key, end = 1520, 1630 if pan_only else 1966
        samples = [590, 733, 816, 968, 1448, 1513]
        if not pan_only:
            points.extend([(1641, 41, 1590, 1713, -2950), (1781, 41, -509, 2084, -4237),
                           (1853, 41, -204, 1727, -2882)])
            inputs.extend([press(1657, [80, 0], 28), press(1694, [-78, 18], 24),
                           press(1722, "B"), press(1805, "B"), press(1875, [60, 60], 36)])

    # Run the pan lesson before handing the stick to the moving-key pursuit.
    start = key - 383
    inputs.extend([press(start, [65, -50], 270), press(start + 270, [-50, 65], 50)])
    inputs.extend(press(start + dt, "A") for dt in (310, 330, 350))
    # Dumps use game frames. All six precede the variable-length pursuit.
    delay = 0 if pan_only else (112 if mode == "skip" else 6208)
    dumps = [t + delay for t in samples]
    log, scenes, rows, cuts = play_inputs(args, folder, script(inputs, end), end, True, mode,
                                         [at - 2, *dumps], points, key_at=key, walk=walk)
    path = check_entry(entry, folder, at, log, scenes)
    require(path == ([29, 41, 46, 41] if pan_only else [29, 41, 46, 41, 24, 6]), f"wrong route {path}")
    require(log.count("[conker] teleport: scene ") == len(points), "wrong teleport count")
    if not pan_only:
        require(sum(c.end - c.start for c in cuts[:7]) == delay, "lesson timing changed")
    check_pan_interactions(folder, dumps)
    scripts = [(46, 1)]
    events = [[41, 4], [46, 5], [46, 8]]
    if not pan_only:
        scripts = [(41, j) for j in range(1, 8)] + scripts + [(41, 12), (41, 11), (41, 10), (24, 22), (6, 27)]
        events = [[41, j] for j in (0, 2, 3, 1)] + events + [[41, 6], [41, 7], [6, 192]]
    require([(c.scene, c.script) for c in story_sequences(cuts, mode)] == scripts, "wrong script order")
    require(all(c.skipped == (mode == "skip") for c in cuts), "wrong cutscene skips")
    actual = [e[1:] for e in trace(log, rows)["completed"] if e[0] > at]
    require(actual == events, f"unexpected events {actual}")
    goal = (-207, 733, -5659) if pan_only else (2863, -2472, -4596)
    require(math.dist(position(rows[-1]), goal) < 25, "wrong exit position")
    check_watch(args, log)
    return dict(cutscenes=mode, scripts=len(cuts), skipped=sum(c.skipped for c in cuts),
                frames=len(rows) + 1, teleports=len(points))


def check_watch(args, log):
    if args.watch:
        require("SDL audio output" in log and "RT64 renders" in log and "test speed x" not in log,
                "expected RT64 at normal speed with SDL audio")
        stats = re.findall(r"output queue min (\d+) ms, (\d+) underruns", log)
        if stats:
            print(f"Audio over {len(stats)} five-second intervals: "
                  f"{sum(int(n) for _, n in stats)} underruns, "
                  f"highest interval minimum queue {max(int(q) for q, _ in stats)} ms")


def check_hive(folder, samples):
    before, uphill, downhill, after = [regress.Dump(folder / f"frame{t}.bin") for t in samples]
    # The hive (model 19) travels just in front of Conker while carried.
    hive = regress.ACTORS + 8 * regress.ACTOR_SIZE
    for dump in (uphill, downhill):
        def xyz(actor):
            return [dump.read(f"f32:{actor + offset:#x}") for offset in (20, 24, 28)]

        require(dump.read(f"u8:{hive + 4:#x}") == 19 and
                math.dist(xyz(regress.ACTORS), xyz(hive)) < 180, "lost the hive")
    require(after.read("u32:0x800D2148") - before.read("u32:0x800D2148") == 100,
            "missing Mrs Bee cash reward")


def beetle_path(inputs, walk, start):
    # Step onto the slingshot pad, equip with B and answer the lesson.
    for lo, hi, x, z in ((0, 100, 490, -1593), (101, 145, 534, -1043), (146, 225, 1060, 100)):
        walk.append((start + lo, start + hi, x, z))
    inputs.append(press(start + 270, "B"))
    inputs.extend(press(start + j, "A", 3) for j in range(303, 550, 7))

    # After the fourth beetle falls, cross the opened path into the farmyard.
    crossing = start + 1510
    first = crossing
    for duration, x, z in ((40, 653, -58), (30, 214, -317), (30, -235, -453), (30, -730, -394),
                           (30, -1124, -118), (30, -1617, -64), (45, -1760, -500),
                           (38, -1531, -889), (60, -1230, -1880)):
        walk.append((first, first + duration - 1, x, z))
        first += duration
    inputs.extend(press(crossing + j, "A", duration) for j, duration in ((38, 6), (123, 7), (175, 8)))


def check_beetles(log, rows, events, arrival):
    targets = set(re.findall(r"test beetle shot (\d+) at input", log))
    require(targets == {"1", "2", "3", "4"}, "missing slingshot targets")
    # The logger compares adjacent frames only while the event table
    # pointer stays fixed. Read the result after the farmyard has loaded.
    route = [[6, event] for event in (10, 20, 19, 21, 22)]
    require(events in (route, route + [[12, 193]]), f"unexpected Windy progression {events}")
    require(arrival.read("scene") == 12 and arrival.read("u8:0x800D2F31") == 3,
            "The Experiment did not complete in Barn Boys")
    opened = event_after(log, 6, 22, 3, 0)
    event_after(log, 12, 45, 1, opened)
    require(math.dist(position(rows[-1]), (717, -480, -5909)) < 25, "wrong Barn Boys entrance")


def mrs_bee(args, folder, entry, mode, route, beetles=False):
    inputs = [press(t, [80, 0], 3) for t in (16, 28, 40, 78)] + [press(52, "A", 3), press(98, "A", 3)]
    points, walk = [], [(225, 363, 650, -2760)]
    if route == "long":
        walk.extend([(380, 441, 1238, -2423), (442, 501, 2264, -2517), (502, 561, 3247, -2342),
                     (562, 621, 4069, -1707), (622, 681, 4562, -824), (682, 741, 4665, 185),
                     (742, 801, 4444, 890), (802, 861, 3904, 1411), (862, 921, 3085, 1836),
                     (922, 981, 2104, 1863), (982, 1060, 680, 1480)])
        inputs.extend(press(t, "A", hold) for t, hold in [(733, 9), (748, 37), (806, 9), (820, 37)])
        start, end = 1061, 2050
    else:
        points.append((400, 6, 2150, -2200, 1863))
        walk.append((425, 514, 680, 1480))
        start, end = 515, 1480

    # Teleporting during the pursuit drops the hive. Both routes have to
    # outrun the wasps, carry it around the bend and deliver it to Mrs Bee.
    for j, (x, z) in enumerate(((1906, 1857), (2708, 1917), (3475, 1700), (4254, 1510),
                                (5002, 1227), (5067, 443), (4637, -232), (4502, -1033),
                                (4039, -1701), (3440, -2280), (2701, -2661), (1903, -2809),
                                (1090, -2700))):
        first = start if not j else start + 85 + (j - 1) * 60
        last = start + 84 + j * 60 + (5 if j == 12 else 0)
        walk.append((first, last, x, z))

    # Physical frames include the conversation and the wasps' arrival.
    chase = start + (32 if mode == "skip" else 1249)
    samples = [340, chase + 120, chase + 430, end + (48 if mode == "skip" else 3584) - 30]
    beetles_at = None
    if beetles:
        beetle_path(inputs, walk, end)
        beetles_at = end + 610
        end += 1990
        # The final sample is 30 frames before exit, after the scene load.
        arrival = end + (192 if mode == "skip" else 7613) - 30
    dumps = [96, *samples]
    if beetles:
        dumps.append(arrival)
    log, scenes, rows, cuts = play_inputs(args, folder, script(inputs, end), end, True, mode,
                                         dumps, points, walk=walk, beetles_at=beetles_at)
    path = check_entry(entry, folder, 98, log, scenes)
    require(path == ([29, 6, 24, 12] if beetles else [29, 6]), f"wrong Windy route {path}")
    require(log.count("[conker] teleport: scene ") == len(points), "wrong teleport count")
    scripts = [(6, 2), (6, 7), (6, 8)]
    events = [e[1:] for e in trace(log, rows)["completed"]]
    if beetles:
        scripts.extend([(6, 5), (6, 21), (6, 37), (6, 39), (24, 21)])
        check_beetles(log, rows, events, regress.Dump(folder / f"frame{arrival}.bin"))
    else:
        require(events == [[6, 10]], "missing hive delivery")
    sequences = story_sequences(cuts, mode)
    require([(c.scene, c.script) for c in sequences] == scripts and
            all(c.skipped == (mode == "skip") for c in sequences), "wrong Windy scripts")
    check_hive(folder, samples)
    check_watch(args, log)
    return dict(cutscenes=mode, scripts=len(cuts), skipped=sum(c.skipped for c in cuts),
                frames=len(rows) + 1, teleports=len(points))


def marvin_inputs(log):
    markers = re.findall(r"\[conker\] test Marvin (carried|delivered) trip (\d+) at frame (\d+) after (\d+) inputs", log)
    require([(int(t), action) for action, t, _, _ in markers] ==
            [(trip, action) for trip in (1, 2, 3) for action in ("carried", "delivered")],
            "expected three cheese pickups and deliveries")
    last = 0
    for _, _, frame, steps in markers:
        require(0 < int(steps) <= 2400 and int(frame) - int(steps) > last, "invalid cheese run duration")
        last = int(frame)
    return sum(int(m[3]) for m in markers)


def marvin(args, folder, entry, mode, route):
    inputs = [press(t, [80, 0], 3) for t in (16, 28, 40, 78, 98, 118)] + [press(52, "A", 3), press(138, "A", 3)]
    if route == "long":
        start = 1420
        points = []
        walk = [(260, 420, 762, -3360), (421, 485, 512, -2570), (486, 560, -366, -2340),
                (561, 685, -160, -1690), (710, 770, 210, -2510), (771, 870, 1854, -2439),
                (871, 940, 2520, -1720), (941, 1030, 2770, -450), (1031, 1150, 2380, 960),
                (1151, 1410, 2420, 1750)]
        inputs.extend([press(355, "A", 13), press(372, "A", 64)])
        inputs.extend(press(t, "A", 6) for t in (450, 488, 526, 560, 590, 625))
    else:
        start = 600
        points = [(260, 12, -320, -140, -2310), (435, 12, 2391, -215, 858)]
        points.extend((start + trip * 240 - 28, 12, 2391, -215, 1020) for trip in (1, 2))
        walk = [(285, 375, -160, -1690), (460, 550, 2450, 1700)]

    # Each trip holds two inputs for pursuit and return, then allows the handoff to finish.
    end = start + 3 * 240
    # At the first pursuit input both the introductory and gate scripts have ended.
    opened = start + (32 if mode == "skip" else 1558)
    log, scenes, rows, cuts = play_inputs(args, folder, script(inputs, end), end, True, mode,
                                         [136, 250, opened], points, walk=walk, marvin_at=start)
    require(check_entry(entry, folder, 138, log, scenes) == [29, 12], "left Barn Boys")
    require(log.count("[conker] teleport: scene ") == len(points), "wrong teleport count")
    closed = regress.Dump(folder / "frame250.bin")
    gate = regress.Dump(folder / f"frame{opened}.bin")
    state = "u8:[0x800DBEF4]+0x4D3"  # prop 7, offset 0x73
    require(closed.read(state) == 4 and gate.read(state) == 7, "cheese gate did not open")
    sequences = story_sequences(cuts, mode)
    require([(c.scene, c.script) for c in sequences] == [(12, i) for i in (3, 4, 9, 10, 1)] and
            all(c.skipped == (mode == "skip") for c in sequences), "wrong Marvin scripts")
    require(math.dist(position(rows[-1]), (-162, -145, -1840)) < 25, "wrong position after feeding Marvin")
    completed = trace(log, rows)["completed"]
    require([e[1:] for e in completed] == [[12, 45]] and completed[0][0] >= sequences[-1].end,
            "missing Feed Marvin completion")
    check_watch(args, log)
    return dict(cutscenes=mode, scripts=len(cuts), skipped=sum(c.skipped for c in cuts),
                frames=len(rows) + 1, teleports=len(points))


def pitchfork_inputs(log):
    counts = re.findall(r"\[conker\] test pitchfork (\d+) hay at frame (\d+)", log)
    result = re.findall(r"\[conker\] test pitchfork cleared at frame (\d+) after (\d+) inputs and (\d+) jumps", log)
    # Native code verifies eight at the start. A thrust can clear two on one frame.
    remaining = [8] + [int(n) for n, _ in counts]
    require(len(result) == 1 and remaining[-1] == 0 and
            all(a > b for a, b in zip(remaining, remaining[1:])),
            "expected Frankie to clear all eight hay enemies")
    end, steps, jumps = map(int, result[0])
    frames = [int(t) for _, t in counts] + [end]
    require(0 < jumps <= steps <= 3500 and all(a < b for a, b in zip(frames, frames[1:])),
            "invalid pitchfork fight timing")
    return steps


def mad_pitchfork(args, folder, entry, mode, route):
    inputs = [press(t, [80, 0], 3) for t in (16, 28, 40, 78, 98, 118)]
    inputs.extend([press(52, "A", 3), press(138, [0, -80], 3), press(158, "A", 3)])
    if route == "long":
        points = []
        walk = [(255, 350, 800, -1580), (351, 468, 1730, -2230)]
        inputs.extend(press(t, "A", 12) for t in (268, 309, 352, 395))
        start = 470
    else:
        points = [(260, 1, 1230, 44, -1890)]
        # Allow Frankie to step off the platform after the full introduction.
        start = 330 if mode == "skip" else 360
        walk = [(278, start - 1 if mode == "skip" else 357, 1730, -2230)]

    # Resume the recorded high jump after the fight, on the gameplay clock.
    walk.extend([(start + 64, start + 132, -910, -1360), (start + 156, start + 235, -1090, -1513)])
    inputs.extend([press(start + 135, "Z", 25), press(start + 141, "A", 16)])
    end = start + 310
    log, scenes, rows, cuts = play_inputs(args, folder, script(inputs, end), end, True, mode,
                                         [156], points, walk=walk, pitchfork_at=start)
    require(check_entry(entry, folder, 158, log, scenes) == [29, 1], "left the barn")
    require(log.count("[conker] teleport: scene ") == len(points), "wrong teleport count")
    sequences = story_sequences(cuts, mode)
    require([(c.scene, c.script) for c in sequences] == [(1, i) for i in (2, 6, 4, 17)] and
            all(c.skipped == (mode == "skip") for c in sequences), "wrong pitchfork scripts")
    events = trace(log, rows)["completed"]
    require([e[1:] for e in events] == [[1, 60], [1, 49]] and
            sequences[2].end <= events[0][0] < sequences[3].start and sequences[3].end <= events[1][0],
            "missing pitchfork victory or follow-up")
    require(math.dist(position(rows[-1]), (-1089, 1, -1513)) < 30, "missed the post-fight landing")
    check_watch(args, log)
    return dict(cutscenes=mode, scripts=len(cuts), skipped=sum(c.skipped for c in cuts),
                frames=len(rows) + 1, teleports=len(points))


def sunny_walk(inputs):
    walk = []

    def leg(start, *goals):
        for end, x, z in goals:
            walk.append((start, end, x, z))
            start = end + 1

    def high(t):
        inputs.extend([press(t, "Z", 18), press(t + 6, "A", 11), press(t + 26, "A", 30)])

    # Meet King Bee, talk to the sunflower, then pick up the first swarm.
    leg(295, (374, 330, -4660), (455, -700, -4170), (548, -2110, -3850), (629, -3130, -3080),
        (705, -3460, -1980), (787, -2980, -920), (867, -1810, -310), (950, -1070, 280))
    leg(971, (1105, -2480, -475), (1154, -2920, -965), (1204, -3420, -1370),
        (1276, -3460, -2290), (1370, -2810, -3330))
    leg(1390, (1470, -3460, -2150), (1540, -3300, -1160), (1630, -2490, -728), (1690, -1680, -774))
    inputs.extend(press(t, "A", 6) for t in (340, 400, 895, 993, 1030))
    inputs.extend(press(t, "A", 7) for t in (1090, 1335, 1530))

    # Climb to the second swarm and slam the switch from the upper ledge.
    leg(1730, (1790, -1940, 85), (1900, -570, 1000), (1980, 500, 1590), (2070, 1140, 2120),
        (2140, 1450, 2280), (2200, 1720, 2450), (2290, 2170, 3110), (2440, 2710, 3600),
        (2510, 3230, 3780), (2590, 3630, 3660), (2655, 4160, 3100), (2760, 4155, 1925))
    leg(2790, (2850, 4155, 1925))
    leg(2880, (2944, 4295, 2425))
    for t in (1980, 2070, 2140, 2500, 2770):
        high(t)
    inputs.extend([press(1743, "A", 8), press(1820, "A", 10), press(2318, "A", 8),
                   press(2590, "A", 10), press(2914, "A", 12), press(2930, "B", 4)])

    # Cross the water clear of the boxes and high jump for the stream swarm.
    leg(3010, (3120, 2800, 2400), (3195, 2430, 1430), (3275, 1590, 530), (3400, 1900, -940),
        (3490, 1900, -2390), (3610, 1740, -3860), (3760, 1380, -4810))
    for t in (3130, 3200, 3340, 3430, 3530, 3620):
        inputs.extend([press(t, "A", 11), press(t + 20, "A", 53)])
    high(3790)

    # Return to the barn via the outside bank and jump onto the boxes.
    leg(3870, (4000, 1010, -3430), (4075, 845, -2950), (4175, -320, -2530), (4250, -255, -1920))
    for t in (3890, 3980, 4040, 4120):
        inputs.extend([press(t, "A", 10), press(t + 20, "A", 44)])
    leg(4268, (4325, 50, -1531))
    leg(4358, (4410, 386, -1530))
    high(4255)
    high(4340)
    # A running jump and a short hover land on the sloping platform.
    leg(4430, (4492, 386, -1490), (4535, 386, -1695))
    inputs.extend([press(4445, "A", 9), press(4461, "A", 25)])
    leg(4545, (4615, 322, -940), (4750, 125, -918))
    for t in (4530, 4590, 4650):
        high(t)
    leg(4770, (4825, 328, -820), (4950, 663, -1419))
    high(4750)
    inputs.append(press(4809, "A", 9))
    # Delay the hover until the high jump clears the lip below the rope.
    leg(4970, (5025, 950, -1410), (5080, 910, -1020), (5170, 881, -506))
    inputs.extend([press(4950, "Z", 18), press(4956, "A", 11), press(4983, "A", 28),
                   press(5160, "A", 9), press(5171, [0, 80], 280)])

    # Clear the water tank, hover back and climb down the rope.
    leg(5484, (5545, 470, -1120), (5620, 536, -1640))
    leg(5630, (5699, 815, -616), (5765, 868, -513))
    inputs.extend([press(5508, "A", 10), press(5527, "A", 51),
                   press(5640, "A", 11), press(5660, "A", 61),
                   press(5860, [0, -80], 340)])
    leg(6210, (6270, 678, -900), (6360, -654, -728))
    inputs.extend([press(6223, "A", 12), press(6247, "A", 55), press(6303, "A", 9)])

    # Hover over the enemy, then stay on the outside of the bend by the water.
    leg(6410, (6523, -1547, -616))
    leg(6525, (6618, -2480, -475), (6667, -2920, -965), (6717, -3420, -1370),
        (6789, -3460, -2290), (6883, -2810, -3330))
    inputs.extend([press(6418, "A", 12), press(6448, "A", 68), press(6529, "A", 10),
                   press(6549, "A", 36), press(6602, "A", 7), press(6646, "A", 7), press(6849, "A", 7)])
    return walk, 6786, 7100


def check_sunny_cash(before, following, after):
    # Type 58 effects point at Conker's position while the bees follow him.
    node = following.read("u32:0x800DCF38")
    seen, swarms = set(), set()
    while node:
        require(0x80000000 <= node < 0x80800000 - 0x38 and node not in seen and len(seen) < 32,
                "invalid bee swarm list")
        seen.add(node)
        if (following.read(f"u16:{node + 0x14:#x}") == 0x8000 and
                following.read(f"u32:{node + 0x10:#x}") == regress.ACTORS + 0x14):
            swarms.add(following.read(f"u8:{node + 0x34:#x}"))
        node = following.read(f"u32:{node + 8:#x}")
    require(swarms == {1, 2, 3, 4, 5}, f"missing tickling bees, following swarms {sorted(swarms)}")
    cash = [dump.read("u32:0x800D2148") for dump in (before, following, after)]
    require(cash[1] == cash[0] + 100 and cash[2] == cash[1] + 100, f"missing Sunny Days cash stack {cash}")


def barn_menu(row):
    inputs = [press(t, [80, 0], 3) for t in (16, 28, 40, 78, 98, 118)]
    inputs.append(press(52, "A", 3))
    select = 138 + 20 * row
    inputs.extend(press(t, [0, -80], 3) for t in range(138, select, 20))
    inputs.append(press(select, "A", 3))
    return inputs, select


def haybot_inputs(log):
    result = re.findall(r"\[conker\] test Haybot finished after (\d+) inputs", log)
    require(len(result) == 1 and 0 < int(result[0]) <= 4800, "missing or invalid Haybot fight")
    return int(result[0])


def check_haybot(cuts, mode, events):
    sequences = story_sequences(cuts, mode)
    require([(c.scene, c.script) for c in sequences] == [(16, i) for i in (1, 3, 8, 3, 9, 3, 7, 10)],
            "expected three Haybot hits and the flooding arena")
    # Script 3 is the unskippable button press before each damage sequence.
    require(all(c.skipped == (mode == "skip" and c.script != 3) for c in sequences) and
            all(a.end == b.start for a, b in zip(sequences[1::2], sequences[2::2])),
            "wrong Haybot hit timing")
    require(len(events) == 1 and events[0][1:] == [16, 67] and
            sequences[-1].start <= events[0][0] < sequences[-1].end, "missing Haybot victory")


def haybot_wars(args, folder, entry, mode, route):
    inputs, select = barn_menu(entry.row)
    points = [(340, 16, 0, 29, 0)] if route == "quick" else []
    end = 470
    log, scenes, rows, cuts = play_inputs(args, folder, script(inputs, end), end, True, mode,
                                         [select - 2], points, haybot_at=340 if points else 319)
    require(check_entry(entry, folder, select, log, scenes) == [29, 16], "left the Haybot arena")
    require(log.count("[conker] teleport: scene ") == len(points), "wrong teleport count")
    check_haybot(cuts, mode, trace(log, rows)["completed"])
    require(math.dist(position(rows[-1]), (39, 60, 250)) < 40, "missed the flooded arena")
    check_watch(args, log)
    return dict(cutscenes=mode, scripts=len(cuts), skipped=sum(c.skipped for c in cuts),
                frames=len(rows) + 1, teleports=len(points))


def check_wires(log, before, after):
    targets = {int(slot) for slot in re.findall(r"test wire shot at slot (\d+)", log)}
    require(targets == set(range(1, 7)), f"missing wire shots, targeted {sorted(targets)}")
    for slot in targets:
        model = f"u8:{regress.ACTORS + slot * regress.ACTOR_SIZE + 4:#x}"
        require(before.read(model) == 148 and after.read(model) == 255, f"wire {slot} not cleared")


def frying_tonight(args, folder, entry, mode, route):
    inputs, select = barn_menu(entry.row)
    # Swim around the pipe and climb to the lower slingshot pad.
    walk = [(400, 770, -2540, -390), (771, 855, -2516, 0), (1130, 1210, -2412, -392)]
    inputs.append(press(856, [0, 80], 274))
    inputs.extend(press(t, "B", 4) for t in (1230, 2370, 3190, 3690))
    jumps = [(2436, 5), (2453, 55), (2540, 5), (2562, 7), (2578, 39)]
    if route == "quick":
        points = [(2700, 16, 834, 2569, -1441), (4750, 1, 1360, 1190, -4080)]
    else:
        points = []
        walk.extend([(2420, 2628, 250, -1000), (2629, 2765, 665, -1165), (2933, 3112, 835, -1440)])
        jumps.extend([(2622, 6), (2635, 41), (2715, 11), (2732, 31), (2993, 13), (3016, 26)])
        inputs.extend([press(2766, [0, 80], 167), press(2990, "Z", 16)])

    # Ride the rising water, climb out, then use the barn flipper to reach the cash.
    launch = 4640 if points else (4621 if mode == "keep" else 4670)
    walk.extend([(3690, 4104, -1209, 1185), (4302, 4370, -1550, 1550), (4430, 4560, 1155, -3200),
                 (launch, 4740 if points else launch + 90, 1330, -4090), (4840, 4960, 824, -3710),
                 (4970, 5040, 1100, -4040), (5060, 5132, 1200, -4580)])
    jumps.extend([(3732, 7), (3748, 44), (3796, 4), (3807, 47), (3864, 14), (3881, 43),
                  (3930, 5), (3940, 44), (3989, 4), (3998, 46), (4048, 4), (4062, 27),
                  (4312, 7), (4324, 20), (4345, 5), (4460, 6), (4510, 6), (4543, 5),
                  (launch, 78), (5043, 12), (5066, 55)])
    inputs.extend(press(t, "A", hold) for t, hold in jumps)
    inputs.append(press(5038, "Z", 18))
    end = 5230
    samples = (600, 3880) if mode == "skip" else (3800, 7228)
    log, scenes, rows, cuts = play_inputs(args, folder, script(inputs, end), end, True, mode,
                                         [select - 2, *samples], points, walk=walk, wires_at=(1230, 3190))
    require(check_entry(entry, folder, select, log, scenes) == [29, 16, 1, 12], "missed farmyard exit")
    require(log.count("[conker] teleport: scene ") == len(points), "wrong teleport count")
    sequences = story_sequences(cuts, mode)
    require([(c.scene, c.script) for c in sequences] == [(16, 10), (16, 11), (16, 12), (1, 14)] and
            all(c.skipped == (mode == "skip") for c in sequences), "wrong Frying Tonight scripts")
    check_wires(log, *(regress.Dump(folder / f"frame{t}.bin") for t in samples))
    events = trace(log, rows)["completed"]
    require([e[1:] for e in events] == [[16, 68], [1, 66]], f"missing escape or flipper cash {events}")
    require(math.dist(position(rows[-1]), (878, 1112, -3051)) < 40, "wrong farmyard spawn")
    check_watch(args, log)
    return dict(cutscenes=mode, scripts=len(cuts), skipped=sum(c.skipped for c in cuts),
                frames=len(rows) + 1, teleports=len(points))


def slam_dunk(args, folder, entry, mode, route):
    inputs, select = barn_menu(entry.row)
    if route == "quick":
        points = [(380, 12, 1216, 7554, -2390), (620, 12, 1100, 3345, -534)]
        walk = [(570, 603, 1390, -1400), (630, 695, 880, -506), (746, 793, 881, -506)]
        roof, down = 410, 803
    else:
        # Pause below each flying enemy until the rope is clear.
        points = []
        walk = [(390, 440, 590, -3101), (1130, 1150, 590, -2830), (1151, 1240, 1216, -2498),
                (2130, 2204, 1831, -1091), (2460, 2495, 1800, -420), (2496, 2540, 1320, -345),
                (2541, 2615, 880, -506), (2624, 2671, 881, -506)]
        inputs.extend(press(t, [0, 80], duration) for t, duration in (
            (441, 379), (865, 265), (1241, 319), (1647, 323), (2205, 197)))
        inputs.extend([press(2468, "A", 8), press(2486, "A", 58), press(2566, "A", 7)])
        roof, down = 1970, 2764

    # Jump over the bucket and slam with B. Descend the other rope and
    # hover past the bridge to the cash in the lower passage.
    walk.append((roof, roof + 62, 1194, -1400))
    inputs.extend([press(roof + 39, "A", 15), press(roof + 62, "B", 4), press(down, [0, -80], 249)])
    walk.extend((down + a, down + b, x, z) for a, b, x, z in (
        (250, 406, -600, -676), (407, 470, -649, -135), (471, 588, -195, 730),
        (620, 698, -640, 400), (699, 930, -1750, 369)))
    inputs.extend(press(down + offset, "A", duration) for offset, duration in (
        (342, 5), (471, 6), (492, 53), (793, 5)))
    if points:
        exit_at = down + 990
        points.append((exit_at, 12, 704, -480, -5570))
    else:
        # Go around the west end of the bridge before turning toward the tunnel.
        start = down + 940
        for duration, x, z in ((95, -3340, -390), (93, -3030, -1710), (87, -2100, -2130),
                               (92, -1350, -2990), (90, -615, -4190), (95, 250, -5210), (55, 704, -5570)):
            walk.append((start, start + duration - 1, x, z))
            inputs.extend([press(start + 5, "A", 6), press(start + 17, "A", 55)])
            start += duration
        exit_at = start - 10

    # Follow the take past the chapter boundary to the next conversation in Windy.
    windy = exit_at + (67 if points else 165)
    walk.extend([(exit_at + 15, windy - 1, 737, -6500), (windy, windy + 143, -1750, -510),
                 (windy + 144, windy + 193, -2450, -1010), (windy + 194, windy + 373, -3520, -2413)])
    end = windy + 443
    samples = [370, down + 950 + (32 if mode == "skip" else 838)]
    log, scenes, rows, cuts = play_inputs(args, folder, script(inputs, end), end, True, mode,
                                         [select - 2, *samples], points, walk=sorted(walk))
    require(check_entry(entry, folder, select, log, scenes) == [29, 12, 6], "missing exit to Windy")
    require(log.count("[conker] teleport: scene ") == len(points), "wrong teleport count")
    require([(c.scene, c.script) for c in cuts] == [(12, 20), (12, 22), (6, 14)] and
            all(c.skipped == (mode == "skip") for c in cuts), "wrong Slam Dunk scripts")
    cash = [regress.Dump(folder / f"frame{t}.bin").read("u32:0x800D2148") for t in samples]
    check_dunk(trace(log, rows)["completed"], cash, position(rows[-1]))
    check_watch(args, log)
    return dict(cutscenes=mode, scripts=len(cuts), skipped=sum(c.skipped for c in cuts),
                frames=len(rows) + 1, teleports=len(points))


def check_dunk(events, cash, final):
    require([e[1:] for e in events] == [[12, 59], [12, 58], [6, 25], [6, 23]],
            f"missing dunk, reward or Windy progress {events}")
    require(cash[1] - cash[0] == 100, f"missing Slam Dunk cash {cash}")
    require(math.dist(final, (-3520, -1944, -2414)) < 100, "stopped short in Windy")


def buff_inputs(log):
    result = re.findall(r"\[conker\] test Buff You reached Haybot at frame (\d+) after (\d+) inputs "
                        r"and (\d+) mounted attacks", log)
    require(len(result) == 1, "missing or repeated Haybot transition")
    frame, steps, attacks = map(int, result[0])
    require(0 < attacks <= steps <= 3600 and steps < frame, "invalid mounted fight")
    return steps


def buff_you(args, folder, entry, mode, route):
    inputs = [press(t, [80, 0], 3) for t in (16, 28, 40, 78, 98, 118)]
    inputs.append(press(52, "A", 3))
    inputs.extend(press(t, [0, -80], 3) for t in (138, 158, 178, 198))
    inputs.append(press(218, "A", 3))
    start = 320
    points = [(start, 1, 1050, 100, -1260)] if route == "quick" else []
    end = start + 110
    log, scenes, rows, cuts = play_inputs(args, folder, script(inputs, end), end, True, mode,
                                         [216], points, buff_at=start)
    require(check_entry(entry, folder, 218, log, scenes) == [29, 1, 16], "expected barn to Haybot Wars")
    require(log.count("[conker] teleport: scene ") == len(points), "wrong teleport count")
    sequences = story_sequences(cuts, mode)
    require([(c.scene, c.script) for c in sequences] == [(1, 15), (1, 8), (1, 9), (1, 10), (16, 1)] and
            all(c.skipped == (mode == "skip") for c in sequences), "wrong Buff You scripts")
    # Event 65's completion isn't always logged across the scene change.
    # Check the next fight starts during the uninterrupted floor collapse.
    collapse, arrival = sequences[-2:]
    require(collapse.end == arrival.start and event_after(log, 16, 67, 1, collapse.end) < arrival.end,
            "Haybot fight did not start during the transition")
    require(math.dist(position(rows[-1]), (39, 29, 98)) < 25, "wrong Haybot Wars spawn")
    check_watch(args, log)
    return dict(cutscenes=mode, scripts=len(cuts), skipped=sum(c.skipped for c in cuts),
                frames=len(rows) + 1, teleports=len(points))


def check_barry(before, aiming, after):
    def model(dump, slot):
        return dump.read(f"u8:{regress.ACTORS + slot * regress.ACTOR_SIZE + 4:#x}")

    for slot in (8, 9, 10):
        require(model(before, slot) == 80 and model(aiming, slot) == 255, f"bat {slot} not cleared")
    require(aiming.read("player.item") == 10, "slingshot not equipped")
    height = f"f32:{regress.ACTORS + 3 * regress.ACTOR_SIZE + 24:#x}"
    require(model(aiming, 3) == 55 and aiming.read(height) > 1700 and
            model(after, 3) == 12 and abs(after.read(height) - 44) < 10, "Frankie not freed")


def barry_co(args, folder, entry, mode, route):
    inputs = [press(t, [80, 0], 3) for t in (16, 28, 40, 78, 98, 118)]
    inputs.append(press(52, "A", 3))
    inputs.extend(press(t, [0, -80], 3) for t in (138, 158, 178))
    inputs.append(press(198, "A", 3))
    if route == "quick":
        points = [(300, 1, -705, 1105, -997), (570, 1, -30, 1105, -997),
                  (840, 1, 650, 1105, -997), (1120, 1, 1153, 1105, -1818)]
        walk, equip = [], 1180
    else:
        points = []
        # The full intro changes the third bat's dive and the approach to the gap.
        turn = 1420 if mode == "skip" else 1645
        landing, target = (90, -1770) if mode == "skip" else (98, -1820)
        walk = [(292, 410, -725, -1002), (550, 785, -55, -1000), (850, 1024, 900, -1000),
                (1210, turn - 10, 1150, -1002), (turn, turn + landing, 1153, target)]
        inputs.extend([press(turn + 8, "A", 7), press(turn + 20, "A", 30)])
        equip = turn + 130
    inputs.extend([press(equip, "B", 4), press(equip + 650, "B", 4),
                   press(equip + 721, "A", 5), press(equip + 751, "A", 25)])
    walk.extend([(equip + 702, equip + 741, 1035, -2420), (equip + 760, equip + 884, 1178, -2301)])
    end = equip + 920
    intro, total = (16, 48) if mode == "skip" else (410, 3113)
    samples = [300 + intro, equip + 200 + intro, end + total - 25]
    log, scenes, rows, cuts = play_inputs(args, folder, script(inputs, end), end, True, mode,
                                         [196, *samples], points, walk=walk, barry_at=equip)
    require(check_entry(entry, folder, 198, log, scenes) == [29, 1], "left the barn")
    require(log.count("[conker] teleport: scene ") == len(points), "wrong teleport count")
    sequences = story_sequences(cuts, mode)
    require([(c.scene, c.script) for c in sequences] == [(1, i) for i in (13, 12, 15)] and
            all(c.skipped == (mode == "skip") for c in sequences), "wrong Barry + Co scripts")
    events = trace(log, rows)["completed"]
    require([e[1:] for e in events] == [[1, i] for i in (62, 63, 64)], f"missing Barry + Co progress {events}")
    check_barry(*(regress.Dump(folder / f"frame{t}.bin") for t in samples))
    require(math.dist(position(rows[-1]), (1246, 104, -2225)) < 35, "missed Frankie after the drop")
    check_watch(args, log)
    return dict(cutscenes=mode, scripts=len(cuts), skipped=sum(c.skipped for c in cuts),
                frames=len(rows) + 1, teleports=len(points))


def sunny_days(args, folder, entry, mode, route):
    inputs = [press(t, [80, 0], 3) for t in (16, 28, 40, 78, 98, 118)]
    inputs.extend([press(52, "A", 3), press(138, [0, -80], 3), press(158, [0, -80], 3), press(178, "A", 3)])
    if route == "quick":
        points = [(t, 12, x, y, z) for t, x, y, z in (
            (370, -1740, 40, -365), (520, -3250, -43, -2540), (660, -2490, 0, -730),
            (800, 3440, 835, 3670), (880, 4155, 555, 1925), (1060, 1380, -406, -4800),
            (1180, 530, 3320, -1475), (1280, 881, 2010, -506), (1310, -475, 1130, -681),
            (1490, -1590, 18, -600), (1530, -3300, -94, -2600))]
        walk = [(385, 480, -1070, 250), (536, 625, -2827, -3347), (675, 770, -1700, -785),
                (898, 962, 4295, 2425), (1190, 1240, 536, -1660), (1324, 1420, -795, -728),
                (1550, 1640, -2860, -3400)]
        inputs.extend([press(423, "A", 5), press(570, "A", 4), press(707, "A", 4),
                       press(925, "A", 12), press(941, "B", 3), press(1090, "Z", 18),
                       press(1098, "A", 12), press(1281, [0, -80], 27)])
        following, jump = 1460, 1900
    else:
        points = []
        walk, following, jump = sunny_walk(inputs)

    # High jump onto the sunflower, time two bounces, then hover to the last stack.
    walk.extend([(jump - 90, jump - 30, -2729, -3300), (jump + 16, jump + 53, -2755, -3306),
                 (jump + 126, jump + 245, -3440, -3760)])
    inputs.extend([press(jump, "Z", 12), press(jump + 3, "A", 9), press(jump + 61, "A", 41),
                   press(jump + 134, "A", 18), press(jump + 160, "A", 49)])
    end = jump + 310
    # Dumps use physical frames, including the conversations up to each pickup.
    samples = [365, following + (64 if mode == "skip" else 5323), end + (96 if mode == "skip" else 7295) - 25]
    log, scenes, rows, cuts = play_inputs(args, folder, script(inputs, end), end, True, mode,
                                         [176, *samples], points, walk=walk)
    require(check_entry(entry, folder, 178, log, scenes) == [29, 12], "left the farmyard")
    require(log.count("[conker] teleport: scene ") == len(points), "wrong teleport count")
    sequences = story_sequences(cuts, mode)
    require([(c.scene, c.script) for c in sequences] == [(12, i) for i in (11, 13, 14, 19, 16, 21)] and
            all(c.skipped == (mode == "skip") for c in sequences), "wrong Sunny Days scripts")
    events = trace(log, rows)["completed"]
    require([e[1:] for e in events] == [[12, i] for i in (54, 50, 52, 55, 57)],
            f"missing Sunny Days progress or last cash stack {events}")
    check_sunny_cash(*(regress.Dump(folder / f"frame{t}.bin") for t in samples))
    check_watch(args, log)
    return dict(cutscenes=mode, scripts=len(cuts), skipped=sum(c.skipped for c in cuts),
                frames=len(rows) + 1, teleports=len(points))


def check_gargoyle_hit(folder, before, after):
    actor = regress.ACTORS + 3 * regress.ACTOR_SIZE

    def height(frame):
        dump = regress.Dump(folder / f"frame{frame}.bin")
        require(dump.read("scene") == 41 and dump.read(f"u8:{actor + 4:#x}") == 142, "missing gargoyle")
        return dump.read(f"f32:{actor + 0x18:#x}")

    require(height(before) > 1600, "gargoyle missing from bridge")
    require(height(after) < -2900, "gargoyle did not fall")


def gargoyle(args, folder, entry, mode):
    # Take the short route through the title and down to the third Hungover row.
    inputs = [press(t, [80, 0], 3) for t in (103, 117, 135)]
    inputs.extend([press(154, "A", 3), press(182, [0, -80], 3), press(189, [0, -80], 3), press(208, "A", 3)])
    at = inputs[-1]["at"]
    # Walk across the conversation trigger, then approach and hit the gargoyle.
    # Bypass the jumps to the switch and back, but use B and walk out normally.
    points = [(310, 41, 1590, 1713, -2950), (450, 41, -509, 2084, -4237), (522, 41, -204, 1727, -2882)]
    inputs.extend([press(326, [0, 80], 28), press(363, [-78, 18], 24), press(391, "B"),
                   press(474, "B"), press(544, [60, 60], 36)])
    end = 635
    # Dumps use game frames, including the conversation and the fall.
    before, after = 343, 470 if mode == "skip" else 2360
    dumps = [at - 2, before, after]
    log, scenes, rows, cuts = play_inputs(args, folder, script(inputs, end), end, True, mode, dumps, points)
    path = check_entry(entry, folder, at, log, scenes)
    require(log.count("[conker] teleport: scene 41 to ") == len(points), "missed a teleport")
    scripts = [(c.scene, c.script) for c in story_sequences(cuts, mode)]
    require(scripts == [(41, 12), (41, 11), (41, 10), (24, 22), (6, 27)], f"unexpected Gargoyle scripts {scripts}")
    require(all(c.skipped == (mode == "skip") for c in cuts), "wrong cutscene skip behavior")
    check_gargoyle_hit(folder, before, after)
    # Event 6 finishes during the conversation. A teleport can also get to
    # Windy without the switch, bypassing the entire throne room sequence.
    events = [e[1:] for e in trace(log, rows)["completed"] if e[0] > at]
    require(events == [[41, 6], [41, 7], [6, 192]], f"unexpected Gargoyle events {events}")
    require(path == [29, 41, 24, 6], f"wrong route to Windy {path}")
    require(math.dist(position(rows[-1]), (2863, -2472, -4596)) < 25, "wrong Windy entrance")
    return dict(cutscenes=mode, scripts=len(cuts), skipped=sum(c.skipped for c in cuts), frames=len(rows) + 1)


def tower_inputs(name="bats-tower", frames=17596):
    # Controller changes only. Preserve both sticks for the camera and swimming. Takes that aim a gun
    # also keep the mouse ("-" while it is free) and the control settings recorded with each frame.
    inputs = []
    at = 1
    for line in (DATA / f"{name}.pad").read_text().splitlines():
        if line.startswith("#"):
            continue
        duration, mask, x, y, rx, ry, *extra = line.split()
        buttons = "+".join(name for name, bit in regress.BUTTONS.items() if int(mask, 16) & bit)
        inputs.append(dict(at=at, hold=int(duration), buttons=buttons,
                           stick=[int(x), int(y)], right=[int(rx), int(ry)]))
        if extra:
            mx, my, flags = extra
            inputs[-1]["flags"] = int(flags, 16)
            if mx != "-":
                inputs[-1]["mouse"] = [int(mx), int(my)]
        at += int(duration)
    require(at == frames + 1, f"incomplete {name} input fixture")
    return inputs


def tower_segment(inputs, first, last, at):
    """Copy an inclusive interval, clipping holds at both ends."""
    result = []
    for row in inputs:
        lo = max(row["at"], first)
        hi = min(row["at"] + row["hold"] - 1, last)
        if lo <= hi:
            result.append(dict(row, at=at + lo - first, hold=hi - lo + 1))
    return result


def tower_quick(source):
    # Select Mrs Catfish once, cross the inlet and dive through the real trigger.
    inputs = tower_segment(source, 1, 120, 1) + [press(427, "B", 28)]
    points = [(240, 7, 250, -1670, 760), (410, 7, -965, -2330, 1640)]
    walk = [(265, 390, -790, 1300)]
    # Swim up to the cog, ride the lift and cross the bat platforms to the cash.
    inputs += tower_segment(source, 1154, 1508, 455)
    inputs += tower_segment(source, 1557, 1846, 810)
    inputs += tower_segment(source, 1886, 1886, 1100)
    points += [(1201, 11, -2333, 915, 1235), (1341, 11, -2353, 2195, 1256),
               (1491, 11, -1760, 2740, 2520), (1671, 11, -3460, -2110, -820)]
    walk.append((1511, 1591, -1850, 2670))

    # Land in water before approaching the cogs to avoid fatal fall damage.
    # Each ambush faces the moving target, pans once and walks up for pickup.
    base = 1737
    inputs += [press(base + 35, "A", 6)] + [press(base + t, "B", 3) for t in (114, 464, 810)]
    for start, approaches, path in [
        (240, [(5, -3569, -1440, -1233)],
         [(35, 75, -3750, -1400), (82, 106, -3510, -1160), (155, 193, -3457, -1139)]),
        (590, [(440, -4368, -1410, -2530)],
         [(458, 479, -4368, -2700), (505, 545, -4386, -2707)]),
        (940, [(790, -4350, -1400, -2030), (802, -4397, -1456, -1890)],
         [(803, 847, -4397, -1743), (852, 906, -4400, -1740)]),
    ]:
        points.extend((base + t, 11, x, y, z) for t, x, y, z in approaches)
        walk.extend((base + a, base + b, x, z) for a, b, x, z in path)
        # Carry up the ramp and turn at the top to trigger each handoff.
        at = base + start
        points.append((at, 11, -2970, -1510, 1530))
        walk.extend([(at + 25, at + 77, -3400, 1240), (at + 78, at + 130, -3510, 1400)])

    points.append((base + 1130, 11, -2570, -1425, 1660))
    for step in range(29):
        angle = step * math.pi / 4 - math.pi / 2
        radius = 208 if step < 9 else 260
        at = base + 1150 + 13 * step
        walk.append((at, at + 12, round(-2440 + radius * math.cos(angle)),
                     round(1720 + radius * math.sin(angle))))

    # Pass through the underwater exit, open the safe and jump into Blast Doors.
    points.extend([(base + 1600, 11, -985, -2300, 1743), (base + 1780, 7, 3410, -1680, 920)])
    walk.extend((base + a, base + b, x, z) for a, b, x, z in [
        (1805, 1932, 3970, 932), (1970, 2140, 2310, 692), (2141, 2310, 710, 530),
        (2311, 2455, -340, 1100), (2456, 2570, -565, 1970), (2571, 2710, -140, 3110)])
    for jump in range(6):
        at = base + 1970 + jump * 85
        inputs.extend([press(at, "A", 7), press(at + 13, "A", 59)])
    inputs.extend(press(base + t, "A", hold) for t, hold in [(2642, 11), (2655, 19), (2687, 9)])
    # Continue through the switches and the helmet pad after the safe opens.
    inputs += tower_segment(source, 14599, 17483, base + 2711)
    inputs += tower_segment(source, 17530, 17596, base + 5596)
    return inputs, base + 5663, points, walk


def bats_tower(args, folder, entry, mode, route):
    inputs = tower_inputs()
    if route == "quick":
        inputs, end, points, walk = tower_quick(inputs)
        clock = mode
    else:
        # The bats and moving cogs depend on the exact timing of the L presses.
        end, points, walk, clock = 17596, (), (), "trace"
    log, scenes, rows, cuts = play_inputs(args, folder, script(inputs, end), end, True, clock,
                                           (116,), points, walk=walk)
    check_watch(args, log)
    path = check_entry(entry, folder, 118, log, scenes)
    require(path == [29, 7, 11, 7, 11, 7, 18], f"wrong Bats Tower path {path}")
    expected = [(7, 20)]
    if clock != "skip":
        expected.append((7, 4))
    expected += [(7, 2), (11, 1), (11, 8), (11, 7), (11, 2), (11, 9), (11, 10), (7, 5), (11, 4)]
    if mode == "keep":
        expected += [(11, 5), (11, 6), (7, 6), (7, 17), (7, 9), (7, 7), (7, 8)]
    else:
        expected += [(7, 6), (7, 7)]
    expected += [(18, 1), (18, 2)]
    actual = [(c.scene, c.script) for c in cuts]
    require(actual == expected, f"wrong introductions, cog deliveries or safe sequence {actual}")
    if mode == "skip":
        require(all(c.skipped for c in cuts[int(clock == "trace"):]), "missed a Bats Tower skip")
    # Cash alone does not advance the tower objective. Check both, the crank,
    # dogfish, safe and both locks before accepting the helmet handoff.
    after = 118
    for scene, event in [(11, 85), (11, 86), (11, 81), (11, 83), (7, 70), (7, 71), (18, 75), (18, 76)]:
        after = event_after(log, scene, event, 3, after)
    event_after(log, 18, 77, 1, after - 1)
    require(math.dist(position(rows[-1]), (3, -734, -845)) < 25, "missed the helmet pad")
    return dict(cutscenes=mode, scripts=len(cuts), skipped=sum(c.skipped for c in cuts), frames=len(rows) + 1)


def pisstastic_quick(source):
    # The imps depend on the skip timing and precise aiming with both sticks.
    inputs = tower_segment(source, 1, 2193, 1)
    points, walk = [], []
    # Slam each corner switch, then approach the exposed boiler and swing.
    # The last switch holds Conker in its landing animation for longer.
    for at, sx, sz in [(2220, -1, 1), (3020, -1, -1), (3820, 1, -1), (4620, 1, 1)]:
        last = at == 4620
        approach = at + (455 if last else 310)
        points.extend([(at, 10, 1382 * sx, 204, 1393 * sz),
                       (approach, 10, 570 * sx, 2, 570 * sz)])
        inputs.extend([press(at + 48, "Z+A", 12), press(at + 193, "Z+A", 12),
                       press(approach + 70, "B"), press(approach + 152, "L")])
        if last:
            inputs.append(press(approach + 76, "B", 3))
        else:
            inputs.append(press(approach + 170, "L"))
        walk.append((approach + 22, approach + 95, 0, 0))

    # Push the first ball, reposition behind the second and steer it to the door.
    inputs += tower_segment(source, 7140, 7510, 5243)
    points.append((5630, 10, 240, -9, -840))
    walk.append((5650, 5998, -1650, 300))
    # Preserve the safe pickup and the entire chase, including the final cash.
    inputs += tower_segment(source, 8085, 10208, 5999)
    return inputs, 8122, points, walk


def check_bullfish(log, rows, cuts):
    expected = [(10, s) for s in (2, 3, 4, 8, 11, 8, 8, 10, 5, 12)]
    expected += [(18, 3)] + [(7, s) for s in (18, 10, 15, 3, 3, 11, 16)]
    actual = [(c.scene, c.script) for c in cuts]
    require(actual == expected, f"wrong boiler or bullfish sequence {actual}")
    unskipped = [(c.scene, c.script) for c in cuts if not c.skipped]
    require(unskipped == [(10, 8)] * 3 + [(10, 12), (7, 18)], f"unexpected skip timing {unskipped}")
    # Event 72 fires on entering the pool. Require the escape and reward as well.
    after = 238
    for scene, event in [(10, 134), (10, 135), (10, 136), (18, 79), (7, 72), (7, 73), (7, 74)]:
        after = event_after(log, scene, event, 3, after)
    require(after < len(rows) and int(rows[-2][2], 16) == 7 and int(rows[-1][2], 16) == 6,
            "expected to stop on the first Windy frame after the reward")
    require(math.dist(position(rows[-1]), (-4506, -2037, 5332)) < 25, "wrong Windy entrance")


def pisstastic(args, folder, entry, route):
    inputs = tower_inputs("pisstastic", 10208)
    end, points, walk = 10208, (), ()
    if route == "quick":
        inputs, end, points, walk = pisstastic_quick(inputs)
    log, scenes, rows, cuts = play_inputs(args, folder, script(inputs, end), end, True, "trace",
                                          (236,), points, walk=walk)
    check_watch(args, log)
    path = check_entry(entry, folder, 238, log, scenes)
    require(path == [29, 10, 18, 7, 6], f"wrong route from Pisstastic to Windy {path}")
    require(log.count("[conker] teleport: scene ") == len(points), "unexpected teleport count")
    check_bullfish(log, rows, cuts)
    return dict(cutscenes="skip", scripts=len(cuts), skipped=sum(c.skipped for c in cuts), frames=len(rows) + 1)


def raptor_food_quick(source):
    # The arena fight keeps its timing. Only the walk back to Windy is shortened.
    inputs = tower_segment(source, 1, 14754, 1)
    inputs += [press(t, "L", 4) for t in (14831, 14843, 15101, 15113, 15375, 15387)]
    points = [(14760, 20, -4900, 360, 1300), (14958, 25, 2300, 4830, 1690), (15140, 55, -2564, -360, -1150),
              (15185, 53, -1137, -2400, 760), (15305, 44, 150, 700, 2180)]
    walk = [(14766, 14826, -5600, 1480), (14849, 14927, -10400, 330), (14964, 15025, 3300, 2100),
            (15038, 15095, 60, -2100), (15146, 15154, -2620, -1500), (15191, 15274, -300, 60),
            (15311, 15359, 95, 2600)]
    return inputs, 15521, points, walk


def raptor_food(args, folder, entry, route):
    inputs = tower_inputs("raptor-food", 17313)
    end, points, walk = 17313, (), ()
    if route == "quick":
        inputs, end, points, walk = raptor_food_quick(inputs)
    at = select(entry)[-1]["at"]
    log, scenes, rows, cuts = play_inputs(args, folder, script(inputs, end), end, True, "trace",
                                          (at - 2,), points, walk=walk)
    check_watch(args, log)
    path = check_entry(entry, folder, at, log, scenes)
    require(path == [29, 20, 25, 55, 53, 44, 6], f"wrong route from Raptor Food to Windy {path}")
    require(log.count("[conker] teleport: scene ") == len(points), "unexpected teleport count")
    check_buga(log, rows, cuts, at)
    return dict(cutscenes="skip", scripts=len(cuts), skipped=sum(c.skipped for c in cuts), frames=len(rows) + 1)


def check_buga(log, rows, cuts, after):
    expected = [(20, s) for s in (1, 17, 16, 10, 7, 19, 15, 12, 5, 6, 5, 6, 5, 5, 5, 5, 5, 6, 21, 25)]
    expected += [(55, 4), (6, 34)]
    actual = [(c.scene, c.script) for c in cuts]
    require(actual == expected, f"wrong raptor or Buga sequence {actual}")
    # Dining Dino, Buga the Knut, the cash and the way out of the volcano.
    for scene, event in [(20, 113), (20, 114), (20, 115), (55, 116), (6, 14)]:
        after = event_after(log, scene, event, 3, after)
    require(math.dist(position(rows[-1]), (-3762, -1892, -2805)) < 25, "wrong Windy entrance")


@dataclass(frozen=True)
class Take:
    """A recorded stretch of the story, played back with its own movement and skip timing."""
    entry: str
    goal: str
    end: int
    path: tuple        # scenes from the CHAPTERS screen on
    cutscenes: tuple   # (scene, script)
    events: tuple      # (scene, event) finished in this order
    finish: tuple      # Conker's last position
    pauses: tuple = ()
    picture: bool = False
    select: int = 0    # the A press that chose the chapter, when it was not the menu script's


TAKES = {
    # These three recordings chose the chapter by hand.
    "poo-cabin": Take(
        "windy-poo-cabin", "Poo Cabin, Pruned, Yee Haa! and the sewers through Great Balls of Poo", 20948,
        (29, 44, 0, 44, 6),
        ((44, 1), (0, 1), (0, 2), (0, 3), (0, 6), (0, 10), (0, 10), (0, 11), (0, 8), (44, 3), (44, 2), (6, 33),
         (6, 13), (6, 11), (6, 17), (6, 26), (6, 10), (6, 12), (6, 15)),
        ((44, 118), (0, 132), (0, 133), (44, 121), (44, 120), (6, 26), (6, 28), (6, 29), (6, 30),
         (6, 31), (6, 27), (6, 32)), (-4890, -2037, 5817), select=118),
    "sloprano": Take(
        "sloprano-corn-off-the-cob", "The whole of Sloprano and The Bluff to Uga Buga", 19579,
        (29, 53, 29, 55, 25),
        ((53, 7), (53, 9), (53, 5), (53, 4), (53, 1), (53, 2), (53, 3), (53, 6), (53, 10), (29, 5), (55, 1)),
        ((53, 122), (53, 123), (53, 124), (53, 125), (55, 196)), (2308, 2451, -1623), select=158),
    "drunken-gits": Take(
        "uga-buga-drunken-gits", "Drunken Gits through Sacrifice, Phlegm, Worship, Rock Solid, Bomb Run and Mugged",
        45174, (29, 2, 67, 2, 66, 67, 66, 2, 49, 56, 2, 66, 67, 68, 50, 20),
        ((2, 2), (2, 3), (67, 3), (67, 4), (2, 14), (2, 4), (2, 10), (2, 6), (67, 1), (2, 7), (2, 12), (2, 9),
         (49, 6), (49, 7), (49, 6), (49, 1), (49, 2), (49, 7), (49, 6), (49, 8), (49, 3), (49, 8), (49, 4),
         (49, 5), (49, 10), (56, 1), (67, 2), (50, 1), (20, 1), (20, 2)),
        ((2, 87), (2, 88), (67, 102), (67, 103), (2, 89), (2, 95), (2, 94), (67, 104), (2, 96), (2, 91), (49, 108),
         (49, 107), (49, 110), (2, 179), (50, 130), (50, 131)), (916, -38, -2301),
        ((20784, 71116, 2286220301),), select=178),
    "clangs-lair": Take(
        "bats-tower-clangs-lair", "Cross Clang's lair with the helmet and come out at Pisstastic", 8960, (29, 18, 23, 10),
        ((18, 2),), ((23, 80),), (27, 511, -1986)),
    "wasps-revenge": Take(
        "windy-wasps-revenge", "Wasps' Revenge through the wasps' nest and back to Windy", 9876, (29, 6, 39, 6),
        ((6, 34), (6, 28), (39, 2), (39, 1), (6, 29), (6, 30)),
        ((6, 11), (39, 43), (6, 13), (6, 12), (6, 44), (6, 35)), (1078, -3398, -2889)),
    "mr-barrel": Take(
        "windy-mr-barrel", "Mr Barrel, Mr Death and the graveyard to the Count's mansion", 17600,
        (29, 6, 65, 61, 60),
        ((6, 4), (6, 19), (6, 18), (6, 32), (65, 6), (65, 1), (65, 8), (65, 5), (65, 3), (65, 7), (65, 1), (65, 7),
         (65, 9), (65, 4), (61, 1), (60, 1)),
        ((6, 40), (6, 39), (65, 166), (65, 167), (60, 169)), (666, 99, -1356)),
    "count-batula": Take(
        "spooky-count-batula", "Feed Count Batula until the zombies arrive", 21700, (29, 60),
        ((60, 1), (60, 8), (60, 10), (60, 11), (60, 8), (60, 10), (60, 11), (60, 12)), ((60, 170),), (1787, 90, 31)),
    # The camera looks at the drawn depth picture, so without a renderer it stops following the take.
    # The pause's seed has the high word of the game's 64-bit random state set.
    "zombies": Take(
        "spooky-zombies", "Collect the mansion's keys, ride out and pass the broken bridge to Power's Off", 35147,
        (29, 60, 61, 60, 61, 65, 41, 6, 19),
        ((60, 15), (60, 16), (60, 13), (60, 1), (41, 8), (6, 24), (19, 2)),
        ((60, 172), (60, 171), (65, 173), (41, 9), (6, 13), (6, 197)), (-167, 1186, -3092),
        ((1660, 9200, 1 << 32 | 605099350),), True),
    "powers-off": Take(
        "its-war-powers-off", "Power's Off, TNT and the beach through Casualty Dept. to the machine gun nest", 23470,
        (29, 19, 4, 27, 30, 47, 38),
        ((19, 2), (19, 11), (19, 3), (19, 4), (19, 13), (19, 7), (19, 6), (19, 12), (19, 8), (4, 9), (4, 1), (4, 2),
         (27, 1), (27, 2), (47, 1), (47, 2), (47, 3), (38, 1)),
        ((19, 158), (19, 159), (4, 138), (4, 139), (27, 142), (30, 144), (47, 164), (47, 165)), (764, 0, 167),
        ((22760, 45430, 1 << 32 | 410272804),)),
    # Keeps a game over in the tank section. Choosing The Tower from boot instead plays the lab differently.
    "casualty-dept": Take(
        "its-war-casualty-dept", "Casualty Dept. through Rodent, the tank, The Tower and Little Girl to The Experiment",
        43520, (29, 47, 38, 28, 14, 40, 14, 24, 29, 14, 29, 14, 35),
        ((47, 1), (47, 2), (47, 3), (38, 1), (38, 2), (28, 6), (28, 9), (28, 8), (28, 5), (28, 1), (14, 2),
         (40, 1), (14, 1), (14, 1), (35, 2), (35, 1), (35, 3), (35, 5), (35, 7), (35, 12), (35, 13), (35, 6),
         (35, 21), (35, 14), (35, 10), (35, 21), (35, 15), (35, 11), (35, 23)),
        ((47, 164), (47, 165), (38, 145), (38, 146), (28, 147), (28, 148), (28, 150), (28, 149), (14, 152),
         (14, 154), (40, 156), (14, 155), (35, 161), (35, 162)), (2265, 1040, -75),
        # The game over film cannot be skipped any more and ends sooner than in the recording. Put back the
        # clock, the random seed and the blink timers of the first four characters once the level restarts.
        ((28108, 3, 261882562, *"-----", 66, 94, 80, 62, *"-" * 22),)),
    # Leaves out the two failed attempts. The clock and random state go on as if they had been played.
    "countdown": Take(
        "its-war-countdown", "Beat the lasers before the time runs out and reach the beach", 4489,
        (29, 35, 27, 4),
        ((27, 4),),
        ((27, 143),), (-952, -273, 3916), ((1629, 2811, 5138090109),)),
    "peace-at-last": Take(
        "its-war-peace-at-last", "Leave the beach, play the whole Heist and return to the title", 37560,
        (29, 4, 19, 59, 57, 54, 58, 64, 24, 29, 33),
        ((4, 4), (19, 16), (59, 1), (57, 4), (57, 5), (54, 1), (54, 7), (54, 1), (54, 7), (54, 5), (54, 8),
         (54, 9), (54, 4), (58, 1), (64, 8), (64, 10), (64, 2), (64, 2), (64, 5), (64, 1), (64, 3), (64, 1),
         (64, 3), (64, 1), (64, 4), (64, 18), (24, 16), (24, 17), (24, 18), (24, 19)),
        ((4, 141), (19, 160), (59, 42), (57, 175), (57, 176), (54, 177), (58, 178), (64, 180), (64, 181),
         (64, 182)), (0, 0, -491)),
}


def visible(args):
    # The 4:3 window of the recordings. A wider view wakes other zombies and the take drifts.
    args = copy(args)
    args.windowed = True
    if args.binary.resolve() == regress.DEFAULT_BINARY.resolve():
        args.binary = regress.ROOT / "build/rt64" / regress.DEFAULT_BINARY.name
        require(args.binary.exists(), "this route needs the standalone RT64 executable in build/rt64")
    return args


def quick_take(name):
    """A shortened recording: its inputs, length, teleports and the frames each one leaves out."""
    rows = {"end": [], "teleport": [], "cut": []}
    for line in (DATA / f"{name}-quick.pad").read_text().splitlines():
        fields = line.split()
        if fields[0] == "#" and fields[1] in rows:
            rows[fields[1]].append(tuple(fields[2:]))
    end = int(rows["end"][0][0])
    return tower_inputs(f"{name}-quick", end), end, rows["teleport"], rows["cut"]


def take(args, folder, entry, name, route):
    expected = TAKES[name]
    if expected.picture:
        args = visible(args)
    if route == "quick":
        inputs, end, points, pauses = quick_take(name)
    else:
        inputs, end, points, pauses = tower_inputs(name, expected.end), expected.end, (), expected.pauses
    at = expected.select or select(entry)[-1]["at"]
    log, scenes, rows, cuts = play_inputs(args, folder, script(inputs, end), end, True, "trace", (at - 2,), points,
                                          pauses=pauses)
    check_watch(args, log)
    path = check_entry(entry, folder, at, log, scenes)
    require(path == list(expected.path), f"wrong {name} path {path}")
    require(log.count("[conker] teleport: scene ") == len(points), "unexpected teleport count")
    require(log.count("[conker] test cut: ") == len(pauses), "wrong number of pauses left out")
    check_take(expected, log, rows, cuts, at)
    return dict(cutscenes="skip", scripts=len(cuts), skipped=sum(c.skipped for c in cuts), frames=len(rows) + 1)


def check_take(route, log, rows, cuts, after):
    actual = tuple((c.scene, c.script) for c in cuts)
    require(actual == route.cutscenes, f"wrong cutscene sequence {actual}")
    for scene, event in route.events:
        after = event_after(log, scene, event, 3, after - 1)  # two can finish on one frame
    require(math.dist(position(rows[-1]), route.finish) < 25, f"wrong finish {position(rows[-1])}")


SHORTCUTS = {
    "teleport": ("hungover-scaredy-birdy", scaredy_birdy),
    "teleport-pan-handled": ("hungover-pan-handled", pan_handled),
    "teleport-gargoyle": ("hungover-gargoyle", gargoyle),
}


CONTROLS = """Number keys, in the game's window (its title says where the replay is):
  1 next sub-chapter    2 previous       3 pause        4 play
  5 back 10 seconds     6 faster         7 one frame    8 mark this spot
  9 smooth motion (60 fps or more) on or off"""


def whole_game_controls(game, route):
    """The folder of the replay's controls: its sub-chapters, their snapshots and the marks made. A new
    recording gets a new one. The snapshots hold game memory, so it stays under build/."""
    recording = hashlib.sha256(whole_game.FILE.read_bytes()).hexdigest()[:12]
    folder = OUT / "stops" / f"{route}-{recording}"
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "stops.txt").write_text(
        "".join(f"{at} {name}\n" for at, name in whole_game.stops(chapters(), game.checks)))
    return folder


def finish_watching(process, folder, controls, marked):
    """Waits for as long as the window is open. True when the replay played from start to end by itself, so
    it can be checked."""
    code = process.wait()
    log = (folder / "run.log").read_text(errors="replace")
    marks = controls / "marks.txt"
    if marks.exists() and len(new := marks.read_text().splitlines()[marked:]):
        print("\n".join(["Marked:"] + [f"  {line}" for line in new] + [f"  (kept in {marks})"]), flush=True)
    require(code == 0 and "[conker] heap damaged" not in log, f"early exit ({code})")
    return "[conker] test exit at frame" in log and "[conker] replay controls: moved" not in log


def play_whole_game(args, folder, route):
    game = whole_game.load(route)
    end = len(game.rows)
    # The recordings' port settings. Only their inputs differ from the opening's.
    header = [line for line in script(opening_pad(), 1).splitlines() if line.startswith("#")]
    pad = "\n".join(header + [f"{i} {2 * i} {row}" for i, row in enumerate(game.rows, 1)]) + "\n"
    controls = whole_game_controls(game, route)
    watch = getattr(args, "watch", False)
    marks = controls / "marks.txt"
    marked = len(marks.read_text().splitlines()) if marks.exists() else 0
    if watch:
        print(CONTROLS, flush=True)
    try:
        with running(args, folder, pad, end, cutscenes="trace", teleports=game.teleports, pauses=game.cuts,
                     clear_depth=True, speed=64, controls=controls) as proc:
            if watch and not finish_watching(proc, folder, controls, marked):
                return dict(watched=True)
            log, _, rows = finish(proc, folder, end, 900 + end // 40)
    finally:
        # Too large to keep with a failure's logs, and always the same.
        (folder / "cuts.log").unlink(missing_ok=True)
    require(f"replaying {end} frames of input" in log, "the game did not read every input")
    # A game over shows a film in the same room and returns to the title too.
    require(re.search(r"test cutscene begin at frame \d+ scene 24 script 19\b", log), "the final film did not play")
    whole_game.check(game.checks, trace(log, rows))


def cases(entries):
    image = unlock(entries)
    by_key = {e.key: e for e in entries}
    for name, (key, test) in SHORTCUTS.items():
        for mode in ("skip", "keep"):
            yield f"{name}-{mode}", "teleport", partial(test, entry=by_key[key], mode=mode)
    for name, expected in TAKES.items():
        for route in ("quick", "long"):
            if route == "long" or name not in LONG_ONLY:
                yield f"{name}-{route}-skip", "story", partial(
                    take, entry=by_key[expected.entry], name=name, route=route)
    for route in ("quick", "long"):
        yield f"raptor-food-{route}-skip", "story", partial(
            raptor_food, entry=by_key["uga-buga-raptor-food"], route=route)
        yield f"pisstastic-{route}-skip", "story", partial(
            pisstastic, entry=by_key["bats-tower-pisstastic"], route=route)
        for mode in ("skip", "keep"):
            if route == "quick" or mode == "skip":
                yield f"bats-tower-{route}-{mode}", "story", partial(
                    bats_tower, entry=by_key["bats-tower-mrs-catfish"], mode=mode, route=route)
            yield f"hungover-{route}-{mode}", "story", partial(
                hungover, entry=by_key["hungover-scaredy-birdy"], mode=mode, route=route)
            yield f"mrs-bee-{route}-{mode}", "story", partial(
                mrs_bee, entry=by_key["windy-mrs-bee"], mode=mode, route=route)
            yield f"dung-beetles-{route}-{mode}", "story", partial(
                mrs_bee, entry=by_key["windy-mrs-bee"], mode=mode, route=route, beetles=True)
            yield f"marvin-{route}-{mode}", "story", partial(
                marvin, entry=by_key["barn-boys-marvin"], mode=mode, route=route)
            yield f"mad-pitchfork-{route}-{mode}", "story", partial(
                mad_pitchfork, entry=by_key["barn-boys-mad-pitchfork"], mode=mode, route=route)
            yield f"sunny-days-{route}-{mode}", "story", partial(
                sunny_days, entry=by_key["barn-boys-sunny-days"], mode=mode, route=route)
            yield f"barry-co-{route}-{mode}", "story", partial(
                barry_co, entry=by_key["barn-boys-barry-co"], mode=mode, route=route)
            yield f"buff-you-{route}-{mode}", "story", partial(
                buff_you, entry=by_key["barn-boys-buff-you"], mode=mode, route=route)
            yield f"haybot-wars-{route}-{mode}", "story", partial(
                haybot_wars, entry=by_key["barn-boys-haybot-wars"], mode=mode, route=route)
            yield f"frying-tonight-{route}-{mode}", "story", partial(
                frying_tonight, entry=by_key["barn-boys-frying-tonight"], mode=mode, route=route)
            yield f"slam-dunk-{route}-{mode}", "story", partial(
                slam_dunk, entry=by_key["barn-boys-slam-dunk"], mode=mode, route=route)
    yield "opening", "story", opening
    for route in ("quick", "long"):
        yield f"whole-game-{route}", "whole", partial(play_whole_game, route=route)
    for entry in entries:
        yield entry.key, "entry", lambda args, folder, e=entry: story(args, folder, e, image)
    yield "ending", "story", lambda args, folder: story(args, folder, entries[-1], image, True)
    for mode in MODES:
        yield "local-" + mode, "local", lambda args, folder, m=mode: multi(args, folder, m, False)
        yield "online-" + mode, "online", lambda args, folder, m=mode: multi(args, folder, m, True)


STORY_ROUTES = ("hungover", "mrs-bee", "dung-beetles", "marvin", "mad-pitchfork", "sunny-days", "barry-co",
                "buff-you", "haybot-wars", "frying-tonight", "slam-dunk", "bats-tower", "pisstastic",
                "raptor-food", *TAKES)
# Recorded movement only so far.
LONG_ONLY = tuple(name for name in TAKES if not (DATA / f"{name}-quick.pad").exists())
# The story from New Game to the title after the credits, in order. Each part after the opening
# starts from CHAPTERS, so the walks between some of them are not played.
GAME = ("hungover", "dung-beetles", "marvin", "mad-pitchfork", "sunny-days", "barry-co", "buff-you", "haybot-wars",
        "frying-tonight", "slam-dunk", "poo-cabin", "bats-tower", "clangs-lair", "pisstastic", "sloprano",
        "drunken-gits", "raptor-food", "wasps-revenge", "mr-barrel", "count-batula", "zombies", "powers-off",
        "casualty-dept", "countdown", "peace-at-last")


def choose(entries, selectors):
    available = list(cases(entries))
    names = {name for name, _, _ in available}
    groups = {group for _, group, _ in available}
    quick = {e.key for e in entries if e.row == 0} | {"local-deathmatch"}
    quick.update(name + "-quick-skip" for name in STORY_ROUTES)
    quick.update(name + "-skip" for name in SHORTCUTS)
    game = [f"{name}-{'long' if name in LONG_ONLY else 'quick'}-skip" for name in GAME]
    if list(selectors) == ["game"]:
        by_name = {case[0]: case for case in available}
        return [by_name[name] for name in ("opening", *game)]
    chosen = set()
    for selector in selectors:
        if selector == "all":
            # Not the whole game in one go, which takes too long to run on every change.
            chosen.update(n for n, g, _ in available if g != "whole")
        elif selector in SHORTCUTS:
            chosen.add(selector + "-skip")
        elif selector == "quick":
            chosen.update(quick)
        elif selector == "game":
            chosen.update(("opening", *game))
        elif selector in groups:
            chosen.update(n for n, g, _ in available if g == selector)
        else:
            matching = {n for n in names if n == selector or n.startswith(selector + "-")}
            require(matching, f"unknown case or group {selector!r}")
            chosen.update(matching)
    return [case for case in available if case[0] in chosen]


def run_case(args, case):
    name, group, test = case
    start = time.monotonic()
    error = ""
    details = {}
    with tempfile.TemporaryDirectory(prefix=name + "-", dir=args.output) as tmp:
        folder = Path(tmp)
        try:
            details = test(args, folder) or {}
        except (OSError, ValueError, IndexError, KeyError, TypeError) as exc:
            error = str(exc)
        if error or args.keep:
            # Retain only diagnostics, never copy the ROM, identity, save or memory dumps.
            for log in folder.rglob("*.log"):
                if "conker-recomp-data" not in log.parts:
                    target = args.output / name / log.relative_to(folder)
                    target.parent.mkdir(parents=True, exist_ok=True)
                    if group == "online" and log.name == "run.log":
                        # Never retain the join line, even for a disposable loopback session.
                        lines = log.read_text(errors="replace").splitlines(keepends=True)
                        target.write_text("".join(line for line in lines if "--net-token" not in line))
                    else:
                        log.replace(target)
    outcome = "FAIL" if error else "PASS"
    seconds = round(time.monotonic() - start, 1)
    note = ""
    if details.get("watched"):
        outcome, note = "WATCHED", "not checked, as the run was moved or closed before its end"
    elif details:
        note = f"{details['frames']} frames, {details['skipped']}/{details['scripts']} cutscenes skipped"
    print(f"{outcome} {name} ({seconds}s) {error or note}".rstrip(), flush=True)
    return dict(name=name, group=group, passed=not error, seconds=seconds, error=error, **details)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("selectors", nargs="*",
                        help=f"{', '.join(STORY_ROUTES)}, quick, game, whole-game, {', '.join(SHORTCUTS)}, entry, story, local, online, all, "
                             "chapter prefix or case name")
    parser.add_argument("--list", action="store_true", help="print the plan without launching")
    parser.add_argument("--rom", type=Path, default=regress.default_rom())
    parser.add_argument("--binary", type=Path, default=regress.DEFAULT_BINARY)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--keep", action="store_true", help="keep successful logs as well as failures")
    movies = parser.add_mutually_exclusive_group()
    movies.add_argument("--record", type=Path, help="play once with an RT64 binary and save a new reference directory")
    movies.add_argument("--replay", type=Path, help="check a trusted reference directory instead of built-in cases")
    parser.add_argument("--continue-from", type=Path, help="replay a trusted take, then record live input")
    parser.add_argument("--unlocked", action="store_true", help="start --record with CHAPTERS unlocked")
    parser.add_argument("--cutscenes", choices=("recorded", "skip", "keep", "all"),
                        help="record or replay as played (default), request early skips, or watch in full. "
                             "Use all to check all three replay modes. Teleport shortcuts default to skip.")
    parser.add_argument("--route", choices=("quick", "long"), help="Story travel (default quick)")
    parser.add_argument("--watch", action="store_true",
                        help="play a route visibly at 1x with audio. The number keys control whole-game")
    parser.add_argument("--keys", help="whole-game: press the controls by script (CONKER_REPLAY_KEYS)")
    args = parser.parse_args()
    if args.cutscenes == "all" and not args.replay:
        parser.error("--cutscenes all needs --replay")
    if args.selectors == ["whole-game"] and not (args.record or args.replay or args.cutscenes):
        args.selectors = [f"whole-game-{args.route or 'quick'}"]
        if args.watch and args.binary == regress.DEFAULT_BINARY:
            args.binary = regress.ROOT / "build/rt64" / regress.DEFAULT_BINARY.name
        args.route = None
        whole = True
    else:
        whole = False
    continuous = (len(args.selectors) == 1 and args.selectors[0] in STORY_ROUTES) or (
        not args.selectors and bool(args.route or args.watch))
    if not whole and (args.watch or args.route or continuous):
        if not continuous or args.record or args.replay:
            parser.error(f"--route and --watch apply to whole-game, {', '.join(STORY_ROUTES)}")
        name = args.selectors[0] if args.selectors else "hungover"
        if name == "pisstastic" and args.cutscenes == "keep":
            parser.error("Pisstastic uses the recorded skip timing for both travel routes.")
        if name == "bats-tower" and args.route == "long" and args.cutscenes == "keep":
            parser.error("Bats Tower long uses recorded skip timing. Use --route quick for full cutscenes.")
        if name in ("raptor-food", *TAKES) and args.cutscenes == "keep":
            parser.error(f"{name} uses the recorded skip timing.")
        if name in LONG_ONLY:
            if args.route == "quick":
                parser.error(f"{name} has no quick route yet. Use --route long.")
            args.route = "long"
        args.selectors = [f"{name}-{args.route or 'quick'}-{args.cutscenes or 'skip'}"]
        if args.watch and args.binary == regress.DEFAULT_BINARY:
            args.binary = regress.ROOT / "build/rt64" / regress.DEFAULT_BINARY.name
    if args.cutscenes == "recorded":
        if not (args.record or args.replay):
            parser.error("--cutscenes recorded needs --record or --replay")
        args.cutscenes = None
    if args.cutscenes and not (args.record or args.replay or continuous):
        if len(args.selectors) != 1 or args.selectors[0] not in SHORTCUTS:
            parser.error("--cutscenes applies to a teleport shortcut, --record or --replay")
        args.selectors = [args.selectors[0] + "-" + args.cutscenes]
    if (args.record or args.replay) and (args.selectors or args.list):
        parser.error("record and replay run separately from built-in cases")
    if args.continue_from and (not args.record or args.unlocked or args.cutscenes):
        parser.error("--continue-from needs --record and inherits the take's profile and timing")
    if args.unlocked and not args.record:
        parser.error("--unlocked needs --record")
    if args.record and args.binary.resolve() == regress.DEFAULT_BINARY.resolve():
        parser.error("--record needs --binary pointing to the standalone RT64 executable")
    entries = chapters()
    try:
        selected = choose(entries, args.selectors or ["quick"])
    except ValueError as exc:
        parser.error(str(exc))
    if args.list:
        goals = {e.key: f"scene {e.scene} | guide goal | {e.objective}" for e in entries}
        for name, group, _ in selected:
            if group == "story" and name.startswith("hungover-"):
                goals[name] = "Scaredy Birdy through Pan Handled and Gargoyle to Windy"
            if name.startswith("dung-beetles-"):
                goals[name] = "Return the hive, defeat the beetles and enter Barn Boys"
            if name.startswith("haybot-wars-"):
                goals[name] = "Defeat Haybot and reach the flooded arena"
            if name.startswith("frying-tonight-"):
                goals[name] = "Shoot all six wires, escape the water and return to the farmyard"
            if name.startswith("slam-dunk-"):
                goals[name] = "Dunk in the bucket, collect the cash and leave Barn Boys for Windy"
            if group == "whole":
                goals[name] = "New Game to the credits in one process, " + (
                    "walking all the way" if name.endswith("long") else "with teleports in the early sections")
            recorded = re.sub("-(quick|long)-skip$", "", name)
            if recorded in TAKES:
                goals[name] = TAKES[recorded].goal
            if name.startswith("raptor-food-"):
                goals[name] = "Raptor Food and Buga the Knut through the return to Windy"
            if name.startswith("pisstastic-"):
                goals[name] = "Pisstastic, Brass Monkeys and Bullfish's Revenge through the return to Windy"
            if name.startswith(("bats-tower-quick-", "bats-tower-long-")):
                goals[name] = "From Mrs Catfish through all three cogs, the safe and Blast Doors"
            if name.startswith("buff-you-"):
                goals[name] = "Ride Frankie, defeat the giant haystack and enter Haybot Wars"
            if name.startswith("barry-co-"):
                goals[name] = "Clear three bats, shoot the rope and reach Frankie"
            if name.startswith("sunny-days-"):
                goals[name] = "Lead all five swarms to the sunflower and collect both cash stacks"
            if name.startswith("mad-pitchfork-"):
                goals[name] = "Dodge Frankie, clear eight hay enemies and make the follow-up jump"
            if name.startswith("marvin-"):
                goals[name] = "Open the gate and feed Marvin three pieces of cheese"
            if name.startswith("mrs-bee-"):
                goals[name] = goals["windy-mrs-bee"]
            if group == "teleport":
                key, _ = SHORTCUTS[name.rsplit("-", 1)[0]]
                goals[name] = goals[key]
            print(f"{group:7} {name}  {goals.get(name, '')}")
        return 0
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    for arg in ("rom", "binary"):
        path = getattr(args, arg)
        if not path or not path.is_file():
            parser.error(f"missing --{arg} (see tests/playthrough/README.md)")
        setattr(args, arg, path.resolve())
    if any(group == "online" for _, group, _ in selected) and b"CONKER_NET_TEST_INPUT" not in args.binary.read_bytes():
        parser.error("online matches need a headless test build, made with -DCONKER_SCRIPTED_INPUT=ON "
                     "(see tests/playthrough/README.md)")
    if any(part.endswith(".app") for part in args.binary.parts):
        parser.error("use a standalone executable, a macOS app bundle changes to your personal profile")
    if args.record:
        try:
            record(args, unlock(entries))
        except (OSError, ValueError, subprocess.CalledProcessError) as exc:
            parser.error(str(exc))
        return 0
    if args.replay:
        selected = replay_cases(args)
    OUT.mkdir(parents=True, exist_ok=True)
    args.output = Path(tempfile.mkdtemp(prefix="run-", dir=OUT))
    print(f"Results in {args.output}", flush=True)
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as executor:
        results = list(executor.map(lambda case: run_case(args, case), selected))
    (args.output / "results.json").write_text(json.dumps(results, indent=2) + "\n")
    summary = ["## Playthrough checks", ""]
    labels = {"teleport": "Story shortcuts", "entry": "Subchapter starts", "story": "Story routes", "whole": "Whole game", "local": "Local matches",
              "online": "Loopback matches", "recording": "Recorded routes"}
    for group, label in labels.items():
        subset = [r for r in results if r["group"] == group and not r.get("watched")]
        if subset:
            summary.append(f"- {label} {sum(r['passed'] for r in subset)}/{len(subset)} passed")
    failed = [r["name"] for r in results if not r["passed"]]
    summary.extend(f"- Failed `{name}`" for name in failed)
    print("\n".join(summary))
    (args.output / "summary.md").write_text("\n".join(summary) + "\n")
    return int(bool(failed))


if __name__ == "__main__":
    raise SystemExit(main())
