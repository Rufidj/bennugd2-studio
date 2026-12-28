// ============================================================================
//  planta.h - modo PLANTA del editor: mapas .wld con capas (las plantas de un
//  edificio). Se dibuja en planta, como en el editor de DIV, y se ve en 3D al
//  momento con el mismo motor que lo carga en el juego.
//
//  Todo lo que cambia el mapa lo hace el nucleo C de libmod_3d
//  (libmod_3d_wldedit.c): aqui solo esta el manejo (raton, paneles, deshacer).
//  Diseno: docs/DISENO_WLD_CAPAS.md
// ============================================================================
#ifndef PLANTA_H
#define PLANTA_H

#include <string>
#include <functional>

/* Lo que el editor le presta al modo planta. */
struct PlantaHost {
    int    scene_main = -1;          // la escena del editor (se devuelve al salir)
    float* cam_target = nullptr;     // pivote de la camara orbital del visor 3D (x, y, z)
    float* cam_dist   = nullptr;
    float* cam_pitch  = nullptr;
    float* cam_yaw    = nullptr;
    std::function<void(const std::string&)> log;   // a la consola del editor
    std::string project_dir;         // carpeta del proyecto (donde se proponen los mapas)
    std::string bgd2_bin;            // carpeta con bgdc y bgdi ("" = no hay)
    std::string bgd3_bin;            // carpeta con bgd3c y bgd3i ("" = no hay)
};

namespace planta {

void enter(PlantaHost& h);           // al entrar en el modo (escena 3D propia, luces)
void leave(PlantaHost& h);           // al salir
void rail();                         // los botones de las herramientas, en el rail del editor
void frame(PlantaHost& h);           // ventanas: Planta, Capas, Propiedades, Texturas, Problemas
int  scene();                        // la escena 3D del modo (la que se ve en el visor)
void undo();
void redo();
bool busy_text();                    // se esta escribiendo en un campo del modo (no robar teclas)

}

#endif
