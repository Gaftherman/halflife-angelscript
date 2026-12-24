FROM ubuntu:24.04@sha256:2cdbdced2e493da98397988c0b9d4da21e8d4e4294a9bda51ee17d2df95e246a

RUN dpkg --add-architecture i386 && \
    DEBIAN_FRONTEND=noninteractive apt-get update && \
    DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      ca-certificates \
      cmake \
      ninja-build \
      gcc-13 \
      g++-13 \
      gcc-13-multilib \
      g++-13-multilib \
      libc6-dev-i386 \
      linux-libc-dev:i386 \
      libasan8 \
      libubsan1 \
      binutils \
      file \
      git \
      clang-18 \
      libclang-18-dev \
      python3 \
      python3-clang-18 && \
    rm -rf /var/lib/apt/lists/*

ENV CC=gcc-13 \
    CXX=g++-13 \
    LANG=C.UTF-8 \
    LC_ALL=C.UTF-8
