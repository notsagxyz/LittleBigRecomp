---
tags: [plan, toolchain]
---
# Toolchain (instalado el 2026-12-05)

Volver a [[Plan general]] · [[Lenguajes]]

| Herramienta | Versión | Paquete winget | Para qué |
|---|---|---|---|
| Rust (rustup, cargo) | 1.100.1, host **`x86_64-pc-windows-gnullvm`** | `Rustlang.Rustup` | `psprecomp` |
| LLVM-MinGW (clang/clang++, lld, libc++) | clang 23.1.6, runtime UCRT | `MartinStorsjo.LLVM-MinGW.UCRT` | Runtime C++20 y C generado, en PC |
| CMake | 4.4.4 | `Kitware.CMake` | Build del runtime (mismo `CMakeLists` en PC y en Android) |
| Ninja | 1.13.2 | `Ninja-build.Ninja` | Compilación paralela del C generado |
| Vulkan SDK (glslc, validation layers) | 1.4.363.0 en `C:\VulkanSDK\1.4.363.0` | `KhronosGroup.VulkanSDK` | Shaders GLSL → SPIR-V y depuración con validation layers |

## Decisiones
- **Sin Visual Studio ni MSVC.** Todo es LLVM: clang en la PC y el clang del NDK en Android. Así el C generado se compila con el mismo compilador en las dos plataformas, y el comportamiento y los warnings coinciden.
- **Rust con `gnullvm`, no con `gnu`.** El toolchain `gnu` intenta enlazar contra `libgcc`, que LLVM-MinGW no trae (falló con `unable to find library -lgcc_eh`). `gnullvm` usa libunwind y compiler-rt, que es justo lo que trae LLVM-MinGW. ✔ Verificado.
- **Vulkan con `volk`** (loader dinámico): no hace falta la `vulkan-1.lib` de MSVC y es el mismo código en Android.
- SDL3, Oboe y volk se suman como fuentes vendoreadas o como submódulos con CMake, sin instalarlos en el sistema.

## Verificado
- CMake + Ninja + clang: un ejecutable C++20 enlazado con un `.c` (el mismo patrón que runtime + código generado) compila y corre.
- `cargo run` corre.
- `glslc` responde (shaderc v2026.4).

## FFmpeg (fase 3)
Solo el decodificador ATRAC3/ATRAC3+ (LGPL 2.1), compilado con `tools/build_ffmpeg.sh` usando el mismo clang y `mingw32-make` de LLVM-MinGW. Ver [[Audio]].

## Pendiente (fase 4)
Android SDK + **NDK r27+** + JDK 17 (o Android Studio). No se instala hasta la fase 4.

## Nota para nuevas terminales
winget modificó el PATH. Las terminales que ya estaban abiertas no lo ven: hay que abrir una nueva.
