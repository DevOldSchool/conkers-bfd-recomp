# Put each fitted take over exactly the span it replaces; write a 4 s clip and the whole stream.
# Mounts: /w holds us_<stream>.wav; /o holds plan.json and fit_*.wav (vc_fit.py, rb.sh) and gets the
# results.
import json
import wave

import numpy as np

F = 88  # 4 ms crossfade into the untouched audio at each edge


def load(p):
    with wave.open(p) as w:
        return np.frombuffer(w.readframes(w.getnframes()), np.int16).astype(np.float32), w.getframerate()


def save(p, x, sr):
    with wave.open(p, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(sr)
        w.writeframes(np.clip(x, -32768, 32767).astype(np.int16).tobytes())


with open("/o/plan.json") as f:
    plan = json.load(f)
for p in plan:
    us, sr = load(f"/w/us_{p['stream']}.wav")
    g, _ = load(f"/o/fit_{p['id']}_{p['seed']}.wav")
    a, b = p["i0"], p["i1"]
    g = np.concatenate([g, np.zeros(max(0, b - a - len(g)), np.float32)])[:b - a]
    r = np.linspace(0, 1, F, dtype=np.float32)
    g[:F] = g[:F] * r + us[a:a + F] * (1 - r)
    g[-F:] = g[-F:] * r[::-1] + us[b - F:b] * (1 - r[::-1])
    out = us.copy()
    out[a:b] = g
    save(f"/o/track_{p['id']}_{p['seed']}.wav", out, sr)
    c0 = int(7.95 * sr)
    save(f"/o/cand_{p['id']}_{p['seed']}.wav", out[c0:], sr)
print("spliced")
