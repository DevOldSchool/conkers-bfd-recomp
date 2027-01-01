#!/usr/bin/env python3
"""Refuse a game binary that can take scripted input online (-DCONKER_SCRIPTED_INPUT=ON).

    tools/check_scripted_input.py <binary>...

The packaging scripts run it on the build, and tools/check_launcher_package.py on the program in the
finished download. It looks for what only the scripted input's code holds, so a build whose
CMakeCache.txt is newer or older than the program is judged by the program itself.
"""

from pathlib import Path
import sys

# Each is in the binary only when the code that reads or prints it is. A new way to script the input a
# session sends goes behind CONKER_SCRIPTED_INPUT, and its variable here.
SCRIPTED = [
    b"scripted input test build",  # src/main.cpp, printed at the start of every such build
    b"CONKER_PRESS_START",
    b"CONKER_PRESS_A",
    b"CONKER_VIRTUAL_PAD",
    b"CONKER_LOBBY_SCRIPT",
    b"CONKER_NET_TEST_INPUT",
    b"CONKER_SPLIT_SCREEN_TEST",
    b"SDL_JoystickAttachVirtual",  # SDL's own virtual pads, whatever drives them
]
# In every build: without it this is not the game, or not one whose text can be read.
ALWAYS = b"CONKER_FRAME_INPUT_REPLAY"


def problem(data):
    """What is wrong with the program, or None when it takes no scripted input online."""
    if ALWAYS not in data:
        return f"no {ALWAYS.decode()} in it: not the game, or it cannot be checked"
    found = [text.decode() for text in SCRIPTED if text in data]
    if found:
        return (
            "a test build that takes scripted input online (" + ", ".join(found) + "): "
            "build it with -DCONKER_SCRIPTED_INPUT=OFF for players"
        )
    return None


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    for name in sys.argv[1:]:
        found = problem(Path(name).read_bytes())
        if found:
            raise SystemExit(f"{name}: {found}")
        print(f"No scripted input for online play in {Path(name).name}")


if __name__ == "__main__":
    main()
