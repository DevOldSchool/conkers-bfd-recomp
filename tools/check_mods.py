#!/usr/bin/env python3
"""Check that no mod in mods/ hooks or replaces a function this port changes itself.

librecomp refuses to load such a mod ("Function is not hookable", docs/modding.md). The mods' code and
the port's hooks (config/us.toml) are written apart, so a new hook can break a mod that is not
touched. This reads the sources only: no ROM or MIPS compiler.

    python3 tools/check_mods.py
"""

from __future__ import annotations

import argparse
import re
import sys
import tomllib
from pathlib import Path

from gen_mod_locks import locked_functions

ROOT = Path(__file__).resolve().parent.parent

COMMENT_OR_STRING = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"', re.DOTALL)
HOOK = re.compile(r'\bRECOMP_HOOK(?:_RETURN)?\s*\(\s*"(\w+)"\s*\)')
# The name is the last word before the arguments, or an asm label after them (docs/modding.md).
# RECOMP_FORCE_PATCH is allowed to replace a locked function.
PATCH = re.compile(r'\bRECOMP_PATCH\b[^(){};]*?(\w+)\s*\([^{;]*')
ASM_LABEL = re.compile(r'__asm__\s*\(\s*"(\w+)"\s*\)')


def without_comments(source: str) -> str:
    """The source with its comments blanked, keeping strings and line numbers."""
    def blank(match: re.Match) -> str:
        text = match.group()
        return text if text.startswith('"') else re.sub(r"[^\n]", " ", text)
    return COMMENT_OR_STRING.sub(blank, source)


def targets(source: str) -> list[tuple[int, str]]:
    """The game functions a mod's source hooks or replaces, with the line of each."""
    source = without_comments(source)
    found = [(match.start(), match.group(1)) for match in HOOK.finditer(source)]
    for match in PATCH.finditer(source):
        label = ASM_LABEL.search(match.group())
        found.append((match.start(), label.group(1) if label else match.group(1)))
    return [(source.count("\n", 0, start) + 1, name) for start, name in sorted(found)]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--config", type=Path, default=ROOT / "config/us.toml")
    parser.add_argument("--syms", type=Path, default=ROOT / "config/us.syms.toml")
    parser.add_argument("--mods", type=Path, default=ROOT / "mods")
    args = parser.parse_args()

    syms = tomllib.loads(args.syms.read_text())
    locked = locked_functions(tomllib.loads(args.config.read_text()), syms)
    vram_by_name = {func["name"]: func["vram"]
                    for section in syms["section"] for func in section.get("functions", [])}

    checked = 0
    problems = []
    for path in sorted(args.mods.glob("*/src/**/*.c")):
        for line, name in targets(path.read_text()):
            checked += 1
            where = f"{path.relative_to(args.mods.parent)}:{line}"
            if name not in vram_by_name:
                problems.append(f"{where}: {name} is not a function in {args.syms.name}")
            elif vram_by_name[name] in locked:
                problems.append(f"{where}: the port changes {locked[vram_by_name[name]]}, so this mod would not load")

    for problem in problems:
        print(problem)
    if problems:
        print("Move the port's hook to another function (a caller, say) or change the mod: docs/modding.md, "
              '"What a mod cannot do".')
        return 1
    if checked == 0:  # the mods moved, or their markers changed
        print(f"no hooks or replacements found under {args.mods}")
        return 1
    print(f"ok: {checked} mod hooks and replacements, none on a function the port changes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
