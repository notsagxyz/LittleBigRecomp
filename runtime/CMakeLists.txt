cmake_minimum_required(VERSION 3.25)
project(lbp_runtime C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Código del juego: en PC se compila acá el C que generó psprecomp desde el ISO del usuario (no está en
# el repo). En Android no: el APK no lleva código del juego, lo compila el teléfono (game_build.cpp).
if(NOT ANDROID)
  set(PSP_GENERATED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../generated" CACHE PATH "Salida de psprecomp")
  if(NOT EXISTS "${PSP_GENERATED_DIR}/generated.cmake")
    message(FATAL_ERROR "Falta ${PSP_GENERATED_DIR}/generated.cmake: correr psprecomp primero")
  endif()
  include("${PSP_GENERATED_DIR}/generated.cmake")
  add_library(psp_generated STATIC ${PSP_GENERATED_SOURCES})
  target_include_directories(psp_generated PUBLIC include "${PSP_GENERATED_DIR}")
  # -fno-strict-aliasing: el código MIPS accede a la misma memoria con distintos tipos
  target_compile_options(psp_generated PRIVATE -O2 -w -fno-strict-aliasing)
else()
  include("${CMAKE_CURRENT_SOURCE_DIR}/cmake_embed.cmake")
endif()

# ---- Video: SDL3 (ventana/entrada), volk (carga de Vulkan), shaders GLSL -> SPIR-V embebido ----
set(THIRD_PARTY "${CMAKE_CURRENT_SOURCE_DIR}/../third_party")
set(SDL3_ROOT "${THIRD_PARTY}/SDL3-3.4.22/x86_64-w64-mingw32" CACHE PATH "SDL3 (include/lib/bin)")
file(GLOB _vk_sdks "C:/VulkanSDK/*")
set(VULKAN_INCLUDE "$ENV{VULKAN_SDK}/Include" CACHE PATH "Cabeceras de Vulkan")
if(NOT EXISTS "${VULKAN_INCLUDE}/vulkan/vulkan_core.h")
  foreach(d ${_vk_sdks})
    if(EXISTS "${d}/Include/vulkan/vulkan_core.h")
      set(VULKAN_INCLUDE "${d}/Include" CACHE PATH "" FORCE)
    endif()
  endforeach()
endif()
find_program(GLSLC glslc HINTS "$ENV{VULKAN_SDK}/Bin" "${VULKAN_INCLUDE}/../Bin" REQUIRED)
set(SHADER_OUT "${CMAKE_CURRENT_BINARY_DIR}/shaders")
file(MAKE_DIRECTORY "${SHADER_OUT}")
set(SHADER_INCS "")
foreach(s ge.vert ge.frag)
  add_custom_command(OUTPUT "${SHADER_OUT}/${s}.inc"
    COMMAND "${GLSLC}" -O -mfmt=c "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${s}" -o "${SHADER_OUT}/${s}.inc"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${s}" VERBATIM)
  list(APPEND SHADER_INCS "${SHADER_OUT}/${s}.inc")
endforeach()

set(RUNTIME_SOURCES
  src/main.cpp src/core.cpp src/kernel.cpp src/hle.cpp src/hle_sys.cpp
  src/hle_io.cpp src/hle_audio.cpp src/gpu.cpp src/nid_names.cpp src/overrides.cpp
  src/ge_state.cpp src/vk_backend.cpp src/config.cpp src/ui.cpp src/hle_savedata.cpp src/hle_sas.cpp src/hle_atrac.cpp src/audio_sdl.cpp src/input.cpp src/video_skip.cpp src/touch.cpp src/launcher.cpp src/eboot.cpp src/perf_hint.cpp src/game_build.cpp src/gpu_driver.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/volk/volk.c
  ${SHADER_INCS})

if(ANDROID)
  # Android: el runtime es libmain.so, que carga SDLActivity; SDL3 se compila desde la fuente.
  set(TGT main)
  add_library(main SHARED ${RUNTIME_SOURCES})
  set(SDL_SHARED ON CACHE BOOL "" FORCE)
  set(SDL_STATIC OFF CACHE BOOL "" FORCE)
  set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
  add_subdirectory("${THIRD_PARTY}/SDL3-3.4.22-src" SDL3 EXCLUDE_FROM_ALL)
  target_link_libraries(main PRIVATE SDL3::SDL3 android log)
  # Drivers de GPU propios (p. ej. PanVK para Mali): libadrenotools carga el driver elegido por el usuario
  # en lugar del del sistema. Sus ganchos (libmain_hook.so, libhook_impl.so) van sueltos en el APK.
  add_subdirectory("${THIRD_PARTY}/libadrenotools" adrenotools EXCLUDE_FROM_ALL)
  target_link_libraries(main PRIVATE adrenotools)
  add_dependencies(main main_hook hook_impl)
  # los símbolos de las bibliotecas estáticas (FFmpeg, código generado) quedan ocultos dentro de libmain.so
  target_link_options(main PRIVATE "-Wl,--exclude-libs,ALL")
  set(FFMPEG_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../build/ffmpeg-android/install" CACHE PATH "FFmpeg mínimo (include/lib)" FORCE)
else()
  set(TGT lbp_runtime)
  add_executable(lbp_runtime ${RUNTIME_SOURCES})
  target_include_directories(${TGT} PRIVATE "${SDL3_ROOT}/include")
  target_link_libraries(${TGT} PRIVATE "${SDL3_ROOT}/lib/libSDL3.dll.a")
  add_custom_command(TARGET lbp_runtime POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SDL3_ROOT}/bin/SDL3.dll" "$<TARGET_FILE_DIR:lbp_runtime>")
endif()
target_include_directories(${TGT} PRIVATE include src "${SHADER_OUT}" "${THIRD_PARTY}/volk" "${VULKAN_INCLUDE}")
target_compile_definitions(${TGT} PRIVATE VK_NO_PROTOTYPES)
# ---- Audio: decodificador ATRAC3/ATRAC3+ de FFmpeg (LGPL 2.1), compilado por tools/build_ffmpeg.sh ----
if(NOT ANDROID)
  set(FFMPEG_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../build/ffmpeg-pc/install" CACHE PATH "FFmpeg mínimo (include/lib)")
endif()
if(NOT EXISTS "${FFMPEG_ROOT}/lib/libavcodec.a")
  message(FATAL_ERROR "Falta FFmpeg en ${FFMPEG_ROOT}: correr tools/build_ffmpeg.sh")
endif()
target_include_directories(${TGT} PRIVATE "${FFMPEG_ROOT}/include")
target_link_libraries(${TGT} PRIVATE "${FFMPEG_ROOT}/lib/libavcodec.a" "${FFMPEG_ROOT}/lib/libavutil.a")
if(WIN32)
  target_link_libraries(${TGT} PRIVATE bcrypt)
endif()
if(ANDROID)
  # recompilador (Rust) para traducir el ejecutable en el teléfono
  target_link_libraries(${TGT} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../psprecomp/target/aarch64-linux-android/release/libpsprecomp.a")
  target_compile_definitions(${TGT} PRIVATE PSP_GAME_DYNAMIC)
  target_include_directories(${TGT} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
else()
  target_link_libraries(${TGT} PRIVATE psp_generated)
endif()
if(WIN32)
  target_link_libraries(${TGT} PRIVATE winmm)
endif()
target_compile_options(${TGT} PRIVATE -Wall -Wno-unused-function -fno-strict-aliasing)
if(MINGW)
  target_link_options(${TGT} PRIVATE -static)
endif()
