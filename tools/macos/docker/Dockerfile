FROM --platform=linux/amd64 ubuntu:22.04

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
        make bash ca-certificates xz-utils unzip file python3 \
        libtinfo5 libstdc++6 libgcc-s1 libusb-1.0-0 \
        libsm6 libice6 libx11-6 libxext6 libxkbcommon0 \
        libxkbcommon-x11-0 libfontconfig1 libfreetype6 libgl1 libegl1 \
        libdbus-1-3 libglib2.0-0 libxrender1 libxrandr2 libxfixes3 \
        libxcursor1 libxi6 libxcb-xfixes0 libxcb-icccm4 libxcb-image0 \
        libxcb-keysyms1 libxcb-randr0 libxcb-render-util0 libxcb-shape0 \
        libxcb-xinerama0 libxcb-xkb1 \
    && rm -rf /var/lib/apt/lists/*

ENV PATH=/opt/jieli/pi32v2/bin:/opt/jieli/common/bin:$PATH
WORKDIR /work
CMD ["bash"]
