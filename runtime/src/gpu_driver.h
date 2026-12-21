// Drivers de GPU propios (Android): el usuario instala desde el menú un .zip de driver (meta.json + .so,
// el mismo formato que usan los emuladores) y vk_backend lo carga con libadrenotools en lugar del driver
// del sistema. Útil en GPU Mali con drivers viejos o con errores (p. ej. PanVK).
#pragma once
#include <string>
#include <vector>

namespace rt::gpu_driver {

struct Info {
    std::string id;     // carpeta dentro de drivers/ (lo que se guarda en la configuración)
    std::string name;   // nombre para mostrar
    std::string lib;    // la .so del driver
};

std::vector<Info> list();                       // instalados, ordenados por nombre
bool find(const std::string& id, Info& out);
std::string dir(const std::string& id);         // ruta con "/" al final

// Si el driver propio hace caer la app al arrancar, el siguiente arranque vuelve al del sistema.
void guard_begin();
void guard_end();
bool guard_tripped();

// Abre el cargador de Vulkan con el driver indicado; devuelve vkGetInstanceProcAddr o nullptr.
void* open(const Info& d);

}
