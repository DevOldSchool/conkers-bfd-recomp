# Cut each take's regenerated span at 22.05 kHz; plan an exact fit to the replaced span (Rubber Band).
# Mounts: /w holds edits.json, us_<stream>.wav, clips/ and gen/ (vc_edit.py); /o gets span_*.wav,
# plan.json and rb.sh (run rb.sh in /o with conker-rubberband to make the fit_*.wav files).
import json
import os
import wave

import numpy as np
from scipy.signal import resample_poly


def load(p):
    with wave.open(p) as w:
        return np.frombuffer(w.readframes(w.getnframes()), np.int16).astype(np.float32) / 32768, w.getframerate()


def save(p, x, sr):
    with wave.open(p, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(sr)
        w.writeframes((np.clip(x, -1, 1) * 32767).astype(np.int16).tobytes())


def f0(x, sr):
    """Median pitch of the voiced 30 ms windows, or None."""
    n = int(0.03 * sr)
    out = []
    for i in range(0, len(x) - n, n // 2):
        s = x[i:i + n] - x[i:i + n].mean()
        if np.sqrt((s ** 2).mean()) < 0.02:
            continue
        ac = np.correlate(s, s, "full")[n - 1:]
        lo, hi = int(sr / 600), int(sr / 70)
        k = lo + int(np.argmax(ac[lo:hi]))
        if ac[k] > 0.3 * ac[0]:
            out.append(sr / k)
    return float(np.median(out)) if len(out) >= 3 else None


with open("/w/edits.json") as f:
    edits = json.load(f)["edits"]
plan = []
for e in edits:
    clip16, _ = load(f"/w/clips/{e['id']}.wav")
    c0 = e["clip"][0]
    pre, post = e.get("margin", [0.08, 0.08])
    a, b = e["bleep"][0] - c0 - pre, e["bleep"][1] - c0 + post
    m0, m1 = max(1, round(a * 50)) * 320, round(b * 50) * 320
    us, sr = load(f"/w/us_{e['stream']}.wav")
    base = int(c0 * sr)
    i0, i1 = base + int(m0 / 16000 * sr), base + int(m1 / 16000 * sr)
    ctx = f0(np.concatenate([us[base:i0], us[i1:base + int((e["clip"][1] - c0) * sr)]]), sr)
    for name in sorted(os.listdir("/w/gen")):
        if not name.startswith(e["id"]):
            continue
        seed = int(name.split("seed")[1][:-4])
        new, _ = load(f"/w/gen/{name}")
        span = len(new) - (len(clip16) - (m1 - m0))
        if span <= 320:
            continue
        g = resample_poly(new[m0:m0 + span], 441, 320).astype(np.float32)
        save(f"/o/span_{e['id']}_{seed}.wav", g, sr)
        gf = f0(g, sr)
        semis = 0.0 if not (ctx and gf) else float(np.clip(12 * np.log2(ctx / gf), -2.5, 2.5))
        if abs(semis) < 0.5:
            semis = 0.0
        plan.append({"id": e["id"], "stream": e["stream"], "seed": seed, "i0": i0, "i1": i1,
                     "gen_len": round(span / 16000, 3), "mask_len": round((i1 - i0) / sr, 4),
                     "semitones": round(semis, 2)})
with open("/o/plan.json", "w") as f:
    json.dump(plan, f, indent=1)
with open("/o/rb.sh", "w") as f:
    f.write("".join(f"rubberband -q -3 -F -p {p['semitones']} -D {p['mask_len']} "
                    f"span_{p['id']}_{p['seed']}.wav fit_{p['id']}_{p['seed']}.wav\n" for p in plan))
for p in plan:
    print(p["seed"], "gen", p["gen_len"], "mask", p["mask_len"], "ratio",
          round(p["gen_len"] / p["mask_len"], 2), "semis", p["semitones"])
