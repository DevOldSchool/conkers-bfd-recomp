#!/usr/bin/env python3
"""Find the word behind each censor run in the US subtitles, from a ROM with uncensored subtitles.

The US game draws a censored word as a run of control codes: usually 0xA6 (pulse), then colour
codes (0xA2-0xA4) and grawlix icons (0xB2-0xB5), usually ended by 0xA1. This lines the US texts up with the
same texts in an uncensored ROM, word by word, and prints the table for
src/enhancements/uncensored/subtitle_words.inc (scene, script, text index, the run's words).
Only the words are kept: the game's own US text supplies the rest of each subtitle.

Needs the decomp's scripts/ on the path (rzip_extract) for the ROM's asset table.
usage: subtitle_words.py <decomp>/scripts us.z64 uncensored.z64
"""
import difflib
import re
import struct
import sys
import zlib

def container(d):
    n = struct.unpack_from(">I", d)[0] // 8
    return [d[a:a + (f & 0x0FFFFFFF)] for a, f in (struct.unpack_from(">II", d, i * 8) for i in range(n))]

def texts(rom):
    from rzip_extract import load_layout, normalize_rom, parse_asset_banks
    norm, _ = normalize_rom(open(rom, "rb").read())
    bank = [b for b in parse_asset_banks(norm, load_layout("us")["asset_table"]) if b.index == 6][0]
    out = {}
    for si, scene in enumerate(container(norm[bank.start:bank.end])):
        for ji, sc in enumerate(container(scene) if scene else []):
            if not sc:
                continue
            parts = container(zlib.decompress(sc[4:], -15))
            n, a, b, c = struct.unpack(">4H", parts[0][:8])
            for ti, t in enumerate(parts[1 + 2 * n + a + b:]):
                out[(si, ji, ti)] = t.split(b"\0")[0]
    return out

# A censored word, as conker::uncensored finds it: an optional 0xA6 (pulse), colour codes (0xA2-0xA4)
# and at least two grawlix icons (0xB2-0xB5), spaces between, an optional 0xA1 (normal again).
_RUN = re.compile(rb"\xa6?[\xa2-\xa4 ]*[\xb2-\xb5](?:[\xa2-\xa4\xb2-\xb5 ]*[\xb2-\xb5])?\xa1?")

class _Runs:
    @staticmethod
    def finditer(text):
        return [m for m in _RUN.finditer(text) if len(re.findall(rb"[\xb2-\xb5]", m.group())) >= 2]

    def findall(self, text):
        return [m.group() for m in self.finditer(text)]

    def sub(self, repl, text):
        out, at = [], 0
        for m in self.finditer(text):
            out += [text[at:m.start()], repl if isinstance(repl, bytes) else repl(m)]
            at = m.end()
        return b"".join(out + [text[at:]])

RUN = _Runs()

def main(scripts, us_rom, hack_rom):
    sys.path.insert(0, scripts)
    us, hack = texts(us_rom), texts(hack_rom)
    for key, u in sorted(us.items()):
        runs = RUN.findall(u)
        if not runs:
            continue
        marked = RUN.sub(b" \x01 ", u).lower()
        tu = re.findall(rb"[a-z0-9']+|\x01", marked)
        th = re.findall(rb"[a-z0-9']+", hack.get(key, b"").lower())
        words = []
        for op, i1, i2, j1, j2 in difflib.SequenceMatcher(None, tu, th, autojunk=False).get_opcodes():
            seg = tu[i1:i2]
            n = seg.count(b"\x01")
            if op == "equal" or not n:
                continue
            hw = [w for w in th[j1:j2] if w not in seg]
            words += [b" ".join(hw).decode()] if n == 1 else [w.decode() for w in hw[:n]] + [""] * (n - len(hw))
        flag = "" if len(words) == len(runs) and all(words) else "  // CHECK"
        print("    {%d, %d, %d, {%s}},%s" % (*key, ", ".join(f'"{w}"' for w in words), flag))

if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*sys.argv[1:])
