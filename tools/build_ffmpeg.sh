#!/bin/sh
# Descarga FFmpeg (fuente oficial) y compila SOLO los decodificadores ATRAC3/ATRAC3+ como
# bibliotecas estáticas (libavcodec + libavutil, LGPL 2.1). Uso: tools/build_ffmpeg.sh
# Resultado: build/ffmpeg-pc/install/{include,lib}. El runtime lo encuentra con FFMPEG_ROOT.
set -e
VER=9.1
cd "$(dirname "$0")/.."
ROOT="$(pwd -W 2>/dev/null || pwd)"
export PATH="$LOCALAPPDATA/Microsoft/WinGet/Links:$PATH"
# configure no soporta rutas temporales de Windows con barras invertidas
export TMPDIR="${TMPDIR_FFMPEG:-$(pwd)/build/fftmp}"
mkdir -p "$TMPDIR" third_party/ffmpeg_dl build/ffmpeg-pc

SRC=third_party/ffmpeg_dl/ffmpeg-$VER
if [ ! -d "$SRC" ]; then
  curl -sSfL -o third_party/ffmpeg_dl/ffmpeg-$VER.tar.xz https://ffmpeg.org/releases/ffmpeg-$VER.tar.xz
  tar -xJf third_party/ffmpeg_dl/ffmpeg-$VER.tar.xz -C third_party/ffmpeg_dl
fi

cd build/ffmpeg-pc
../../$SRC/configure --prefix=install --target-os=mingw32 --arch=x86_64 \
  --cc=clang --cxx=clang++ --ar=llvm-ar --ranlib=llvm-ranlib --nm=llvm-nm --strip=llvm-strip \
  --disable-everything --enable-decoder=atrac3p,atrac3,atrac3pal \
  --disable-programs --disable-doc --disable-avdevice --disable-avformat --disable-swscale \
  --disable-swresample --disable-avfilter --disable-network --disable-x86asm --disable-autodetect \
  --disable-debug --enable-static --disable-shared --disable-pthreads --enable-w32threads
# el make nativo (mingw32-make) no entiende rutas /c/...: pasarlas a C:/...
sed -i 's#^\(.*\)/\([a-z]\)/Users/#\1\U\2:/Users/#' Makefile ffbuild/config.mak
mingw32-make -j8 SHELL=sh
# "make install" se corta con rutas largas: copiar a mano bibliotecas y cabeceras públicas
mkdir -p install/lib install/include/libavcodec install/include/libavutil
cp libavcodec/libavcodec.a libavutil/libavutil.a install/lib/
cp ../../$SRC/libavcodec/*.h install/include/libavcodec/
cp ../../$SRC/libavutil/*.h install/include/libavutil/
cp libavutil/avconfig.h libavutil/ffversion.h install/include/libavutil/
echo "FFmpeg $VER listo en build/ffmpeg-pc/install"
