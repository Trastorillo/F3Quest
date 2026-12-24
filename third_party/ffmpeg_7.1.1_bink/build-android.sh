#!/bin/sh
# FFmpeg mínimo para F3Quest: solo lo que hace falta para los vídeos Bink del juego. Bibliotecas compartidas (LGPL).
set -e
export TMPDIR="$(cd "$(dirname "$0")" && pwd)/tmp"
mkdir -p "$TMPDIR"
TC="${ANDROID_SDK:-$LOCALAPPDATA/Android/Sdk}/ndk/29.0.14206865/toolchains/llvm/prebuilt/windows-x86_64"
cd "$(dirname "$0")"
OUT="$PWD/out-arm64"
cd ffmpeg-7.1.1
# FFmpeg guarda dentro de las bibliotecas la línea de configure entera. Las herramientas van por el PATH y el destino por
# DESTDIR: así no queda ninguna ruta (ni usuario) de quien compila
PATH="$(cygpath -u "$TC")/bin:$PATH"
export PATH
./configure --prefix=/ffmpeg \
  --target-os=android --arch=aarch64 --enable-cross-compile \
  --cc="clang --target=aarch64-linux-android29" --cxx="clang++ --target=aarch64-linux-android29" \
  --ld="clang --target=aarch64-linux-android29" \
  --ar=llvm-ar --nm=llvm-nm --ranlib=llvm-ranlib --strip=llvm-strip \
  --host-cc="clang --target=aarch64-linux-android29" --host-ld="clang --target=aarch64-linux-android29" \
  --enable-shared --disable-static --disable-programs --disable-doc --disable-avdevice --disable-avfilter \
  --disable-swscale --disable-swresample --disable-postproc --disable-network --disable-everything \
  --disable-debug --enable-small \
  --enable-decoder=bink,binkaudio_rdft,binkaudio_dct --enable-demuxer=bink --enable-protocol=file \
  --disable-asm --disable-iconv --disable-zlib --disable-bzlib --disable-lzma
MAKE="$(dirname "$(dirname "$(dirname "$(dirname "$TC")")")")/prebuilt/windows-x86_64/bin/make.exe"
"$MAKE" -j8
"$MAKE" install DESTDIR="$(cygpath -m "$OUT")"
mv "$OUT"/ffmpeg/* "$OUT"/ && rmdir "$OUT/ffmpeg"
