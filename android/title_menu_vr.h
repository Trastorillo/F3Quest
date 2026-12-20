// Pantalla de título al abrir la app, como el menú principal del juego: Continuar, Nueva, Cargar, Ajustes,
// Créditos y Salir. Todo lo que se ve sale de la copia del jugador al vuelo: los rótulos son los GMST de su
// Fallout3.esm (sContinue, sNew...), la imagen del título es su textures\interface\shared\title.dds y la música
// su Music\Special\MainTitle.mp3. Ni el APK ni el repositorio llevan nada del juego.
#pragma once
#include <GLES3/gl3.h>
#include <openxr/openxr.h>

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "vr_text.h"

namespace f3 {
class EsmFile;
class GameData;
}

class TitleMenuVr {
public:
    enum class Choice { kNone, kContinue, kNew, kLoad, kSettings, kQuit };

    // saves: (nombre, texto) de las partidas guardadas, la última primero
    void open(std::vector<std::pair<std::string, std::string>> saves);
    bool active() const { return open_; }
    void close();
    // En cuanto estén el ESM y los BSA: rótulos e imagen del título de los datos del jugador
    void setData(const f3::EsmFile& esm, f3::GameData& data);
    bool hasData() const { return haveData_; }
    // Texto de los créditos (Data\Credits.txt de la copia del jugador), si se puede leer
    void setCredits(std::string text);

    // Cada fotograma. stickY: arriba +1; select: A o gatillo; back: B.
    void update(const XrPosef& head, float stickY, bool select, bool back);
    // Lo elegido desde la última llamada (y la partida, con kLoad/kContinue)
    Choice take(std::string* save);

    void initGl();
    void draw(const float eyeVp[16]);

    // Rótulos (públicos para la prueba en el PC: f3info titulo)
    static std::string gmstString(const f3::EsmFile& esm, const char* edid);
    const vrtext::Canvas& canvas() { redraw(); return canvas_; }

private:
    enum class Page { kMain, kLoad, kCredits };
    void redraw();
    std::vector<int> mainItems() const;  // índices de kMainKeys que se ven (sin partidas no hay Continuar ni Cargar)

    bool open_ = false, haveData_ = false, dirty_ = true, gl_ = false;
    Page page_ = Page::kMain;
    int sel_ = 0, first_ = 0;
    bool selLatched_ = true, backLatched_ = true, stickLatched_ = false;
    bool anchored_ = false;
    float anchor_[3] = {0, 0, 0}, yaw_ = 0;
    std::vector<std::pair<std::string, std::string>> saves_;
    std::string labels_[6];
    std::string loadTitle_;
    std::vector<std::string> credits_;
    int titleW_ = 0, titleH_ = 0;
    std::vector<uint8_t> title_;  // RGBA de title.dds
    Choice choice_ = Choice::kNone;
    std::string choiceSave_;
    vrtext::Canvas canvas_;
    vrtext::Panel panel_;
};
