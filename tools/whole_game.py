"""The whole game in one process, from New Game to the credits, never through CHAPTERS.

A route is one recorded input per frame, plus the state the recordings carried between their sections:
the random seed, clock, camera and similar. src/runtime/frame_input.cpp puts that state back
(CONKER_TEST_CUTS). The file holds one table of frames. Each route is a list of ranges in it, so the
two versions share the parts they have in common.
"""
from array import array
from dataclasses import dataclass, field
import itertools
import json
import lzma
import math
from pathlib import Path
import struct
import sys

import regress

FILE = regress.ROOT / "tests/playthrough/whole-game.xz"
MASK = 0xFFFFFFFF
COUNTERS = 31   # the first words of a state are decimal, the rest are hexadecimal
MAGIC = b"CONKER WHOLE GAME 2\n"
SAME = "-"      # a word of a state that the game already has right, so it is not stored


@dataclass
class Route:
    rows: list                                      # one input per frame, for all four ports
    cuts: list                                      # (frame, clock step, random seed, state words)
    teleports: list = field(default_factory=list)   # (frame, scene, x, y, z, yaw, facing, camera)
    checks: dict = field(default_factory=dict)      # scenes, completed events and positions of a good run


def draw(seed):
    """The game's random number generator, one step."""
    wide = (1 << 64) - 1
    a = ((seed & 1) << 32) | ((seed << 31 & wide) >> 32)
    a ^= (seed << 44 & wide) >> 32
    return a ^ (a >> 20 & 0xFFF)


def runs(values):
    return [[len(list(same)), value] for value, same in itertools.groupby(values)]


def spread(pairs):
    return [value for count, value in pairs for _ in range(count)]


def signed(word):
    return word - (1 << 32) if word >> 31 else word


def absolute(cuts):
    """frame -> how far the recording's clock is ahead of the frame number."""
    total = 0
    result = {}
    for frame, step, _, _ in cuts:
        total += signed(step)
        result[frame] = total
    return result


def pack_seeds(seeds):
    """Most seeds are a few draws after the one before. Store the number of draws."""
    result = []
    last = None
    for seed in seeds:
        steps = None
        if last is not None and "/" not in seed:
            value = last
            for i in range(200):
                if value == int(seed):
                    steps = i
                    break
                value = draw(value)
        result.append(str(steps) if steps is not None else "=" + seed)
        last = int(seed.split("/")[0])
    return result


def unpack_seeds(packed):
    result = []
    last = None
    for item in packed:
        if item[0] == "=":
            result.append(item[1:])
            last = int(item[1:].split("/")[0])
        else:
            for _ in range(int(item)):
                last = draw(last)
            result.append(str(last))
    return result


def pack_words(states):
    """Column by column: which states have the word, then its change from the last one, split into byte planes."""
    width = max(map(len, states), default=0)
    blob = bytearray()
    for column in range(width):
        words = [state[column] for state in states if len(state) > column]
        blob += bytes(word is not None for word in words)
        values = array("I", (word for word in words if word is not None))
        change = array("I", ((b - a) & MASK for a, b in zip(itertools.chain((0,), values), values)))
        if sys.byteorder == "big":
            change.byteswap()
        raw = change.tobytes()
        for plane in range(4):
            blob += raw[plane::4]
    return bytes(blob)


def unpack_words(blob, lengths):
    states = [[] for _ in lengths]
    at = 0
    for column in range(max(lengths, default=0)):
        having = [state for state, length in zip(states, lengths) if length > column]
        there = blob[at:at + len(having)]
        at += len(having)
        count = sum(there)
        raw = bytearray(4 * count)
        for plane in range(4):
            raw[plane::4] = blob[at:at + count]
            at += count
        change = array("I")
        change.frombytes(raw)
        if sys.byteorder == "big":
            change.byteswap()
        values = itertools.accumulate(change)
        for state, stored in zip(having, there):
            state.append(next(values) & MASK if stored else None)
    if at != len(blob):
        raise ValueError("bad state table")
    return states


def number(text, index):
    return None if text == SAME else int(text, 10 if index < COUNTERS else 16) & MASK


def text(words):
    return " ".join(SAME if w is None else str(w) if i < COUNTERS else f"{w:x}" for i, w in enumerate(words))


def save(path, table, routes):
    """table: a Route holding every frame. routes: name -> (ranges, teleports, checks)."""
    cuts = {cut[0]: cut for cut in table.cuts}
    clock = absolute(table.cuts)
    frames = range(1, len(table.rows) + 1)
    states = [[number(w, i) for i, w in enumerate(cuts[f][3].split())] for f in frames if f in cuts]
    for state, frame in zip(states, (f for f in frames if f in cuts)):
        if text(state) != " ".join(cuts[frame][3].split()):
            raise ValueError(f"cannot store the state at frame {frame}")
    head = {
        "rows": runs(table.rows),
        "words": runs([len(cuts[f][3].split()) if f in cuts else -1 for f in frames]),
        "clock": runs([clock[f] for f in frames if f in cuts]),
        "seeds": " ".join(pack_seeds([cuts[f][2] for f in frames if f in cuts])),
        "routes": {name: dict(ranges=ranges, teleports=teleports, checks=checks)
                   for name, (ranges, teleports, checks) in routes.items()},
    }
    data = json.dumps(head, separators=(",", ":")).encode()
    options = [{"id": lzma.FILTER_LZMA2, "preset": 9 | lzma.PRESET_EXTREME, "dict_size": 1 << 26}]
    Path(path).write_bytes(MAGIC + lzma.compress(
        struct.pack("<I", len(data)) + data + pack_words(states), filters=options))


def read(path):
    data = Path(path).read_bytes()
    if not data.startswith(MAGIC):
        raise ValueError(f"{path} is not a whole game recording")
    data = lzma.decompress(data[len(MAGIC):])
    size, = struct.unpack_from("<I", data)
    return json.loads(data[4:4 + size]), data[4 + size:]


def contents(path=FILE):
    """name -> ranges, teleports and checks, without unpacking the frames."""
    return read(path)[0]["routes"]


def load(name, path=FILE):
    head, words = read(path)
    rows = spread(head["rows"])
    lengths = spread(head["words"])
    states = iter(unpack_words(words, [n for n in lengths if n >= 0]))
    clocks = iter(spread(head["clock"]))
    seeds = iter(unpack_seeds(head["seeds"].split()))
    table = {i: (next(clocks), next(seeds), next(states)) for i, n in enumerate(lengths, 1) if n >= 0}
    route = head["routes"][name]
    result = Route([], [], [tuple(t) for t in route["teleports"]], route["checks"])
    total = 0
    for first, last in route["ranges"]:
        # The recording's clock runs on from its own frame number, wherever the frame ends up.
        offset = len(result.rows) + 1 - first
        result.rows += rows[first - 1:last]
        for i in range(first, last + 1):
            if i in table:
                clock, seed, words = table[i]
                step = clock - offset - total
                total += step
                result.cuts.append((i + offset, step & MASK, seed, text(words)))
    return result


def stops(entries, checks):
    """Where each sub-chapter starts, as (input, name) in playing order: once the one before it has finished
    and the game is in its scene."""
    scenes = [tuple(row) for row in checks["scenes"]]
    finished = {(scene, event): frame for frame, scene, event in checks["completed"]}
    result = []
    after = 0
    for entry in sorted(entries, key=lambda entry: entry.route):
        now = [scene for frame, scene in scenes if frame <= after]
        if not now or now[-1] != entry.scene:
            after = next((frame for frame, scene in scenes if frame > after and scene == entry.scene), None)
            if after is None:
                raise ValueError(f"the recording never enters {entry.name}")
        if result and after <= result[-1][0]:
            raise ValueError(f"{entry.name} does not start after {result[-1][1]}")
        result.append((after, f"{entry.chapter}: {entry.name}"))
        after = max(after, finished.get((entry.scene, entry.event), 0))
    return result


def check(expected, actual, distance=60):
    """Same rooms and finished events in the same order, and never far from the good run's path."""
    for name in ("scenes", "completed"):
        for ref, got in itertools.zip_longest(expected[name], actual[name]):
            if not (ref and got and ref[1:] == got[1:]):
                raise ValueError(f"{name} changed, expected {ref}, got {got}")
    for ref, got in itertools.zip_longest(expected["positions"], actual["positions"]):
        if not (ref and got and ref[0] == got[0] and math.dist(ref[1:], got[1:]) < distance):
            raise ValueError(f"left the path, expected {ref}, got {got}")
