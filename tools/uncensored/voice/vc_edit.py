# VoiceCraft speech editing for the edits in /work/edits.json (seeds from SEEDS). Resumable: a take
# already written is skipped. Runs in conker-voicecraft (docker/voicecraft.Dockerfile).
# Mounts: /work holds edits.json and us_<stream>.wav; /out gets clips/ and gen/.
import json
import os
import random
import sys
import time
import wave
from argparse import Namespace

import numpy as np
import torch
from huggingface_hub import hf_hub_download
from scipy.signal import resample_poly

# VoiceCraft is a checkout, not a package: its modules load from /vc.
sys.path.insert(0, "/vc")
os.chdir("/vc")
from data.tokenizer import AudioTokenizer, TextTokenizer  # noqa: E402
from inference_speech_editing_scale import inference_one_sample  # noqa: E402
from models import voicecraft  # noqa: E402

torch.set_num_threads(int(os.environ.get("THREADS", "4")))


def load(p):
    with wave.open(p) as w:
        x = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(np.float32) / 32768
        return x, w.getframerate()


def save(p, x, sr):
    with wave.open(p, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(sr)
        w.writeframes((np.clip(x, -1, 1) * 32767).astype(np.int16).tobytes())


ckpt = torch.load(hf_hub_download("pyp1/VoiceCraft", "giga830M.pth"), map_location="cpu")
model = voicecraft.VoiceCraft(ckpt["config"])
model.load_state_dict(ckpt["model"])
model.eval()
config = vars(model.args)
phn2num = ckpt["phn2num"]
del ckpt
audio_tokenizer = AudioTokenizer(signature=hf_hub_download("pyp1/VoiceCraft", "encodec_4cb2048_giga.th"),
                                 device=torch.device("cpu"))
text_tokenizer = TextTokenizer(backend="espeak")
margin, codec_sr = 0.08, 50
SEEDS = [int(v) for v in os.environ.get("SEEDS", "1,2,3").split(",")]
with open("/work/edits.json") as f:
    edits = json.load(f)["edits"]
for e in edits:
    x, sr = load(f"/work/us_{e['stream']}.wav")
    c0, c1 = e["clip"]
    clip16 = resample_poly(x[int(c0 * sr):int(c1 * sr)], 320, 441).astype(np.float32)
    clip_fn = f"/out/clips/{e['id']}.wav"
    save(clip_fn, clip16, 16000)
    a, b = e["bleep"][0] - c0, e["bleep"][1] - c0
    pre, post = e.get("margin", [margin, margin])
    mask = torch.LongTensor([[max(1, round((a - pre) * codec_sr)), round((b + post) * codec_sr)]])
    for seed in SEEDS:
        out_fn = f"/out/gen/{e['id']}_seed{seed}.wav"
        if os.path.exists(out_fn):
            continue
        os.environ["PYTHONHASHSEED"] = str(seed)
        random.seed(seed)
        np.random.seed(seed)
        torch.manual_seed(seed)
        cfg = {"top_k": 40, "top_p": 1, "temperature": 1, "stop_repetition": 3, "kvcache": 1,
               "codec_audio_sr": 16000, "codec_sr": codec_sr, "silence_tokens": [1388, 1898, 131]}
        t = time.time()
        try:
            _, new = inference_one_sample(model, Namespace(**config), phn2num, text_tokenizer, audio_tokenizer,
                                          clip_fn, e["text"], mask, "cpu", cfg)
            save(out_fn, new[0].cpu().numpy().reshape(-1), 16000)
            print(f"{e['id']} seed{seed} ok {time.time() - t:.0f}s", flush=True)
        except Exception as err:  # one failed take must not stop the rest
            print(f"{e['id']} seed{seed} FAILED {err}", flush=True)
