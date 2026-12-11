#!/bin/sh
# Compila Clang + lld para Android arm64 en un solo ejecutable (llvm-driver), que va en el APK como
# libllvm.so: con él el teléfono compila el código del juego desde el ISO del usuario.
# Uso: tools/build_llvm_android.sh     Resultado: build/llvm-android/bin/llvm
# Necesita: Python 3, CMake, Ninja, el NDK de Android y LLVM-MinGW (clang para Windows). Tarda horas.
set -e
cd "$(dirname "$0")/.."
VER=23.1.7
SDK="${ANDROID_SDK_ROOT:-$LOCALAPPDATA/Android/Sdk}"
NDK="$(ls -d "$SDK"/ndk/* | sort | tail -1)"
PY="${PYTHON:-$(command -v python3 || command -v python)}"
win() { (cd "$(dirname "$1")" && echo "$(pwd -W 2>/dev/null || pwd)/$(basename "$1")"); }

mkdir -p build/llvm_dl
SRC=build/llvm_dl/llvm-project-$VER.src
if [ ! -d "$SRC/llvm" ]; then
  curl -sSL -o build/llvm_dl/llvm.tar.xz "https://github.com/llvm/llvm-project/releases/download/llvmorg-$VER/llvm-project-$VER.src.tar.xz"
  (cd build/llvm_dl && for d in llvm clang lld cmake third-party libc libunwind/include; do
     tar xJf llvm.tar.xz "llvm-project-$VER.src/$d" 2>/dev/null || true; done)
fi
SRCW="$(cd "$SRC" && pwd -W 2>/dev/null || pwd)"

echo "== 1/2 herramientas de generación para esta PC (tablegen)"
cmake -G Ninja -S "$SRCW/llvm" -B build/llvm-host -DCMAKE_BUILD_TYPE=Release -DPython3_EXECUTABLE="$PY" \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DLLVM_ENABLE_PROJECTS=clang -DLLVM_TARGETS_TO_BUILD=AArch64 \
  -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF \
  -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_ZSTD=OFF -DLLVM_ENABLE_LIBXML2=OFF > /dev/null
cmake --build build/llvm-host --target llvm-tblgen clang-tblgen llvm-min-tblgen
H="$(cd build/llvm-host/bin && pwd -W 2>/dev/null || pwd)"

echo "== 2/2 clang + lld para Android"
cmake -G Ninja -S "$SRCW/llvm" -B build/llvm-android -DCMAKE_BUILD_TYPE=Release -DPython3_EXECUTABLE="$PY" \
  -DCMAKE_TOOLCHAIN_FILE="$(win "$NDK/build/cmake/android.toolchain.cmake")" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
  -DLLVM_ENABLE_PROJECTS="clang;lld" -DLLVM_TARGETS_TO_BUILD=AArch64 -DLLVM_TOOL_LLVM_DRIVER_BUILD=ON \
  -DLLVM_TABLEGEN="$H/llvm-tblgen.exe" -DCLANG_TABLEGEN="$H/clang-tblgen.exe" -DLLVM_NATIVE_TOOL_DIR="$H" \
  -DLLVM_HOST_TRIPLE=aarch64-linux-android26 -DLLVM_DEFAULT_TARGET_TRIPLE=aarch64-linux-android26 \
  -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_INCLUDE_DOCS=OFF \
  -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_ZSTD=OFF -DLLVM_ENABLE_LIBXML2=OFF -DLLVM_ENABLE_TERMINFO=OFF \
  -DCLANG_ENABLE_ARCMT=OFF -DCLANG_ENABLE_STATIC_ANALYZER=OFF -DCLANG_INCLUDE_TESTS=OFF -DLLVM_ENABLE_BINDINGS=OFF > /dev/null
cmake --build build/llvm-android --target llvm-driver
ls -la build/llvm-android/bin/llvm
