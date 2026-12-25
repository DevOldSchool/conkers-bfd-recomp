"""Check the launcher manifest and the program in a player download."""

import json
from pathlib import Path
import sys
import tarfile
import zipfile

import check_scripted_input


def check(package):
    source = Path(__file__).resolve().parents[1] / "recomplauncher.json"
    game = "ConkersBadFurDayRecompiled"
    if package.name.endswith(".tar.gz"):
        program = game
        prefix = package.name.removesuffix(".tar.gz") + "/"
        with tarfile.open(package) as archive:
            names = set(archive.getnames())
            manifest = archive.extractfile(prefix + source.name).read()
            if not archive.getmember(prefix + game).mode & 0o111:
                raise SystemExit("Linux program is not executable")
            binary = archive.extractfile(prefix + game).read()
    else:
        mac = package.name.endswith("-macos.zip")
        program = "Conker's Bad Fur Day Recompiled.app" if mac else game + ".exe"
        prefix = "" if mac else package.stem + "/"
        with zipfile.ZipFile(package) as archive:
            names = set(archive.namelist())
            manifest = archive.read(prefix + source.name)
            entry = prefix + program + ("/Contents/MacOS/" + game if mac else "")
            binary = archive.read(entry) if entry in names else None
    for name in names:
        entry = Path(name.lower().replace("\\", "/"))
        if (entry.name.startswith("._") or "__macosx" in entry.parts
                or {"conker-recomp-data", "recompdata"}.intersection(entry.parts)
                or entry.suffix in {".z64", ".n64", ".v64", ".rom", ".bin", ".resume", ".log", ".dmp", ".key"}):
            raise SystemExit(f"{package.name}: unexpected player data or metadata in archive")
    if manifest != source.read_bytes() or program not in json.loads(manifest)["start"]["program"]:
        raise SystemExit(f"{package}: wrong launcher manifest or missing {program} entry")
    if binary is None:
        raise SystemExit(f"{package}: missing {program}'s program")
    scripted = check_scripted_input.problem(binary)
    if scripted:
        raise SystemExit(f"{package.name}: {scripted}")
    print(f"Verified {source.name} and {program} in {package.name}")


if __name__ == "__main__":
    check(Path(sys.argv[1]))
