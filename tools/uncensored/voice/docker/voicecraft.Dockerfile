# VoiceCraft (speech editing), CPU only. Recovered from the image's history; build with
#   docker build -f voicecraft.Dockerfile -t conker-voicecraft .
FROM python:3.10-slim
RUN apt-get update && apt-get install -y --no-install-recommends git ffmpeg espeak-ng build-essential pkg-config && rm -rf /var/lib/apt/lists/*
RUN pip install --no-cache-dir torch==2.1.2 torchaudio==2.1.2 --extra-index-url https://download.pytorch.org/whl/cpu
RUN git clone https://github.com/jasonppy/VoiceCraft /vc && cd /vc && git log -1 --format=%H > COMMIT
RUN pip install --no-cache-dir "numpy<2" phonemizer==3.2.1 huggingface_hub==0.23.4 soundfile einops omegaconf==2.3.0 hydra-core==1.3.2 julius flashy==0.0.2 num2words sentencepiece tqdm encodec==0.1.1 "transformers<4.45" && \
    pip install --no-cache-dir --no-deps git+https://github.com/facebookresearch/audiocraft.git@c5157b5bf14bf83449c17ea1eeb66c19fb4bc7f0
RUN useradd -m runner && mkdir -p /models && chown runner /models
USER runner
ENV HF_HOME=/models/hf
RUN python -c "from huggingface_hub import hf_hub_download as d; d('pyp1/VoiceCraft','giga830M.pth'); d('pyp1/VoiceCraft','encodec_4cb2048_giga.th')"
ENV HF_HUB_OFFLINE=1
WORKDIR /work
USER root
RUN pip install --no-cache-dir "av>=12,<14" torchmetrics==1.3.2 scipy==1.13.1
# audiocraft imports xformers, which has no arm64 CPU build; VoiceCraft never calls it.
RUN mkdir -p /stubs/xformers && printf "" > /stubs/xformers/__init__.py && \
    printf "def _no(*a, **k):\n    raise RuntimeError(\"xformers stub\")\nmemory_efficient_attention = unbind = _no\nclass LowerTriangularMask: pass\n" > /stubs/xformers/ops.py
ENV PYTHONPATH=/stubs
RUN git clone https://github.com/facebookresearch/audiocraft /tmp/ac && cd /tmp/ac && git checkout -q c5157b5bf14bf83449c17ea1eeb66c19fb4bc7f0 && \
    cp -r config /usr/local/lib/python3.10/site-packages/config && rm -rf /tmp/ac
USER runner
