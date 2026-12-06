---
tags: [plan, decisiones]
---
# Lenguaje de cada parte y por qué

Volver a [[Plan general]]

| Parte | Lenguaje | Por qué |
|---|---|---|
| **Recompilador** `psprecomp` (herramienta de PC) | **Rust** | Es parsing + análisis de grafos + generación de texto. Rust da enums/`match` ideales para decodificar instrucciones, `cargo` compila igual en Windows/Linux sin pelear con CMake, y como no se enlaza con la app su ABI no importa. La velocidad sobra (procesa ~750k instrucciones en segundos). |
| **Código generado** | **C (C11)** | Compila mucho más rápido que C++ (sin templates ni headers pesados), y con decenas de MB de fuente eso importa. clang lo optimiza igual de bien (`-O2`, registros del `Ctx` en locales). Es lo mismo que hacen N64Recomp y XenonRecomp. |
| **Runtime** (kernel HLE, GE→Vulkan, audio, input, UI) | **C++20** | Oboe es una API C++. Vulkan y SDL3 son C y se usan directo. El NDK compila C++ de forma nativa, sin glue. RAII para recursos Vulkan, y se enlaza con el C generado vía `extern "C"`. Rust en Android sumaría un puente con cargo-ndk y FFI en cada syscall, sin ganar rendimiento. |
| **Capa Android** (Activity, selector de ISO con SAF, permisos) | **Kotlin mínimo** + `SDLActivity` | SDL3 ya trae la Activity. Solo hace falta el diálogo de elegir ISO (Storage Access Framework, sin pedir acceso a todo el almacenamiento) y pasar el file descriptor a C++. |
| **Shaders** | GLSL → SPIR-V (glslc, al compilar) | Un ubershader con especializaciones para estados del GE; nada se compila en el dispositivo salvo los pipelines. |
