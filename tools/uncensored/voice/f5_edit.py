# F5-TTS speech editing: refill the bleep (exact same length) in each clip (speaker context + bleeped
# sample), then splice the new span into the 16 kHz sample with 3 ms joins. Runs in conker-f5
# (docker/f5.Dockerfile) with HF_HUB_OFFLINE=1. Resumable: a take already written is skipped.
# Mounts: /w holds the clips, samples/w16/<sample>.wav and the jobs file (JOBS); takes go to
# /w/f5/out. Each job: {"sample", "clip", "bleep": [start, end] in seconds of the clip,
# "sample_base": where the sample starts in the clip (16 kHz samples), "text", optional "tag"}.
import json
import os
import wave
from importlib.resources import files

import numpy as np
import torch
import torchaudio
from cached_path import cached_path
from f5_tts.infer.utils_infer import load_checkpoint, load_vocoder
from f5_tts.model import CFM
from f5_tts.model.utils import get_tokenizer
from hydra.utils import get_class
from omegaconf import OmegaConf

torch.set_num_threads(int(os.environ.get("THREADS", "10")))
cfg = OmegaConf.load(str(files("f5_tts").joinpath("configs/F5TTS_v1_Base.yaml")))
m = cfg.model.mel_spec
SR, HOP = m.target_sample_rate, m.hop_length
vocoder = load_vocoder(vocoder_name="vocos", is_local=False)
# The custom vocabulary: the default one names a dataset folder the image does not have.
vmap, vsize = get_tokenizer(str(cached_path("hf://SWivid/F5-TTS/F5TTS_v1_Base/vocab.txt")), "custom")
backbone = get_class(f"f5_tts.model.{cfg.model.backbone}")
model = CFM(transformer=backbone(**cfg.model.arch, text_num_embeds=vsize, mel_dim=m.n_mel_channels),
            mel_spec_kwargs={"n_fft": m.n_fft, "hop_length": HOP, "win_length": m.win_length,
                             "n_mel_channels": m.n_mel_channels, "target_sample_rate": SR,
                             "mel_spec_type": "vocos"},
            odeint_kwargs={"method": "euler"}, vocab_char_map=vmap)
model = load_checkpoint(model, str(cached_path("hf://SWivid/F5-TTS/F5TTS_v1_Base/model_1250000.safetensors")),
                        "cpu", use_ema=True)


def load16(p):
    with wave.open(p) as w:
        return np.frombuffer(w.readframes(w.getnframes()), np.int16).astype(np.float32) / 32768


def save16(p, x):
    # x * 32768, not 32767: the untouched samples must come back bit for bit, or every VADPCM frame
    # differs from the ROM's and the patch grows to the whole sample.
    with wave.open(p, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(16000)
        w.writeframes(np.clip(np.round(x * 32768), -32768, 32767).astype(np.int16).tobytes())


SEEDS = [int(s) for s in os.environ.get("SEEDS", "1,2,3,4").split(",")]
CFGS = [float(c) for c in os.environ.get("CFGS", "2").split(",")]
FADE = 48  # 3 ms at 16 kHz
with open(os.environ.get("JOBS", "/w/f5/jobs.json")) as f:
    jobs = json.load(f)
for j in jobs:
    clip = torch.from_numpy(load16(f"/w/{j['clip']}"))[None]
    a16, b16 = round((j["bleep"][0] - 0.03) * 16000), round((j["bleep"][1] + 0.03) * 16000)
    audio = torchaudio.functional.resample(clip, 16000, SR)
    rms = audio.square().mean().sqrt()
    if rms < 0.1:
        audio = audio * 0.1 / rms
    s, e = round(a16 / 16000 * SR / HOP), round(b16 / 16000 * SR / HOP)  # mel frames
    audio = torch.cat([audio[:, :s * HOP], torch.zeros(1, (e - s) * HOP), audio[:, e * HOP:]], -1)
    n = audio.shape[-1] // HOP
    mask = torch.ones(1, n + 1, dtype=torch.bool)
    mask[:, s:e] = False
    orig = load16(f"/w/samples/w16/{j['sample']}.wav")
    A, B = a16 - j["sample_base"], min(b16 - j["sample_base"], len(orig))
    for c in CFGS:
        for seed in SEEDS:
            out = f"/w/f5/out/f5_{j['sample']}_{j.get('tag', '')}c{c:g}_s{seed}.wav"
            if os.path.exists(out):
                continue
            with torch.inference_mode():
                gen, _ = model.sample(cond=audio, text=[j["text"]], duration=n, steps=32, cfg_strength=c,
                                      sway_sampling_coef=-1.0, seed=seed, edit_mask=mask)
                wav = vocoder.decode(gen.float().permute(0, 2, 1)).cpu()
            if rms < 0.1:
                wav = wav * rms / 0.1
            y = torchaudio.functional.resample(wav, SR, 16000)[0].numpy()
            g = y[a16:a16 + (B - A)].copy()
            g = np.concatenate([g, np.zeros(B - A - len(g), np.float32)])
            r = np.linspace(0, 1, FADE, dtype=np.float32)
            g[:FADE] = g[:FADE] * r + orig[A:A + FADE] * (1 - r)
            g[-FADE:] = g[-FADE:] * r[::-1] + orig[B - FADE:B] * (1 - r[::-1])
            x = orig.copy()
            x[A:B] = g
            save16(out, x)
            print(j["sample"], c, seed, "ok", flush=True)
