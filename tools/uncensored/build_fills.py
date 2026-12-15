#!/usr/bin/env python3
"""Pack the generated uncensored words into assets/uncensored/fills.cuf.

Each fill is the AI-generated audio (VoiceCraft) that replaces one bleep in a US dialogue stream (bank
0x16), already stretched to exactly the span it replaces, so the stream keeps its length and its
lip-sync records. Only these spans are shipped: the game's own decode supplies the rest of each line
(src/enhancements/uncensored).

Input: the plan.json and fit_<stream>_<n>.wav files of the fill pipeline (mono 16-bit 22050 Hz).
Format, little-endian: "CUF1", u32 count, u32 rate, then per fill u16 stream, u16 0, u32 start sample,
u32 length, length x s16.
"""
import json
import struct
import sys
import wave

def main(plan_path, wav_dir, out_path):
    plan = sorted(json.load(open(plan_path)), key=lambda p: (int(p["s"]), p["a"]))
    out = [b"CUF1", struct.pack("<II", len(plan), 22050)]
    for p in plan:
        with wave.open(f"{wav_dir}/fit_{p['s']}_{p['k']}.wav") as w:
            assert (w.getnchannels(), w.getsampwidth(), w.getframerate()) == (1, 2, 22050)
            data = w.readframes(w.getnframes())
        length = p["b"] - p["a"]
        data = (data + b"\0" * (2 * length))[:2 * length]  # exactly the replaced span
        out += [struct.pack("<HHII", int(p["s"]), 0, p["a"], length), data]
    open(out_path, "wb").write(b"".join(out))
    print(f"{len(plan)} fills, {sum(p['b'] - p['a'] for p in plan) / 22050:.1f} s of audio -> {out_path}")

if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit("usage: build_fills.py plan.json wav_dir fills.cuf")
    main(*sys.argv[1:])
