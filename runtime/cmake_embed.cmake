# Mete en el runtime de Android, como texto, las cabeceras y la lista de reemplazos que necesita el
# teléfono para compilar el código traducido (device_headers.inc).
set(_files
  "include/psp_ctx.h" "include/psp_vfpu.h" "include/psp_runtime_tables.h"
  "device_include/stdint.h" "device_include/string.h" "device_include/math.h" "device_include/float.h"
  "../psprecomp/overrides.txt")
set(_out "")
foreach(f ${_files})
  file(READ "${CMAKE_CURRENT_SOURCE_DIR}/${f}" _c)
  get_filename_component(_n "${f}" NAME)
  string(APPEND _out "{\"${_n}\", R\"LBPEMBED(${_c})LBPEMBED\"},\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${f}")
endforeach()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/device_headers.inc" "${_out}")
