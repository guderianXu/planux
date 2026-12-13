#!/usr/bin/env bash
# Private FFmpeg for the Planux WSLg wallpaper worker. Uses WSL's CUDA driver at run time.
set -euo pipefail
if [ "$#" -ne 2 ]; then
    echo "Usage: $0 CONFIGURED_BUILDROOT_OUTPUT WORK_DIRECTORY" >&2
    exit 2
fi
out=$(realpath "$1")
mkdir -p "$2"
dir=$(realpath "$2")
cd "$dir"
src="$out/build/ffmpeg-6.1.5"
test -f "$src/configure"
if [ ! -e headers.tar.gz ]; then
    curl -fSL --retry 2 https://codeload.github.com/FFmpeg/nv-codec-headers/tar.gz/refs/tags/n12.1.14.0 -o headers.tar.gz
fi
echo '2fefaa227d2a3b4170797796425a59d1dd2ed5fd231db9b4244468ba327acd0b  headers.tar.gz' | sha256sum -c -
tar xzf headers.tar.gz
make -C nv-codec-headers-n12.1.14.0 PREFIX="$dir/headers" install
export PATH="$out/host/bin:$out/host/sbin:/usr/local/bin:/usr/bin:/bin"
export PKG_CONFIG_LIBDIR="$dir/headers/lib/pkgconfig"
unset PKG_CONFIG_SYSROOT_DIR PKG_CONFIG_PATH
if [ ! -f src/configure ]; then
    mkdir -p src
    cp -a "$src"/. src/
    (cd src && make distclean)
fi
cd src
./configure --prefix=/usr --enable-cross-compile --arch=x86_64 --target-os=linux \
    --cross-prefix="$out/host/bin/x86_64-buildroot-linux-gnu-" --sysroot="$out/staging" \
    --pkg-config=/usr/bin/pkg-config --disable-autodetect --disable-everything --disable-doc \
    --disable-debug --disable-network --disable-ffplay --disable-ffprobe --disable-avdevice \
    --disable-shared --enable-static --enable-pthreads --enable-ffmpeg \
    --enable-protocol=file,pipe --enable-demuxer=mov --enable-muxer=rawvideo,null \
    --enable-decoder=hevc,h264 --enable-encoder=rawvideo,wrapped_avframe --enable-parser=hevc,h264 \
    --enable-filter=scale,fps,format,buffer,buffersink,null,transpose,hflip,vflip,trim,hwdownload \
    --enable-swscale --enable-zlib --enable-ffnvcodec --enable-nvdec \
    --enable-hwaccel=hevc_nvdec,h264_nvdec
grep -q '^#define CONFIG_HEVC_NVDEC_HWACCEL 1' config_components.h
grep -q '^#define CONFIG_H264_NVDEC_HWACCEL 1' config_components.h
make -j8 ffmpeg
x86_64-buildroot-linux-gnu-strip --strip-unneeded -o "$dir/plaos-wsl-ffmpeg" ffmpeg
