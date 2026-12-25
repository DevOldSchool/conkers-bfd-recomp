#!/usr/bin/env python3
"""Scripted input online: a player's build sends none of it, a test build does.

    CONKER_ROM=us.z64 python3 tests/online_input.py --player <binary> --test <binary>

--player is a build as players get it, --test one with -DCONKER_SCRIPTED_INPUT=ON. Every run sets every
way there is to script the input (scripted_input), on the host and on the guest, and reads the session's
own input records (CONKER_FRAME_INPUT_LOG) on both. Headless builds do; an RT64 pair covers the virtual
pad too, and a replay already running when the lobby starts a session (leave the keyboard, mouse and
pads alone meanwhile). One session at a time, silent, on 127.0.0.1.
"""

import argparse
import os
from pathlib import Path
import secrets
import socket
import subprocess
import sys
import tempfile
import time

FRAMES = 300
REJOIN_FRAMES = 700
LOBBY_FRAMES = 900  # of the session: the lobby's own frames before it must be fewer
REJOIN_AT = 200  # the guest is dropped here and starts itself again
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import check_scripted_input  # noqa: E402


def require(ok, message):
    if not ok:
        raise SystemExit(f"FAIL: {message}")


def scripted_input(folder):
    """Every variable that scripts input, each pressing something from the start to past the end."""
    replay = folder / "replay.log"
    idle = " 0:0000,0,0,0,0"
    lines = ["# conker-replay 1 build=test fixed_step=1"]
    for frame in range(1, 2 * REJOIN_FRAMES):
        press = " 43:{:04x},80,-80,127,127".format(0x9000 if frame % 20 < 10 else 0)
        lines.append(f"{frame} 0{press * 2}{idle * 2} m1:5,5,1" + " m0:0,0,0" * 3)
    replay.write_text("\n".join(lines) + "\n")
    pad = folder / "script.pad"
    pad.write_text("".join(f"{vi} 10 a start leftx=1 mousex=5\n" for vi in range(60, 4 * REJOIN_FRAMES, 20)))
    lobby = folder / "lobby.script"
    lobby.write_text("0 key enter\n")
    presses = ",".join(str(vi) for vi in range(60, 4 * REJOIN_FRAMES, 20))
    return {
        "CONKER_PRESS_START": presses,
        "CONKER_PRESS_A": presses,
        "CONKER_VIRTUAL_PAD": str(pad),
        "CONKER_LOBBY_SCRIPT": str(lobby),
        "CONKER_FRAME_INPUT_REPLAY": str(replay),
        "CONKER_NET_TEST_INPUT": str(replay),
    }


def start(binary, rom, folder, options=(), end=FRAMES, scripted=None, **extra):
    (folder / "conker-recomp-data/saves").mkdir(parents=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith(("CONKER_", "RECOMPLAUNCHER"))}
    env.update(scripted_input(folder) if scripted is None else scripted)
    env.update(CONKER_AUDIO="0", CONKER_SKIP_INTRO="1", CONKER_DISPLAY="windowed", CONKER_FIXED_STEP="1",
               CONKER_60FPS="0", CONKER_NET_PORTMAP="0", CONKER_TEST_EXIT_AT=str(end),
               CONKER_FRAME_INPUT_LOG=str(folder / "input.log"), **extra)
    with (folder / "run.log").open("w") as log:
        return subprocess.Popen([binary, rom, *options], cwd=folder, env=env, stdout=log, stderr=subprocess.STDOUT)


def finish(processes, seconds):
    deadline = time.monotonic() + seconds
    try:
        for name, process in processes.items():
            try:
                code = process.wait(max(1, deadline - time.monotonic()))
            except subprocess.TimeoutExpired:
                raise SystemExit(f"FAIL: {name} did not finish in {seconds} s") from None
            require(code == 0, f"{name} exited with {code}")
    finally:
        for process in processes.values():
            if process.poll() is None:
                process.kill()
                process.wait()


def records(folder):
    """The input the game played: by frame, whether ports 1 and 2 each pressed or moved anything. For a
    game that went from its own frames into a session's, which count from 1 again, the session's."""
    frames = {}
    for line in (folder / "input.log").read_text().splitlines():
        if line.startswith("#"):
            continue
        fields = line.split()
        if len(fields) != 10:
            continue  # the last line of a game that started again
        ports = []
        for port, mouse in zip(fields[2:4], fields[6:8]):
            played = [port.split(":")[1].split(",")[0].strip("0"), *port.split(",")[1:], *mouse.split(":")[1].split(",")]
            ports.append(any(value not in ("", "0", "-0") for value in played))
        if int(fields[0]) == 1:
            frames = {}
        frames[int(fields[0])] = ports
    return frames


def free_port():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def session(folder, rom, host, guest, rejoin=False):
    port = free_port()
    token = secrets.token_hex(8)
    folders = {"host": folder / "host", "guest": folder / "guest"}
    end = REJOIN_FRAMES if rejoin else FRAMES
    trouble = {"CONKER_NET_TEST_DESYNC": str(REJOIN_AT)} if rejoin else {}
    processes = {}
    processes["host"] = start(host, rom, folders["host"], ["--net-host", str(port), "--net-players", "2", "--net-lan-only"],
                              end, CONKER_NET_TOKEN=token)
    processes["guest"] = start(guest, rom, folders["guest"], ["--net-join", f"127.0.0.1:{port}", "--net-lan-only"],
                               end, CONKER_NET_TOKEN=token, **trouble)
    finish(processes, 120)
    played = {role: records(path) for role, path in folders.items()}
    require(len(played["host"]) >= end - 1, f"the host logged {len(played['host'])} frames")
    common = played["host"].keys() & played["guest"].keys()
    require(max(common) >= end - 1, "the guest did not play to the end")
    require(all(played["host"][f] == played["guest"][f] for f in common), "the two machines played different input")
    if rejoin:
        log = (folders["guest"] / "run.log").read_text(errors="replace")
        require("starting again to rejoin" in log, "the guest did not rejoin")
    return played["host"]


def lobby_session(folder, rom, test):
    """Two lobbies, each game playing a replay of its own, start a session: the replays stop there. The
    replays are what is tested, in a test build only because its lobby can be scripted; what refuses them
    is in every build."""
    port = free_port()
    scripts = {"host": f"500 name Host\n1000 host {port}\n9000 start\n",
               "guest": f"500 name Guest\n4000 join 127.0.0.1:{port}\n7000 ready\n"}
    processes = {}
    for role, text in scripts.items():
        path = folder / role
        path.mkdir(parents=True)
        (path / "lobby.script").write_text(text)
        idle = " 0:0000,0,0,0,0" * 3
        # L held, which does nothing on the title.
        (path / "replay.log").write_text("# conker-replay 1 build=test fixed_step=1\n" + "".join(
            f"{frame} 0 43:0020,0,0,0,0{idle}" + " m0:0,0,0" * 4 + "\n" for frame in range(1, 3000)))
        processes[role] = start(test, rom, path, ["--net-lobby", "--net-lan-only"], LOBBY_FRAMES, scripted={
            "CONKER_LOBBY_SCRIPT": str(path / "lobby.script"), "CONKER_FRAME_INPUT_REPLAY": str(path / "replay.log")})
    finish(processes, 120)
    for role in scripts:
        path = folder / role
        require("in the session as player" in (path / "run.log").read_text(errors="replace"), f"the {role} started no session")
        before = [line for line in (path / "input.log").read_text().splitlines() if line.startswith("100 ")]
        require(before and ":0020," in before[0], f"the {role}'s replay was not playing before the session")
    return records(folder / "host"), records(folder / "guest")


def check(name, frames, host_scripted, guest_scripted):
    for player, port, scripted in (("host", 0, host_scripted), ("guest", 1, guest_scripted)):
        count = sum(ports[port] for ports in frames.values())
        if scripted:
            require(count > 30, f"{name}: the {player}'s test build sent only {count} frames of scripted input")
        else:
            require(count == 0, f"{name}: the {player}'s scripted input was played on {count} frames")
        print(f"  {name}: {player} played {count} scripted frames of {len(frames)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--test", type=Path, required=True)
    parser.add_argument("--keep", type=Path, help="run in this folder and keep it, instead of a temporary one")
    args = parser.parse_args()
    rom = str(Path(os.environ["CONKER_ROM"]).resolve())
    player, test = args.player.resolve(), args.test.resolve()
    require(check_scripted_input.problem(player.read_bytes()) is None, "--player is a test build")
    require(check_scripted_input.problem(test.read_bytes()) is not None, "--test is not a test build")
    with tempfile.TemporaryDirectory() as temporary:
        folder = args.keep.resolve() if args.keep else Path(temporary)
        offline = folder / "offline"
        finish({"offline": start(player, rom, offline)}, 120)
        require(sum(ports[0] for ports in records(offline).values()) >= FRAMES - 10, "an offline replay did not play")
        print("  offline: the player's build played its replay")
        check("player's builds", session(folder / "players", rom, player, player), False, False)
        check("player's builds, guest rejoined", session(folder / "rejoin", rom, player, player, rejoin=True), False, False)
        # The same variables do reach a session from a test build, which plays with a player's build.
        check("test build hosting", session(folder / "test-host", rom, test, player), True, False)
        check("test build joining", session(folder / "test-guest", rom, player, test), False, True)
        if b"CONKER_LOBBY_SCRIPT" in test.read_bytes():
            host, guest = lobby_session(folder / "lobby", rom, test)
            check("replays as the lobby starts", host, False, False)
            check("replays as the lobby starts (guest's log)", guest, False, False)
    print("PASS")


if __name__ == "__main__":
    main()
