#!/usr/bin/env bash
# Optional local macOS 13 libraries for newer Homebrew hosts (Apple Silicon).
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p .build
prefix="$PWD/.build/compat13"
tmp=$(mktemp -d "$PWD/.build/md-libs.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
fetch_source() {
    local name=$1 url=$2 digest=$3
    curl --fail --silent --show-error --location --retry 2 "$url" -o "$name.tar"
    echo "$digest  $name.tar" | shasum -a 256 -c -
    mkdir "$name"
    tar -xf "$name.tar" --strip-components=1 -C "$name"
}
fetch_source libusb https://github.com/libusb/libusb/releases/download/v1.0.30/libusb-1.0.30.tar.bz2 \
    fea36f34f9156400209595e300840767ab1a385ede1dc7ee893015aea9c6dbaf
fetch_source jpeg https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.2.0/libjpeg-turbo-3.2.0.tar.gz \
    6f30092cef9fb839779646608f4ee14ae3cbac989c47fa05e841b0841f09878e
export MACOSX_DEPLOYMENT_TARGET=13.0
# New Xcode SDKs can weak-link pipe2 even when the deployment OS lacks it.
# Use libusb's pipe + fcntl fallback throughout the supported OS range.
(cd libusb && ac_cv_func_pipe2=no ./configure --disable-shared --enable-static && make -j"${JOBS:-6}")
cmake -S jpeg -B jpeg-build -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 -DENABLE_SHARED=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build jpeg-build --target turbojpeg-static -j"${JOBS:-6}"
mkdir -p "$prefix/lib" "$prefix/include/libusb-1.0"
cp libusb/libusb/libusb.h "$prefix/include/libusb-1.0/"
cp jpeg/src/turbojpeg.h "$prefix/include/"
cp libusb/libusb/.libs/libusb-1.0.a jpeg-build/libturbojpeg.a "$prefix/lib/"
cp libusb/COPYING "$prefix/COPYING.libusb"
cp jpeg/LICENSE.md "$prefix/LICENSE.jpeg.md"
