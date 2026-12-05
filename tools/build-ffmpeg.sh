#!/usr/bin/env bash
# Build the independent FFmpeg CLI from the same source archives shipped with it.
set -euo pipefail

if [[ $# != 2 ]]; then
    echo "Usage: $0 SOURCE_ARCHIVE_DIR OUTPUT_DIR" >&2
    exit 2
fi
sources=$(cd "$1" && pwd)
mkdir -p "$2"
output=$(cd "$2" && pwd)
build=$(mktemp -d)
trap 'rm -rf -- "$build"' EXIT
prefix="$build/prefix"

export PKG_CONFIG_PATH="$prefix/lib/pkgconfig"
export PKG_CONFIG_LIBDIR="$prefix/lib/pkgconfig"
export MACOSX_DEPLOYMENT_TARGET="${MACOSX_DEPLOYMENT_TARGET:-11.0}"
workers=${FFMPEG_BUILD_JOBS:-$(getconf _NPROCESSORS_ONLN)}
platform_flags=()
suffix=""
nv_headers=false
case "$(uname -s)" in
    Darwin) platform_flags+=(--enable-videotoolbox) ;;
    Linux)
        platform_flags+=(--enable-ffnvcodec --enable-nvenc)
        nv_headers=true
        ;;
    MINGW*|MSYS*|UCRT*)
        # The Windows runner uses the MSYS2 UCRT64 compiler toolchain.
        platform_flags+=(--target-os=mingw32 --enable-ffnvcodec --enable-nvenc --extra-ldflags=-static)
        nv_headers=true
        suffix=".exe"
        ;;
    *) echo "Unsupported build host: $(uname -s)" >&2; exit 2 ;;
esac

for component in x264 ffmpeg nv-codec-headers; do
    mkdir "$build/$component"
done
tar -xf "$sources/x264-c24e06c.tar.gz" --strip-components=1 -C "$build/x264"
(
    cd "$build/x264"
    ./configure --prefix="$prefix" --enable-static --disable-cli --enable-pic
    make -j "$workers"
    make install
)
if $nv_headers; then
    tar -xf "$sources/nv-codec-headers-n13.0.19.0.tar.gz" --strip-components=1 -C "$build/nv-codec-headers"
    make -C "$build/nv-codec-headers" PREFIX="$prefix" install
fi

tar -xf "$sources/ffmpeg-8.1.2.tar.xz" --strip-components=1 -C "$build/ffmpeg"
(
    cd "$build/ffmpeg"
    ./configure --prefix="$prefix" --enable-gpl --enable-libx264 \
        --disable-autodetect --enable-static --disable-shared --disable-doc \
        --disable-ffplay --disable-ffprobe --pkg-config-flags=--static \
        "${platform_flags[@]}"
    make -j "$workers" "ffmpeg$suffix"
    cp "ffmpeg$suffix" "$output/ffmpeg$suffix"
    cp COPYING.GPLv2 "$output/FFmpeg-COPYING.GPLv2"
)
cp "$build/x264/COPYING" "$output/x264-COPYING"
if $nv_headers; then
    sed -n '1,/^[[:space:]]*\*\//p' "$build/nv-codec-headers/include/ffnvcodec/nvEncodeAPI.h" > "$output/nv-codec-headers-LICENSE"
fi
"$output/ffmpeg$suffix" -hide_banner -encoders > "$output/encoders.txt"
grep -q ' libx264 ' "$output/encoders.txt"
if $nv_headers; then
    grep -q ' h264_nvenc ' "$output/encoders.txt"
else
    grep -q ' h264_videotoolbox ' "$output/encoders.txt"
fi
