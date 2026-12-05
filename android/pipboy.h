// Menú de muñeca (prototipo): un panel plano sobre el antebrazo izquierdo, con pestañas de texto.
// Se abre y se cierra con B (como en la consola); X cambia de pestaña. Va aparte de main.cpp para no mezclarse con el resto.
#pragma once
#include <GLES3/gl3.h>
#include <openxr/openxr.h>

#include <string>
#include <vector>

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
    // OpenXR
    XrAction poseAction = XR_NULL_HANDLE, toggleAction = XR_NULL_HANDLE, tabAction = XR_NULL_HANDLE;
    XrSpace handSpace = XR_NULL_HANDLE;
    bool handValid = false;
    float hand[16];  // mano izquierda (agarre) -> espacio de la escena (STAGE), en columnas
    bool toggleLatched = false, tabLatched = false;
    // GL
    GLuint program = 0, vao = 0, vbo = 0, tex = 0;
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
// viewProj: proyección · vista del ojo, en el espacio STAGE (sin el paso del mundo del juego)
void pipboyDraw(const PipBoy& pb, const float viewProj[16]);
