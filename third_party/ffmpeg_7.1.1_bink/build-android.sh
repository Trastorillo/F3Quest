#!/bin/sh
# FFmpeg mínimo para F3Quest: solo lo que hace falta para los vídeos Bink del juego. Bibliotecas compartidas (LGPL).
set -e
export TMPDIR="$(cd "$(dirname "$0")" && pwd)/tmp"
mkdir -p "$TMPDIR"
TC="${ANDROID_SDK:-$LOCALAPPDATA/Android/Sdk}/ndk/29.0.14206865/toolchains/llvm/prebuilt/windows-x86_64"
cd "$(dirname "$0")"
OUT="$(cygpath -m "$PWD")/out-arm64"
cd ffmpeg-7.1.1
./configure --prefix="$OUT" \
  --target-os=android --arch=aarch64 --enable-cross-compile \
  --cc="$TC/bin/clang.exe --target=aarch64-linux-android29" --cxx="$TC/bin/clang++.exe --target=aarch64-linux-android29" \
  --ld="$TC/bin/clang.exe --target=aarch64-linux-android29" \
  --ar="$TC/bin/llvm-ar.exe" --nm="$TC/bin/llvm-nm.exe" --ranlib="$TC/bin/llvm-ranlib.exe" --strip="$TC/bin/llvm-strip.exe" \
  --sysroot="$TC/sysroot" --host-cc="$TC/bin/clang.exe --target=aarch64-linux-android29" --host-ld="$TC/bin/clang.exe --target=aarch64-linux-android29" \
  --enable-shared --disable-static --disable-programs --disable-doc --disable-avdevice --disable-avfilter \
  --disable-swscale --disable-swresample --disable-postproc --disable-network --disable-everything \
  --disable-debug --enable-small \
  --enable-decoder=bink,binkaudio_rdft,binkaudio_dct --enable-demuxer=bink --enable-protocol=file \
  --disable-asm --disable-iconv --disable-zlib --disable-bzlib --disable-lzma
MAKE="$(dirname "$(dirname "$(dirname "$(dirname "$TC")")")")/prebuilt/windows-x86_64/bin/make.exe"
"$MAKE" -j8
"$MAKE" install
