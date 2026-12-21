#!/bin/sh
# Arma la APK de prueba sin Gradle: compila el runtime para arm64 (CMake + NDK), el Java de SDL3 y
# de android/ (javac + d8), los recursos (aapt2), suma las .so y la firma con una clave de depuración.
# Uso: tools/build_apk.sh      Resultado: build/LBP-Port.apk (firmada con una clave de prueba)
#      LBP_RELEASE_KS=<keystore> tools/build_apk.sh   firma con la clave de release (alias lbr)
# Necesita: tools/build_ffmpeg_android.sh y tools/build_llvm_android.sh corridos antes. El APK no lleva
# código del juego: lo compila el teléfono desde el ISO del usuario (Clang incluido como libllvm.so).
set -e
cd "$(dirname "$0")/.."
ROOT="$(pwd)"
SDK="${ANDROID_SDK_ROOT:-$LOCALAPPDATA/Android/Sdk}"
NDK="$(ls -d "$SDK"/ndk/* | sort | tail -1)"
BT="$(ls -d "$SDK"/build-tools/* | sort | tail -1)"
PLAT="$(ls -d "$SDK"/platforms/android-* | sort -V | tail -1)"
JDK="${JAVA_HOME:-$(ls -d "/c/Program Files/Microsoft"/jdk-17* 2>/dev/null | tail -1)}"
export PATH="$JDK/bin:$PATH"
ANDROID_JAR="$PLAT/android.jar"
TC="$NDK/toolchains/llvm/prebuilt/windows-x86_64/bin"
SDL_JAVA=third_party/SDL3-3.4.22-src/android-project/app/src/main/java
OUT=build/apk
win() { (cd "$(dirname "$1")" && echo "$(pwd -W 2>/dev/null || pwd)/$(basename "$1")"); }

echo "== 1/6 nativo (arm64-v8a)"
(cd psprecomp && cargo build --release --lib --target aarch64-linux-android -q)
LLVM_BIN=build/llvm-android/bin/llvm
[ -f "$LLVM_BIN" ] || { echo "falta $LLVM_BIN: correr tools/build_llvm_android.sh"; exit 1; }
mkdir -p build/android
if [ ! -f build/android/build.ninja ]; then
  cmake -S runtime -B build/android -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$(win "$NDK/build/cmake/android.toolchain.cmake")" \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 > /dev/null
fi
cmake --build build/android

echo "== 2/6 java"
rm -rf "$OUT" && mkdir -p "$OUT/classes" "$OUT/dex" "$OUT/stage/lib/arm64-v8a"
find "$SDL_JAVA" android/java -name '*.java' > "$OUT/sources.txt"
javac -nowarn -encoding UTF-8 -source 8 -target 8 -Xlint:-options -bootclasspath "$(win "$ANDROID_JAR")" \
  -d "$OUT/classes" @"$OUT/sources.txt"

echo "== 3/6 dex"
"$BT/d8.bat" --release --min-api 26 --lib "$(win "$ANDROID_JAR")" --output "$OUT/dex" $(find "$OUT/classes" -name '*.class')

echo "== 4/6 recursos y manifiesto"
"$BT/aapt2.exe" compile --dir android/res -o "$OUT/res.zip"
# android/res-local/ (opcional, fuera del repo): recursos personales que reemplazan a los de android/res
OVERLAY=""
if [ -d android/res-local ]; then
  "$BT/aapt2.exe" compile --dir android/res-local -o "$OUT/res-local.zip"
  OVERLAY="--auto-add-overlay -R $OUT/res-local.zip"
  echo "   (con recursos personales de android/res-local)"
fi
# LBP_TEST=1: versión de pruebas con otro paquete (io.github.lbpport.test), firmada con la clave de prueba:
# se instala al lado de la de release sin tocarla ni pedir su contraseña.
[ -n "$LBP_TEST" ] && OVERLAY="$OVERLAY --rename-manifest-package io.github.lbpport.test"
"$BT/aapt2.exe" link -I "$(win "$ANDROID_JAR")" --manifest android/AndroidManifest.xml \
  --min-sdk-version 26 --target-sdk-version 35 -o "$OUT/unsigned.apk" "$OUT/res.zip" $OVERLAY

echo "== 5/6 bibliotecas y código"
"$TC/llvm-strip.exe" --strip-debug -o "$OUT/stage/lib/arm64-v8a/libmain.so" build/android/libmain.so
"$TC/llvm-strip.exe" --strip-debug -o "$OUT/stage/lib/arm64-v8a/libSDL3.so" build/android/SDL3/libSDL3.so
# Clang + lld para compilar el juego en el teléfono (Android solo deja ejecutar lo instalado como lib*.so)
"$TC/llvm-strip.exe" --strip-all -o "$OUT/stage/lib/arm64-v8a/libllvm.so" "$LLVM_BIN"
# libadrenotools: ganchos para cargar un driver de GPU propio (los busca junto a libmain.so)
for h in main_hook hook_impl; do
  "$TC/llvm-strip.exe" --strip-unneeded -o "$OUT/stage/lib/arm64-v8a/lib$h.so" build/android/adrenotools/src/hook/lib$h.so
done
cp "$OUT/dex/classes.dex" "$OUT/stage/"
# las .so van comprimidas y Android las extrae al instalar (extractNativeLibs=true)
(cd "$OUT/stage" && "$BT/aapt.exe" add ../unsigned.apk classes.dex lib/arm64-v8a/libSDL3.so lib/arm64-v8a/libmain.so lib/arm64-v8a/libllvm.so lib/arm64-v8a/libmain_hook.so lib/arm64-v8a/libhook_impl.so > /dev/null)

echo "== 6/6 alineado y firma"
"$BT/zipalign.exe" -P 16 -f 4 "$OUT/unsigned.apk" "$OUT/aligned.apk"
if [ -n "$LBP_RELEASE_KS" ]; then
  # Release: firma con la clave propia (fuera del repo). apksigner pide la contraseña en la consola.
  "$BT/apksigner.bat" sign --ks "$LBP_RELEASE_KS" --ks-key-alias lbr --out build/LBP-Port.apk "$OUT/aligned.apk"
  "$BT/apksigner.bat" verify --print-certs build/LBP-Port.apk | head -3
  ls -la build/LBP-Port.apk
  echo "APK de release lista: build/LBP-Port.apk"
  exit 0
fi
KS=build/debug.keystore
if [ ! -f "$KS" ]; then
  keytool -genkeypair -keystore "$KS" -storepass android -keypass android -alias lbp -keyalg RSA -keysize 2048 \
    -validity 10000 -dname "CN=LBP Port (debug)" > /dev/null 2>&1
fi
"$BT/apksigner.bat" sign --ks "$KS" --ks-pass pass:android --key-pass pass:android --out build/LBP-Port.apk "$OUT/aligned.apk"
"$BT/apksigner.bat" verify build/LBP-Port.apk
ls -la build/LBP-Port.apk
echo "APK lista: build/LBP-Port.apk"
