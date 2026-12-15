# Rubber Band, to fit a take to the exact span it replaces.  docker build -f rubberband.Dockerfile -t conker-rubberband .
FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends rubberband-cli && rm -rf /var/lib/apt/lists/*
RUN useradd -m runner
USER runner
WORKDIR /work
