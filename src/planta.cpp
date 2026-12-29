// ============================================================================
//  planta.cpp - modo PLANTA: dibujar mapas .wld con capas. Ver planta.h.
//
//  El mapa vive en memoria como un G3DWldMap del motor. Cada cambio pasa por
//  el nucleo de libmod_3d (libmod_3d_wldedit.c) y despues se reconstruye:
//  - la PLANTA (lo que el constructor ve en cada capa: sus caras, rellenas por
//    sector), con g3d_wld_plan;
//  - el 3D, con g3d_wld_build, el mismo que usa G3D_LOAD_WLD en el juego.
//  Deshacer guarda el mapa entero en el formato del archivo (unos kB).
// ============================================================================
#include "planta.h"
#include "imgui.h"
#include "imfilebrowser.h"
#include "IconsFontAwesome6.h"
#include "hud2d.h"
#include <SDL.h>
#include <SDL_opengl.h>
#include "libmod_3d_wld.h"
#include "libmod_3d_wldedit.h"
#include "libmod_3d_wad.h"
#include "libmod_3d_build.h"
#include "libmod_3d_texture.h"
extern "C" {
#include "libmod_3d_water.h"
}
#include <vector>
#include <map>
#include <string>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
namespace fs = std::filesystem;

extern "C" {
    int  g3d_scene_create(const char *name);
    int  g3d_scene_set_active(int scene_id);
    int  g3d_light_create(int type, float r, float g, float b);
    int  g3d_light_set_direction(int light_id, float dx, float dy, float dz);
    int  g3d_light_set_intensity(int light_id, float intensity);
    int  g3d_model_spawn(int scene_id, void *model, float x, float y, float z, float height, float yaw);
    int  g3d_entity_impl_destroy_tree(int root_id, int free_materials);
}

namespace planta {

// ---------------------------------------------------------------------------
//  Estado
// ---------------------------------------------------------------------------
enum Herr { H_SELEC, H_SECTOR, H_BLOQUE, H_PARTIR, H_PINTAR, H_BANDERA, H_ESCALERA, H_HUECO, H_ASCENSOR, H_OBJETO, H_NUM };
enum Pinta { P_SUELO, P_TECHO, P_PARED, P_LOSA };

struct Estado {
    G3DWldMap* map = nullptr;
    std::string path;                 // archivo del mapa ("" = sin guardar)
    bool de_div = false;              // se abrio un mapa de DIV: guardar lo pasa al formato nuevo
    bool cambiado = false;            // hay cambios sin guardar
    bool geo_sucia = true;            // hay que reconstruir planta y 3D
    int  cur = 0;                     // capa en la que se trabaja
    std::vector<char> visible, bloqueada;   // por capa (solo del editor)

    int herr = H_SECTOR;
    int sel_sector = -1, sel_pared = -1, sel_bandera = -1;
    int arrastra_v = -1;              // vertice que se esta arrastrando
    int arrastra_b = -1;              // bandera que se esta arrastrando
    int sel_objeto = -1, arrastra_o = -1;   // objeto elegido / que se arrastra
    G3DWldObject obj_nuevo = { G3D_WLD_OBJ_LIGHT, 0, 0, 2.0f };   // lo que pone la herramienta Objeto (una luz cerca del techo)
    std::vector<std::string> modelos; // modelos junto al mapa (para elegir)
    std::vector<std::string> sonidos; // sonidos (.wav .ogg) junto al mapa
    double arr_x = 0, arr_z = 0;      // donde va el arrastre
    bool uniendo = false;             // "Unir con..." espera el clic en el otro sector
    std::vector<double> trazo;        // puntos del sector que se esta dibujando (x, z)
    int  esc_dir = G3D_WLDEDIT_UP_PZ; // hacia donde sube la escalera nueva
    bool rect = false; double rx0 = 0, rz0 = 0;   // el rectangulo de la escalera que se arrastra
    int  asc_lado = 0;                // lado de la puerta del ascensor nuevo (0: -z 1: +z 2: -x 3: +x)
    int  asc_tex[4] = { 0, 0, 0, 0 }; // graficos del ascensor: suelo y techo de la cabina, paredes, puertas (0: el de las paredes)

    // vista
    float zoom = 40.0f;               // pixeles por metro
    double ox = 0.0, oz = 0.0;        // punto del mapa en el centro del lienzo
    float rejilla = 0.25f;
    bool ajustar = true, cebolla = true, todas = false;
    bool encuadrar = true;            // encuadrar al abrir

    // plantillas de lo nuevo
    G3DWldSector nuevo = { 0.0f, 3.0f, 1, 2, 0, 0.0f, 0 };
    int tex_pared = 3;
    float bloque_alto = 3.0f, bloque_desde = 0.0f;
    int pinta_que = P_SUELO, pinta_cod = 1;

    // deshacer
    std::vector<std::vector<unsigned char>> deshacer, rehacer;

    // planta construida por capa
    std::vector<G3DWldPlan*> plans;

    // graficos (FPG)
    H2Fpg fpg{};                      // miniaturas para la paleta (texturas de OpenGL)
    std::string fpg_abs;              // ruta absoluta del FPG cargado
    std::map<int, void*> tex3d;       // texturas del motor por codigo
    std::map<int, std::pair<int,int>> tex_tam;
    std::map<std::string, std::pair<void*, std::pair<int,int>>> png;   // imagenes de las texturas del mapa, por ruta
    void* tex_falta = nullptr;        // la que se pone si un codigo no esta en el FPG

    // 3D
    int escena = -1, sol = -1;
    int ent = -1;
    G3DModel* modelo = nullptr;
    Uint32 ult_build = 0;
    std::vector<G3DWldIssue> problemas;

    // mensajes
    std::string estado;
    // archivos
    ImGui::FileBrowser dlg_abrir, dlg_guardar{ ImGuiFileBrowserFlags_EnterNewFilename | ImGuiFileBrowserFlags_CreateNewDir },
                       dlg_fpg, dlg_png;
    bool dlg_listos = false;
    bool pedir_aviso_div = false;
    // abrir un mapa de Doom: el WAD del juego (IWAD), el de un anadido (PWAD) y el mapa
    bool pedir_wad = false;
    std::vector<std::string> wad_iwads; int wad_iwad_i = 0;
    std::string wad_pwad;
    std::vector<std::string> wad_mapas; int wad_mapa_i = 0;
    // abrir un mapa de Build (Duke Nukem 3D): el GRP del juego y uno de sus mapas
    bool pedir_build = false;
    std::string build_grp;
    std::vector<std::string> build_mapas; int build_mapa_i = 0;
    bool texto_activo = false;
    // guion de pruebas (EDITOR_PLANTA_GUION)
    std::vector<std::string> guion; size_t guion_i = 0; int guion_espera = 0; bool guion_leido = false;
    PlantaHost* host = nullptr;
};
static Estado S;

static void log(const std::string& t) {
    if (S.host && S.host->log) S.host->log(t + "\n");
    S.estado = t;
}

static G3DWldLayer* capa() {
    if (!S.map || S.cur < 0 || S.cur >= S.map->nlayer) return nullptr;
    return &S.map->layer[S.cur];
}
static bool capa_bloqueada() { return S.cur < (int)S.bloqueada.size() && S.bloqueada[S.cur]; }

static void ajustar_vectores() {
    int n = S.map ? S.map->nlayer : 0;
    S.visible.resize(n, 1); S.bloqueada.resize(n, 0);
    if (S.cur >= n) S.cur = n - 1;
    if (S.cur < 0) S.cur = 0;
}

static void quitar_plans() {
    for (auto* p : S.plans) g3d_wld_plan_free(p);
    S.plans.clear();
}

// ---------------------------------------------------------------------------
//  Deshacer: el mapa entero, en el formato del archivo
// ---------------------------------------------------------------------------
static std::vector<unsigned char> foto() {
    std::vector<unsigned char> v;
    unsigned char* b = nullptr; long n = 0;
    if (S.map && g3d_wldmap_write(S.map, &b, &n) && b) v.assign(b, b + n);
    free(b);
    return v;
}
static void poner_foto(const std::vector<unsigned char>& v) {
    G3DWldMap* m = g3d_wldmap_read(v.data(), (long)v.size(), S.map ? S.map->texel : 0.025f);
    if (!m) return;
    g3d_wldmap_free(S.map);
    S.map = m;
    ajustar_vectores();
    S.sel_sector = S.sel_pared = S.sel_bandera = S.sel_objeto = -1;
    S.geo_sucia = true; S.cambiado = true;
}
static void apuntar() {                // antes de cada cambio
    S.deshacer.push_back(foto());
    if (S.deshacer.size() > 200) S.deshacer.erase(S.deshacer.begin());
    S.rehacer.clear();
}
static void hecho() { S.geo_sucia = true; S.cambiado = true; }

void undo() {
    if (S.deshacer.empty()) return;
    S.rehacer.push_back(foto());
    poner_foto(S.deshacer.back()); S.deshacer.pop_back();
    S.estado = "Deshecho";
}
void redo() {
    if (S.rehacer.empty()) return;
    S.deshacer.push_back(foto());
    poner_foto(S.rehacer.back()); S.rehacer.pop_back();
    S.estado = "Rehecho";
}

// ---------------------------------------------------------------------------
//  Graficos: miniaturas (H2Fpg) y texturas del motor por codigo
// ---------------------------------------------------------------------------
static const H2FpgGraph* grafico(int code) {
    for (int i = 0; i < S.fpg.n; i++) if (S.fpg.g[i].code == code) return &S.fpg.g[i];
    return nullptr;
}

static void* tex_de_pixels(const char* nombre, int w, int h, std::vector<unsigned char>& rgba) {
    G3DTexture* t = g3d_texture_create_from_data(nombre, (uint32_t)w, (uint32_t)h, 4, rgba.data());
    if (t) g3d_texture_upload_gpu(t);
    return t;
}

/* La textura que pide el constructor para un codigo: el grafico del FPG (leido de su textura de OpenGL) o,
   si no esta, un damero para que la pared se vea igual. Se crean una vez. */
static void* tex_cb(void*, int code, int* w, int* h) {
    auto it = S.tex3d.find(code);
    if (it != S.tex3d.end()) { *w = S.tex_tam[code].first; *h = S.tex_tam[code].second; return it->second; }
    const H2FpgGraph* g = grafico(code);
    void* t = nullptr; int tw = 64, th = 64;
    if (g && g->img.tex) {
        tw = g->img.w; th = g->img.h;
        std::vector<unsigned char> px((size_t)tw * th * 4);
        GLint prev = 0; glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev);
        glBindTexture(GL_TEXTURE_2D, g->img.tex);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        glBindTexture(GL_TEXTURE_2D, (GLuint)prev);
        for (size_t i = 0; i < (size_t)tw * th; i++) px[i * 4 + 3] = 255;   // las superficies del mapa son opacas
        char nm[48]; snprintf(nm, sizeof nm, "planta_%d", code);
        t = tex_de_pixels(nm, tw, th, px);
    }
    if (!t) {
        if (!S.tex_falta) {
            std::vector<unsigned char> px(64 * 64 * 4);
            for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) {
                bool c = ((x / 8) + (y / 8)) & 1;
                unsigned char* p = &px[(y * 64 + x) * 4];
                p[0] = c ? 200 : 120; p[1] = c ? 120 : 60; p[2] = c ? 200 : 120; p[3] = 255;
            }
            S.tex_falta = tex_de_pixels("planta_falta", 64, 64, px);
        }
        t = S.tex_falta; tw = th = 64;
    }
    S.tex3d[code] = t; S.tex_tam[code] = { tw, th };
    *w = tw; *h = th;
    return t;
}

static std::string dir_del_mapa() {
    if (!S.path.empty()) return fs::path(S.path).parent_path().generic_string();
    return S.host ? S.host->project_dir : std::string(".");
}

static bool cargar_fpg(const std::string& ruta) {
    H2Fpg f{};
    if (!h2_load_fpg(ruta.c_str(), &f)) { log("[Planta] no pude abrir el FPG " + ruta); return false; }
    h2_free_fpg(&S.fpg);
    S.fpg = f;
    S.fpg_abs = fs::absolute(ruta).generic_string();
    S.tex3d.clear(); S.tex_tam.clear();          // las del motor se quedan en su cache; se piden de nuevo
    S.geo_sucia = true;
    if (S.map) {                                  // el mapa recuerda su FPG, junto a el si se puede
        std::error_code ec;
        std::string rel = fs::relative(S.fpg_abs, dir_del_mapa(), ec).generic_string();
        std::string guardar = (!ec && rel.size() < sizeof(S.map->fpg) && rel.rfind("..", 0) != 0) ? rel : S.fpg_abs;
        if (guardar.size() < sizeof(S.map->fpg)) { strncpy(S.map->fpg, guardar.c_str(), sizeof(S.map->fpg) - 1); S.map->fpg[sizeof(S.map->fpg) - 1] = 0; }
    }
    log("[Planta] graficos: " + S.fpg_abs + " (" + std::to_string(S.fpg.n) + ")");
    return true;
}

// ---------------------------------------------------------------------------
//  Reconstruir: planta por capa, 3D y problemas
// ---------------------------------------------------------------------------
static void quitar_3d() {
    g3d_wld_objects_clear();
    g3d_fluid_clear_owner(G3D_FLUID_OWNER_WLD);           // el agua y la lava del mapa
    if (S.ent >= 0) { g3d_entity_impl_destroy_tree(S.ent, 1); S.ent = -1; }
    if (S.modelo) { g3d_model_free(S.modelo); S.modelo = nullptr; }
}

/* la carpeta del mapa, con su barra: de ahi salen las imagenes de las texturas del mapa */
static void poner_dir() {
    if (!S.map) return;
    std::string d = dir_del_mapa();
    if (!d.empty() && d.back() != '/') d += '/';
    if (d.size() < sizeof(S.map->dir)) { memset(S.map->dir, 0, sizeof(S.map->dir)); memcpy(S.map->dir, d.data(), d.size()); }
}

/* el cargador de imagenes de las texturas PNG del mapa: una vez cada archivo */
static void* png_cb(const char* ruta, int* w, int* h) {
    auto it = S.png.find(ruta);
    if (it == S.png.end()) {
        G3DTexture* t = g3d_texture_load_impl(ruta);
        if (!t) { log(std::string("[Planta] no pude leer la imagen ") + ruta); return nullptr; }   // quiza aun no: mapa sin guardar
        g3d_texture_upload_gpu(t);
        it = S.png.emplace(ruta, std::make_pair((void*)t, std::make_pair((int)t->width, (int)t->height))).first;
    }
    *w = it->second.second.first; *h = it->second.second.second;
    return it->second.first;
}

static void reconstruir(bool con_3d) {
    quitar_plans();
    if (!S.map) return;
    poner_dir();
    for (int i = 0; i < S.map->nlayer; i++) S.plans.push_back(g3d_wld_plan(S.map, i));
    if (!con_3d) return;
    quitar_3d();
    /* el 3D lleva solo las capas visibles */
    G3DWldMap* m = g3d_wldmap_copy(S.map);
    if (!m) return;
    for (int i = m->nlayer - 1; i >= 0; i--)
        if (i < (int)S.visible.size() && !S.visible[i]) g3d_wldedit_remove_layer(m, i);
    bool algo = false;
    for (int i = 0; i < m->nlayer; i++) if (m->layer[i].nwall > 0) algo = true;
    if (algo && S.escena >= 0) {
        S.modelo = g3d_wld_build(m, tex_cb, nullptr, "planta");
        if (S.modelo) {
            g3d_scene_set_active(S.escena);
            S.ent = g3d_model_spawn(S.escena, S.modelo, 0, 0, 0, 0.0f, 0.0f);
            g3d_wld_objects_spawn(S.escena);                  // sus modelos, luces, fuegos y humo
            if (S.host) g3d_scene_set_active(S.host->scene_main);
        }
    }
    g3d_wldmap_free(m);
    /* problemas */
    S.problemas.clear();
    G3DWldIssue* is = nullptr;
    int n = g3d_wld_check(S.map, &is);
    for (int i = 0; i < n; i++) S.problemas.push_back(is[i]);
    free(is);
    S.ult_build = SDL_GetTicks();
}

// ---------------------------------------------------------------------------
//  Mapa: nuevo, abrir, guardar
// ---------------------------------------------------------------------------
static void tras_cargar() {
    S.deshacer.clear(); S.rehacer.clear();
    S.visible.clear(); S.bloqueada.clear();
    ajustar_vectores();
    S.cur = 0; S.sel_sector = S.sel_pared = S.sel_bandera = S.sel_objeto = -1; S.trazo.clear();
    S.geo_sucia = true; S.cambiado = false; S.encuadrar = true;
}

static void nuevo_mapa() {
    g3d_wldmap_free(S.map);
    S.map = g3d_wldmap_new(1.0f / 40.0f);
    g3d_wldmap_add_layer(S.map, "Planta baja", 0.0f);
    if (!S.fpg_abs.empty()) {                     // se queda el FPG que habia
        strncpy(S.map->fpg, S.fpg_abs.c_str(), sizeof(S.map->fpg) - 1);
    }
    S.path.clear(); S.de_div = false;
    tras_cargar();
    log("[Planta] mapa nuevo");
}

// ---- mapas de Doom ---------------------------------------------------------------------------------------------
// "IWAD" (el del juego), "PWAD" (un anadido) o "" (no es un WAD)
static std::string tipo_wad(const std::string& ruta) {
    std::ifstream f(ruta, std::ios::binary);
    char c[4] = { 0 };
    f.read(c, 4);
    std::string t(c, 4);
    return t == "IWAD" || t == "PWAD" ? t : "";
}
static std::string minusculas(std::string t) { for (auto& c : t) c = (char)std::tolower((unsigned char)c); return t; }
static bool es_wad(const std::string& ruta) { return minusculas(fs::path(ruta).extension().string()) == ".wad"; }

// los mapas de un WAD (solo los suyos)
static std::vector<std::string> mapas_wad(const std::string& ruta) {
    std::vector<std::string> v;
    G3DWad* w = g3d_wad_open(ruta.c_str(), nullptr);
    for (int i = 0; w && i < g3d_wad_map_count(w); i++) v.push_back(g3d_wad_map_name(w, i));
    g3d_wad_close(w);
    return v;
}

// elegido un .wad en Abrir: sus mapas y el WAD del juego que hace falta (los de la misma carpeta), y se pregunta cual
static void preparar_wad(const std::string& ruta) {
    S.wad_iwads.clear(); S.wad_pwad.clear(); S.wad_iwad_i = 0; S.wad_mapa_i = 0;
    std::string t = tipo_wad(ruta);
    if (t.empty()) { log("[Planta] no es un WAD: " + ruta); return; }
    std::string abs = fs::absolute(ruta).generic_string();
    S.wad_mapas = mapas_wad(abs);
    if (S.wad_mapas.empty()) { log("[Planta] el WAD no tiene mapas: " + abs); return; }
    if (t == "IWAD") S.wad_iwads.push_back(abs);
    else {
        S.wad_pwad = abs;
        std::error_code ec;
        for (auto& e : fs::directory_iterator(fs::path(abs).parent_path(), ec))
            if (e.is_regular_file() && es_wad(e.path().string()) && tipo_wad(e.path().string()) == "IWAD")
                S.wad_iwads.push_back(e.path().generic_string());
        std::sort(S.wad_iwads.begin(), S.wad_iwads.end());
        bool doom2 = S.wad_mapas[0].rfind("MAP", 0) == 0;      // MAPxx: Doom II; ExMy: Doom
        for (size_t i = 0; i < S.wad_iwads.size(); i++) {
            std::string n = minusculas(fs::path(S.wad_iwads[i]).stem().string());
            bool d2 = n.find("doom2") != std::string::npos || n == "tnt" || n == "plutonia" || n.find("freedoom2") != std::string::npos;
            if (d2 == doom2) { S.wad_iwad_i = (int)i; if (n == "doom" || n == "doom2") break; }
        }
    }
    S.pedir_wad = true;
}

// convierte el mapa elegido en un .wld junto al WAD (sus graficos en PNG en <nombre>_tex) y lo abre
static bool abrir_mapa(const std::string& ruta);
static bool convertir_wad(const std::string& iwad, const std::string& pwad, const std::string& mapa) {
    fs::path base = fs::path(pwad.empty() ? iwad : pwad);
    std::string dest = (base.parent_path() / (minusculas(base.stem().string()) + "_" + minusculas(mapa) + ".wld")).generic_string();
    G3DWad* w = g3d_wad_open(iwad.c_str(), pwad.empty() ? nullptr : pwad.c_str());
    if (!w) { log("[Planta] no se puede abrir " + iwad + (pwad.empty() ? "" : " + " + pwad)); return false; }
    int ok = g3d_wad_export(w, mapa.c_str(), 0, dest.c_str());
    g3d_wad_close(w);
    if (!ok) { log("[Planta] no se pudo convertir " + mapa); return false; }
    log("[Planta] " + mapa + " convertido en " + dest + " (sus graficos en " + fs::path(dest).stem().string() + "_tex)");
    return abrir_mapa(dest);
}

// un mapa de Build (Duke Nukem 3D): un .map suelto (los graficos del juego en su carpeta: DUKE3D.GRP o TILES*.ART) o
// el .grp del juego (se elige el mapa en una ventana)
static bool es_build(const std::string& ruta) {
    std::string e = minusculas(fs::path(ruta).extension().string());
    return e == ".map" || e == ".grp";
}
// convierte el mapa en un .wld junto a su fichero (sus graficos en PNG en <nombre>_tex) y lo abre. datos: el .grp o
// el .map; mapa: su nombre en el GRP o la ruta del .map
static bool convertir_build(const std::string& datos, const std::string& mapa) {
    fs::path base = fs::path(datos);
    bool suelto = minusculas(base.extension().string()) == ".map";
    std::string dest = (base.parent_path() / (minusculas(base.stem().string()) + (suelto ? "" : "_" + minusculas(mapa)) + ".wld")).generic_string();
    G3DBuild* b = g3d_build_open(datos.c_str());
    if (!b) { log("[Planta] faltan los graficos del juego (DUKE3D.GRP o TILES*.ART y PALETTE.DAT) junto a " + datos); return false; }
    int ok = g3d_build_export(b, mapa.c_str(), 0, dest.c_str());
    g3d_build_close(b);
    if (!ok) { log("[Planta] no se pudo convertir " + mapa); return false; }
    log("[Planta] " + fs::path(mapa).filename().string() + " convertido en " + dest + " (sus graficos en " + fs::path(dest).stem().string() + "_tex)");
    return abrir_mapa(dest);
}
static void preparar_build(const std::string& ruta) {
    std::string abs = fs::absolute(ruta).generic_string();
    if (minusculas(fs::path(ruta).extension().string()) == ".map") { convertir_build(abs, abs); return; }
    S.build_grp = abs; S.build_mapas.clear(); S.build_mapa_i = 0;
    G3DBuild* b = g3d_build_open(abs.c_str());
    for (int i = 0; b && i < g3d_build_map_count(b); i++) S.build_mapas.push_back(g3d_build_map_name(b, i));
    g3d_build_close(b);
    if (S.build_mapas.empty()) { log("[Planta] no hay mapas en " + abs); return; }
    S.pedir_build = true;
}

static bool abrir_mapa(const std::string& ruta) {
    if (es_wad(ruta)) { preparar_wad(ruta); return true; }   // se elige el mapa en una ventana
    if (es_build(ruta)) { preparar_build(ruta); return true; }
    std::ifstream f(ruta, std::ios::binary);
    unsigned char cab[8] = { 0 };
    f.read((char*)cab, 8);
    G3DWldMap* m = g3d_wldmap_load(ruta.c_str(), 0.0f);
    if (!m) { log("[Planta] no es un .wld que se pueda leer: " + ruta); return false; }
    g3d_wldmap_free(S.map);
    S.map = m;
    S.path = fs::absolute(ruta).generic_string();
    S.de_div = cab[6] == 1;
    tras_cargar();
    /* sus graficos: los que dice el mapa, o un .fpg con su nombre al lado */
    std::string fp;
    if (m->fpg[0]) {
        fs::path p = m->fpg;
        fp = p.is_absolute() ? p.generic_string() : (fs::path(S.path).parent_path() / p).generic_string();
    } else {
        fs::path p = fs::path(S.path).replace_extension(".fpg");
        if (fs::exists(p)) fp = p.generic_string();
    }
    if (!fp.empty() && fs::exists(fp)) cargar_fpg(fp);
    log(std::string("[Planta] abierto ") + S.path + (S.de_div ? " (de DIV: al guardar pasa al formato nuevo)" : "") +
        ", " + std::to_string(m->nlayer) + " capa(s)");
    return true;
}

static bool guardar_en(const std::string& ruta) {
    if (!S.map) return false;
    std::string r = ruta;
    if (fs::path(r).extension() != ".wld") r += ".wld";
    if (!S.fpg_abs.empty()) {                     // la ruta del FPG, relativa al sitio nuevo
        std::error_code ec;
        std::string rel = fs::relative(S.fpg_abs, fs::path(fs::absolute(r)).parent_path(), ec).generic_string();
        std::string g = (!ec && rel.rfind("..", 0) != 0) ? rel : S.fpg_abs;
        if (g.size() < sizeof(S.map->fpg)) { memset(S.map->fpg, 0, sizeof(S.map->fpg)); strncpy(S.map->fpg, g.c_str(), sizeof(S.map->fpg) - 1); }
    }
    if (!g3d_wldmap_save(S.map, r.c_str())) { log("[Planta] no pude guardar " + r); return false; }
    S.path = fs::absolute(r).generic_string();
    S.de_div = false; S.cambiado = false;
    log("[Planta] guardado " + S.path);
    return true;
}

// ---------------------------------------------------------------------------
//  Operaciones (las usan el raton, los paneles y el guion de pruebas)
// ---------------------------------------------------------------------------
static int sector_en(int capa_i, double x, double z) {
    if (capa_i < 0 || capa_i >= (int)S.plans.size() || !S.plans[capa_i]) return -1;
    return g3d_wld_plan_sector_at(S.plans[capa_i], x, z);
}

static const char* texto_error(int e) {
    switch (e) {
        case G3D_WLDEDIT_TOO_SMALL:  return "hace falta un poligono de al menos tres puntos y con area";
        case G3D_WLDEDIT_SELF_CROSS: return "el contorno se cruza consigo mismo";
        case G3D_WLDEDIT_CROSSES:    return "las paredes se cruzarian con otras";
        case G3D_WLDEDIT_NO_LAYER:   return "hace falta una capa encima (escalera, ascensor) o debajo (hueco)";
        default:                     return "no se puede";
    }
}

/* la plantilla de un sector nuevo en la capa actual: en las capas de arriba el suelo es un forjado */
static G3DWldSector plantilla() {
    G3DWldSector s = S.nuevo;
    const G3DWldLayer* l = capa();
    bool arriba = false;
    if (l) for (int i = 0; i < S.map->nlayer; i++) if (S.map->layer[i].elevation < l->elevation) arriba = true;
    if (arriba && s.slab <= 0 && s.floor_tex) s.slab = 0.2f;
    return s;
}

static int op_sector(const std::vector<double>& xz, bool bloque) {
    if (!S.map || capa_bloqueada()) return -1;
    G3DWldSector s = plantilla();
    if (bloque) {
        s.floor_h = s.ceil_h = S.bloque_desde + S.bloque_alto;
        s.slab = S.bloque_alto; s.slab_tex = S.tex_pared; s.ceil_tex = 0;
        if (!s.floor_tex) s.floor_tex = S.tex_pared;
    }
    G3DWldWall w{}; w.top = w.mid = w.bot = S.tex_pared;
    apuntar();
    int r = g3d_wldedit_draw_sector(S.map, S.cur, xz.data(), (int)xz.size() / 2, &s, &w);
    if (r < 0) { S.deshacer.pop_back(); log(std::string("[Planta] ") + texto_error(r)); return r; }
    hecho();
    S.sel_sector = r; S.sel_pared = -1;
    S.estado = bloque ? "Bloque dibujado" : "Sector dibujado";
    return r;
}

/* una escalera en el rectangulo, hasta el suelo de la capa de encima (alli abre el hueco) */
static int op_escalera(double x0, double z0, double x1, double z1, int dir) {
    if (!S.map || capa_bloqueada()) return -1;
    G3DWldSector s = plantilla();
    G3DWldWall w{}; w.top = w.mid = w.bot = S.tex_pared;
    apuntar();
    int r = g3d_wldedit_stair(S.map, S.cur, x0, z0, x1, z1, dir, &s, &w);
    if (r < 0) { S.deshacer.pop_back(); log(std::string("[Planta] ") + texto_error(r)); return r; }
    hecho(); S.sel_sector = S.sel_pared = -1;
    log("[Planta] escalera de " + std::to_string(r) + " peldanos");
    return r;
}

/* el grafico de una puerta: las caras que tapan el hueco, las paredes entre ella y sus vecinos abiertos (su parte de
   arriba es lo que baja al cerrar). Devuelve el que tienen ahora (0 si no hay ninguna) */
static int grafico_puerta(G3DWldLayer* l, int sec, int code) {
    int ahora = 0;
    for (int i = 0; l && i < l->nwall; i++) {
        G3DWldWall& w = l->wall[i];
        if (w.front != sec && w.back != sec) continue;
        int o = w.front == sec ? w.back : w.front;
        if (o < 0 || o >= l->nsector || l->sector[o].ceil_h <= l->sector[o].floor_h) continue;
        if (!ahora) ahora = w.mid ? w.mid : w.top;
        if (code) w.top = w.mid = code;              // arriba: la puerta que baja; central: la hoja de una corredera
    }
    return ahora;
}

/* una etiqueta que no use ningun sector ni pared del mapa */
static int etiqueta_libre() {
    int t = 0;
    for (int i = 0; S.map && i < S.map->nlayer; i++) {
        const G3DWldLayer& l = S.map->layer[i];
        for (int k = 0; k < l.nsector; k++) t = std::max(t, l.sector[k].tag);
        for (int k = 0; k < l.nwall; k++) t = std::max(t, l.wall[k].tag);
    }
    return t + 1;
}

/* un ascensor cerrado en el rectangulo: hueco con paredes, puerta en cada planta y la cabina abajo, hasta la capa `arriba` (-1: la ultima) */
static int op_ascensor(double x0, double z0, double x1, double z1, int lado, int tag, int arriba) {
    if (!S.map || capa_bloqueada()) return -1;
    G3DWldWall w{}; w.top = w.mid = w.bot = S.tex_pared;
    if (tag <= 0) tag = etiqueta_libre();
    apuntar();
    int r = g3d_wldedit_lift(S.map, S.cur, arriba, x0, z0, x1, z1, lado, tag, S.asc_tex, &w);
    if (r < 0) {
        S.deshacer.pop_back();
        log(std::string("[Planta] ") + (r == G3D_WLDEDIT_TOO_SMALL ? "la cabina necesita al menos 1,1 x 1 m (las paredes van por fuera)" : texto_error(r)));
        return r;
    }
    hecho(); S.sel_sector = S.sel_pared = -1;
    log("[Planta] ascensor con etiqueta " + std::to_string(tag) + " (E en el juego: llamar / subir)");
    return tag;
}

/* un hueco en el suelo de esta capa (y el techo de la de abajo se abre) */
static int op_hueco(const std::vector<double>& xz) {
    if (!S.map || capa_bloqueada()) return -1;
    G3DWldWall w{}; w.top = w.mid = w.bot = S.tex_pared;
    apuntar();
    int r = g3d_wldedit_hole(S.map, S.cur, xz.data(), (int)xz.size() / 2, &w);
    if (r < 0) { S.deshacer.pop_back(); log(std::string("[Planta] ") + texto_error(r)); return r; }
    hecho(); S.sel_sector = S.sel_pared = -1;
    S.estado = "Hueco hecho";
    return r;
}

/* un codigo libre para una textura nueva del mapa (de 1000 en adelante, lejos de los del FPG) */
static int codigo_libre() {
    int c = 1000;
    while (g3d_wldmap_find_tex(S.map, c) || grafico(c)) c++;
    return c;
}
static int op_textura(int code, int kind, int first, int count, float fps, float alpha, const std::string& ruta) {
    if (!S.map) return -1;
    G3DWldTex t{}; t.code = code > 0 ? code : codigo_libre(); t.kind = kind; t.first = first; t.count = count; t.fps = fps; t.alpha = alpha;
    snprintf(t.path, sizeof t.path, "%s", ruta.c_str());
    apuntar();
    if (g3d_wldmap_set_tex(S.map, &t) < 0) { S.deshacer.pop_back(); return -1; }
    hecho();
    return t.code;
}

static void op_borrar_sector(int s) {
    if (!S.map || capa_bloqueada() || s < 0) return;
    apuntar();
    if (g3d_wldedit_delete_sector(S.map, S.cur, s) < 0) { S.deshacer.pop_back(); return; }
    hecho(); S.sel_sector = -1; S.sel_pared = -1;
    S.estado = "Sector borrado";
}

static void op_unir(int s, int en) {
    if (!S.map || capa_bloqueada() || s < 0 || en < 0 || s == en) return;
    apuntar();
    int r = g3d_wldedit_merge_sector(S.map, S.cur, s, en);
    if (r < 0) { S.deshacer.pop_back(); return; }
    hecho(); S.sel_sector = r;
    S.estado = "Sectores unidos";
}

static void op_partir(double x, double z, float radio) {
    G3DWldLayer* l = capa();
    if (!l || capa_bloqueada()) return;
    double px, pz;
    int w = g3d_wldedit_find_wall(l, x, z, radio, &px, &pz);
    if (w < 0) return;
    apuntar();
    g3d_wldedit_split_wall(l, w, px, pz);
    hecho();
    S.estado = "Pared partida";
}

static void op_pintar(double x, double z, float radio_pared) {
    G3DWldLayer* l = capa();
    if (!l || capa_bloqueada()) return;
    if (S.pinta_que == P_PARED) {
        int w = g3d_wldedit_find_wall(l, x, z, radio_pared, nullptr, nullptr);
        if (w < 0) return;
        apuntar();
        l->wall[w].top = l->wall[w].mid = l->wall[w].bot = S.pinta_cod;
        hecho(); S.sel_pared = w;
        return;
    }
    int s = sector_en(S.cur, x, z);
    if (s < 0) return;
    apuntar();
    G3DWldSector& sc = l->sector[s];
    if (S.pinta_que == P_SUELO) sc.floor_tex = S.pinta_cod;
    else if (S.pinta_que == P_TECHO) sc.ceil_tex = S.pinta_cod;
    else sc.slab_tex = S.pinta_cod;
    hecho(); S.sel_sector = s;
}

static int siguiente_bandera() {
    int n = 0;
    if (S.map) for (int i = 0; i < S.map->nlayer; i++)
        for (int k = 0; k < S.map->layer[i].nflag; k++) n = std::max(n, S.map->layer[i].flag[k].number + 1);
    return n;
}

static void op_bandera(int num, double x, double z) {
    G3DWldLayer* l = capa();
    if (!l || capa_bloqueada()) return;
    apuntar();
    S.sel_bandera = g3d_wldmap_add_flag(l, x, z, num);
    hecho();
}

static void op_quitar_bandera(int b) {
    G3DWldLayer* l = capa();
    if (!l || capa_bloqueada() || b < 0 || b >= l->nflag) return;
    apuntar();
    memmove(&l->flag[b], &l->flag[b + 1], (size_t)(l->nflag - b - 1) * sizeof(G3DWldFlag));
    l->nflag--;
    hecho(); S.sel_bandera = S.sel_objeto = -1;
}

// ---- objetos: modelos, luces, fuego, humo, zonas ----
static const char* NOMBRE_OBJ[] = { "?", "Modelo", "Luz", "Fuego", "Humo", "Zona", "Puerta", "Sonido" };

static void op_objeto(double x, double z) {
    G3DWldLayer* l = capa();
    if (!l || capa_bloqueada()) return;
    apuntar();
    G3DWldObject o = S.obj_nuevo; o.x = x; o.z = z;
    S.sel_objeto = g3d_wldmap_add_object(l, &o);
    hecho();
}

static void op_quitar_objeto(int i) {
    G3DWldLayer* l = capa();
    if (!l || capa_bloqueada() || i < 0 || i >= l->nobj) return;
    apuntar();
    g3d_wldmap_remove_object(l, i);
    hecho(); S.sel_objeto = -1;
}

/* los modelos (o los sonidos) que hay junto al mapa, con su ruta relativa a el */
static void buscar_modelos(bool sonidos = false) {
    std::vector<std::string>& lista = sonidos ? S.sonidos : S.modelos;
    lista.clear();
    std::error_code ec;
    fs::path d = dir_del_mapa();
    int n = 0;
    for (auto it = fs::recursive_directory_iterator(d, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator() && n < 2000; it.increment(ec), n++) {
        if (it.depth() > 3) { it.disable_recursion_pending(); continue; }
        if (!it->is_regular_file(ec)) continue;
        std::string e = it->path().extension().string();
        for (auto& c : e) c = (char)tolower((unsigned char)c);
        bool vale = sonidos ? (e == ".wav" || e == ".ogg") : (e == ".glb" || e == ".gltf" || e == ".obj" || e == ".fbx");
        if (vale) lista.push_back(fs::relative(it->path(), d, ec).generic_string());
    }
    std::sort(lista.begin(), lista.end());
}

/* un campo de un objeto, por su nombre (las ordenes del guion) */
static bool obj_campo(G3DWldObject& o, const std::string& c, const std::vector<std::string>& val) {
    if (val.empty()) return false;
    float f = (float)atof(val[0].c_str());
    if (c == "nombre") snprintf(o.name, sizeof o.name, "%s", val[0].c_str());
    else if (c == "ruta") snprintf(o.path, sizeof o.path, "%s", val[0].c_str());
    else if (c == "tag") o.tag = (int)f;
    else if (c == "y") o.y = f;
    else if (c == "giro") o.yaw = f;
    else if (c == "cabeceo") o.pitch = f;
    else if (c == "alabeo") o.roll = f;
    else if (c == "escala") { o.sx = f; o.sy = o.sz = 0; }
    else if (c == "ancho") o.sx = f;
    else if (c == "alto") o.sy = f;
    else if (c == "fondo") o.sz = f;
    else if (c == "color" && val.size() >= 3) { o.r = f; o.g = (float)atof(val[1].c_str()); o.b = (float)atof(val[2].c_str()); }
    else if (c == "p0" || c == "intensidad" || c == "tam") o.p0 = f;
    else if (c == "p1" || c == "alcance" || c == "cantidad") o.p1 = f;
    else if (c == "solido") o.flags = f != 0 ? o.flags | G3D_WLD_OBJ_SOLID : o.flags & ~G3D_WLD_OBJ_SOLID;
    else if (c == "sombra") o.flags = f != 0 ? o.flags | G3D_WLD_OBJ_SHADOW : o.flags & ~G3D_WLD_OBJ_SHADOW;
    else if (c == "foco") o.flags = f != 0 ? o.flags | G3D_WLD_OBJ_SPOT : o.flags & ~G3D_WLD_OBJ_SPOT;
    else if (c == "angulo") o.p0 = f;                       // una puerta: cuanto abre (grados)
    else if (c == "vel") o.p1 = f;                          // grados por segundo
    else if (c == "bisagra_der") o.flags = f != 0 ? o.flags | G3D_WLD_OBJ_HINGE_R : o.flags & ~G3D_WLD_OBJ_HINGE_R;
    else if (c == "auto") o.flags = f != 0 ? o.flags | G3D_WLD_OBJ_AUTO : o.flags & ~G3D_WLD_OBJ_AUTO;
    else if (c == "una_vez") o.flags = f != 0 ? o.flags | G3D_WLD_OBJ_ONCE : o.flags & ~G3D_WLD_OBJ_ONCE;
    else if (c == "mapa") snprintf(o.path, sizeof o.path, "%s", val[0].c_str());   // una salida: el mapa al que lleva
    else if (c == "accion") {                               // una zona: nada activar mensaje teleporte salida
        const std::string& a = val[0];
        o.action = a == "activar" ? G3D_WLD_ZONE_START : a == "mensaje" ? G3D_WLD_ZONE_MESSAGE :
                   a == "teleporte" ? G3D_WLD_ZONE_TELEPORT : a == "salida" ? G3D_WLD_ZONE_EXIT : (int)f;
    }
    else if (c == "objetivo") o.target = (int)f;            // la etiqueta o la bandera
    else if (c == "radio") o.p0 = f;                        // un sonido: hasta donde se oye (m)
    else if (c == "volumen") o.p1 = f;                      // 0..1
    else if (c == "bucle") o.flags = f != 0 ? o.flags | G3D_WLD_OBJ_LOOP : o.flags & ~G3D_WLD_OBJ_LOOP;
    else if (c == "texto") {                                // _ = espacio
        std::string t = val[0]; for (auto& ch : t) if (ch == '_') ch = ' ';
        snprintf(o.text, sizeof o.text, "%s", t.c_str());
    }
    else return false;
    return true;
}

static int tipo_objeto(const std::string& t) {
    if (t == "modelo") return G3D_WLD_OBJ_MODEL;
    if (t == "luz") return G3D_WLD_OBJ_LIGHT;
    if (t == "fuego") return G3D_WLD_OBJ_FIRE;
    if (t == "humo") return G3D_WLD_OBJ_SMOKE;
    if (t == "zona") return G3D_WLD_OBJ_ZONE;
    if (t == "puerta") return G3D_WLD_OBJ_DOOR;
    if (t == "sonido") return G3D_WLD_OBJ_SOUND;
    int k = atoi(t.c_str());
    return k >= 1 && k <= G3D_WLD_OBJ_KINDS ? k : 0;
}

/* el punto mas alto de una capa: la elevacion de la de encima por defecto */
static float techo_de_capa(int i) {
    const G3DWldLayer& l = S.map->layer[i];
    float top = 0.0f;
    for (int k = 0; k < l.nsector; k++) top = std::max(top, std::max(l.sector[k].ceil_h, l.sector[k].floor_h));
    return l.elevation + top;
}

/* las capas, de abajo arriba (el constructor y las comprobaciones cuentan con ese orden) */
static void ordenar_capas() {
    if (!S.map) return;
    for (int i = 1; i < S.map->nlayer; i++)
        for (int j = i; j > 0 && S.map->layer[j].elevation < S.map->layer[j - 1].elevation; j--) {
            g3d_wldedit_move_layer(S.map, j, j - 1);
            std::swap(S.visible[j], S.visible[j - 1]); std::swap(S.bloqueada[j], S.bloqueada[j - 1]);
            if (S.cur == j) S.cur = j - 1; else if (S.cur == j - 1) S.cur = j;
        }
}

static int op_capa_nueva(float elev, bool copiar, const std::string& nombre) {
    if (!S.map) return -1;
    apuntar();
    int i;
    if (copiar && capa()) {
        i = g3d_wldedit_copy_layer(S.map, S.cur, nombre.c_str(), elev);
        if (i >= 0) {                              // su suelo es ahora un forjado sobre la de abajo
            G3DWldLayer& l = S.map->layer[i];
            for (int k = 0; k < l.nsector; k++) if (l.sector[k].slab <= 0 && l.sector[k].floor_tex) l.sector[k].slab = 0.2f;
            l.nflag = 0;                           // las banderas no se copian (cada numero es uno)
        }
    } else {
        g3d_wldmap_add_layer(S.map, nombre.c_str(), elev);
        i = S.map->nlayer - 1;
    }
    if (i < 0) { S.deshacer.pop_back(); return -1; }
    S.visible.push_back(1); S.bloqueada.push_back(0);
    S.cur = i;
    ordenar_capas();
    hecho();
    S.sel_sector = S.sel_pared = S.sel_bandera = S.sel_objeto = -1;
    S.estado = "Capa nueva";
    return S.cur;
}

static void op_quitar_capa(int i) {
    if (!S.map || S.map->nlayer <= 1 || i < 0 || i >= S.map->nlayer) return;
    apuntar();
    g3d_wldedit_remove_layer(S.map, i);
    S.visible.erase(S.visible.begin() + i); S.bloqueada.erase(S.bloqueada.begin() + i);
    ajustar_vectores();
    hecho();
}

static void op_encuadrar() {
    if (!S.map) return;
    double x0 = 1e30, x1 = -1e30, z0 = 1e30, z1 = -1e30; float y0 = 1e30f, y1 = -1e30f;
    for (int i = 0; i < S.map->nlayer; i++) {
        const G3DWldLayer& l = S.map->layer[i];
        for (int k = 0; k < l.nvert; k++) {
            x0 = std::min(x0, l.vert[k].x); x1 = std::max(x1, l.vert[k].x);
            z0 = std::min(z0, l.vert[k].z); z1 = std::max(z1, l.vert[k].z);
        }
        y0 = std::min(y0, l.elevation); y1 = std::max(y1, techo_de_capa(i));
    }
    if (x0 > x1) { x0 = -5; x1 = 5; z0 = -5; z1 = 5; y0 = 0; y1 = 3; }
    S.ox = (x0 + x1) / 2; S.oz = (z0 + z1) / 2;
    double ext = std::max(x1 - x0, z1 - z0);
    S.zoom = (float)std::clamp(500.0 / std::max(ext, 1.0), 2.0, 400.0);
    if (S.host && S.host->cam_target) {
        S.host->cam_target[0] = (float)S.ox; S.host->cam_target[1] = (y0 + y1) * 0.5f; S.host->cam_target[2] = (float)S.oz;
        *S.host->cam_dist = (float)std::clamp(ext * 1.1, 6.0, 1500.0);
        *S.host->cam_pitch = 0.75f;
    }
}

// ---------------------------------------------------------------------------
//  Jugar: el mapa (tal como esta, sin guardarlo encima del tuyo) en BennuGD
// ---------------------------------------------------------------------------
static std::string guion_jugar(bool bgd3) {
    std::string s =
"// jugar.prg - lo genera el editor (modo Planta) para probar el mapa. Se puede borrar.\n"
"// W A S D / flechas: andar y girar.  SHIFT: correr.  ESPACIO: saltar.  F: volar.  TAB: siguiente bandera.  E: usar puerta/ascensor (dentro, 0-9: planta).  K: todas las llaves.  ESC: salir.\n"
"import \"libmod_gfx\";\nimport \"libmod_input\";\nimport \"libmod_misc\";\nimport \"libmod_sound\";\nimport \"libmod_3d\";\n\n"
"PROCESS main()\nPRIVATE\n"
"    int scene; int camera; int sun; int fpg; int level; int player; int sky; int i; int fly; int f_was; int tab_was; int e_was; int cur_flag; int mdx; int mdy; int lift; int panel;\n"
"    float yaw; float pitch; float px; float py; float pz; float vx; float vz; float walk; float fwd; float side; float sx; float sy; float sz;\n"
"    int level_ent; int body; int keys; int k_was; string mapa;\n"
"END\nBEGIN\n"
"    set_mode(1280, 720, MODE_WINDOW);\n    set_fps(60, 0);\n"
"    IF (argv[2] != \"-\")   // sin FPG (\"-\"): solo las texturas del propio mapa (PNG, como un mapa de Doom)\n"
"        fpg = fpg_load(argv[2]);\n"
"        IF (fpg < 0) say(\"no puedo abrir \" + argv[2]); exit(); END\n"
"    END\n"
"    scene = g3d_scene_create(\"wld\"); g3d_scene_set_active(scene);\n"
"    level = g3d_load_wld(argv[1], fpg, 0.025);\n"
"    IF (level <= 0) say(\"no puedo abrir \" + argv[1]); exit(); END\n"
"    level_ent = g3d_model_spawn(scene, level, 0.0, 0.0, 0.0, 0.0, 0.0);\n"
"    body = g3d_collider_add_model(level, 0.0, 0.0, 0.0, 1.0);\n"
"    g3d_wld_objects(scene);   // sus modelos, luces, fuegos y humo\n"
"    camera = g3d_camera_create(); g3d_camera_set_active(camera);\n"
"    g3d_camera_set_fov(camera, 75.0); g3d_camera_set_clip(camera, 0.05, 2000.0);\n"
"    g3d_sky_set_gradient(0.30, 0.45, 0.75, 0.80, 0.85, 0.95); g3d_sky_enable(1);\n"
"    sky = g3d_wld_sky_texture(fpg); IF (sky > 0) g3d_sky_set_texture(sky); END\n"
"    g3d_set_ambient_light(0.45, 0.45, 0.50, 1.0);\n"
"    g3d_wld_lights(4.0, 0.0, 0.0, 0.0);\n"
"    sun = g3d_light_create(G3D_LIGHT_DIRECTIONAL, 1.0, 0.95, 0.85);\n"
"    g3d_light_set_direction(sun, -0.4, -1.0, -0.3); g3d_light_set_intensity(sun, 1.4);\n"
"    // donde se empieza: lo que dice el editor (x, altura de la capa, z)\n"
"    sx = atof(argv[3]); sy = atof(argv[4]); sz = atof(argv[5]); yaw = atof(argv[6]);\n"
"    px = sx; pz = sz; py = g3d_wld_floor_at(sx, sy, sz);\n"
"    IF (py < -1000.0) py = sy; END\n"
"    player = g3d_char_create(px, py + 0.05, pz, 0.30, 1.75);\n"
"    pista(player, 1280, 720);\n"
"    zona(player, 1280, 720);\n"
"    liquido(player, 1280, 720);\n"
"    sonidos();\n";
    if (bgd3) s += "    mouse_set_relative(1);\n";
    s +=
"    WHILE (NOT key(_ESC))\n"
"        IF (g3d_wld_leaving())   // una zona de salida: el mapa que dice (de la carpeta de este)\n"
"            mapa = g3d_wld_next_map();\n"
"            IF (mapa == \"\") say(\"la salida no dice a que mapa\"); g3d_wld_arrive(0);\n"
"            ELSE\n"
"                IF (find(mapa, \"/\") != 0 AND find(mapa, \":\") != 1) mapa = g3d_wld_dir() + mapa; END\n"
"                IF (find(lcase(mapa), \".wld\") < 0) mapa = mapa + \".wld\"; END\n"
"                g3d_rigidbody_destroy(body); g3d_model_despawn(level_ent);\n"
"                g3d_wld_unload(level);   // el mapa de antes, fuera de la memoria\n"
"                level = g3d_load_wld(mapa, fpg, 0.025);\n"
"                IF (level <= 0) say(\"no puedo abrir \" + mapa); exit(); END\n"
"                level_ent = g3d_model_spawn(scene, level, 0.0, 0.0, 0.0, 0.0, 0.0);\n"
"                body = g3d_collider_add_model(level, 0.0, 0.0, 0.0, 1.0);\n"
"                g3d_wld_objects(scene);\n"
"                sky = g3d_wld_sky_texture(fpg); IF (sky > 0) g3d_sky_set_texture(sky); END\n"
"                g3d_wld_arrive(player);   // en su bandera\n"
"                px = g3d_char_x(player); py = g3d_char_y(player); pz = g3d_char_z(player);\n"
"            END\n"
"        END\n"
"        IF (key(_K) AND NOT k_was) keys = 7 - keys; g3d_map_keys(keys); say(\"llaves: \" + keys); END\n        k_was = key(_K);\n"
"        IF (key(_LEFT))  yaw += 2.2; END\n        IF (key(_RIGHT)) yaw -= 2.2; END\n"
"        IF (key(_UP))    pitch += 1.5; END\n        IF (key(_DOWN))  pitch -= 1.5; END\n";
    if (bgd3) s +=
"        mouse_get_motion(&mdx, &mdy);\n"
"        IF (i > 2) yaw -= mdx * 0.12; pitch -= mdy * 0.12; END\n"
"        i++;\n";
    s +=
"        IF (pitch > 85.0) pitch = 85.0; END\n        IF (pitch < -85.0) pitch = -85.0; END\n"
"        fwd = 0.0; side = 0.0;\n"
"        IF (key(_W)) fwd += 1.0; END\n        IF (key(_S)) fwd -= 1.0; END\n"
"        IF (key(_A)) side += 1.0; END\n        IF (key(_D)) side -= 1.0; END\n"
"        walk = 6.0; IF (key(_L_SHIFT) OR key(_R_SHIFT)) walk = 11.0; END\n"
"        vx = (sin(yaw * 1000.0) * fwd + cos(yaw * 1000.0) * side) * walk;\n"
"        vz = (cos(yaw * 1000.0) * fwd - sin(yaw * 1000.0) * side) * walk;\n"
"        IF (key(_F) AND NOT f_was) fly = NOT fly; END\n        f_was = key(_F);\n"
"        IF (key(_TAB) AND NOT tab_was)\n"
"            FOR (cur_flag = cur_flag + 1; cur_flag < 1000; cur_flag++)\n"
"                IF (g3d_wld_flag_x(cur_flag) != 0.0 OR g3d_wld_flag_z(cur_flag) != 0.0) BREAK; END\n"
"            END\n"
"            IF (cur_flag >= 1000) cur_flag = -1;\n"
"            ELSE px = g3d_wld_flag_x(cur_flag); py = g3d_wld_flag_y(cur_flag); pz = g3d_wld_flag_z(cur_flag);\n"
"                 g3d_char_set_position(player, px, py + 0.05, pz); END\n"
"        END\n        tab_was = key(_TAB);\n"
"        IF (key(_E) AND NOT e_was) g3d_wld_use(px, py, pz, 1.5); END\n        e_was = key(_E);\n"
"        lift = g3d_wld_lift_at(px, py, pz);\n"
"        IF (lift >= 0 AND NOT exists(panel)) panel = botonera(lift, player, 1280, 720); END\n"
"        IF (fly)\n"
"            px += vx / 60.0; pz += vz / 60.0;\n"
"            IF (key(_SPACE)) py += 0.1; END\n            IF (key(_C)) py -= 0.1; END\n"
"            g3d_char_set_position(player, px, py, pz);\n"
"        ELSE\n"
"            g3d_char_move(player, vx, vz);\n"
"            IF (key(_SPACE) AND g3d_char_grounded(player)) g3d_char_jump(player, 5.0); END\n"
"            IF (key(_SPACE) AND nadando(px, py, pz)) g3d_char_jump(player, 2.5); END   // en el agua: brazada hacia arriba\n"
"            g3d_char_update(player, 1.0 / 60.0);\n"
"            px = g3d_char_x(player); py = g3d_char_y(player); pz = g3d_char_z(player);\n"
"        END\n"
"        g3d_camera_set_position(camera, px, py + 1.5, pz);\n"
"        g3d_camera_look_at(camera, px + sin(yaw * 1000.0) * cos(pitch * 1000.0), py + 1.5 + sin(pitch * 1000.0),\n"
"                           pz + cos(yaw * 1000.0) * cos(pitch * 1000.0), 0.0, 1.0, 0.0);\n"
"        FRAME;\n"
"    END\n"
"    exit();\n"
"END\n\n"
R"BGD(// ---- the panel of a lift and the hints ---------------------------------------------------------------------

// a piece of the panel on the screen
PROCESS pieza(graph, x, y, z, size)
BEGIN
    LOOP FRAME; END
END

// a round button: a metal ring and its face (lit: amber)
FUNCTION boton_grafico(int lit)
PRIVATE int g;
BEGIN
    g = map_new(56, 56);
    drawing_map(0, g);
    drawing_color(rgb(175, 178, 185)); draw_circle_filled(28, 28, 27);
    IF (lit) drawing_color(rgb(255, 176, 40)); ELSE drawing_color(rgb(45, 47, 52)); END
    draw_circle_filled(28, 28, 21);
    drawing_map(0, 0);
    return g;
END

// the panel of the lift with tag `tag`, while the character `pl` is inside: a display with its floor and where it
// goes, a button per floor (0 at the bottom), lit while called. Keys 0-9 press them.
PROCESS botonera(int tag, int pl, int sw, int sh)
PRIVATE
    int n; int i; int k; float u; int cx; int cy; int top; int calls; int fl; int dr; int last_fl; int last_dr;
    int g_on; int g_off; int g_plate; int g_disp; int g_num; int g_arrow; int g_hint;
    int p_num; int p_arrow; int btn[9]; int lbl_g[9]; int k_was[9]; int teclas[9];
    int mine[29]; int nmine;                 // its pieces on the screen: only these go when it goes
END
BEGIN
    teclas[0] = _0; teclas[1] = _1; teclas[2] = _2; teclas[3] = _3; teclas[4] = _4;
    teclas[5] = _5; teclas[6] = _6; teclas[7] = _7; teclas[8] = _8; teclas[9] = _9;
    n = g3d_wld_lift_stops(tag); IF (n > 10) n = 10; END
    u = sh / 720.0;
    cx = sw - 90 * u; cy = sh / 2;
    top = cy - (130 + n * 62) * u / 2;
    g_on = boton_grafico(1); g_off = boton_grafico(0);
    g_plate = map_new(120, 130 + n * 62); map_clear(0, g_plate, rgb(92, 95, 102));
    g_disp = map_new(96, 56); map_clear(0, g_disp, rgb(12, 12, 14));
    g_hint = write_in_map(0, "0-9", 4);
    mine[nmine++] = pieza(g_plate, cx, cy, -100, 100 * u);
    mine[nmine++] = pieza(g_disp, cx, top + 40 * u, -101, 100 * u);
    p_num = pieza(0, cx - 12 * u, top + 40 * u, -102, 400 * u); mine[nmine++] = p_num;
    p_arrow = pieza(0, cx + 26 * u, top + 40 * u, -102, 300 * u); mine[nmine++] = p_arrow;
    mine[nmine++] = pieza(g_hint, cx, top + (100 + n * 62) * u, -102, 200 * u);
    FOR (i = 0; i < n; i++)
        k = top + (100 + (n - 1 - i) * 62) * u - 4 * u;
        btn[i] = pieza(g_off, cx, k, -101, 100 * u); mine[nmine++] = btn[i];
        lbl_g[i] = write_in_map(0, "" + i, 4);
        mine[nmine++] = pieza(lbl_g[i], cx, k, -102, 300 * u);
    END
    last_fl = -1; last_dr = 99;
    WHILE (g3d_wld_lift_at(g3d_char_x(pl), g3d_char_y(pl), g3d_char_z(pl)) == tag)
        calls = g3d_wld_lift_calls(tag);
        FOR (i = 0; i < n; i++)
            IF (calls & (1 << i)) btn[i].graph = g_on; ELSE btn[i].graph = g_off; END
        END
        FOR (i = 0; i < 10; i++)
            k = key(teclas[i]);
            IF (k AND NOT k_was[i] AND i < n) g3d_wld_lift_call(tag, i); END
            k_was[i] = k;
        END
        fl = g3d_wld_lift_floor(tag); dr = g3d_wld_lift_dir(tag);
        IF (fl != last_fl)
            IF (g_num) map_del(0, g_num); END
            g_num = write_in_map(0, "" + fl, 4); p_num.graph = g_num; last_fl = fl;
        END
        IF (dr != last_dr)
            IF (g_arrow) map_del(0, g_arrow); g_arrow = 0; END
            IF (dr > 0) g_arrow = write_in_map(0, "^", 4); END
            IF (dr < 0) g_arrow = write_in_map(0, "v", 4); END
            p_arrow.graph = g_arrow; last_dr = dr;
        END
        FRAME;
    END
    FOR (i = 0; i < nmine; i++) signal(mine[i], s_kill); END
    map_del(0, g_on); map_del(0, g_off); map_del(0, g_plate); map_del(0, g_disp); map_del(0, g_hint);
    IF (g_num) map_del(0, g_num); END
    IF (g_arrow) map_del(0, g_arrow); END
    FOR (i = 0; i < n; i++) map_del(0, lbl_g[i]); END
END

// what E would do there, at the bottom of the screen
PROCESS pista(int pl, int sw, int sh)
PRIVATE int kind; int last; int g[7]; int back; int fondo; float u; int k;
BEGIN
    u = sh / 720.0;
    g[0] = write_in_map(0, "E: abrir la puerta", 4);
    g[1] = write_in_map(0, "E: cerrar la puerta", 4);
    g[2] = write_in_map(0, "E: mover la plataforma", 4);
    g[3] = write_in_map(0, "E: llamar al ascensor", 4);
    g[4] = write_in_map(0, "E: siguiente planta   0-9: elegir", 4);
    g[5] = write_in_map(0, "E: pulsar el interruptor", 4);
    back = map_new(300, 22); map_clear(0, back, rgb(10, 10, 12));
    x = sw / 2; y = sh - 60 * u; z = -100; size = 200 * u;
    fondo = pieza(0, x, y, -99, 100 * u);
    fondo.alpha = 170;
    last = -1;
    LOOP
        kind = g3d_wld_usable(g3d_char_x(pl), g3d_char_y(pl), g3d_char_z(pl), 1.5);
        IF (kind != last)
            IF (kind == G3D_WLD_USABLE_LOCKED)                     // a door with a key: which one (K: all keys)
                k = g3d_map_locked();
                IF (g[6]) map_unload(0, g[6]); END
                IF (k & G3D_KEY_RED) g[6] = write_in_map(0, "Hace falta la llave roja   (K: todas las llaves)", 4);
                ELSEIF (k & G3D_KEY_YELLOW) g[6] = write_in_map(0, "Hace falta la llave amarilla   (K: todas las llaves)", 4);
                ELSE g[6] = write_in_map(0, "Hace falta la llave azul   (K: todas las llaves)", 4);
                END
            END
            IF (kind > 0 AND kind <= 7) graph = g[kind - 1]; fondo.graph = back; ELSE graph = 0; fondo.graph = 0; END
            last = kind;
        END
        FRAME;
    END
END
// ---- liquids: in water or acid you swim (the engine does it); lava and acid say so ---------------------------
FUNCTION nadando(float fx, float fy, float fz)
PRIVATE int k;
BEGIN
    k = g3d_wld_liquid_at(fx, fy + 0.9, fz);
    return k == G3D_WLD_LIQUID_WATER OR k == G3D_WLD_LIQUID_ACID;
END

PROCESS liquido(int pl, int sw, int sh)
PRIVATE int k; int last; int txt;
BEGIN
    last = 0;
    LOOP
        k = g3d_wld_liquid_at(g3d_char_x(pl), g3d_char_y(pl) + 0.1, g3d_char_z(pl));
        IF (k != last)
            IF (txt) write_delete(txt); txt = 0; END
            IF (k == G3D_WLD_LIQUID_LAVA) txt = write(0, sw / 2, sh - 120, 4, "LAVA: te quemas"); END
            IF (k == G3D_WLD_LIQUID_ACID) txt = write(0, sw / 2, sh - 120, 4, "ACIDO: te quemas"); END
            last = k;
        END
        FRAME;
    END
END

// ---- the sounds of the map: the engine says how loud (G3D_WLD_SOUND_GAIN) and where (_PAN), here they play -----
FUNCTION sonido_ajusta(int ch, int i)
PRIVATE float pn;
BEGIN
    pn = g3d_wld_sound_pan(i);
    channel_set_volume(ch, g3d_wld_sound_gain(i) * 128.0);
    IF (pn < 0.0) set_panning(ch, 255, (1.0 + pn) * 255.0); ELSE set_panning(ch, (1.0 - pn) * 255.0, 255); END
    return 0;
END

PROCESS sonidos()
PRIVATE int n; int i; int k; int snd[255]; int lch[255]; int och[255];
BEGIN
    n = g3d_wld_object_count(); IF (n > 256) n = 256; END
    FOR (i = 0; i < n; i++)
        lch[i] = -1; och[i] = -1; snd[i] = 0;
        IF (g3d_wld_object_kind(i) == G3D_WLD_OBJ_SOUND) snd[i] = sound_load(g3d_wld_object_path(i)); END
    END
    LOOP
        k = g3d_wld_sound_next();                       // once: something with its tag started to move
        WHILE (k >= 0)
            IF (k < n AND snd[k]) och[k] = sound_play(snd[k], 0); IF (och[k] >= 0) sonido_ajusta(och[k], k); END END
            k = g3d_wld_sound_next();
        END
        FOR (i = 0; i < n; i++)
            IF (NOT snd[i]) CONTINUE; END
            IF (g3d_wld_sound_active(i) AND g3d_wld_sound_gain(i) > 0.005)   // loops: while they sound
                IF (lch[i] < 0) lch[i] = sound_play(snd[i], -1); END
                IF (lch[i] >= 0) sonido_ajusta(lch[i], i); END
            ELSE
                IF (lch[i] >= 0) sound_stop(lch[i]); lch[i] = -1; END
            END
            IF (och[i] >= 0)
                IF (sound_is_playing(och[i])) sonido_ajusta(och[i], i); ELSE och[i] = -1; END
            END
        END
        FRAME;
    END
END

// ---- the zone of the map the player is in (G3D_WLD_ZONE_AT): its name at the top ----------------------------
PROCESS zona(int pl, int sw, int sh)
PRIVATE int zn; int last; int txt; string nom;
BEGIN
    last = -1; txt = 0;
    LOOP
        zn = g3d_wld_zone_at(g3d_char_x(pl), g3d_char_y(pl), g3d_char_z(pl));
        IF (zn != last)
            IF (txt) write_delete(txt); txt = 0; END
            IF (zn >= 0)
                IF (g3d_wld_object_action(zn) == G3D_WLD_ZONE_MESSAGE)   // a zone with a message: the message
                    txt = write(0, sw / 2, sh / 3, 4, g3d_wld_object_text(zn));
                ELSE
                    nom = g3d_wld_object_name(zn);
                    IF (nom == "") nom = "zona " + itoa(g3d_wld_object_tag(zn)); END
                    txt = write(0, sw / 2, 24, 4, "- " + nom + " -");
                END
            END
            last = zn;
        END
        FRAME;
    END
END
)BGD";
    return s;
}

static std::string comillas(const std::string& s) { return "\"" + s + "\""; }

static void jugar(bool bgd3, double x, double y, double z, double yaw) {
    if (!S.map) return;
    const std::string bin = bgd3 ? S.host->bgd3_bin : S.host->bgd2_bin;
    if (bin.empty()) { log(std::string("[Planta] no encuentro ") + (bgd3 ? "BennuGD3 (bgd3c/bgd3i)" : "BennuGD2 (bgdc/bgdi)")); return; }
    if (S.fpg_abs.empty()) {                      // sin FPG: vale si el mapa trae sus texturas (un mapa de Doom: PNG)
        int faltan = 0;
        auto mira = [&](int c) { if (c > 0 && !g3d_wldmap_find_tex(S.map, c)) faltan++; };
        for (int li = 0; li < S.map->nlayer; li++) {
            const G3DWldLayer& l = S.map->layer[li];
            for (int k = 0; k < l.nsector; k++) { mira(l.sector[k].floor_tex); mira(l.sector[k].ceil_tex); mira(l.sector[k].slab_tex); }
            for (int k = 0; k < l.nwall; k++) { mira(l.wall[k].top); mira(l.wall[k].mid); mira(l.wall[k].bot);
                                                mira(l.wall[k].btop); mira(l.wall[k].bmid); mira(l.wall[k].bbot); }
        }
        if (S.map->ntex == 0 && faltan) { log("[Planta] elige antes el FPG con los graficos (panel Texturas)"); return; }
        if (faltan) log("[Planta] sin FPG: " + std::to_string(faltan) + " superficies usan graficos que el mapa no trae (saldran sin textura)");
    }
    std::error_code ec;
    fs::path dir = fs::temp_directory_path(ec) / "editor3d_planta";
    fs::create_directories(dir, ec);
    std::string mapa = (dir / "mapa.wld").generic_string();
    /* los archivos de los objetos (modelos, sonidos) estan junto al mapa de verdad: en la copia van con su ruta entera */
    std::vector<std::pair<char*, std::string>> rutas;
    for (int li = 0; li < S.map->nlayer; li++)
        for (int k = 0; k < S.map->layer[li].nobj; k++) {
            G3DWldObject& o = S.map->layer[li].obj[k];
            if (!o.path[0] || fs::path(o.path).is_absolute()) continue;
            std::string a = (fs::path(dir_del_mapa()) / o.path).generic_string();
            if (a.size() >= sizeof o.path) {             // no cabe: el archivo va con el mapa
                fs::path b = dir / o.path; fs::create_directories(b.parent_path(), ec);
                fs::copy_file(a, b, fs::copy_options::overwrite_existing, ec);
                continue;
            }
            rutas.push_back({ o.path, o.path });
            snprintf(o.path, sizeof o.path, "%s", a.c_str());
        }
    bool guardado = g3d_wldmap_save(S.map, mapa.c_str());
    for (auto& r : rutas) snprintf(r.first, sizeof(((G3DWldObject*)0)->path), "%s", r.second.c_str());
    if (!guardado) { log("[Planta] no pude escribir " + mapa); return; }
    for (int i = 0; i < S.map->ntex; i++) {         // las imagenes con ruta relativa van con el mapa
        const G3DWldTex& t = S.map->tex[i];
        if (t.kind != G3D_WLD_TEX_PNG || !t.path[0] || fs::path(t.path).is_absolute()) continue;
        fs::path a = fs::path(dir_del_mapa()) / t.path, b = dir / t.path;
        fs::create_directories(b.parent_path(), ec);
        fs::copy_file(a, b, fs::copy_options::overwrite_existing, ec);
    }
    { std::ofstream f(dir / "jugar.prg"); f << guion_jugar(bgd3); }
    char args[256];
    snprintf(args, sizeof args, " %s %s %.3f %.3f %.3f %.1f", comillas(mapa).c_str(), S.fpg_abs.empty() ? "-" : comillas(S.fpg_abs).c_str(), x, y, z, yaw);
#ifdef _WIN32
    const char* exe = ".exe";
#else
    const char* exe = "";
#endif
    std::string comp = (fs::path(bin) / (std::string(bgd3 ? "bgd3c" : "bgdc") + exe)).generic_string();
    std::string intr = (fs::path(bin) / (std::string(bgd3 ? "bgd3i" : "bgdi") + exe)).generic_string();
    std::string dcb = bgd3 ? "jugar.dcb3" : "jugar.dcb";
    std::string slog = (dir / "jugar.log").generic_string();
#ifdef _WIN32
    std::string cmd = "cd /d " + comillas(dir.generic_string()) + " && " + comillas(comp) + " jugar.prg 2>&1";
    std::string sal; FILE* p = _popen(("\"" + cmd + "\"").c_str(), "r");
    int rc = -1;
    if (p) { char b[512]; size_t n; while ((n = fread(b, 1, sizeof b - 1, p)) > 0) { b[n] = 0; sal += b; } rc = _pclose(p); }
    if (S.host->log) S.host->log(sal);
    if (rc != 0) { log("[Planta] no compilo jugar.prg"); return; }
    std::string run = "start \"\" /D " + comillas(dir.generic_string()) + " " + comillas(intr) + " " + dcb + args;
    system(run.c_str());
#else
    std::string env = "LD_LIBRARY_PATH=" + comillas(bin) + ":$LD_LIBRARY_PATH PATH=" + comillas(bin) + ":$PATH ";
    if (bgd3) {                                   // Vulkan: los shaders se compilan a SPIR-V con la herramienta del motor
        fs::path raiz = fs::path(bin).parent_path().parent_path().parent_path();   // .../BennuGD3/build/<plat>/bin
        fs::path g2s = raiz / "bgdmodules/libmod_3d/src/tools/rhi_vk/glsl2spv.py";
        if (fs::exists(g2s)) env += "G3D_GLSL2SPV=" + comillas(g2s.generic_string()) + " ";
        env += "G3D_SPV_DIR=" + comillas((dir / "spv").generic_string()) + " ";
        if (getenv("SDL_AUDIODRIVER")) env += std::string("SDL_AUDIODRIVER=") + getenv("SDL_AUDIODRIVER") + " ";
    }
    std::string cmd = "cd " + comillas(dir.generic_string()) + " && " + env + comillas(comp) + " jugar.prg 2>&1";
    std::string sal; FILE* p = popen(cmd.c_str(), "r");
    int rc = -1;
    if (p) { char b[512]; size_t n; while ((n = fread(b, 1, sizeof b - 1, p)) > 0) { b[n] = 0; sal += b; } rc = pclose(p); }
    if (rc != 0) { if (S.host->log) S.host->log(sal); log("[Planta] no compilo jugar.prg"); return; }
    std::string run = "cd " + comillas(dir.generic_string()) + " && " + env + comillas(intr) + " " + dcb + args +
                      " > " + comillas(slog) + " 2>&1 &";
    if (system(run.c_str()) == -1) { log("[Planta] no pude lanzar el juego"); return; }
#endif
    log(std::string("[Planta] jugando con ") + (bgd3 ? "BennuGD3" : "BennuGD2") + " (salida en " + slog + ")");
}

/* donde empezar a jugar: lo que mira el visor 3D, a la altura de la capa en la que trabajas */
static void jugar_aqui(bool bgd3) {
    double x = S.ox, z = S.oz, y = 0.0, yaw = 0.0;
    if (S.host && S.host->cam_target) {
        x = S.host->cam_target[0]; z = S.host->cam_target[2];
        yaw = (*S.host->cam_yaw) * 57.29578 + 180.0;
    }
    if (capa()) y = capa()->elevation + 1.0;
    jugar(bgd3, x, y, z, yaw);
}

// ---------------------------------------------------------------------------
//  Guion de pruebas: EDITOR_PLANTA_GUION=archivo (una orden por linea)
//  Hace lo mismo que el raton y los paneles, para probar sin manos.
// ---------------------------------------------------------------------------
// ---- rampas -------------------------------------------------------------------------------------------------
// hasta donde llega un sector hacia atras (lo) y hacia delante (hi) en la direccion dir (grados; 0 = +z, 90 = +x)
static bool sector_rango(const G3DWldLayer* l, int sc, float dir, double* lo, double* hi) {
    double a = dir * M_PI / 180.0, ux = std::sin(a), uz = std::cos(a);
    *lo = 1e30; *hi = -1e30;
    for (int k = 0; k < l->nwall; k++) {
        const G3DWldWall& w = l->wall[k];
        if ((w.front != sc && w.back != sc) || w.v0 < 0 || w.v0 >= l->nvert || w.v1 < 0 || w.v1 >= l->nvert) continue;
        for (int t = 0; t < 2; t++) {
            const G3DWldVertex& v = l->vert[t ? w.v1 : w.v0];
            double d = v.x * ux + v.z * uz;
            *lo = std::min(*lo, d); *hi = std::max(*hi, d);
        }
    }
    return *hi - *lo > 1e-6;
}
// la altura del suelo de un sector en un punto (con su rampa, como la construye el motor)
static double suelo_en(const G3DWldLayer* l, int sc, double x, double z) {
    const G3DWldSector& s = l->sector[sc];
    double lo, hi;
    if (!(s.slope & G3D_WLD_SLOPE_FLOOR) || (s.move & G3D_WLD_MOVE_KIND) || !sector_rango(l, sc, s.slope_dir, &lo, &hi)) return s.floor_h;
    double a = s.slope_dir * M_PI / 180.0, d = x * std::sin(a) + z * std::cos(a);
    return s.floor_h + (s.floor_to - s.floor_h) * (d - lo) / (hi - lo);
}
// el suelo de la rampa empieza a la altura del sector que toca su extremo de atras y acaba a la del de delante
static bool rampa_ajustar(G3DWldLayer* l, int sc) {
    if (!l || sc < 0 || sc >= l->nsector) return false;
    G3DWldSector& s = l->sector[sc];
    double lo, hi;
    if (!sector_rango(l, sc, s.slope_dir, &lo, &hi)) return false;
    double a = s.slope_dir * M_PI / 180.0, ux = std::sin(a), uz = std::cos(a), eps = std::max(0.02, (hi - lo) * 0.01);
    int atras = -1, delante = -1; double ha = 0, hd = 0;
    for (int k = 0; k < l->nwall; k++) {
        const G3DWldWall& w = l->wall[k];
        if ((w.front != sc && w.back != sc) || w.front < 0 || w.back < 0 || w.front == w.back) continue;
        int otro = w.front == sc ? w.back : w.front;
        const G3DWldVertex &p = l->vert[w.v0], &q = l->vert[w.v1];
        double dp = p.x * ux + p.z * uz, dq = q.x * ux + q.z * uz, mx = (p.x + q.x) / 2, mz = (p.z + q.z) / 2;
        if (std::fabs(dp - lo) < eps && std::fabs(dq - lo) < eps && atras < 0) { atras = otro; ha = suelo_en(l, otro, mx, mz); }
        if (std::fabs(dp - hi) < eps && std::fabs(dq - hi) < eps && delante < 0) { delante = otro; hd = suelo_en(l, otro, mx, mz); }
    }
    if (atras < 0 && delante < 0) { log("Rampa: no hay sectores en sus extremos (en esta capa)"); return false; }
    if (atras >= 0) s.floor_h = (float)ha;
    if (delante >= 0) s.floor_to = (float)hd;
    s.slope |= G3D_WLD_SLOPE_FLOOR;
    log("Rampa: de " + std::to_string(s.floor_h).substr(0, 5) + " a " + std::to_string(s.floor_to).substr(0, 5) + " m");
    return true;
}

static void guion_paso() {
    if (!S.guion_leido) {
        S.guion_leido = true;
        const char* g = getenv("EDITOR_PLANTA_GUION");
        if (!g) return;
        std::ifstream f(g); std::string l;
        while (std::getline(f, l)) if (!l.empty() && l[0] != '#') S.guion.push_back(l);
        log(std::string("[Planta] guion ") + g + ": " + std::to_string(S.guion.size()) + " ordenes");
    }
    if (S.guion_espera > 0) { S.guion_espera--; return; }
    if (S.guion_i >= S.guion.size()) return;
    std::istringstream in(S.guion[S.guion_i++]);
    std::string o; in >> o;
    std::vector<double> v; std::string palabra; std::vector<std::string> pal;
    while (in >> palabra) { pal.push_back(palabra); char* fin; double d = strtod(palabra.c_str(), &fin); if (*fin == 0) v.push_back(d); }
    if (S.host && S.host->log) S.host->log("[guion] " + S.guion[S.guion_i - 1] + "\n");
    if (o == "nuevo") nuevo_mapa();
    else if (o == "abrir" && !pal.empty()) abrir_mapa(pal[0]);
    else if (o == "abrir_wad" && pal.size() >= 3) convertir_wad(pal[0], pal[1] == "-" ? "" : pal[1], pal[2]);   // iwad pwad|- mapa
    else if (o == "abrir_build" && pal.size() >= 2) convertir_build(pal[0], pal[1]);   // grp|map mapa
    else if (o == "fpg" && !pal.empty()) cargar_fpg(pal[0]);
    else if (o == "guardar" && !pal.empty()) guardar_en(pal[0]);
    else if (o == "plantilla" && v.size() >= 7) {      // suelo techo tsuelo ttecho losa tlosa tpared
        S.nuevo.floor_h = (float)v[0]; S.nuevo.ceil_h = (float)v[1]; S.nuevo.floor_tex = (int)v[2]; S.nuevo.ceil_tex = (int)v[3];
        S.nuevo.slab = (float)v[4]; S.nuevo.slab_tex = (int)v[5]; S.tex_pared = (int)v[6];
    }
    else if (o == "sector") op_sector(v, false);
    else if (o == "bloque" && v.size() >= 2) { S.bloque_alto = (float)v[0]; S.bloque_desde = (float)v[1]; op_sector(std::vector<double>(v.begin() + 2, v.end()), true); }
    else if (o == "capa_nueva" && v.size() >= 2) op_capa_nueva((float)v[0], v[1] != 0, pal.size() > 2 ? pal[2] : "Planta");
    else if (o == "capa" && !v.empty()) { S.cur = std::clamp((int)v[0], 0, S.map->nlayer - 1); }
    else if (o == "prop" && v.size() >= 2 && pal.size() >= 4) {   // x z campo valor
        G3DWldLayer* l = capa(); int s = sector_en(S.cur, v[0], v[1]);
        if (l && s >= 0) {
            apuntar(); G3DWldSector& sc = l->sector[s]; float val = (float)atof(pal[3].c_str());
            if (pal[2] == "suelo") sc.floor_h = val; else if (pal[2] == "techo") sc.ceil_h = val;
            else if (pal[2] == "tsuelo") sc.floor_tex = (int)val; else if (pal[2] == "ttecho") sc.ceil_tex = (int)val;
            else if (pal[2] == "losa") sc.slab = val; else if (pal[2] == "tlosa") sc.slab_tex = (int)val;
            else if (pal[2] == "tag") sc.tag = (int)val;
            else if (pal[2] == "mov") sc.move = (sc.move & ~G3D_WLD_MOVE_KIND) | std::clamp((int)val, 0, G3D_WLD_MOVE_SLIDE);
            else if (pal[2] == "hojas") {          // 0 dos desde el centro, -1 una hacia -x/-z, 1 una hacia +x/+z
                sc.move &= ~(G3D_WLD_MOVE_SLIDE_NEG | G3D_WLD_MOVE_SLIDE_POS);
                if (val < 0) sc.move |= G3D_WLD_MOVE_SLIDE_NEG; else if (val > 0) sc.move |= G3D_WLD_MOVE_SLIDE_POS;
            }
            else if (pal[2] == "auto") sc.move = val != 0 ? sc.move | G3D_WLD_MOVE_AUTO : sc.move & ~G3D_WLD_MOVE_AUTO;
            else if (pal[2] == "hasta") sc.move_to = val; else if (pal[2] == "vel") sc.move_speed = val;
            else if (pal[2] == "espera") sc.move_wait = val;
            else if (pal[2] == "llave")            // nada | azul | amarilla | roja: la que pide la puerta
                sc.key = pal[3] == "azul" ? G3D_WLD_KEY_BLUE : pal[3] == "amarilla" ? G3D_WLD_KEY_YELLOW : pal[3] == "roja" ? G3D_WLD_KEY_RED : 0;
            else if (pal[2] == "liquido") {        // nada | agua | lava | acido
                sc.liquid = pal[3] == "agua" ? G3D_WLD_LIQUID_WATER : pal[3] == "lava" ? G3D_WLD_LIQUID_LAVA :
                            pal[3] == "acido" ? G3D_WLD_LIQUID_ACID : 0;
                if (sc.liquid && sc.liquid_h <= sc.floor_h) sc.liquid_h = sc.floor_h + 1.0f;
            }
            else if (pal[2] == "nivel") sc.liquid_h = val;   // la superficie, sobre la elevacion de la capa
            else if (pal[2] == "luz") sc.bright = val >= 1.0f ? 0.0f : val;
            else if (pal[2] == "rampa") {          // dir suelo_al_final [techo_al_final]  |  rampa no
                if (pal[3] == "no") sc.slope = 0;
                else {
                    sc.slope_dir = val; sc.slope = 0;
                    if (pal.size() > 4) { sc.floor_to = (float)atof(pal[4].c_str()); sc.slope |= G3D_WLD_SLOPE_FLOOR; }
                    if (pal.size() > 5) { sc.ceil_to = (float)atof(pal[5].c_str()); sc.slope |= G3D_WLD_SLOPE_CEIL; }
                }
            }
            else if (pal[2] == "rampa_ajustar") rampa_ajustar(l, s);
            hecho();
        } else log("[guion] no hay sector en ese punto");
    }
    else if (o == "borrar" && v.size() >= 2) op_borrar_sector(sector_en(S.cur, v[0], v[1]));
    else if (o == "unir" && v.size() >= 4) op_unir(sector_en(S.cur, v[0], v[1]), sector_en(S.cur, v[2], v[3]));
    else if (o == "partir" && v.size() >= 2) op_partir(v[0], v[1], 0.05f);
    else if (o == "mover" && v.size() >= 4) {             // x z -> x2 z2
        G3DWldLayer* l = capa(); int vi = l ? g3d_wldedit_find_vertex(l, v[0], v[1], 0.05) : -1;
        if (vi >= 0) { apuntar(); int r = g3d_wldedit_move_vertex(S.map, S.cur, vi, v[2], v[3]); if (r < 0) { S.deshacer.pop_back(); log(texto_error(r)); } else hecho(); }
    }
    else if (o == "pintar" && v.size() >= 4) { S.pinta_que = (int)v[0]; S.pinta_cod = (int)v[1]; op_pintar(v[2], v[3], 0.1f); }
    else if (o == "bandera" && v.size() >= 3) op_bandera((int)v[0], v[1], v[2]);
    else if (o == "objeto" && pal.size() >= 3) {           // tipo x z [campo valor...]: modelo luz fuego humo zona
        int k = tipo_objeto(pal[0]);
        if (!k) log("[guion] objeto: tipo desconocido " + pal[0]);
        else {
            G3DWldObject ob = {}; ob.kind = k;
            if (k == G3D_WLD_OBJ_LIGHT) ob.y = 2.0f;
            for (size_t i = 3; i + 1 < pal.size(); ) {
                size_t n = pal[i] == "color" ? 3 : 1;
                std::vector<std::string> val(pal.begin() + (long)i + 1, pal.begin() + (long)std::min(pal.size(), i + 1 + n));
                if (!obj_campo(ob, pal[i], val)) log("[guion] objeto: no se que es " + pal[i]);
                i += 1 + n;
            }
            G3DWldObject keep = S.obj_nuevo; S.obj_nuevo = ob;
            op_objeto(atof(pal[1].c_str()), atof(pal[2].c_str()));
            S.obj_nuevo = keep;
        }
    }
    else if (o == "mapa" && v.size() >= 2 && S.map) {      // cielo metros_por_pixel [titulo]
        apuntar(); S.map->sky = (int)v[0]; S.map->texel = (float)v[1];
        if (pal.size() >= 3) snprintf(S.map->title, sizeof S.map->title, "%s", pal[2].c_str());
        hecho();
    }
    else if (o == "escalera" && v.size() >= 5) op_escalera(v[0], v[1], v[2], v[3], (int)v[4]);   // x0 z0 x1 z1 dir
    else if (o == "hueco") op_hueco(v);
    else if (o == "puerta_grafico" && v.size() >= 3) {      // x z codigo
        G3DWldLayer* l = capa(); int sc = sector_en(S.cur, v[0], v[1]);
        if (l && sc >= 0) { apuntar(); grafico_puerta(l, sc, (int)v[2]); hecho(); } else log("[guion] no hay sector en ese punto");
    }
    else if (o == "asc_graficos" && v.size() >= 4) for (int k = 0; k < 4; k++) S.asc_tex[k] = (int)v[k];   // suelo techo paredes puertas
    else if (o == "ascensor" && v.size() >= 5)             // x0 z0 x1 z1 lado [etiqueta [capa_arriba]]
        op_ascensor(v[0], v[1], v[2], v[3], (int)v[4], v.size() > 5 ? (int)v[5] : 0, v.size() > 6 ? (int)v[6] : -1);
    else if (o == "panel" && v.size() >= 3) {              // x z codigo: la pared mas cercana pasa a panel con ese grafico
        G3DWldLayer* l = capa(); double px, pz;
        int k = l ? g3d_wldedit_find_wall(l, v[0], v[1], 0.1, &px, &pz) : -1;
        if (k >= 0) { apuntar(); l->wall[k].flags |= G3D_WLD_WALL_PANE; l->wall[k].mid = (int)v[2]; hecho(); }
        else log("[guion] no hay pared en ese punto");
    }
    else if (o == "pared" && v.size() >= 2 && pal.size() >= 4) {   // x z campo valor...: la pared mas cercana
        G3DWldLayer* l = capa(); double px, pz;
        int k = l ? g3d_wldedit_find_wall(l, v[0], v[1], 0.1, &px, &pz) : -1;
        if (k >= 0) {
            apuntar(); G3DWldWall& w = l->wall[k]; int val = atoi(pal[3].c_str());
            if (pal[2] == "interruptor") { w.flags |= G3D_WLD_WALL_SWITCH; w.tag = val;   // etiqueta [una]
                                           if (pal.size() > 4 && pal[4] == "una") w.flags |= G3D_WLD_WALL_ONCE; }
            else if (pal[2] == "tag") w.tag = val;
            else if (pal[2] == "central") w.mid = val; else if (pal[2] == "arriba") w.top = val; else if (pal[2] == "abajo") w.bot = val;
            else if (pal[2] == "bcentral") w.bmid = val; else if (pal[2] == "barriba") w.btop = val; else if (pal[2] == "babajo") w.bbot = val;
            else log("[guion] pared: no se que es " + pal[2]);
            hecho();
        } else log("[guion] no hay pared en ese punto");
    }
    else if (o == "textura" && v.size() >= 6) {            // codigo tipo primero cuantos fps opacidad [ruta]
        op_textura((int)v[0], (int)v[1], (int)v[2], (int)v[3], (float)v[4], (float)v[5], pal.size() > 6 ? pal[6] : "");
    }
    else if (o == "encuadrar") op_encuadrar();
    else if (o == "camara" && v.size() >= 6 && S.host && S.host->cam_target) {   // x y z dist pitch yaw
        S.host->cam_target[0] = (float)v[0]; S.host->cam_target[1] = (float)v[1]; S.host->cam_target[2] = (float)v[2];
        *S.host->cam_dist = (float)v[3]; *S.host->cam_pitch = (float)v[4]; *S.host->cam_yaw = (float)v[5];
    }
    else if (o == "vista" && v.size() >= 3) { S.ox = v[0]; S.oz = v[1]; S.zoom = (float)v[2]; }
    else if (o == "herramienta" && !v.empty()) S.herr = (int)v[0];
    else if (o == "deshacer") undo();
    else if (o == "rehacer") redo();
    else if (o == "jugar" && !v.empty()) {
        if (v.size() >= 5) jugar(v[0] == 3, v[1], v[2], v[3], v[4]); else jugar_aqui(v[0] == 3);
    }
    else if (o == "esperar" && !v.empty()) S.guion_espera = (int)v[0];
    else if (o == "problemas") { for (auto& p : S.problemas) log(std::string("[problema] ") + p.text); log("[Planta] problemas: " + std::to_string(S.problemas.size())); }
    else if (o == "salir") { SDL_Event e{}; e.type = SDL_QUIT; SDL_PushEvent(&e); }
    else log("[guion] orden desconocida: " + o);
}

// ---------------------------------------------------------------------------
//  Entrar / salir
// ---------------------------------------------------------------------------
int scene() { return S.escena; }
bool busy_text() { return S.texto_activo; }

void enter(PlantaHost& h) {
    S.host = &h;
    if (!S.dlg_listos) {
        S.dlg_listos = true;
        S.dlg_abrir.SetTitle("Abrir mapa (.wld, .wad de Doom, .map o .grp de Duke Nukem 3D)"); S.dlg_abrir.SetTypeFilters({ ".wld", ".wad", ".WAD", ".map", ".MAP", ".grp", ".GRP" });
        S.dlg_guardar.SetTitle("Guardar mapa .wld"); S.dlg_guardar.SetTypeFilters({ ".wld" });
        S.dlg_fpg.SetTitle("Graficos del mapa (FPG)"); S.dlg_fpg.SetTypeFilters({ ".fpg", ".f16", ".f32" });
        S.dlg_png.SetTitle("Imagen para una textura del mapa"); S.dlg_png.SetTypeFilters({ ".png", ".jpg", ".jpeg", ".tga", ".bmp" });
    }
    if (S.escena < 0) {
        int antes = h.scene_main;
        S.escena = g3d_scene_create("planta");
        g3d_scene_set_active(S.escena);
        S.sol = g3d_light_create(0, 1.0f, 0.95f, 0.85f);   // las luces son de la escena activa al crearlas
        g3d_light_set_direction(S.sol, -0.4f, -1.0f, -0.3f);
        g3d_light_set_intensity(S.sol, 1.4f);
        g3d_scene_set_active(antes);
    }
    if (!S.map) {
        const char* a = getenv("EDITOR_PLANTA_ABRIR");
        if (!(a && abrir_mapa(a))) nuevo_mapa();
    }
    g3d_wld_set_lights(4.0f, 0, 0, 0);               // una luz en cada sala con techo
    g3d_wld_set_file_loader(png_cb);                 // las texturas PNG del mapa
    S.geo_sucia = true;
}

void leave(PlantaHost& h) {
    g3d_wld_set_lights(0.0f, 0, 0, 0);
    S.trazo.clear();
    g3d_scene_set_active(h.scene_main);
}

// ---------------------------------------------------------------------------
//  Rail de herramientas
// ---------------------------------------------------------------------------
void rail() {
    float ancho = ImGui::GetContentRegionAvail().x;
    auto grupo = [&](const char* t) { ImGui::Spacing(); ImGui::TextDisabled("%s", t); ImGui::Separator(); };
    auto btn = [&](const char* icon, int h, const char* nombre, const char* tip) {
        bool on = S.herr == h;
        if (on) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.949f, 0.686f, 0.259f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.09f, 0.10f, 0.12f, 1.0f));
        }
        std::string et = ancho > 92 ? (std::string(icon) + "  " + nombre) : std::string(icon);
        if (ImGui::Button(et.c_str(), ImVec2(-1, 0))) { S.herr = h; S.trazo.clear(); S.uniendo = false; }
        if (on) ImGui::PopStyleColor(2);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
    };
    grupo("ELEGIR");
    btn(ICON_FA_ARROW_POINTER, H_SELEC, "Seleccionar", "Clic: sector, pared o bandera.\nArrastrar un vertice: moverlo (Supr borra el sector elegido)");
    grupo("DIBUJAR");
    btn(ICON_FA_DRAW_POLYGON, H_SECTOR, "Sector", "Clic punto a punto; se cierra al volver al primero, con doble clic o con Intro.\n"
                                                   "Dentro de otro sector lo parte; sobre varios, se pone encima.\nRetroceso quita el ultimo punto, Esc cancela");
    btn(ICON_FA_CUBE, H_BLOQUE, "Bloque", "Como Sector, pero macizo: muros gruesos, pilares, pretiles");
    btn(ICON_FA_SCISSORS, H_PARTIR, "Partir pared", "Clic en una pared: le pone un vertice ahi");
    grupo("EDIFICIO");
    btn(ICON_FA_STAIRS, H_ESCALERA, "Escalera", "Arrastra un rectangulo: una escalera hasta la capa de encima\n"
                                                 "(alli abre el hueco). R gira hacia donde sube");
    btn(ICON_FA_SQUARE_MINUS, H_HUECO, "Hueco", "Como Sector: quita el suelo de esta capa y abre el techo de la de abajo\n"
                                                "(patios, dobles alturas, el hueco de un ascensor)");
    grupo("DECORAR");
    btn(ICON_FA_ELEVATOR, H_ASCENSOR, "Ascensor", "Arrastra el rectangulo de la cabina (al menos 1,1 x 1 m; las paredes, de 20 cm, van por fuera): un ascensor cerrado desde esta capa\n"
        "hasta la ultima, con su puerta en cada planta y la cabina abajo. R: gira el lado de la puerta.\n"
        "En el juego, E junto a la puerta lo llama; dentro, E sube o baja a la siguiente planta.\n"
        "G3D_WLD_LIFT_CALL(etiqueta, planta) lo manda a una planta (botonera)");
    btn(ICON_FA_PAINTBRUSH, H_PINTAR, "Pintar", "Clic en un sector o en una pared con el grafico elegido en Texturas");
    btn(ICON_FA_FLAG, H_BANDERA, "Bandera", "Puntos con numero para el juego (salida, enemigos...). G3D_WLD_FLAG_X/Y/Z");
    btn(ICON_FA_CHAIR, H_OBJETO, "Objeto", "Clic: pone un objeto del tipo elegido en Propiedades: un modelo (.glb, .obj, .fbx junto al mapa),\n"
        "una luz, un fuego, humo, una zona invisible (que al entrar activa una etiqueta, muestra un mensaje o lleva a una bandera)\nuna puerta hecha con un modelo que gira sobre una bisagra\no un sonido (que suena siempre, una vez al moverse su etiqueta o en bucle mientras se mueve).\nEn el juego, G3D_WLD_OBJECTS(escena) los pone y G3D_WLD_ZONE_AT dice en que zona se esta");
}

// ---------------------------------------------------------------------------
//  El lienzo de la planta
// ---------------------------------------------------------------------------
static ImU32 color_sector(const G3DWldSector& s, bool sel, float alfa) {
    if (s.ceil_h <= s.floor_h) {                     // macizo (bloque)
        int g = sel ? 150 : 95;
        return IM_COL32(g, g, g + 10, (int)(255 * alfa));
    }
    if (!s.floor_tex) return IM_COL32(25, 25, 30, (int)(220 * alfa));   // hueco
    float t = std::clamp((s.floor_h + 1.0f) / 6.0f, 0.0f, 1.0f);       // el color dice la altura del suelo
    float r = 0.25f + 0.45f * t, g = 0.45f - 0.10f * t, b = 0.65f - 0.40f * t;
    if (sel) { r = r * 0.5f + 0.5f; g = g * 0.5f + 0.42f; b = b * 0.5f + 0.15f; }
    if (!s.ceil_tex) { r += 0.08f; g += 0.08f; b += 0.08f; }            // sin techo, un poco mas claro
    if (s.liquid > 0 && s.liquid <= 3 && s.liquid_h > s.floor_h) {     // su liquido, encima
        static const float lc[4][3] = { { 0, 0, 0 }, { 0.15f, 0.45f, 0.85f }, { 0.95f, 0.35f, 0.05f }, { 0.40f, 0.85f, 0.15f } };
        r = r * 0.35f + lc[s.liquid][0] * 0.65f; g = g * 0.35f + lc[s.liquid][1] * 0.65f; b = b * 0.35f + lc[s.liquid][2] * 0.65f;
    }
    return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, alfa));
}

/* la capa de abajo (la de elevacion mas alta por debajo de la actual): el papel cebolla */
static int capa_de_abajo() {
    if (!S.map || !capa()) return -1;
    int best = -1; float e = capa()->elevation;
    for (int i = 0; i < S.map->nlayer; i++)
        if (i != S.cur && S.map->layer[i].elevation < e && (best < 0 || S.map->layer[i].elevation > S.map->layer[best].elevation)) best = i;
    return best;
}

static void lienzo() {
    ImVec2 p0 = ImGui::GetCursorScreenPos(), tam = ImGui::GetContentRegionAvail();
    if (tam.x < 50 || tam.y < 50) return;
    ImGui::InvisibleButton("##lienzo", tam, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    bool hov = ImGui::IsItemHovered();
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 c(p0.x + tam.x * 0.5f, p0.y + tam.y * 0.5f);
    auto a_pant = [&](double x, double z) { return ImVec2(c.x + (float)((x - S.ox) * S.zoom), c.y + (float)((z - S.oz) * S.zoom)); };
    auto a_mapa = [&](ImVec2 p, double& x, double& z) { x = S.ox + (p.x - c.x) / S.zoom; z = S.oz + (p.y - c.y) / S.zoom; };

    // ---- moverse: arrastrar con el boton central o derecho; rueda = acercar donde esta el raton ----
    if (hov && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) || ImGui::IsMouseDragging(ImGuiMouseButton_Right))) {
        S.ox -= io.MouseDelta.x / S.zoom; S.oz -= io.MouseDelta.y / S.zoom;
    }
    if (hov && io.MouseWheel != 0.0f) {
        double mx, mz; a_mapa(io.MousePos, mx, mz);
        S.zoom = std::clamp(S.zoom * powf(1.2f, io.MouseWheel), 1.0f, 2000.0f);
        double nx, nz; a_mapa(io.MousePos, nx, nz);
        S.ox += mx - nx; S.oz += mz - nz;
    }

    dl->PushClipRect(p0, ImVec2(p0.x + tam.x, p0.y + tam.y), true);
    dl->AddRectFilled(p0, ImVec2(p0.x + tam.x, p0.y + tam.y), IM_COL32(18, 20, 24, 255));

    // ---- rejilla ----
    {
        double paso = S.rejilla;
        while (paso * S.zoom < 8.0) paso *= 4.0;
        double x0, z0, x1, z1; a_mapa(p0, x0, z0); a_mapa(ImVec2(p0.x + tam.x, p0.y + tam.y), x1, z1);
        for (double x = std::floor(x0 / paso) * paso; x <= x1; x += paso) {
            bool metro = std::fabs(x - std::round(x)) < 1e-6, eje = std::fabs(x) < 1e-6;
            ImU32 col = eje ? IM_COL32(120, 60, 60, 255) : metro ? IM_COL32(48, 52, 60, 255) : IM_COL32(32, 35, 41, 255);
            float sx = a_pant(x, 0).x; dl->AddLine(ImVec2(sx, p0.y), ImVec2(sx, p0.y + tam.y), col);
        }
        for (double z = std::floor(z0 / paso) * paso; z <= z1; z += paso) {
            bool metro = std::fabs(z - std::round(z)) < 1e-6, eje = std::fabs(z) < 1e-6;
            ImU32 col = eje ? IM_COL32(60, 60, 120, 255) : metro ? IM_COL32(48, 52, 60, 255) : IM_COL32(32, 35, 41, 255);
            float sy = a_pant(0, z).y; dl->AddLine(ImVec2(p0.x, sy), ImVec2(p0.x + tam.x, sy), col);
        }
    }

    auto dibuja_capa = [&](int i, float alfa, bool lineas_solo) {
        if (i < 0 || i >= (int)S.plans.size() || !S.plans[i]) return;
        const G3DWldLayer& l = S.map->layer[i];
        if (!lineas_solo) {
            ImDrawListFlags fl = dl->Flags;
            dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;   // sin el borde suavizado no se ven las costuras entre triangulos
            const double* xz; const int* sec;
            int nt = g3d_wld_plan_triangles(S.plans[i], &xz, &sec);
            for (int t = 0; t < nt; t++) {
                if (sec[t] < 0 || sec[t] >= l.nsector) continue;
                ImU32 col = color_sector(l.sector[sec[t]], i == S.cur && sec[t] == S.sel_sector, alfa);
                dl->AddTriangleFilled(a_pant(xz[6 * t], xz[6 * t + 1]), a_pant(xz[6 * t + 2], xz[6 * t + 3]), a_pant(xz[6 * t + 4], xz[6 * t + 5]), col);
            }
            dl->Flags = fl;
        }
        for (int k = 0; k < l.nwall; k++) {
            const G3DWldWall& w = l.wall[k];
            if (w.v0 < 0 || w.v0 >= l.nvert || w.v1 < 0 || w.v1 >= l.nvert) continue;
            bool doble = w.front >= 0 && w.back >= 0;
            ImU32 col = doble ? IM_COL32(150, 160, 175, (int)(200 * alfa)) : IM_COL32(240, 240, 240, (int)(255 * alfa));
            float grosor = doble ? 1.0f : 2.0f;
            if (i == S.cur && k == S.sel_pared) { col = IM_COL32(255, 180, 60, 255); grosor = 3.5f; }
            dl->AddLine(a_pant(l.vert[w.v0].x, l.vert[w.v0].z), a_pant(l.vert[w.v1].x, l.vert[w.v1].z), col, grosor);
        }
        if (!lineas_solo && i == S.cur)                       // las rampas: una flecha hacia donde suben
            for (int sc = 0; sc < l.nsector; sc++) {
                const G3DWldSector& se = l.sector[sc];
                if (!(se.slope & 3) || (se.move & G3D_WLD_MOVE_KIND)) continue;
                double cx = 0, cz = 0, x0 = 1e30, x1 = -1e30; int n = 0;
                for (int k = 0; k < l.nwall; k++) {
                    const G3DWldWall& w = l.wall[k];
                    if ((w.front != sc && w.back != sc) || w.v0 < 0 || w.v0 >= l.nvert || w.v1 < 0 || w.v1 >= l.nvert) continue;
                    for (int t = 0; t < 2; t++) {
                        const G3DWldVertex& vv = l.vert[t ? w.v1 : w.v0];
                        cx += vv.x; cz += vv.z; n++;
                        x0 = std::min(x0, std::min(vv.x, vv.z)); x1 = std::max(x1, std::max(vv.x, vv.z));
                    }
                }
                if (!n) continue;
                cx /= n; cz /= n;
                double a = se.slope_dir * M_PI / 180.0, dx = std::sin(a), dz = std::cos(a), L = std::min(2.0, (x1 - x0) * 0.25);
                ImVec2 t0 = a_pant(cx - dx * L, cz - dz * L), t1 = a_pant(cx + dx * L, cz + dz * L);
                ImU32 c = IM_COL32(255, 235, 120, 230);
                dl->AddLine(t0, t1, c, 2.5f);
                ImVec2 ld = a_pant(cx + dx * L * 0.6 - dz * L * 0.25, cz + dz * L * 0.6 + dx * L * 0.25);
                ImVec2 rd = a_pant(cx + dx * L * 0.6 + dz * L * 0.25, cz + dz * L * 0.6 - dx * L * 0.25);
                dl->AddTriangleFilled(t1, ld, rd, c);
            }
    };

    int abajo = capa_de_abajo();
    if (S.todas)
        for (int i = 0; i < (int)S.plans.size(); i++)
            if (i != S.cur && S.visible[i]) dibuja_capa(i, 0.25f, true);
    if (S.cebolla && abajo >= 0 && S.visible[abajo]) dibuja_capa(abajo, 0.30f, false);
    if (S.cur < (int)S.visible.size() && S.visible[S.cur]) dibuja_capa(S.cur, 0.85f, false);

    G3DWldLayer* l = capa();
    // vertices y banderas de la capa actual
    if (l) {
        if (S.zoom > 12)
            for (int k = 0; k < l->nvert; k++) dl->AddCircleFilled(a_pant(l->vert[k].x, l->vert[k].z), 2.5f, IM_COL32(230, 230, 230, 200));
        for (int k = 0; k < l->nflag; k++) {
            ImVec2 p = a_pant(l->flag[k].x, l->flag[k].z);
            bool sel = k == S.sel_bandera;
            dl->AddCircleFilled(p, 6.0f, sel ? IM_COL32(255, 180, 60, 255) : IM_COL32(80, 220, 120, 255));
            char t[16]; snprintf(t, sizeof t, "%d", l->flag[k].number);
            dl->AddText(ImVec2(p.x + 7, p.y - 8), IM_COL32(255, 255, 255, 255), t);
        }
        for (int k = 0; k < l->nobj; k++) {
            const G3DWldObject& o = l->obj[k];
            bool sel = k == S.sel_objeto;
            double a = o.yaw * (3.14159265358979 / 180.0), c = std::cos(a), sn = std::sin(a);
            ImVec2 p = a_pant(o.x, o.z);
            static const ImU32 col[] = { IM_COL32(200, 200, 200, 255), IM_COL32(110, 170, 255, 255), IM_COL32(255, 230, 90, 255),
                                         IM_COL32(255, 130, 40, 255), IM_COL32(170, 170, 170, 255), IM_COL32(200, 120, 255, 255),
                                         IM_COL32(190, 140, 90, 255), IM_COL32(90, 230, 210, 255) };
            ImU32 cl = sel ? IM_COL32(255, 180, 60, 255) : col[o.kind >= 1 && o.kind <= G3D_WLD_OBJ_KINDS ? o.kind : 0];
            if (o.kind == G3D_WLD_OBJ_ZONE) {                // su caja, girada
                double hx = (o.sx > 0 ? o.sx : 2.0) * 0.5, hz = (o.sz > 0 ? o.sz : 2.0) * 0.5;
                ImVec2 q[4];
                for (int i = 0; i < 4; i++) {
                    double lx = (i == 1 || i == 2) ? hx : -hx, lz = i >= 2 ? hz : -hz;
                    q[i] = a_pant(o.x + lx * c + lz * sn, o.z - lx * sn + lz * c);
                }
                dl->AddQuadFilled(q[0], q[1], q[2], q[3], (cl & 0x00FFFFFF) | 0x30000000);
                dl->AddQuad(q[0], q[1], q[2], q[3], cl, sel ? 2.5f : 1.5f);
            }
            if (o.kind == G3D_WLD_OBJ_DOOR) {                // la hoja (0,9 m sin su modelo) y el arco por donde abre
                double hx = (o.flags & G3D_WLD_OBJ_HINGE_R) ? 0.45 : -0.45, fx = -hx, A = (o.p0 != 0 ? o.p0 : 90.0);
                double es = o.sx > 0 ? o.sx : 1.0;
                hx *= es; fx *= es;
                double H[2] = { o.x + hx * c, o.z - hx * sn };
                dl->AddLine(a_pant(H[0], H[1]), a_pant(o.x + fx * c, o.z - fx * sn), cl, 3.0f);
                double L = std::fabs(fx - hx);
                for (int i = 0; i < 12; i++) {
                    double b0 = (o.yaw + A * i / 12.0) * (3.14159265358979 / 180.0), b1 = (o.yaw + A * (i + 1) / 12.0) * (3.14159265358979 / 180.0);
                    double d = fx > hx ? 1.0 : -1.0;
                    dl->AddLine(a_pant(H[0] + d * L * std::cos(b0), H[1] - d * L * std::sin(b0)),
                                a_pant(H[0] + d * L * std::cos(b1), H[1] - d * L * std::sin(b1)), (cl & 0x00FFFFFF) | 0x80000000, 1.0f);
                }
            }
            if (o.kind == G3D_WLD_OBJ_SOUND)                 // hasta donde se oye
                dl->AddCircle(p, (float)((o.p0 > 0 ? o.p0 : 15.0) * S.zoom), (cl & 0x00FFFFFF) | (sel ? 0x90000000 : 0x40000000), 48, 1.0f);
            if (o.kind == G3D_WLD_OBJ_MODEL || (o.kind == G3D_WLD_OBJ_LIGHT && (o.flags & G3D_WLD_OBJ_SPOT)))   // hacia donde mira
                dl->AddLine(p, a_pant(o.x + 0.6 * sn, o.z + 0.6 * c), cl, 2.0f);
            dl->AddRectFilled(ImVec2(p.x - 5, p.y - 5), ImVec2(p.x + 5, p.y + 5), cl, 2.0f);
            const char* letra[] = { "?", "M", "L", "F", "H", "Z", "P", "S" };
            dl->AddText(ImVec2(p.x - 3.5f, p.y - 7), IM_COL32(0, 0, 0, 255), letra[o.kind >= 1 && o.kind <= G3D_WLD_OBJ_KINDS ? o.kind : 0]);
            if (o.name[0] && S.zoom > 15) dl->AddText(ImVec2(p.x + 7, p.y - 8), IM_COL32(230, 230, 230, 230), o.name);
        }
    }

    // ---- ajustar el raton: vertice (de esta capa o de la de abajo), pared, rejilla ----
    double mx, mz; a_mapa(io.MousePos, mx, mz);
    double ax = mx, az = mz; int ajuste = 0;            // 1 vertice, 2 vertice de abajo, 3 pared, 4 rejilla
    const float R_V = 9.0f / S.zoom, R_P = 6.0f / S.zoom;
    if (l) {
        int v = g3d_wldedit_find_vertex(l, mx, mz, R_V);
        if (v >= 0) { ax = l->vert[v].x; az = l->vert[v].z; ajuste = 1; }
    }
    if (!ajuste && abajo >= 0 && S.cebolla) {
        int v = g3d_wldedit_find_vertex(&S.map->layer[abajo], mx, mz, R_V);
        if (v >= 0) { ax = S.map->layer[abajo].vert[v].x; az = S.map->layer[abajo].vert[v].z; ajuste = 2; }
    }
    if (!ajuste && S.trazo.size() >= 2) {                // el primer punto del trazo (para cerrarlo)
        double dx = mx - S.trazo[0], dz = mz - S.trazo[1];
        if (dx * dx + dz * dz < R_V * R_V) { ax = S.trazo[0]; az = S.trazo[1]; ajuste = 1; }
    }
    if (!ajuste && l) {
        double px, pz;
        if (g3d_wldedit_find_wall(l, mx, mz, R_P, &px, &pz) >= 0) {
            ajuste = 3; ax = px; az = pz;
            if (S.ajustar) {                              // sobre la pared, en el punto de rejilla mas cercano si cae en ella
                double gx = std::round(mx / S.rejilla) * S.rejilla, gz = std::round(mz / S.rejilla) * S.rejilla;
                double qx, qz;
                if (g3d_wldedit_find_wall(l, gx, gz, 1e-6, &qx, &qz) >= 0) { ax = gx; az = gz; }
            }
        }
    }
    if (!ajuste && S.ajustar) { ax = std::round(mx / S.rejilla) * S.rejilla; az = std::round(mz / S.rejilla) * S.rejilla; ajuste = 4; }

    bool dibujando = S.herr == H_SECTOR || S.herr == H_BLOQUE || S.herr == H_HUECO;
    auto cerrar = [&] { if (S.herr == H_HUECO) op_hueco(S.trazo); else op_sector(S.trazo, S.herr == H_BLOQUE); S.trazo.clear(); };
    bool editable = !capa_bloqueada();
    if (hov && (dibujando || S.herr == H_BANDERA || S.herr == H_OBJETO || S.herr == H_ESCALERA || S.herr == H_ASCENSOR || S.arrastra_v >= 0)) {
        ImVec2 p = a_pant(ax, az);
        ImU32 col = ajuste == 1 ? IM_COL32(255, 200, 60, 255) : ajuste == 2 ? IM_COL32(120, 200, 255, 255) :
                    ajuste == 3 ? IM_COL32(255, 120, 200, 255) : IM_COL32(200, 200, 200, 200);
        dl->AddCircle(p, 6.0f, col, 12, 2.0f);
    }

    // ---- herramientas ----
    bool clic = hov && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    if (dibujando && editable) {
        if (clic) {
            bool cierra = S.trazo.size() >= 6 && std::fabs(ax - S.trazo[0]) < 1e-9 && std::fabs(az - S.trazo[1]) < 1e-9;
            if (cierra) cerrar();
            else { S.trazo.push_back(ax); S.trazo.push_back(az); }
        }
        if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && S.trazo.size() >= 8) {
            S.trazo.resize(S.trazo.size() - 2);        // el doble clic ya puso el punto dos veces
            cerrar();
        }
        if (!S.texto_activo) {
            if (ImGui::IsKeyPressed(ImGuiKey_Enter) && S.trazo.size() >= 6) cerrar();
            if (ImGui::IsKeyPressed(ImGuiKey_Escape)) S.trazo.clear();
            if (ImGui::IsKeyPressed(ImGuiKey_Backspace) && S.trazo.size() >= 2) S.trazo.resize(S.trazo.size() - 2);
        }
        // el trazo
        for (size_t i = 0; i + 3 < S.trazo.size(); i += 2)
            dl->AddLine(a_pant(S.trazo[i], S.trazo[i + 1]), a_pant(S.trazo[i + 2], S.trazo[i + 3]), IM_COL32(255, 200, 60, 255), 2.0f);
        if (!S.trazo.empty() && hov) {
            ImVec2 a = a_pant(S.trazo[S.trazo.size() - 2], S.trazo.back()), b = a_pant(ax, az);
            dl->AddLine(a, b, IM_COL32(255, 200, 60, 160), 1.5f);
            double d = std::hypot(ax - S.trazo[S.trazo.size() - 2], az - S.trazo.back());
            char t[32]; snprintf(t, sizeof t, "%.2f m", d);
            dl->AddText(ImVec2((a.x + b.x) / 2 + 6, (a.y + b.y) / 2), IM_COL32(255, 230, 150, 255), t);
        }
        for (size_t i = 0; i + 1 < S.trazo.size(); i += 2) dl->AddCircleFilled(a_pant(S.trazo[i], S.trazo[i + 1]), i == 0 ? 5.0f : 3.5f, IM_COL32(255, 200, 60, 255));
    }
    else if (S.herr == H_ESCALERA && editable) {
        if (!S.texto_activo && ImGui::IsKeyPressed(ImGuiKey_R)) {      // gira: +z, +x, -z, -x
            static const int sig[4] = { G3D_WLDEDIT_UP_PX, G3D_WLDEDIT_UP_NX, G3D_WLDEDIT_UP_NZ, G3D_WLDEDIT_UP_PZ };
            S.esc_dir = sig[S.esc_dir & 3];
        }
        if (clic) { S.rect = true; S.rx0 = ax; S.rz0 = az; }
        if (S.rect) {
            double x0 = std::min(S.rx0, ax), x1 = std::max(S.rx0, ax), z0 = std::min(S.rz0, az), z1 = std::max(S.rz0, az);
            dl->AddRect(a_pant(x0, z0), a_pant(x1, z1), IM_COL32(255, 200, 60, 255), 0, 0, 2.0f);
            bool en_z = S.esc_dir == G3D_WLDEDIT_UP_PZ || S.esc_dir == G3D_WLDEDIT_UP_NZ;
            double largo = en_z ? z1 - z0 : x1 - x0;
            float sube = 0;                              // hasta la capa de encima: los peldanos que saldrian, para verlos
            for (int i = 0; S.map && capa() && i < S.map->nlayer; i++) {
                float e = S.map->layer[i].elevation - capa()->elevation;
                if (e > 0 && (sube == 0 || e < sube)) sube = e;
            }
            int n = sube > 0 ? (int)std::ceil(sube / 0.35f - 1e-6) : 0;
            for (int k = 1; k < n - 1 && largo > 0; k++) {
                double f = largo * k / std::max(1, n - 1);
                if (en_z) dl->AddLine(a_pant(x0, z0 + f), a_pant(x1, z0 + f), IM_COL32(255, 200, 60, 110));
                else      dl->AddLine(a_pant(x0 + f, z0), a_pant(x0 + f, z1), IM_COL32(255, 200, 60, 110));
            }
            double cx = (x0 + x1) / 2, cz = (z0 + z1) / 2, dx = 0, dz = 0, m = std::min(x1 - x0, z1 - z0) * 0.35;
            switch (S.esc_dir) { case G3D_WLDEDIT_UP_PZ: dz = 1; break; case G3D_WLDEDIT_UP_NZ: dz = -1; break;
                                 case G3D_WLDEDIT_UP_PX: dx = 1; break; default: dx = -1; }
            dl->AddLine(a_pant(cx - dx * m, cz - dz * m), a_pant(cx + dx * m, cz + dz * m), IM_COL32(255, 230, 150, 255), 2.5f);
            dl->AddCircleFilled(a_pant(cx + dx * m, cz + dz * m), 5.0f, IM_COL32(255, 230, 150, 255));
            char t[48]; snprintf(t, sizeof t, "%.2f x %.2f m, %d peldanos", x1 - x0, z1 - z0, std::max(0, n - 1));
            dl->AddText(ImVec2(a_pant(x1, z1).x + 6, a_pant(x1, z1).y), IM_COL32(255, 230, 150, 255), t);
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                S.rect = false;
                if (x1 - x0 > 0.2 && z1 - z0 > 0.2) op_escalera(x0, z0, x1, z1, S.esc_dir);
            }
            if (!S.texto_activo && ImGui::IsKeyPressed(ImGuiKey_Escape)) S.rect = false;
        }
    }
    else if (S.herr == H_ASCENSOR && editable) {
        if (!S.texto_activo && ImGui::IsKeyPressed(ImGuiKey_R)) {      // gira: -z, +x, +z, -x
            static const int sig[4] = { 3, 2, 0, 1 };
            S.asc_lado = sig[S.asc_lado & 3];
        }
        if (clic) { S.rect = true; S.rx0 = ax; S.rz0 = az; }
        if (S.rect) {
            double x0 = std::min(S.rx0, ax), x1 = std::max(S.rx0, ax), z0 = std::min(S.rz0, az), z1 = std::max(S.rz0, az);
            dl->AddRect(a_pant(x0, z0), a_pant(x1, z1), IM_COL32(120, 200, 255, 255), 0, 0, 2.0f);
            double cx = (x0 + x1) / 2, cz = (z0 + z1) / 2, d = 0.5;      // la puerta, de 1 m, en el lado elegido
            ImVec2 a, b;
            switch (S.asc_lado) {
                case 0:  a = a_pant(cx - d, z0); b = a_pant(cx + d, z0); break;
                case 1:  a = a_pant(cx - d, z1); b = a_pant(cx + d, z1); break;
                case 2:  a = a_pant(x0, cz - d); b = a_pant(x0, cz + d); break;
                default: a = a_pant(x1, cz - d); b = a_pant(x1, cz + d); break;
            }
            dl->AddLine(a, b, IM_COL32(255, 230, 150, 255), 5.0f);
            int plantas = 0;
            for (int i = 0; S.map && capa() && i < S.map->nlayer; i++)
                if (S.map->layer[i].elevation >= capa()->elevation - 1e-3f) plantas++;
            char t[64]; snprintf(t, sizeof t, "%.2f x %.2f m, %d plantas", x1 - x0, z1 - z0, plantas);
            dl->AddText(ImVec2(a_pant(x1, z1).x + 6, a_pant(x1, z1).y), IM_COL32(180, 220, 255, 255), t);
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                S.rect = false;
                if (x1 - x0 > 0.2 && z1 - z0 > 0.2) op_ascensor(x0, z0, x1, z1, S.asc_lado, 0, -1);
            }
            if (!S.texto_activo && ImGui::IsKeyPressed(ImGuiKey_Escape)) S.rect = false;
        }
    }
    else if (S.herr == H_SELEC) {
        if (clic) {
            if (S.uniendo) {
                int otro = sector_en(S.cur, mx, mz);
                if (otro >= 0 && otro != S.sel_sector) op_unir(S.sel_sector, otro);
                S.uniendo = false;
            } else {
                S.sel_sector = S.sel_pared = S.sel_bandera = S.sel_objeto = -1;
                int b = -1, ob = -1;
                if (l) for (int k = 0; k < l->nflag; k++)
                    if (std::hypot(l->flag[k].x - mx, l->flag[k].z - mz) < R_V) b = k;
                if (l) for (int k = 0; k < l->nobj; k++)
                    if (std::hypot(l->obj[k].x - mx, l->obj[k].z - mz) < R_V) ob = k;
                int v = l ? g3d_wldedit_find_vertex(l, mx, mz, R_V) : -1;
                if (ob >= 0) { S.sel_objeto = ob; if (editable) { S.arrastra_o = ob; S.arr_x = l->obj[ob].x; S.arr_z = l->obj[ob].z; } }
                else if (b >= 0) { S.sel_bandera = b; if (editable) { S.arrastra_b = b; S.arr_x = mx; S.arr_z = mz; } }
                else if (v >= 0 && editable) { S.arrastra_v = v; S.arr_x = l->vert[v].x; S.arr_z = l->vert[v].z; }
                else {
                    int w = l ? g3d_wldedit_find_wall(l, mx, mz, R_P, nullptr, nullptr) : -1;
                    if (w >= 0) S.sel_pared = w;
                    else S.sel_sector = sector_en(S.cur, mx, mz);
                }
            }
        }
        if (S.arrastra_v >= 0 && l) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                // el ajuste no debe pegarse al propio vertice
                double tx = ajuste == 1 && std::fabs(ax - l->vert[S.arrastra_v].x) < 1e-9 && std::fabs(az - l->vert[S.arrastra_v].z) < 1e-9
                            ? (S.ajustar ? std::round(mx / S.rejilla) * S.rejilla : mx) : ax;
                double tz = ajuste == 1 && std::fabs(ax - l->vert[S.arrastra_v].x) < 1e-9 && std::fabs(az - l->vert[S.arrastra_v].z) < 1e-9
                            ? (S.ajustar ? std::round(mz / S.rejilla) * S.rejilla : mz) : az;
                S.arr_x = tx; S.arr_z = tz;
                for (int k = 0; k < l->nwall; k++) {
                    const G3DWldWall& w = l->wall[k];
                    if (w.v0 != S.arrastra_v && w.v1 != S.arrastra_v) continue;
                    int o = w.v0 == S.arrastra_v ? w.v1 : w.v0;
                    dl->AddLine(a_pant(l->vert[o].x, l->vert[o].z), a_pant(tx, tz), IM_COL32(255, 200, 60, 220), 2.0f);
                }
                dl->AddCircleFilled(a_pant(tx, tz), 5.0f, IM_COL32(255, 200, 60, 255));
            } else {
                int v = S.arrastra_v; S.arrastra_v = -1;
                if (std::fabs(S.arr_x - l->vert[v].x) > 1e-9 || std::fabs(S.arr_z - l->vert[v].z) > 1e-9) {
                    apuntar();
                    int r = g3d_wldedit_move_vertex(S.map, S.cur, v, S.arr_x, S.arr_z);
                    if (r < 0) { S.deshacer.pop_back(); log(std::string("[Planta] ") + texto_error(r)); }
                    else { hecho(); S.estado = "Vertice movido"; }
                }
            }
        }
        if (S.arrastra_b >= 0 && l) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                S.arr_x = ax; S.arr_z = az;
                dl->AddCircle(a_pant(ax, az), 7.0f, IM_COL32(255, 180, 60, 255), 12, 2.0f);
            } else {
                int b = S.arrastra_b; S.arrastra_b = -1;
                if (b < l->nflag && (std::fabs(S.arr_x - l->flag[b].x) > 1e-9 || std::fabs(S.arr_z - l->flag[b].z) > 1e-9)) {
                    apuntar(); l->flag[b].x = S.arr_x; l->flag[b].z = S.arr_z; hecho();
                }
            }
        }
        if (S.arrastra_o >= 0 && l) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)) { S.arr_x = ax; S.arr_z = az; }
                dl->AddRect(ImVec2(a_pant(S.arr_x, S.arr_z).x - 7, a_pant(S.arr_x, S.arr_z).y - 7),
                            ImVec2(a_pant(S.arr_x, S.arr_z).x + 7, a_pant(S.arr_x, S.arr_z).y + 7), IM_COL32(255, 180, 60, 255), 2.0f, 0, 2.0f);
            } else {
                int b = S.arrastra_o; S.arrastra_o = -1;
                if (b < l->nobj && (std::fabs(S.arr_x - l->obj[b].x) > 1e-9 || std::fabs(S.arr_z - l->obj[b].z) > 1e-9)) {
                    apuntar(); l->obj[b].x = S.arr_x; l->obj[b].z = S.arr_z; hecho();
                }
            }
        }
        if (!S.texto_activo && ImGui::IsKeyPressed(ImGuiKey_Delete) && hov) {
            if (S.sel_objeto >= 0) op_quitar_objeto(S.sel_objeto);
            else if (S.sel_bandera >= 0) op_quitar_bandera(S.sel_bandera);
            else if (S.sel_sector >= 0) op_borrar_sector(S.sel_sector);
        }
    }
    else if (S.herr == H_PARTIR && clic && editable) op_partir(mx, mz, R_P * 1.5f);
    else if (S.herr == H_PINTAR && clic && editable) op_pintar(mx, mz, R_P);
    else if (S.herr == H_BANDERA && clic && editable) op_bandera(siguiente_bandera(), ax, az);
    else if (S.herr == H_OBJETO && clic && editable) { op_objeto(ax, az); }

    // ---- lo que hay bajo el raton ----
    if (hov && l) {
        int s = sector_en(S.cur, mx, mz);
        char t[160];
        if (s >= 0 && s < l->nsector) {
            const G3DWldSector& sc = l->sector[s];
            snprintf(t, sizeof t, "(%.2f, %.2f)  sector %d: suelo %.2f, techo %.2f%s%s", mx, mz, s, sc.floor_h, sc.ceil_h,
                     sc.ceil_h <= sc.floor_h ? " (macizo)" : "", !sc.floor_tex ? " (hueco)" : "");
        } else snprintf(t, sizeof t, "(%.2f, %.2f)", mx, mz);
        dl->AddText(ImVec2(p0.x + 8, p0.y + tam.y - 22), IM_COL32(220, 220, 220, 255), t);
    }
    if (S.uniendo) dl->AddText(ImVec2(p0.x + 8, p0.y + 8), IM_COL32(255, 200, 60, 255), "Clic en el sector con el que unirlo (Esc: no)");
    if (S.uniendo && ImGui::IsKeyPressed(ImGuiKey_Escape)) S.uniendo = false;
    dl->PopClipRect();
}

// ---------------------------------------------------------------------------
//  Paneles
// ---------------------------------------------------------------------------
static const char* nombre_tipo_tex(const G3DWldTex& t) {
    if (t.kind == G3D_WLD_TEX_PNG) return "imagen";
    if (t.kind == G3D_WLD_TEX_ANIM) return "animada";
    return t.alpha > 0 && t.alpha < 0.999f ? "cristal" : "grafico";
}
/* lo que se ve de un codigo: su grafico del FPG, o el primero de la textura del mapa con ese codigo */
static const H2FpgGraph* miniatura(int code) {
    const G3DWldTex* t = S.map ? g3d_wldmap_find_tex(S.map, code) : nullptr;
    if (t && t->kind != G3D_WLD_TEX_PNG && t->first > 0) return grafico(t->first);
    return grafico(code);
}
static bool boton_tex_mapa(const G3DWldTex& t, float lado) {
    const H2FpgGraph* g = miniatura(t.code);
    bool r = (g && g->img.tex) ? ImGui::ImageButton("##m", (ImTextureID)(intptr_t)g->img.tex, ImVec2(lado, lado))
                               : ImGui::Button(std::to_string(t.code).c_str(), ImVec2(lado + 8, lado + 6));
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%d: %s%s%s", t.code, nombre_tipo_tex(t), t.path[0] ? " " : "", t.path);
    return r;
}

static bool elegir_grafico(const char* id, int* code, bool permite_cero) {
    bool cambio = false;
    ImGui::PushID(id);
    const H2FpgGraph* g = miniatura(*code);
    char et[48];
    if (*code == 0) snprintf(et, sizeof et, "ninguno##b");
    else snprintf(et, sizeof et, "%d##b", *code);
    if (g && g->img.tex) {
        if (ImGui::ImageButton("##img", (ImTextureID)(intptr_t)g->img.tex, ImVec2(28, 28))) ImGui::OpenPopup("pal");
        ImGui::SameLine(); ImGui::Text("%d", *code);
    } else if (ImGui::Button(et, ImVec2(60, 0))) ImGui::OpenPopup("pal");
    { const char* fin = strstr(id, "##"); ImGui::SameLine(); ImGui::TextUnformatted(id, fin); }
    if (ImGui::BeginPopup("pal")) {
        if (permite_cero && ImGui::Button("ninguno (0)")) { *code = 0; cambio = true; ImGui::CloseCurrentPopup(); }
        if (S.fpg.n == 0 && !(S.map && S.map->ntex)) ImGui::TextDisabled("Elige un FPG en el panel Texturas");
        if (S.map && S.map->ntex) {
            ImGui::TextDisabled("Del mapa:");
            for (int i = 0; i < S.map->ntex; i++) {
                const G3DWldTex& t = S.map->tex[i];
                ImGui::PushID(10000 + i); if (i % 10) ImGui::SameLine();   // en filas de 10 (un mapa de Doom trae cien)
                if (boton_tex_mapa(t, 28)) { *code = t.code; cambio = true; ImGui::CloseCurrentPopup(); }
                ImGui::PopID();
            }
        }
        int col = 0;
        for (int i = 0; i < S.fpg.n; i++) {
            const H2FpgGraph& gg = S.fpg.g[i];
            ImGui::PushID(i);
            if (gg.img.tex && ImGui::ImageButton("##g", (ImTextureID)(intptr_t)gg.img.tex, ImVec2(40, 40))) { *code = gg.code; cambio = true; ImGui::CloseCurrentPopup(); }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%d %s", gg.code, gg.name);
            ImGui::PopID();
            if (++col % 8) ImGui::SameLine();
        }
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return cambio;
}

/* un campo que se arrastra: un paso de deshacer por arrastre, no uno por frame */
template <typename F> static bool campo(F fn) {
    bool c = fn();
    if (ImGui::IsItemActivated()) apuntar();
    if (c) hecho();
    if (ImGui::IsItemDeactivatedAfterEdit()) { /* ya apuntado */ }
    return c;
}

static void panel_capas() {
    if (!ImGui::Begin(ICON_FA_LAYER_GROUP "  Capas")) { ImGui::End(); return; }
    if (!S.map) { ImGui::End(); return; }
    ImGui::TextDisabled("Cada capa es una planta del edificio");
    static bool pide_nueva = false; static float elev_nueva = 3.2f; static bool copiar = true; static char nombre[32] = "Planta";
    if (ImGui::Button(ICON_FA_PLUS " Nueva encima")) {
        float top = 0.0f;
        for (int i = 0; i < S.map->nlayer; i++) top = std::max(top, techo_de_capa(i));
        elev_nueva = std::round((techo_de_capa(S.cur) + 0.2f) * 100.0f) / 100.0f;
        snprintf(nombre, sizeof nombre, "Planta %d", S.map->nlayer);
        pide_nueva = true; ImGui::OpenPopup("nueva_capa");
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Una planta mas, encima de la que estas");
    ImGui::SameLine();
    static bool confirma = false;
    if (ImGui::Button(ICON_FA_TRASH " Borrar") && S.map->nlayer > 1) { confirma = true; ImGui::OpenPopup("borrar_capa"); }
    if (ImGui::BeginPopup("nueva_capa")) {
        ImGui::InputText("Nombre", nombre, sizeof nombre);
        ImGui::DragFloat("Elevacion (m)", &elev_nueva, 0.05f, -100.0f, 1000.0f, "%.2f");
        ImGui::TextDisabled("Por defecto, el techo mas alto de esta capa + 20 cm de forjado");
        ImGui::Checkbox("Copiar el contorno de esta capa", &copiar);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Lo normal en un edificio: las paredes de fuera siguen arriba.\nSu suelo pasa a ser un forjado de 20 cm.");
        if (ImGui::Button("Crear")) { op_capa_nueva(elev_nueva, copiar, nombre); ImGui::CloseCurrentPopup(); pide_nueva = false; }
        ImGui::SameLine(); if (ImGui::Button("Cancelar")) { ImGui::CloseCurrentPopup(); pide_nueva = false; }
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopup("borrar_capa")) {
        ImGui::Text("Borrar la capa '%s'?", S.map->layer[S.cur].name);
        if (ImGui::Button("Si, borrarla")) { op_quitar_capa(S.cur); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine(); if (ImGui::Button("No")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::Separator();
    // de arriba abajo, como un edificio
    for (int i = S.map->nlayer - 1; i >= 0; i--) {
        ImGui::PushID(i);
        bool v = S.visible[i], b = S.bloqueada[i];
        if (ImGui::Checkbox("##v", &v)) { S.visible[i] = v; S.geo_sucia = true; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Se ve (en planta y en 3D)");
        ImGui::SameLine();
        if (ImGui::Checkbox("##b", &b)) S.bloqueada[i] = b;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Bloqueada: no se puede cambiar");
        ImGui::SameLine();
        char et[80]; snprintf(et, sizeof et, "%s%s  (%.2f m)", b ? ICON_FA_LOCK " " : "", S.map->layer[i].name, S.map->layer[i].elevation);
        if (ImGui::Selectable(et, S.cur == i)) { S.cur = i; S.sel_sector = S.sel_pared = S.sel_bandera = S.sel_objeto = -1; S.trazo.clear(); }
        ImGui::PopID();
    }
    ImGui::Separator();
    if (G3DWldLayer* l = capa()) {
        ImGui::TextDisabled("CAPA ACTUAL");
        char nb[32]; memcpy(nb, l->name, 32);
        if (ImGui::InputText("Nombre##capa", nb, sizeof nb)) { apuntar(); memcpy(l->name, nb, 32); l->name[31] = 0; S.cambiado = true; }
        float e = l->elevation;
        if (campo([&] { return ImGui::DragFloat("Elevacion##capa", &e, 0.05f, -100.0f, 1000.0f, "%.2f m"); })) l->elevation = e;
        if (ImGui::IsItemDeactivatedAfterEdit()) ordenar_capas();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Sube o baja la planta entera");
        ImGui::Text("%d sectores, %d paredes, %d banderas", l->nsector, l->nwall, l->nflag);
    }
    ImGui::Separator();
    ImGui::Checkbox("Ver la capa de abajo", &S.cebolla);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Papel cebolla: para alinear las paredes de esta planta con las de abajo\n(los vertices de abajo atraen el raton)");
    ImGui::Checkbox("Ver todas", &S.todas);
    ImGui::End();
}

/* los campos de un objeto; plantilla: el de la herramienta Objeto (sin pasos de deshacer) */
static void editar_objeto(G3DWldObject& o, bool plantilla) {
    auto ed = [&](auto fn) { return plantilla ? fn() : campo(fn); };
    int k = o.kind - 1;
    if (ed([&] { return ImGui::Combo("Tipo", &k, "Modelo\0Luz\0Fuego\0Humo\0Zona\0Puerta (modelo con bisagra)\0Sonido\0"); })) {
        o.kind = k + 1;
        if (plantilla) o.y = o.kind == G3D_WLD_OBJ_LIGHT ? 2.0f : 0.0f;   // una luz, cerca del techo; lo demas, en el suelo
    }
    bool con_modelo = o.kind == G3D_WLD_OBJ_MODEL || o.kind == G3D_WLD_OBJ_DOOR;
    if (con_modelo) {
        ed([&] { return ImGui::InputText("Archivo", o.path, sizeof o.path); });
        if (ImGui::BeginCombo("##modelos", "Elegir un modelo junto al mapa...")) {
            if (ImGui::IsWindowAppearing()) buscar_modelos();
            if (S.modelos.empty()) ImGui::TextDisabled("(no hay .glb .gltf .obj .fbx en la carpeta del mapa)");
            for (auto& m : S.modelos)
                if (ImGui::Selectable(m.c_str(), m == o.path)) {
                    if (!plantilla) apuntar();
                    snprintf(o.path, sizeof o.path, "%s", m.c_str());
                    if (!plantilla) hecho();
                }
            ImGui::EndCombo();
        }
    }
    if (o.kind == G3D_WLD_OBJ_SOUND) {
        ed([&] { return ImGui::InputText("Archivo", o.path, sizeof o.path); });
        if (ImGui::BeginCombo("##sonidos", "Elegir un sonido junto al mapa...")) {
            if (ImGui::IsWindowAppearing()) buscar_modelos(true);
            if (S.sonidos.empty()) ImGui::TextDisabled("(no hay .wav ni .ogg en la carpeta del mapa)");
            for (auto& m : S.sonidos)
                if (ImGui::Selectable(m.c_str(), m == o.path)) {
                    if (!plantilla) apuntar();
                    snprintf(o.path, sizeof o.path, "%s", m.c_str());
                    if (!plantilla) hecho();
                }
            ImGui::EndCombo();
        }
    }
    if (!plantilla) {
        float x = (float)o.x, z = (float)o.z;
        if (ed([&] { return ImGui::DragFloat("x##o", &x, 0.05f); })) o.x = x;
        if (ed([&] { return ImGui::DragFloat("z##o", &z, 0.05f); })) o.z = z;
    }
    ed([&] { return ImGui::DragFloat("Altura", &o.y, 0.05f, -50, 50, "%.2f m sobre el suelo"); });
    if (con_modelo || o.kind == G3D_WLD_OBJ_ZONE || (o.kind == G3D_WLD_OBJ_LIGHT && (o.flags & G3D_WLD_OBJ_SPOT)))
        ed([&] { return ImGui::DragFloat("Giro", &o.yaw, 1.0f, -360, 360, "%.0f grados"); });
    if (o.kind == G3D_WLD_OBJ_MODEL || (o.kind == G3D_WLD_OBJ_LIGHT && (o.flags & G3D_WLD_OBJ_SPOT)))
        ed([&] { return ImGui::DragFloat("Cabeceo", &o.pitch, 1.0f, -90, 90, "%.0f grados"); });
    if (con_modelo) {
        ed([&] { return ImGui::DragFloat("Alabeo", &o.roll, 1.0f, -180, 180, "%.0f grados"); });
        ed([&] { return ImGui::DragFloat("Escala", &o.sx, 0.01f, 0, 100, o.sx > 0 ? "%.2f" : "1 (0)"); });
        ed([&] { return ImGui::DragFloat("Escala y", &o.sy, 0.01f, 0, 100, o.sy > 0 ? "%.2f" : "la de arriba"); });
        ed([&] { return ImGui::DragFloat("Escala z", &o.sz, 0.01f, 0, 100, o.sz > 0 ? "%.2f" : "la de arriba"); });
        if (o.kind == G3D_WLD_OBJ_MODEL) {
            bool sol = (o.flags & G3D_WLD_OBJ_SOLID) != 0;
            if (ImGui::Checkbox("Solido (no se atraviesa)", &sol)) { if (!plantilla) apuntar(); o.flags ^= G3D_WLD_OBJ_SOLID; if (!plantilla) hecho(); }
        }
    }
    auto bandera = [&](const char* txt, int bit, const char* ayuda) {
        bool b = (o.flags & bit) != 0;
        if (ImGui::Checkbox(txt, &b)) { if (!plantilla) apuntar(); o.flags ^= bit; if (!plantilla) hecho(); }
        if (ayuda && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", ayuda);
    };
    if (o.kind == G3D_WLD_OBJ_DOOR) {
        ed([&] { return ImGui::DragFloat("Abre", &o.p0, 1.0f, -180, 180, o.p0 != 0 ? "%.0f grados" : "90 grados"); });
        ed([&] { return ImGui::DragFloat("Velocidad", &o.p1, 1.0f, 0, 720, o.p1 > 0 ? "%.0f grados/s" : "120 grados/s"); });
        bandera("Bisagra a la derecha", G3D_WLD_OBJ_HINGE_R, "Gira sobre su borde +x en vez del -x (mirando el modelo de frente)");
        ImGui::SameLine();
        bandera("Automatica", G3D_WLD_OBJ_AUTO, "Se abre sola al acercarse y se cierra a los 3 s");
        ImGui::TextDisabled("E la abre y la cierra; su etiqueta, con G3D_WLD_MOVER_START\no con una zona que la active");
    }
    if (o.kind == G3D_WLD_OBJ_SOUND) {
        ed([&] { return ImGui::DragFloat("Se oye hasta", &o.p0, 0.1f, 0, 500, o.p0 > 0 ? "%.1f m" : "15 m"); });
        ed([&] { return ImGui::DragFloat("Volumen", &o.p1, 0.01f, 0, 1, o.p1 > 0 ? "%.2f" : "1"); });
        bandera("En bucle", G3D_WLD_OBJ_LOOP, "Suena sin parar: siempre (etiqueta 0) o mientras se mueve lo de su etiqueta (un ascensor)");
        ImGui::TextDisabled(o.flags & G3D_WLD_OBJ_LOOP ? "Etiqueta 0: siempre. Otra: mientras se mueve\nlo que tiene esa etiqueta"
                                                       : "Suena una vez cada vez que empieza a moverse lo de\nsu etiqueta (o una zona la activa).\nEl juego: G3D_WLD_SOUND_PLAY(i)");
        ImGui::TextDisabled("Las paredes y las puertas cerradas lo apagan");
    }
    if (o.kind == G3D_WLD_OBJ_ZONE && !plantilla) {
        int a = o.action;
        if (ed([&] { return ImGui::Combo("Al entrar", &a, "Nada\0Activar una etiqueta\0Mostrar un mensaje\0Llevar a una bandera\0Ir a otro mapa\0"); })) o.action = a;
        if (o.action == G3D_WLD_ZONE_START) ed([&] { return ImGui::InputInt("Etiqueta##acc", &o.target); });
        if (o.action == G3D_WLD_ZONE_TELEPORT) ed([&] { return ImGui::InputInt("Bandera##acc", &o.target); });
        if (o.action == G3D_WLD_ZONE_EXIT) {
            ed([&] { return ImGui::InputText("Mapa##acc", o.path, sizeof o.path); });
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Otro .wld de la carpeta de este (nivel2.wld). Vacio: lo decide el juego\n"
                                                          "(G3D_WLD_LEAVING). En el juego: G3D_WLD_NEXT_MAP y G3D_WLD_ARRIVE");
            ed([&] { return ImGui::InputInt("Bandera de llegada##acc", &o.target); });
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Donde aparece en el mapa nuevo (0: la de inicio)");
        }
        if (o.action == G3D_WLD_ZONE_MESSAGE) ed([&] { return ImGui::InputText("Mensaje", o.text, sizeof o.text); });
        if (o.action) bandera("Solo la primera vez", G3D_WLD_OBJ_ONCE, nullptr);
    }
    if (o.kind == G3D_WLD_OBJ_ZONE) {
        ed([&] { return ImGui::DragFloat("Ancho", &o.sx, 0.05f, 0, 500, o.sx > 0 ? "%.2f m" : "2 m"); });
        ed([&] { return ImGui::DragFloat("Alto", &o.sy, 0.05f, 0, 500, o.sy > 0 ? "%.2f m" : "2 m"); });
        ed([&] { return ImGui::DragFloat("Fondo", &o.sz, 0.05f, 0, 500, o.sz > 0 ? "%.2f m" : "2 m"); });
    }
    if (o.kind == G3D_WLD_OBJ_LIGHT) {
        ed([&] { return ImGui::DragFloat("Intensidad", &o.p0, 0.05f, 0, 100, o.p0 > 0 ? "%.2f" : "1"); });
        ed([&] { return ImGui::DragFloat("Alcance", &o.p1, 0.1f, 0, 500, o.p1 > 0 ? "%.1f m" : "8 m"); });
        bool foco = (o.flags & G3D_WLD_OBJ_SPOT) != 0, som = (o.flags & G3D_WLD_OBJ_SHADOW) != 0;
        if (ImGui::Checkbox("Foco (un cono)", &foco)) { if (!plantilla) apuntar(); o.flags ^= G3D_WLD_OBJ_SPOT; if (!plantilla) hecho(); }
        ImGui::SameLine();
        if (ImGui::Checkbox("Sombras", &som)) { if (!plantilla) apuntar(); o.flags ^= G3D_WLD_OBJ_SHADOW; if (!plantilla) hecho(); }
    }
    if (o.kind == G3D_WLD_OBJ_FIRE || o.kind == G3D_WLD_OBJ_SMOKE)
        ed([&] { return ImGui::DragFloat("Tamano", &o.p0, 0.02f, 0, 20, o.p0 > 0 ? "%.2f" : "1"); });
    if (o.kind == G3D_WLD_OBJ_SMOKE)
        ed([&] { return ImGui::DragFloat("Cantidad", &o.p1, 0.01f, 0, 1, o.p1 > 0 ? "%.2f" : "1"); });
    if (o.kind == G3D_WLD_OBJ_MODEL || o.kind == G3D_WLD_OBJ_LIGHT || o.kind == G3D_WLD_OBJ_SMOKE) {
        float c[3] = { o.r, o.g, o.b };
        if (ed([&] { return ImGui::ColorEdit3(o.kind == G3D_WLD_OBJ_MODEL ? "Tinte" : "Color", c); })) { o.r = c[0]; o.g = c[1]; o.b = c[2]; }
        ImGui::SameLine(); ImGui::TextDisabled("(negro = el de siempre)");
    }
    if (!plantilla) {
        ed([&] { return ImGui::InputText("Nombre##o", o.name, sizeof o.name); });
        ed([&] { return ImGui::InputInt("Etiqueta##o", &o.tag); });
        ImGui::TextDisabled("Para el juego: G3D_WLD_OBJECT_FIND(nombre), _TAG(i)");
    }
}

static void panel_propiedades() {
    if (!ImGui::Begin(ICON_FA_SLIDERS "  Propiedades WLD")) { ImGui::End(); return; }
    G3DWldLayer* l = capa();
    if (!S.map || !l) { ImGui::End(); return; }
    bool ed = !capa_bloqueada();
    if (!ed) ImGui::TextColored(ImVec4(1, 0.7f, 0.3f, 1), ICON_FA_LOCK " capa bloqueada");
    ImGui::BeginDisabled(!ed);
    if (S.sel_sector >= 0 && S.sel_sector < l->nsector) {
        G3DWldSector& s = l->sector[S.sel_sector];
        ImGui::SeparatorText("Sector");
        ImGui::Text("Sector %d de '%s'", S.sel_sector, l->name);
        campo([&] { return ImGui::DragFloat("Suelo (m)", &s.floor_h, 0.05f, -100, 100, "%.2f"); });
        campo([&] { return ImGui::DragFloat("Techo (m)", &s.ceil_h, 0.05f, -100, 100, "%.2f"); });
        ImGui::TextDisabled("Sobre la elevacion de la capa. Techo = suelo: macizo");
        if (elegir_grafico("Suelo", &s.floor_tex, true)) { apuntar(); hecho(); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Sin grafico: un hueco (se ve la capa de abajo)");
        if (elegir_grafico("Techo", &s.ceil_tex, true)) { apuntar(); hecho(); }
        campo([&] { return ImGui::DragFloat("Forjado (m)", &s.slab, 0.01f, 0, 50, "%.2f"); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Grosor del suelo como bloque macizo: se ve desde abajo y por los cantos");
        if (s.slab > 0 && elegir_grafico("Bajo el forjado", &s.slab_tex, true)) { apuntar(); hecho(); }
        campo([&] { return ImGui::InputInt("Etiqueta", &s.tag); });
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Para el codigo del juego: G3D_WLD_TAG_AT.\n"
                                                      "Una cabina y las puertas con su misma etiqueta van juntas");
        {   const char* tipos[] = { "Quieto", "Puerta", "Plataforma", "Cabina (ascensor cerrado)", "Corredera" };
            int tipo = std::clamp(s.move & G3D_WLD_MOVE_KIND, 0, 4);
            if (ImGui::Combo("Movimiento", &tipo, tipos, 5)) { apuntar(); s.move = (s.move & ~G3D_WLD_MOVE_KIND) | tipo; hecho(); }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Puerta: el techo baja hasta el suelo (cerrada) y sube al abrir.\n"
                                                          "Corredera: la hoja se mete en la pared de al lado (el hueco de la puerta en un muro grueso).\n"
                                                          "Plataforma: el suelo sube hasta 'Hasta' y vuelve.\n"
                                                          "Cabina: suelo, techo y paredes juntos, parando en cada capa hasta 'Hasta'.\n"
                                                          "En el juego: E (G3D_WLD_USE) o G3D_WLD_MOVER_START(etiqueta)");
            if (tipo) {
                if (tipo == G3D_WLD_MOVE_LIFT || tipo == G3D_WLD_MOVE_CABIN) {
                    campo([&] { return ImGui::DragFloat("Hasta (m)", &s.move_to, 0.05f, -100, 500, "%.2f"); });
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Altura a la que llega el suelo, sobre la elevacion de esta capa");
                }
                campo([&] { return ImGui::DragFloat("Velocidad (m/s)", &s.move_speed, 0.05f, 0, 50, "%.2f"); });
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("0: la de siempre (2 m/s)");
                campo([&] { return ImGui::DragFloat("Espera (s)", &s.move_wait, 0.1f, 0, 600, "%.1f"); });
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Tiempo abierta (puerta) o arriba (plataforma) antes de volver sola. 0: hasta que se use otra vez");
                if (tipo == G3D_WLD_MOVE_DOOR || tipo == G3D_WLD_MOVE_SLIDE) {
                    const char* llaves[] = { "Ninguna", "Azul", "Amarilla", "Roja" };
                    int ll = s.key & G3D_WLD_KEY_RED ? 3 : s.key & G3D_WLD_KEY_YELLOW ? 2 : s.key & G3D_WLD_KEY_BLUE ? 1 : 0;
                    if (ImGui::Combo("Llave", &ll, llaves, 4)) {
                        apuntar(); s.key = ll == 1 ? G3D_WLD_KEY_BLUE : ll == 2 ? G3D_WLD_KEY_YELLOW : ll == 3 ? G3D_WLD_KEY_RED : 0; hecho();
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("No se abre sin esa llave. El juego dice cuales tiene: G3D_MAP_KEYS\n"
                                                                  "(G3D_KEY_BLUE | G3D_KEY_YELLOW | G3D_KEY_RED); G3D_MAP_LOCKED: cual le falto");
                }
                if (tipo == G3D_WLD_MOVE_SLIDE) {
                    const char* hojas[] = { "Dos hojas, desde el centro", "Una hoja, hacia -x / -z", "Una hoja, hacia +x / +z" };
                    int h = (s.move & G3D_WLD_MOVE_SLIDE_NEG) && !(s.move & G3D_WLD_MOVE_SLIDE_POS) ? 1 :
                            (s.move & G3D_WLD_MOVE_SLIDE_POS) && !(s.move & G3D_WLD_MOVE_SLIDE_NEG) ? 2 : 0;
                    if (ImGui::Combo("Hojas", &h, hojas, 3)) {
                        apuntar(); s.move &= ~(G3D_WLD_MOVE_SLIDE_NEG | G3D_WLD_MOVE_SLIDE_POS);
                        if (h == 1) s.move |= G3D_WLD_MOVE_SLIDE_NEG; else if (h == 2) s.move |= G3D_WLD_MOVE_SLIDE_POS;
                        hecho();
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Se deslizan a lo largo del lado mas largo del sector");
                }
                if (tipo == G3D_WLD_MOVE_DOOR || tipo == G3D_WLD_MOVE_SLIDE) {
                    int g = grafico_puerta(l, S.sel_sector, 0);
                    if (elegir_grafico("Grafico de la puerta", &g, false)) { apuntar(); grafico_puerta(l, S.sel_sector, g); hecho(); }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("La hoja que baja al cerrar, por las dos caras.\nSi es el de la pared, la puerta cerrada no se distingue");
                }
                if (tipo != G3D_WLD_MOVE_CABIN) {
                    bool au = (s.move & G3D_WLD_MOVE_AUTO) != 0;
                    if (ImGui::Checkbox("Automatica", &au)) { apuntar(); s.move ^= G3D_WLD_MOVE_AUTO; hecho(); }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Se abre al acercarse (puerta) o sube al pisarla (plataforma)");
                }
            }
        }
        {   float luz = s.bright > 0 ? s.bright : 1.0f;
            if (campo([&] { return ImGui::SliderFloat("Luz de la sala", &luz, 0.05f, 1.0f, "%.2f"); })) s.bright = luz >= 0.999f ? 0.0f : luz;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Cuanto alumbran sus luces automaticas (las de G3D_WLD_LIGHTS). 1: la de siempre");
        }
        {   const char* tipos[] = { "Plano", "Suelo en rampa", "Techo en rampa", "Suelo y techo en rampa" };
            int k = std::clamp(s.slope & 3, 0, 3);
            if (ImGui::Combo("Rampa", &k, tipos, 4)) {
                apuntar();
                if ((k & G3D_WLD_SLOPE_FLOOR) && !(s.slope & G3D_WLD_SLOPE_FLOOR)) s.floor_to = s.floor_h + 1.0f;
                if ((k & G3D_WLD_SLOPE_CEIL) && !(s.slope & G3D_WLD_SLOPE_CEIL)) s.ceil_to = s.ceil_h + 1.0f;
                s.slope = k;
                hecho();
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("El suelo (o el techo) es un plano inclinado: en el extremo de atras esta a la\n"
                                                          "altura de Suelo (Techo) y en el de delante, hacia donde sube, a la de 'al final'.\n"
                                                          "Un sector que se mueve no lleva rampa");
            if (k) {
                campo([&] { return ImGui::SliderFloat("Hacia (grados)", &s.slope_dir, 0.0f, 360.0f, "%.0f"); });
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Hacia donde sube: 0 = +z, 90 = +x, 180 = -z, 270 = -x (la flecha en la planta)");
                const char* dirs[] = { "+z", "+x", "-z", "-x" };
                for (int d = 0; d < 4; d++) {
                    if (d) ImGui::SameLine();
                    if (ImGui::SmallButton(dirs[d])) { apuntar(); s.slope_dir = 90.0f * d; hecho(); }
                }
                if (k & G3D_WLD_SLOPE_FLOOR) campo([&] { return ImGui::DragFloat("Suelo al final (m)", &s.floor_to, 0.05f, -100, 500, "%.2f"); });
                if (k & G3D_WLD_SLOPE_CEIL) campo([&] { return ImGui::DragFloat("Techo al final (m)", &s.ceil_to, 0.05f, -100, 500, "%.2f"); });
                if (ImGui::Button(ICON_FA_LINK " Ajustar a los vecinos")) { apuntar(); if (!rampa_ajustar(l, S.sel_sector)) S.deshacer.pop_back(); else hecho(); }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("El suelo de atras a la altura del sector de atras y el de delante a la del de delante\n"
                                                              "(los que tocan sus extremos en esta capa): la rampa los une sin escalon");
                if (s.move & G3D_WLD_MOVE_KIND) ImGui::TextColored(ImVec4(1, 0.7f, 0.3f, 1), "Un sector que se mueve no lleva rampa");
            }
        }
        {   const char* liq[] = { "Ninguno", "Agua", "Lava", "Acido" };
            int k = std::clamp(s.liquid, 0, 3);
            if (ImGui::Combo("Liquido", &k, liq, 4)) {
                apuntar(); s.liquid = k;
                if (k && s.liquid_h <= s.floor_h) s.liquid_h = s.floor_h + std::min(1.0f, std::max(0.1f, (s.ceil_h - s.floor_h) * 0.5f));
                hecho();
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Una superficie sobre todo el suelo del sector (una piscina: el suelo mas bajo que el de al lado).\n"
                                                          "En el agua y el acido se nada solo; en la lava se anda (y brilla).\n"
                                                          "Para hacer dano: G3D_WLD_LIQUID_AT(x, y, z)");
            if (k) {
                campo([&] { return ImGui::DragFloat("Superficie (m)", &s.liquid_h, 0.05f, -100, 100, "%.2f"); });
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Altura de la superficie sobre la elevacion de la capa (por encima del suelo del sector)");
                if (s.liquid_h <= s.floor_h) ImGui::TextColored(ImVec4(1, 0.7f, 0.3f, 1), "Por debajo del suelo: no se ve");
                if (s.move & G3D_WLD_MOVE_KIND) ImGui::TextColored(ImVec4(1, 0.7f, 0.3f, 1), "Un sector que se mueve no lleva liquido");
            }
        }
        if (ImGui::Button(ICON_FA_OBJECT_GROUP " Unir con...")) S.uniendo = true, S.herr = H_SELEC;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Y luego clic en el otro sector: pasan a ser uno");
        ImGui::SameLine();
        if (ImGui::Button(ICON_FA_TRASH " Borrar")) op_borrar_sector(S.sel_sector);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Se queda en nada. Si estaba rodeado por otros, es un bloque macizo (como en DIV)");
    } else if (S.sel_pared >= 0 && S.sel_pared < l->nwall) {
        G3DWldWall& w = l->wall[S.sel_pared];
        ImGui::SeparatorText("Pared");
        ImGui::Text("Pared %d: sector %d | %s", S.sel_pared, w.front, w.back >= 0 ? std::to_string(w.back).c_str() : "nada");
        if (elegir_grafico("Central", &w.mid, true)) { apuntar(); hecho(); }
        if (elegir_grafico("Arriba", &w.top, true)) { apuntar(); hecho(); }
        if (elegir_grafico("Abajo", &w.bot, true)) { apuntar(); hecho(); }
        ImGui::TextDisabled("Arriba: sobre un techo mas bajo. Abajo: bajo un escalon");
        campo([&] { return ImGui::DragFloat("Desplazar x", &w.tex_x, 1.0f, -4096, 4096, "%.0f"); });
        campo([&] { return ImGui::DragFloat("Desplazar y", &w.tex_y, 1.0f, -4096, 4096, "%.0f"); });
        campo([&] { return ImGui::InputInt("Etiqueta##p", &w.tag); });
        bool panel = (w.flags & G3D_WLD_WALL_PANE) != 0;
        if (ImGui::Checkbox("Panel (cristal, reja)", &panel)) { apuntar(); w.flags ^= G3D_WLD_WALL_PANE; hecho(); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Entre dos sectores abiertos: el grafico Central tapa el hueco de suelo a techo.\n"
                                                      "Con una textura de cristal del mapa (panel Texturas) se ve a traves.");
        bool inter = (w.flags & G3D_WLD_WALL_SWITCH) != 0;
        if (ImGui::Checkbox("Interruptor", &inter)) { apuntar(); w.flags ^= G3D_WLD_WALL_SWITCH; hecho(); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Al usarlo (E en el juego, G3D_WLD_USE) se ponen en marcha las puertas,\n"
                                                      "plataformas y ascensores con su Etiqueta");
        if (inter) {
            ImGui::SameLine();
            bool una = (w.flags & G3D_WLD_WALL_ONCE) != 0;
            if (ImGui::Checkbox("Solo una vez", &una)) { apuntar(); w.flags ^= G3D_WLD_WALL_ONCE; hecho(); }
            if (w.tag == 0) ImGui::TextColored(ImVec4(1, 0.7f, 0.3f, 1), "Sin etiqueta no pone nada en marcha");
        }
        if (w.back >= 0 && ImGui::TreeNode("La otra cara")) {
            ImGui::TextDisabled("Como se ve desde el sector %d. Sin ninguno: igual que esta cara", w.back);
            if (elegir_grafico("Central##b", &w.bmid, true)) { apuntar(); hecho(); }
            if (elegir_grafico("Arriba##b", &w.btop, true)) { apuntar(); hecho(); }
            if (elegir_grafico("Abajo##b", &w.bbot, true)) { apuntar(); hecho(); }
            campo([&] { return ImGui::DragFloat("Desplazar x##b", &w.btex_x, 1.0f, -4096, 4096, "%.0f"); });
            campo([&] { return ImGui::DragFloat("Desplazar y##b", &w.btex_y, 1.0f, -4096, 4096, "%.0f"); });
            ImGui::TreePop();
        }
        if (ImGui::TreeNode("Como se colocan los graficos")) {
            struct { int f; const char* n; const char* t; } an[] = {
                { G3D_WLD_WALL_UPPER_LOW, "Arriba: colgado del techo bajo", "El grafico de Arriba empieza en el techo mas bajo (baja y sube con una puerta)" },
                { G3D_WLD_WALL_LOWER_CEIL, "Abajo: alineado con el techo", "El grafico de Abajo sigue al de la pared de encima, como si fuera uno" },
                { G3D_WLD_WALL_MID_FLOOR, "Central: apoyado en el suelo", "El grafico Central empieza en el suelo en vez de colgar del techo" },
                { G3D_WLD_WALL_PANE_ONCE, "Panel: una sola vez", "Un panel (una reja) de la altura de su grafico, sin repetirse hacia arriba y abajo" } };
            for (auto& a : an) {
                bool on = (w.flags & a.f) != 0;
                if (ImGui::Checkbox(a.n, &on)) { apuntar(); w.flags ^= a.f; hecho(); }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", a.t);
            }
            ImGui::TreePop();
        }
    } else if (S.sel_objeto >= 0 && S.sel_objeto < l->nobj) {
        G3DWldObject& o = l->obj[S.sel_objeto];
        ImGui::SeparatorText(NOMBRE_OBJ[o.kind >= 1 && o.kind <= G3D_WLD_OBJ_KINDS ? o.kind : 0]);
        editar_objeto(o, false);
        if (ImGui::Button(ICON_FA_TRASH " Quitar##o")) op_quitar_objeto(S.sel_objeto);
    } else if (S.sel_bandera >= 0 && S.sel_bandera < l->nflag) {
        G3DWldFlag& f = l->flag[S.sel_bandera];
        ImGui::SeparatorText("Bandera");
        campo([&] { return ImGui::InputInt("Numero", &f.number); });
        float x = (float)f.x, z = (float)f.z;
        if (campo([&] { return ImGui::DragFloat("x", &x, 0.05f); })) f.x = x;
        if (campo([&] { return ImGui::DragFloat("z", &z, 0.05f); })) f.z = z;
        if (ImGui::Button(ICON_FA_TRASH " Quitar")) op_quitar_bandera(S.sel_bandera);
    } else {
        ImGui::TextDisabled("Elige un sector, una pared, una bandera o un objeto\ncon la herramienta Seleccionar");
    }
    ImGui::EndDisabled();

    if (S.herr == H_OBJETO) {
        ImGui::SeparatorText("El objeto que se pone");
        editar_objeto(S.obj_nuevo, true);
    }
    ImGui::SeparatorText("Lo que se dibuja nuevo");
    ImGui::DragFloat("Suelo##n", &S.nuevo.floor_h, 0.05f, -100, 100, "%.2f m");
    ImGui::DragFloat("Techo##n", &S.nuevo.ceil_h, 0.05f, -100, 100, "%.2f m");
    elegir_grafico("Suelo##nt", &S.nuevo.floor_tex, true);
    elegir_grafico("Techo##nt", &S.nuevo.ceil_tex, true);
    elegir_grafico("Paredes##nt", &S.tex_pared, false);
    ImGui::TextDisabled("En las capas de arriba el suelo lleva\n20 cm de forjado");
    ImGui::DragFloat("Alto de bloque", &S.bloque_alto, 0.05f, 0.05f, 100, "%.2f m");
    ImGui::DragFloat("Bloque desde", &S.bloque_desde, 0.05f, -100, 100, "%.2f m");
    { const char* dirs[] = { "+z (abajo en la planta)", "-z (arriba)", "+x (derecha)", "-x (izquierda)" };
      ImGui::Combo("Escalera sube", &S.esc_dir, dirs, 4); }
    { const char* lados[] = { "-z (arriba en la planta)", "+z (abajo)", "-x (izquierda)", "+x (derecha)" };
      ImGui::Combo("Puerta del ascensor", &S.asc_lado, lados, 4); }
    if (ImGui::TreeNode("Graficos del ascensor")) {
        elegir_grafico("Suelo cabina", &S.asc_tex[0], true);
        elegir_grafico("Techo cabina", &S.asc_tex[1], true);
        elegir_grafico("Paredes cabina", &S.asc_tex[2], true);
        elegir_grafico("Puertas", &S.asc_tex[3], true);
        ImGui::TextDisabled("Sin grafico: el de las paredes");
        ImGui::TreePop();
    }

    ImGui::SeparatorText("Mapa");
    char t[32]; memcpy(t, S.map->title, 32);
    if (ImGui::InputText("Titulo", t, sizeof t)) { memcpy(S.map->title, t, 32); S.map->title[31] = 0; S.cambiado = true; }
    float tx = S.map->texel;
    if (campo([&] { return ImGui::DragFloat("Metros por pixel", &tx, 0.0005f, 0.001f, 1.0f, "%.4f"); })) S.map->texel = tx;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Tamano de los graficos en el mundo (DIV: 1/40 = 0.025)");
    elegir_grafico("Cielo", &S.map->sky, true);
    S.texto_activo = ImGui::GetIO().WantTextInput;
    ImGui::End();
}

static void panel_texturas() {
    if (!ImGui::Begin(ICON_FA_IMAGES "  Texturas")) { ImGui::End(); return; }
    if (ImGui::Button(ICON_FA_FOLDER_OPEN " Elegir FPG...")) { S.dlg_fpg.SetPwd(dir_del_mapa()); S.dlg_fpg.Open(); }
    ImGui::SameLine();
    ImGui::TextDisabled("%s", S.fpg_abs.empty() ? "(ninguno)" : fs::path(S.fpg_abs).filename().generic_string().c_str());
    ImGui::TextDisabled("Pintar:"); ImGui::SameLine();
    ImGui::RadioButton("Suelo", &S.pinta_que, P_SUELO); ImGui::SameLine();
    ImGui::RadioButton("Techo", &S.pinta_que, P_TECHO); ImGui::SameLine();
    ImGui::RadioButton("Pared", &S.pinta_que, P_PARED); ImGui::SameLine();
    ImGui::RadioButton("Forjado", &S.pinta_que, P_LOSA);
    ImGui::Separator();
    float ancho = ImGui::GetContentRegionAvail().x;
    int por_fila = std::max(1, (int)(ancho / 52.0f));
    for (int i = 0; i < S.fpg.n; i++) {
        const H2FpgGraph& g = S.fpg.g[i];
        if (!g.img.tex) continue;
        ImGui::PushID(i);
        bool sel = g.code == S.pinta_cod;
        if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.949f, 0.686f, 0.259f, 1.0f));
        if (ImGui::ImageButton("##t", (ImTextureID)(intptr_t)g.img.tex, ImVec2(40, 40))) { S.pinta_cod = g.code; S.herr = H_PINTAR; }
        if (sel) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%d  %s (%dx%d)", g.code, g.name, g.img.w, g.img.h);
        ImGui::PopID();
        if ((i + 1) % por_fila) ImGui::SameLine();
    }
    ImGui::NewLine();
    if (S.map) {
        ImGui::SeparatorText("Texturas del mapa");
        ImGui::TextDisabled("Codigos propios: cristales, animadas, imagenes PNG");
        if (ImGui::Button(ICON_FA_WINDOW_MAXIMIZE " Cristal")) S.pinta_cod = op_textura(0, G3D_WLD_TEX_GRAPH, S.pinta_cod, 0, 0, 0.35f, "");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("El grafico elegido, translucido. Ponlo de Central en una pared marcada como Panel");
        ImGui::SameLine();
        if (ImGui::Button(ICON_FA_FILM " Animada")) S.pinta_cod = op_textura(0, G3D_WLD_TEX_ANIM, S.pinta_cod, 4, 8.0f, 0, "");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Del grafico elegido en adelante, unos cuantos seguidos del FPG (agua, pantallas, fuego)");
        ImGui::SameLine();
        if (ImGui::Button(ICON_FA_FILE_IMAGE " PNG...")) { S.dlg_png.SetPwd(dir_del_mapa()); S.dlg_png.Open(); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Una imagen suelta (mejor junto al mapa: se guarda su ruta relativa)");
        int quitar = -1;
        for (int i = 0; i < S.map->ntex; i++) {
            G3DWldTex& t = S.map->tex[i];
            ImGui::PushID(20000 + i);
            if (boton_tex_mapa(t, 32)) { S.pinta_cod = t.code; S.herr = H_PINTAR; }
            ImGui::SameLine();
            ImGui::BeginGroup();
            ImGui::Text("%d  %s", t.code, nombre_tipo_tex(t));
            ImGui::SameLine(); if (ImGui::SmallButton(ICON_FA_TRASH)) quitar = t.code;
            ImGui::PushItemWidth(120);
            if (t.kind == G3D_WLD_TEX_PNG) ImGui::TextDisabled("%s", t.path);
            else if (elegir_grafico(t.kind == G3D_WLD_TEX_ANIM ? "Primero" : "Grafico", &t.first, false)) { apuntar(); hecho(); }
            if (t.kind == G3D_WLD_TEX_ANIM) {
                campo([&] { return ImGui::DragInt("Fotogramas", &t.count, 0.1f, 1, 256); });
                campo([&] { return ImGui::DragFloat("Por segundo", &t.fps, 0.1f, 0.1f, 60.0f, "%.1f"); });
            }
            campo([&] { return ImGui::SliderFloat("Opacidad", &t.alpha, 0.0f, 1.0f, t.alpha <= 0 ? "opaca" : "%.2f"); });
            ImGui::PopItemWidth();
            ImGui::EndGroup();
            ImGui::PopID();
        }
        if (quitar >= 0) { apuntar(); g3d_wldmap_remove_tex(S.map, quitar); hecho(); }
    }
    ImGui::End();
}

static const char* nombre_problema(int k) {
    switch (k) {
        case G3D_WLD_ISSUE_BAD_VERTEX:     return "pared con un vertice que no existe";
        case G3D_WLD_ISSUE_ZERO_WALL:      return "pared sin longitud";
        case G3D_WLD_ISSUE_CROSSING:       return "dos paredes se cruzan";
        case G3D_WLD_ISSUE_LAYERS_CROSS:   return "un sector queda por encima del forjado de la capa de arriba";
        case G3D_WLD_ISSUE_CEIL_IN_SLAB:   return "un techo se mete en el forjado de arriba";
        case G3D_WLD_ISSUE_GAP_UNDER_SLAB: return "hueco entre un techo y el forjado de arriba";
        case G3D_WLD_ISSUE_FLAG_OUTSIDE:   return "bandera fuera de todo sector";
        default:                           return "problema";
    }
}

static void panel_problemas() {
    if (!ImGui::Begin(ICON_FA_TRIANGLE_EXCLAMATION "  Problemas")) { ImGui::End(); return; }
    if (S.problemas.empty()) ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1), ICON_FA_CHECK " Nada que decir");
    for (size_t i = 0; i < S.problemas.size(); i++) {
        const G3DWldIssue& p = S.problemas[i];
        ImGui::PushID((int)i);
        bool aviso = p.kind == G3D_WLD_ISSUE_ZERO_WALL || p.kind == G3D_WLD_ISSUE_GAP_UNDER_SLAB || p.kind == G3D_WLD_ISSUE_FLAG_OUTSIDE;
        ImVec4 col = aviso ? ImVec4(1, 0.85f, 0.4f, 1) : ImVec4(1, 0.5f, 0.4f, 1);
        char t[200];
        snprintf(t, sizeof t, "%s (capa %d)", nombre_problema(p.kind), p.layer);
        ImGui::PushStyleColor(ImGuiCol_Text, col);
        if (ImGui::Selectable(t)) {
            if (p.layer >= 0 && p.layer < S.map->nlayer) S.cur = p.layer;
            S.ox = p.x; S.oz = p.z;
            if (p.sector >= 0) S.sel_sector = p.sector;
        }
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\nClic: ir alli", p.text);
        ImGui::PopID();
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------
//  Cada frame
// ---------------------------------------------------------------------------
void frame(PlantaHost& h) {
    S.host = &h;
    guion_paso();
    if (!S.map) nuevo_mapa();
    ajustar_vectores();

    // reconstruir: la planta en cuanto cambia, el 3D cuando se deja de arrastrar (y no mas de 6 veces por segundo)
    if (S.geo_sucia) {
        bool arrastrando = ImGui::IsMouseDown(ImGuiMouseButton_Left) && ImGui::IsAnyItemActive();
        bool toca_3d = !arrastrando && SDL_GetTicks() - S.ult_build > 150;
        reconstruir(toca_3d);
        if (toca_3d) S.geo_sucia = false;
    }
    if (S.encuadrar && S.plans.size()) { S.encuadrar = false; op_encuadrar(); }

    // ---- la ventana de la planta, con su barra ----
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4, 4));
    if (ImGui::Begin(ICON_FA_MAP "  Planta")) {
        if (ImGui::Button(ICON_FA_FILE " Nuevo")) ImGui::OpenPopup("nuevo_mapa");
        ImGui::SameLine();
        if (ImGui::Button(ICON_FA_FOLDER_OPEN " Abrir")) { S.dlg_abrir.SetPwd(dir_del_mapa()); S.dlg_abrir.Open(); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Un .wld nuevo o uno de DIV (se abre como una capa)");
        ImGui::SameLine();
        if (ImGui::Button(ICON_FA_FLOPPY_DISK " Guardar")) {
            if (S.path.empty()) { S.dlg_guardar.SetPwd(dir_del_mapa()); S.dlg_guardar.Open(); }
            else if (S.de_div) S.pedir_aviso_div = true;
            else guardar_en(S.path);
        }
        ImGui::SameLine();
        if (ImGui::Button("Como...")) { S.dlg_guardar.SetPwd(dir_del_mapa()); S.dlg_guardar.Open(); }
        ImGui::SameLine(0, 18);
        bool hay2 = !h.bgd2_bin.empty(), hay3 = !h.bgd3_bin.empty();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.65f, 0.25f, 1.0f));
        if (hay3) { if (ImGui::Button(ICON_FA_PLAY " Jugar")) jugar_aqui(true); }
        else if (hay2) { if (ImGui::Button(ICON_FA_PLAY " Jugar")) jugar_aqui(false); }
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Prueba el mapa tal como esta (no hace falta guardarlo).\nEmpiezas donde mira el visor 3D, en la capa en la que estas.");
        if (hay2 && hay3) {
            ImGui::SameLine();
            if (ImGui::Button("con BennuGD2")) jugar_aqui(false);
        }
        ImGui::SameLine(0, 18);
        if (ImGui::Button(ICON_FA_EXPAND)) op_encuadrar();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Encuadrar el mapa (planta y 3D)");
        ImGui::SameLine();
        ImGui::Checkbox("Rejilla", &S.ajustar);
        ImGui::SameLine(); ImGui::SetNextItemWidth(70);
        static const float pasos[] = { 0.05f, 0.1f, 0.125f, 0.25f, 0.5f, 1.0f };
        static const char* nombres[] = { "5 cm", "10 cm", "12.5 cm", "25 cm", "50 cm", "1 m" };
        int ip = 3; for (int i = 0; i < 6; i++) if (std::fabs(pasos[i] - S.rejilla) < 1e-4f) ip = i;
        if (ImGui::Combo("##rej", &ip, nombres, 6)) S.rejilla = pasos[ip];
        ImGui::SameLine(0, 18);
        ImGui::TextDisabled("%s%s", S.path.empty() ? "(sin guardar)" : fs::path(S.path).filename().generic_string().c_str(), S.cambiado ? " *" : "");
        if (ImGui::BeginPopup("nuevo_mapa")) {
            ImGui::Text("Empezar un mapa nuevo?%s", S.cambiado ? " Hay cambios sin guardar." : "");
            if (ImGui::Button("Si")) { nuevo_mapa(); ImGui::CloseCurrentPopup(); }
            ImGui::SameLine(); if (ImGui::Button("No")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        lienzo();
        if (!S.estado.empty()) {
            ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
            ImGui::GetWindowDrawList()->AddText(ImVec2(wp.x + ws.x - 8 - ImGui::CalcTextSize(S.estado.c_str()).x, wp.y + ws.y - 22),
                                                IM_COL32(200, 200, 200, 255), S.estado.c_str());
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();

    if (S.pedir_aviso_div) { ImGui::OpenPopup("aviso_div"); S.pedir_aviso_div = false; }
    if (ImGui::BeginPopupModal("aviso_div", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Este mapa es de DIV. Se guardara en el formato nuevo (con capas)\ny DIV ya no podra abrirlo.");
        if (ImGui::Button("Guardar encima")) { guardar_en(S.path); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (ImGui::Button("Guardar como...")) { S.dlg_guardar.SetPwd(dir_del_mapa()); S.dlg_guardar.Open(); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (ImGui::Button("Cancelar")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (S.pedir_wad) { ImGui::OpenPopup("abrir_wad"); S.pedir_wad = false; }
    ImGui::SetNextWindowSize(ImVec2(420, 0), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("abrir_wad", nullptr)) {
        ImGui::TextUnformatted("Un mapa de Doom");
        if (!S.wad_pwad.empty()) ImGui::Text("Anadido: %s", fs::path(S.wad_pwad).filename().string().c_str());
        if (S.wad_iwads.empty()) {
            ImGui::TextColored(ImVec4(1, 0.7f, 0.3f, 1), "Falta el WAD del juego (doom.wad, doom2.wad...)\nen la misma carpeta: sin el no hay graficos");
        } else {
            std::string act = fs::path(S.wad_iwads[S.wad_iwad_i]).filename().string();
            if (ImGui::BeginCombo("Juego", act.c_str())) {
                for (int i = 0; i < (int)S.wad_iwads.size(); i++)
                    if (ImGui::Selectable(fs::path(S.wad_iwads[i]).filename().string().c_str(), i == S.wad_iwad_i)) S.wad_iwad_i = i;
                ImGui::EndCombo();
            }
        }
        ImGui::TextUnformatted("Mapa");
        if (ImGui::BeginListBox("##mapas", ImVec2(-1, 180))) {
            for (int i = 0; i < (int)S.wad_mapas.size(); i++)
                if (ImGui::Selectable(S.wad_mapas[i].c_str(), i == S.wad_mapa_i, ImGuiSelectableFlags_AllowDoubleClick)) S.wad_mapa_i = i;
            ImGui::EndListBox();
        }
        ImGui::TextDisabled("Se guarda como un .wld junto al WAD, con sus graficos\nen PNG en una carpeta al lado. Luego se edita como otro.");
        ImGui::BeginDisabled(S.wad_iwads.empty());
        if (ImGui::Button(ICON_FA_FOLDER_OPEN " Convertir y abrir")) {
            convertir_wad(S.wad_iwads[S.wad_iwad_i], S.wad_pwad, S.wad_mapas[S.wad_mapa_i]);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancelar")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (S.pedir_build) { ImGui::OpenPopup("abrir_build"); S.pedir_build = false; }
    ImGui::SetNextWindowSize(ImVec2(420, 0), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("abrir_build", nullptr)) {
        ImGui::Text("Un mapa de %s", fs::path(S.build_grp).filename().string().c_str());
        ImGui::TextUnformatted("Mapa");
        if (ImGui::BeginListBox("##mapas_build", ImVec2(-1, 180))) {
            for (int i = 0; i < (int)S.build_mapas.size(); i++)
                if (ImGui::Selectable(S.build_mapas[i].c_str(), i == S.build_mapa_i)) S.build_mapa_i = i;
            ImGui::EndListBox();
        }
        ImGui::TextDisabled("Se guarda como un .wld junto al GRP, con sus graficos\nen PNG en una carpeta al lado. Luego se edita como otro.");
        if (ImGui::Button(ICON_FA_FOLDER_OPEN " Convertir y abrir##build")) {
            convertir_build(S.build_grp, S.build_mapas[S.build_mapa_i]);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancelar##build")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    panel_capas();
    panel_propiedades();
    panel_texturas();
    panel_problemas();

    S.dlg_abrir.Display();
    if (S.dlg_abrir.HasSelected()) { abrir_mapa(S.dlg_abrir.GetSelected().generic_string()); S.dlg_abrir.ClearSelected(); }
    S.dlg_guardar.Display();
    if (S.dlg_guardar.HasSelected()) { guardar_en(S.dlg_guardar.GetSelected().generic_string()); S.dlg_guardar.ClearSelected(); }
    S.dlg_fpg.Display();
    if (S.dlg_fpg.HasSelected()) { cargar_fpg(S.dlg_fpg.GetSelected().generic_string()); S.dlg_fpg.ClearSelected(); }
    S.dlg_png.Display();
    if (S.dlg_png.HasSelected()) {
        std::string abs = fs::absolute(S.dlg_png.GetSelected()).generic_string(); S.dlg_png.ClearSelected();
        std::error_code ec;
        std::string rel = fs::relative(abs, dir_del_mapa(), ec).generic_string();
        std::string r = (!ec && !rel.empty() && rel.rfind("..", 0) != 0) ? rel : abs;
        if (r.size() >= sizeof(((G3DWldTex*)0)->path)) log("[Planta] la ruta de la imagen es demasiado larga: " + r);
        else S.pinta_cod = op_textura(0, G3D_WLD_TEX_PNG, 0, 0, 0, 0, r);
    }
}

} // namespace planta
