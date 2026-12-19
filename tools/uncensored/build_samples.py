#!/usr/bin/env python3
"""Pack UNCENSORED's sound-sample words into assets/uncensored/samples.cup.

Some of the game's sound samples (bank 0x17 ADPCM: the cog's "fuck off", multiplayer taunts) have the
bleep inside the sample. For each, a patched copy of the sample (16-bit WAV at the sample's own
16 kHz, its bleep replaced by a generated word) is encoded back to N64 VADPCM with the sample's own
codebook. Only changed frames ship. Separate edits in the same sample may need separate
patches. The game lays them over the sample as it reads it from the ROM (src/enhancements/uncensored).

usage: build_samples.py <decomp>/scripts <audio extract dir> <us.z64> <out.cup> <sample>=<patched.wav> ...
The extract dir is the decomp's `scripts/audio_assets.py extract` output for the same ROM.
Format, big-endian ROM order kept as is: "CUS1", u32 count, then per patch u32 ROM offset, u32 length,
length bytes.
"""
import json
import struct
import sys
import wave
from pathlib import Path


def encode(pcm, coefficients, order, predictor_count, history):
    """VADPCM-encode whole 16-sample frames, choosing each frame's predictor and scale by error."""
    out = bytearray()
    for start in range(0, len(pcm), 16):
        target = pcm[start:start + 16]
        best = None
        for predictor in range(predictor_count):
            base = predictor * order * 8
            for exponent in range(13):
                scale = 1 << exponent
                h = list(history)
                residuals, decoded, err = [], [], 0
                for v in range(2):
                    vec = []
                    out_vec = []
                    for i in range(8):
                        acc = sum(coefficients[base + k * 8 + i] * h[k] for k in range(order))
                        for prior in range(i - 1, -1, -1):
                            for k in range(1, order):
                                acc += vec[(i - 1) - prior] * coefficients[base + k * 8 + prior]
                        want = target[v * 8 + i]
                        r = max(-8, min(7, round(((want << 11) - acc) / (scale << 11))))
                        sample = max(-32768, min(32767, (r * scale * 2048 + acc) >> 11))
                        vec.append(r * scale)
                        residuals.append(r)
                        out_vec.append(sample)
                        err += (sample - want) ** 2
                    h = out_vec[-order:]
                    decoded.extend(out_vec)
                if best is None or err < best[0]:
                    best = (err, exponent, predictor, residuals, h)
        _, exponent, predictor, residuals, history = best
        out.append((exponent << 4) | predictor)
        out.extend(((a & 15) << 4) | (b & 15) for a, b in zip(residuals[::2], residuals[1::2]))
    return bytes(out)


def changed_runs(offset, original, edited):
    """Yield contiguous runs of changed 9-byte VADPCM frames at absolute ROM offsets."""
    if len(original) != len(edited) or len(original) % 9:
        raise ValueError("Expected equally sized whole VADPCM frames")
    start = None
    for pos in range(0, len(original), 9):
        if original[pos:pos + 9] != edited[pos:pos + 9]:
            if start is None:
                start = pos
        elif start is not None:
            yield offset + start, bytes(edited[start:pos])
            start = None
    if start is not None:
        yield offset + start, bytes(edited[start:])


def main(scripts, extract, rom_path, out_path, pairs):
    sys.path.insert(0, scripts)
    from audio_assets import _graph_decode_context, decode_n64_vadpcm
    from rzip_extract import normalize_rom
    extract = Path(extract)
    graph = json.loads((extract / "sound-bank-graph.json").read_text())
    rom, _ = normalize_rom(Path(rom_path).read_bytes())
    patches = []
    for pair in pairs:
        index, wav = pair.split("=", 1)
        sample = graph["samples"][int(index)]
        stored = (extract / sample["file"]).read_bytes()
        offset = rom.find(stored)
        if offset < 0 or rom.find(stored, offset + 1) >= 0:
            sys.exit(f"sample {index}: not found once in the ROM")
        data = stored[:sample["runtime_payload_length"]]
        data = data[:len(data) - len(data) % 9]  # the frames the game decodes
        book, _ = _graph_decode_context(graph, sample)
        coefficients, order, count = book["coefficients"], book["order"], book["predictor_count"]
        original = decode_n64_vadpcm(data, coefficients, order, count)
        with wave.open(wav) as w:
            raw = w.readframes(w.getnframes())
        pcm = list(struct.unpack(f"<{len(raw) // 2}h", raw))[:len(original)]
        pcm += list(original[len(pcm):])
        changed = [i for i in range(len(original)) if pcm[i] != original[i]]
        if not changed:
            continue
        first = changed[0] // 16
        history = list(original[first * 16 - order:first * 16]) if first else [0] * order
        new = bytearray(data)
        # Encode from the first changed frame; return to the ROM's bytes once they decode back to
        # within a whisper of the original sound (the decoder's history settles in a few frames).
        last_changed = changed[-1] // 16
        for frame in range(first, len(data) // 9):
            new[frame * 9:frame * 9 + 9] = encode(pcm[frame * 16:frame * 16 + 16], coefficients, order, count, history)
            decoded = decode_n64_vadpcm(bytes(new[:(frame + 1) * 9]), coefficients, order, count)
            history = list(decoded[-order:])
            if frame > last_changed:
                rest = decode_n64_vadpcm(bytes(new[:(frame + 1) * 9]) + data[(frame + 1) * 9:], coefficients, order, count)
                drift = max(abs(a - b) for a, b in zip(rest[(frame + 1) * 16:], original[(frame + 1) * 16:])) if frame + 1 < len(data) // 9 else 0
                if drift <= 64:
                    break
        end = frame + 1
        check = decode_n64_vadpcm(bytes(new), coefficients, order, count)
        err = max(abs(a - b) for a, b in zip(check, pcm))
        runs = list(changed_runs(offset, data, new))
        patches.extend(runs)
        print(f"sample {index}: ROM 0x{offset:X}, frames {first}-{end - 1} of {len(data) // 9} "
              f"({sum(len(part) for _, part in runs)} bytes), largest encode error {err}")
    with open(out_path, "wb") as f:
        f.write(b"CUS1" + struct.pack(">I", len(patches)))
        for offset, data in patches:
            f.write(struct.pack(">II", offset, len(data)) + data)


if __name__ == "__main__":
    if len(sys.argv) < 6:
        sys.exit(__doc__)
    main(*sys.argv[1:5], sys.argv[5:])
