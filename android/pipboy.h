// Menú de muñeca: se pinta en la pantalla (curva) del modelo del Pip-Boy del cuerpo, con pestañas de texto.
// Va pegado al antebrazo izquierdo del cuerpo; con el Pip-Boy abierto se agarra con el grip derecho, se recoloca
// (el stick derecho arriba y abajo cambia su tamaño) y al soltarlo se guarda dónde queda respecto al antebrazo.
// Se abre con Y (mantenido, la luz) y se cierra con B (sin menú, B salta: main.cpp); X cambia de pestaña. Va aparte de main.cpp para no mezclarse con el resto.
#pragma once
#include <GLES3/gl3.h>
#include <openxr/openxr.h>

#include <functional>
#include <future>
#include <array>
#include <memory>
#include <string>
#include <vector>

#include "world/front_paint.h"
#include "world/menu_place.h"
#include "world/menu_pointer.h"

namespace f3 { class CharacterSystem; class GameData; class PauseView; class PipboyView; }

struct PipInfo {
    std::string cell;      // celda actual
    float pos[3] = {0, 0, 0};  // posición del jugador (unidades del juego)
    int npcs = 0;
    int doors = 0;
    float fps = 0;
};

struct PipBoy {
    bool open = false;
    int tab = 0;
    // Personaje (src/world/character.h). Con él, el panel enseña sus menús (Pip-Boy, libro S.P.E.C.I.A.L.,
    // habilidades destacadas, contenedores) en vez del prototipo.
    f3::CharacterSystem* character = nullptr;
    // Abrir el Pip-Boy a través del mundo, para que vaya en MenuMode (GameWorld: openHookMenu(GameMenu::kPipboy)).
    // Sin ella se abre directamente en el personaje (sin parar el juego).
    std::function<bool()> requestOpen;
    // Y mantenido, como en el original: enciende o apaga la luz
    std::function<void()> toggleLight;
    double moreSince = -1;  // desde cuándo está pulsado, sin menú (-1: no lo está, o ya ha hecho lo suyo)
    // Mandos para moverse por los menús: stick izquierdo (arriba/abajo elige, izquierda/derecha cambia), A acepta, los
    // gatillos cambian de pestaña, X va al mapa y B vuelve o cierra. El derecho arrastra el mapa; sin mapa, como el otro
    XrAction navAction = XR_NULL_HANDLE, panAction = XR_NULL_HANDLE, prevAction = XR_NULL_HANDLE, nextAction = XR_NULL_HANDLE,
             acceptAction = XR_NULL_HANDLE;
    float navLast[2] = {0, 0};
    double navRepeat = 0;
    bool acceptLatched = false, prevLatched = false, nextLatched = false;
    double pauseSince = -1;  // el botón de menú, como moreSince
    uint32_t drawnRevision = 0;
    // Lo que se puede señalar en cada panel, de lo que se ve; y desde qué revisión vale otra pulsación
    f3::MenuHits textHits, viewHits, frontHits;
    uint32_t frontRevision = 0, pointWait = 0;
    // Páginas del Pip-Boy pintadas con los menús del juego (src/world/pipboy_view.h), en otro hilo. Si la copia del
    // jugador no los trae, se queda el panel de texto.
    std::shared_ptr<f3::GameData> data;
    std::shared_ptr<f3::PipboyView> view;
    std::array<float, 3> color{26, 255, 128};  // menú Ajustes (sRGB, 0-255)
    std::future<std::vector<uint8_t>> drawing;
    bool viewFailed = false, viewShown = false, showView = false;
    uint32_t viewRevision = 0;
    float viewYaw = 0;               // hacia dónde miraba la flecha del mapa la última vez que se pintó
    double viewTurned = 0;           // cuándo: girar la cabeza no la repinta más de cinco veces por segundo
    double viewAgain = 0;             // se repite poco después de tocar algo: lo que se toma tarda un tic en hacer efecto
    // Los que van delante de la cabeza (pausa, balizas, muerte), con la letra del juego y a más resolución (world/pause_view.h).
    // Si la copia del jugador no trae las letras, se queda el panel de texto
    std::shared_ptr<f3::PauseView> front;
    std::future<std::vector<uint8_t>> frontDrawing;
    bool frontFailed = false, showFront = false;
    f3::FrontPaint frontPaint;
    bool large = false;  // ajuste: lo de la muñeca, en grande delante de la cabeza
    // Cabeza (vista -> STAGE): si no hay antebrazo (el jugador es un bebé), un menú abierto va delante de ella
    float head[16];
    bool headValid = false;
    float floating[16];
    bool floatingSet = false;
    f3::MenuLook look;  // menú Ajustes: tamaño y distancia
    // OpenXR
    XrAction poseAction = XR_NULL_HANDLE, backAction = XR_NULL_HANDLE, tabAction = XR_NULL_HANDLE,
             // backAction es B (vuelve o cierra); moreAction, Y: abre el Pip-Boy o, con un menú delante, qué más se
             // puede hacer con lo elegido
             moreAction = XR_NULL_HANDLE,
             pauseAction = XR_NULL_HANDLE; // botón de menú izquierdo: pausa (seguir, guardar, cargar); mantenido, el mapa
    XrSpace handSpace = XR_NULL_HANDLE;
    bool handValid = false;
    float hand[16];  // mano izquierda (agarre) -> espacio de la escena (STAGE), en columnas
    bool backLatched = false, tabLatched = false, moreLatched = false, pauseLatched = false;
    // Colocación: panel (cuadro de 1,5 × 1 centrado en el origen, mirando a +Z) -> espacio del hueso del antebrazo
    // (unidades del juego). Se guarda en savePath.
    float offset[16];
    bool hasOffset = false;
    bool offsetSaved = false;  // la eligió el jugador (agarrándolo o de savePath): no se cambia por la del modelo
    float size = 1;            // tamaño del Pip-Boy de la muñeca ahora (pipboyFit)
    float base[16];            // la de la pantalla del modelo, siempre a mano para comparar con la elegida
    bool hasBase = false;
    float offsetSize = 1;      // tamaño del Pip-Boy (f3::PipboySize) con el que se eligió la guardada
    std::string savePath;
    float anchor[16];        // panel -> espacio STAGE en este fotograma
    bool anchorValid = false;
    bool grabbing = false;
    bool grabFloating = false;  // lo agarrado iba delante de la cabeza: no tiene nada que ver con la muñeca
    float grabRel[16];       // panel respecto a la mano derecha mientras se agarra
    bool grabLatched = false;
    // GL
    GLuint program = 0, vao = 0, vbo = 0, tex = 0, viewTex = 0, frontTex = 0;
    GLuint meshVao = 0, meshVbo = 0;  // pantalla curva del modelo (pipboySetScreen); sin ella, el cuadro plano
    GLsizei meshCount = 0;
    const void* screenOf = nullptr;   // cuerpo del que salió
    GLint uMvp = -1, uTex = -1;
    std::vector<uint8_t> pixels;
    double nextRedraw = 0;
};

// Crea las acciones en el conjunto del juego y añade sus enlaces del mando Touch (antes de adjuntar el conjunto)
void pipboyCreateActions(PipBoy& pb, XrInstance instance, XrSession session, XrActionSet set,
                         std::vector<XrActionSuggestedBinding>& bindings);
void pipboyInitGl(PipBoy& pb);
// Después de xrSyncActions: lee los botones y la pose de la mano. now en segundos.
void pipboyUpdate(PipBoy& pb, XrSession session, XrSpace space, XrTime displayTime, double now, const PipInfo& info);
// Hay un menú del personaje abierto: main.cpp no debe usar el stick derecho, A ni el gatillo derecho para el juego
bool pipboyCapturesInput(const PipBoy& pb);
// Con un puntero (world/menu_pointer.h): el panel que se ve, y lo que ha hecho en él
bool pipboyPointPanel(const PipBoy& pb, f3::MenuPointer::Panel& p);
void pipboyPoint(PipBoy& pb, const f3::MenuPointer::Out& o);
// Cada fotograma, antes de pipboyFollow: pose de la cabeza (vista -> STAGE, en columnas)
void pipboySetHead(PipBoy& pb, const float headStage[16]);
// viewProj: proyección · vista del ojo, en el espacio STAGE (sin el paso del mundo del juego)
void pipboyDraw(const PipBoy& pb, const float viewProj[16]);

// Lee la colocación guardada (si no hay, se queda la de defaultOffset)
void pipboySetMenus(PipBoy& pb, const f3::MenuLook& look);
void pipboySetColor(PipBoy& pb, const float rgb[3], bool factory);
// Los botones que estén pulsados no cuentan hasta soltarlos (al cerrar algo que estaba delante)
void pipboyIgnoreHeld(PipBoy& pb);
void pipboyLoad(PipBoy& pb, const std::string& path);
// Colocación por defecto (sobre la pantalla del modelo), si no hay una guardada
void pipboySetDefault(PipBoy& pb, const float offset[16]);
// La colocación guardada, al tamaño del Pip-Boy de ahora: se agranda desde el mismo punto del antebrazo que el modelo
void pipboyFit(PipBoy& pb, const float pivot[3], float size);
// Pantalla del modelo del Pip-Boy en el espacio del panel, por triángulos (PlayerBody::screenMesh). owner: cuerpo del que
// sale; solo se sube a la GPU cuando cambia. En el hilo de GL.
void pipboySetScreen(PipBoy& pb, const void* owner, const std::vector<float>& mesh);
// Cada fotograma, con el antebrazo del cuerpo (hueso -> STAGE) y la mano derecha (agarre -> STAGE).
// grip: grip derecho apretado; stickY: stick derecho (tamaño). Devuelve true al empezar a agarrar.
bool pipboyFollow(PipBoy& pb, bool forearmValid, const float forearm[16], bool handValid, const float rightHand[16],
                  bool grip, float stickY, float dt);
