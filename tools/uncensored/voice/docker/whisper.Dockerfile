# whisper.cpp small.en, to check what a take says.  docker build -f whisper.Dockerfile -t conker-whisper .
FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends build-essential cmake git curl ca-certificates && rm -rf /var/lib/apt/lists/*
RUN git clone --depth 1 --branch v1.7.6 https://github.com/ggml-org/whisper.cpp /whisper
WORKDIR /whisper
RUN cmake -B build -DCMAKE_BUILD_TYPE=Release -DWHISPER_BUILD_TESTS=OFF -DGGML_NATIVE=OFF -DGGML_CPU_ARM_ARCH=armv8.2-a+dotprod && cmake --build build -j --target whisper-cli
RUN sh ./models/download-ggml-model.sh small.en
RUN useradd -m runner
USER runner
ENTRYPOINT ["/whisper/build/bin/whisper-cli", "-m", "/whisper/models/ggml-small.en.bin"]
