# Bleep span (16 kHz samples) in each bleeped sound sample: the steady 1,421 Hz-at-22,050 tone,
# i.e. ~1,033 Hz at the real 16 kHz.
# Mounts: /w/samples/wav holds the extracted samples; writes /o/spans.json.
# usage: sample_bleeps.py <sample> ...
import json
import sys
import wave

import numpy as np

N = 256
HOP = 32
out = {}
for s in sys.argv[1:]:
    with wave.open(f"/w/samples/wav/{s}.wav") as w:
        x = np.frombuffer(w.readframes(w.getnframes()), np.int16).astype(float)
    fr = np.lib.stride_tricks.sliding_window_view(x, N)[::HOP] * np.hanning(N)
    P = np.abs(np.fft.rfft(fr, axis=1)) ** 2
    f = np.fft.rfftfreq(N, 1 / 16000)
    band = (f > 950) & (f < 1120)
    r = P[:, band].sum(1) / (P.sum(1) + 1e-9)
    rms = np.sqrt((fr ** 2).mean(1))
    idx = np.flatnonzero((r > 0.6) & (rms > 300))
    # the longest run of tone frames
    best = (0, 0)
    i = 0
    while i < len(idx):
        j = i
        while j + 1 < len(idx) and idx[j + 1] - idx[j] <= 2:
            j += 1
        if idx[j] - idx[i] > best[1] - best[0]:
            best = (idx[i], idx[j])
        i = j + 1
    a = best[0] * HOP + N // 4
    b = best[1] * HOP + 3 * N // 4
    out[s] = {"start": int(a), "end": int(b), "len": len(x)}
    print(s, "bleep", round(a / 16000, 3), round(b / 16000, 3), "of", round(len(x) / 16000, 3))
with open("/o/spans.json", "w") as f:
    json.dump(out, f, indent=1)
