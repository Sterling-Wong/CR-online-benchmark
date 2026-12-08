FROM python:3.12.12-slim-bookworm@sha256:593bd06efe90efa80dc4eee3948be7c0fde4134606dd40d8dd8dbcade98e669c
COPY requirements-bot.lock /opt/requirements-bot.lock
RUN python3 -m pip install --no-cache-dir --require-hashes --only-binary=:all: -r /opt/requirements-bot.lock
COPY workspace/sdk /opt/sdk
ENV PYTHONPATH=/opt/sdk OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1 PYTHONDONTWRITEBYTECODE=1
WORKDIR /bot
USER 65534:65534
