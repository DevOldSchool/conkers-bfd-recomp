FROM python:3.11-slim
RUN apt-get update && apt-get install -y --no-install-recommends ffmpeg git && rm -rf /var/lib/apt/lists/*
RUN pip install --no-cache-dir --extra-index-url https://download.pytorch.org/whl/cpu torch==2.4.1 torchaudio==2.4.1 && pip install --no-cache-dir f5-tts==1.1.7 2>&1 | tail -2
ENV HF_HOME=/models/hf
RUN mkdir -p /models/hf && python -c "from huggingface_hub import hf_hub_download as d; print(d('SWivid/F5-TTS', 'F5TTS_v1_Base/model_1250000.safetensors')); print(d('SWivid/F5-TTS', 'F5TTS_v1_Base/vocab.txt'))" && python -c "from vocos import Vocos; Vocos.from_pretrained('charactr/vocos-mel-24khz'); print('vocos ok')" && chmod -R a+rX /models
RUN pip install --no-cache-dir "pyarrow<17" "datasets==2.21.0" 2>&1 | tail -1
RUN useradd -m runner
USER runner
