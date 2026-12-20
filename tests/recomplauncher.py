"""Exercise the headless executable with the same arguments and paths as the launcher."""

import array
import json
import os
from pathlib import Path
import subprocess
import tempfile
import zlib


ROOT = Path(__file__).resolve().parents[1]
PROFILE = json.loads((ROOT / "recomplauncher.json").read_text())
BINARY = ROOT / "build/host/ConkersBadFurDayRecompiled"


def run(cwd, *args, data=None, status=0, quiver=False):
    env = {k: v for k, v in os.environ.items() if not k.startswith(("CONKER_", "RECOMPLAUNCHER"))}
    env["CONKER_TEST_EXIT_AT"] = "8"
    if data is not None:
        env.update(RECOMPLAUNCHER="1", RECOMPLAUNCHER_DATA=str(data))
    if quiver:
        env["RECOMPLAUNCHER_MODE"] = "desktop"
        env["CONKER_TEST_EXIT_AT"] = "40"
        env["CONKER_FRAME_LOG"] = str(cwd / "frames.log")
    result = subprocess.run([BINARY, *args], cwd=cwd, env=env, capture_output=True, timeout=60)
    assert result.returncode == status, (result.returncode, status)
    if status == 0:
        frame = env["CONKER_TEST_EXIT_AT"]
        assert f"test exit at frame {frame}".encode() in result.stdout
    return result


def check_quiver(folder, rom):
    # Quiver supplies the data folder even when the catalog passes no ROM argument.
    install = folder / "Quiver install"
    data = install / "recompdata"
    game = data / "conker-recomp-data"
    game.mkdir(parents=True)
    (game / "frame_rate.cfg").write_bytes(b"fps = 60\r\nsmooth = 0\r\n")
    (game / "audio.cfg").write_text("volume = 6\n")
    (game / "display.cfg").write_text("mode = windowed\n")
    run(install, data=data, quiver=True, status=2)  # Headless, no file chooser.
    run(install, rom, data=data, quiver=True)
    save = game / "saves/conker_us.bin"
    save.write_bytes(bytes(2048))
    resume = save.with_suffix(".resume")
    resume.write_text("{}")
    frames = install / "frames.log"
    frames.unlink()
    run(install, data=data, quiver=True)
    # After boot the 60 fps scheduler advances one retrace per frame.
    ticks = [int(line.split()[1]) for line in frames.read_text().splitlines()]
    assert ticks[-5:] == [1] * 5
    assert save.read_bytes() == bytes(2048) and resume.read_text() == "{}"
    assert not (install / "conker-recomp-data").exists()


def check(folder):
    game = PROFILE["inputs"][0]
    original = Path(os.environ["CONKER_ROM"]).read_bytes()
    assert original[59:63].decode() in game["check"]["ids"]
    rom = folder / "My game.z64"
    rom.write_bytes(original)
    run(folder, rom.name)
    local = folder / "conker-recomp-data"
    assert (local / "conker_us.z64").read_bytes() == original
    run(folder)  # A standalone restart uses the stored copy.
    run(folder, data="")  # An empty override also keeps the ordinary startup path.
    (local / "saves/conker_us.bin").write_bytes(bytes(2048))
    (local / "display.cfg").write_text("mode=fullscreen\n")
    before = {p: p.stat().st_mtime_ns for p in local.rglob("*")}
    check_quiver(folder, rom)
    data = folder / "Launcher data"
    missing = folder / "private name.z64"
    failure = run(folder, missing, data=data, status=1)
    assert b"ROM: failed to open" in failure.stderr
    assert missing.name.encode() not in failure.stdout + failure.stderr
    assert os.fsencode(folder) not in failure.stdout + failure.stderr
    run(folder, data=data, status=2)  # No ROM yet, even though the standalone copy exists.
    assert not (data / "conker-recomp-data/display.cfg").exists()
    assert PROFILE["saves"] == [
        "{data}/conker-recomp-data/saves/conker_us.bin",
        "{data}/conker-recomp-data/saves/conker_us.resume",
    ]
    for ext, code in (("z64", "B"), ("v64", "H"), ("n64", "I")):
        image = array.array(code, original)
        image.byteswap()
        checksum = f"{zlib.crc32(image):08x}"
        assert any(d["size"] == len(original) and d["crc32"] == checksum
                   for d in game["dumps"])
        path = rom.with_suffix("." + ext)
        path.write_bytes(image)
        args = [arg.replace("{input:game}", path.name) for arg in PROFILE["start"]["args"]]
        run(folder, *args, data=data)
        assert (data / "conker-recomp-data/conker_us.z64").read_bytes() == original
    for places in PROFILE["folders"].values():
        assert Path(places[0]["path"].replace("{data}", str(data))).is_dir(), places
    # Simulate replacing the executable folder on update, leaving the data directory intact.
    updated = folder / "New install"
    updated.mkdir()
    save = data / "conker-recomp-data/saves/conker_us.bin"
    save.write_bytes(bytes(2048))
    run(updated, data=data)
    assert save.read_bytes() == bytes(2048)
    assert not (updated / "conker-recomp-data").exists()
    run(folder, data="relative", status=2)
    run(folder, data=rom, status=2)  # An unusable path must never select standalone saves.
    assert before == {p: p.stat().st_mtime_ns for p in local.rglob("*")}


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        check(Path(tmp))
