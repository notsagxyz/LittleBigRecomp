#!/bin/sh
# FFmpeg (solo decodificadores ATRAC3/ATRAC3+, LGPL 2.1) para Android arm64 con el clang del NDK.
# Uso: tools/build_ffmpeg_android.sh   (antes, tools/build_ffmpeg.sh ya bajó la fuente)
# Resultado: build/ffmpeg-android/install/{include,lib}
set -e
VER=9.1
API=26
cd "$(dirname "$0")/.."
SDK="${ANDROID_SDK_ROOT:-$LOCALAPPDATA/Android/Sdk}"
NDK="$(ls -d "$SDK"/ndk/* | sort | tail -1)"
TC="$(cd "$NDK/toolchains/llvm/prebuilt/windows-x86_64" && (pwd -W 2>/dev/null || pwd))"
export TMPDIR="$(pwd)/build/fftmp-android"
mkdir -p "$TMPDIR" build/ffmpeg-android
SRC=third_party/ffmpeg_dl/ffmpeg-$VER
[ -d "$SRC" ] || { echo "falta $SRC: correr tools/build_ffmpeg.sh"; exit 1; }
cd build/ffmpeg-android
FLAGS="--target=aarch64-linux-android$API --sysroot=$TC/sysroot -fPIC"
../../$SRC/configure --prefix=install --target-os=android --arch=aarch64 --enable-cross-compile \
  --cc="$TC/bin/clang.exe" --cxx="$TC/bin/clang++.exe" --ar="$TC/bin/llvm-ar.exe" --ranlib="$TC/bin/llvm-ranlib.exe" \
  --nm="$TC/bin/llvm-nm.exe" --strip="$TC/bin/llvm-strip.exe" \
  --extra-cflags="$FLAGS" --extra-ldflags="$FLAGS" \
  --disable-everything --enable-decoder=atrac3p,atrac3,atrac3pal \
  --disable-programs --disable-doc --disable-avdevice --disable-avformat --disable-swscale \
  --disable-swresample --disable-avfilter --disable-network --disable-autodetect \
  --disable-debug --enable-static --disable-shared --enable-pic --enable-pthreads
sed -i 's#^\(.*\)/\([a-z]\)/Users/#\1\U\2:/Users/#' Makefile ffbuild/config.mak
mingw32-make -j8 SHELL=sh
mkdir -p install/lib install/include/libavcodec install/include/libavutil
cp libavcodec/libavcodec.a libavutil/libavutil.a install/lib/
cp ../../$SRC/libavcodec/*.h install/include/libavcodec/
cp ../../$SRC/libavutil/*.h install/include/libavutil/
cp libavutil/avconfig.h libavutil/ffversion.h install/include/libavutil/
echo "FFmpeg $VER (Android arm64) listo en build/ffmpeg-android/install"
