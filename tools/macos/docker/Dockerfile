# Build with --platform linux/amd64 on both Apple Silicon and Intel.
FROM ubuntu:22.04

RUN apt-get -o Acquire::Retries=3 update && \
    DEBIAN_FRONTEND=noninteractive apt-get -o Acquire::Retries=3 install -y --no-install-recommends \
        make python3 ca-certificates curl xz-utils libtinfo5 libstdc++6 libusb-1.0-0 \
        libsm6 libice6 libx11-6 libxext6 libxkbcommon0 libxkbcommon-x11-0 \
        libfontconfig1 libfreetype6 libgl1 libegl1 libdbus-1-3 libglib2.0-0 \
        libxrender1 libxrandr2 libxfixes3 libxcursor1 libxi6 libxcb-xfixes0 \
        libxcb-icccm4 libxcb-image0 libxcb-keysyms1 libxcb-randr0 libxcb-render-util0 \
        libxcb-shape0 libxcb-xinerama0 && rm -rf /var/lib/apt/lists/*

# Versioned destinations of the two official redirects in sdk/init_env.sh.
RUN set -eu; cd /tmp; \
    curl --retry 3 -fsSL --proto '=https' -o compiler.tar.xz \
        https://jl-update.oss-cn-shenzhen.aliyuncs.com/jieli-linux-toolchains-20260730.1.tar.xz; \
    echo 'a1545cddbc451a06bac43eb5cd96d831470c42a97c5c0b1f98879a20fc7647bd  compiler.tar.xz' | sha256sum -c -; \
    mkdir -p /opt/jieli; \
    tar -xJf compiler.tar.xz --strip-components=1 -C /opt/jieli; \
    rm compiler.tar.xz; /opt/jieli/common/bin/clang --version

RUN set -eu; cd /tmp; \
    curl --retry 3 -fsSL --proto '=https' -o postbuild.tar.xz \
        https://jl-update.oss-cn-shenzhen.aliyuncs.com/jieli-linux-post-build-tools-20261215.1.tar.xz; \
    echo 'eef685b78c3513b5241144bd42345002d6d5014a894c8c639584192896c66b5b  postbuild.tar.xz' | sha256sum -c -; \
    tar -xJf postbuild.tar.xz --strip-components=1 -C /opt/jieli jieli-linux-post-build-tools-20261215.1/isd_download; \
    rm postbuild.tar.xz; test -x /opt/jieli/isd_download

ENV PATH=/opt/jieli/pi32v2/bin:/opt/jieli/common/bin:$PATH
WORKDIR /work
