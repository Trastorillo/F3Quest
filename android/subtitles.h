// Subtítulos y mensajes con botones en VR: un panel de texto que flota delante y algo por debajo de la vista y
// sigue la cabeza con retraso (solo el giro horizontal). Los subtítulos los pone el diálogo de los guiones; los
// mensajes (ShowMessage) se contestan con el stick derecho arriba y abajo y A.
#pragma once
#include <GLES3/gl3.h>

#include <cstdint>
#include <string>
#include <vector>

struct Subtitles {
    struct Line {
        uint32_t speaker = 0;
        std::string who, text;
    };
    std::vector<Line> lines;  // lo que se está diciendo (como mucho dos a la vez)
    // Mensaje abierto
    bool message = false;
    std::string messageText;
    std::vector<std::string> buttons;
    int selected = 0;
    bool stickLatched = false, acceptLatched = false;

    // Colocación (espacio STAGE): giro que sigue a la cabeza
    float yaw = 0;
    bool placed = false;
    float anchor[16];  // panel -> STAGE

    // GL
    GLuint program = 0, vao = 0, vbo = 0, tex = 0;
    GLint uMvp = -1, uTex = -1;
    std::vector<uint8_t> pixels;
    bool dirty = true;
};

void subtitlesInitGl(Subtitles& s);
void subtitlesSay(Subtitles& s, uint32_t speaker, const std::string& who, const std::string& text);
void subtitlesEnd(Subtitles& s, uint32_t speaker);
void subtitlesClear(Subtitles& s);
void subtitlesMessage(Subtitles& s, const std::string& text, const std::vector<std::string>& buttons);
// Cada fotograma con el mensaje abierto: stickY del stick derecho, accept = A. Devuelve el botón elegido o -1.
int subtitlesInput(Subtitles& s, float stickY, bool accept);
// Cada fotograma: cabeza en STAGE (metros) y su giro horizontal (yawOf)
void subtitlesUpdate(Subtitles& s, const float headPos[3], float headYaw, float dt);
// viewProj: proyección · vista del ojo, en el espacio STAGE
void subtitlesDraw(const Subtitles& s, const float viewProj[16]);
