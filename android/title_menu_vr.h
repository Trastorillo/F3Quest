// Arranque y menú de inicio en las gafas: los rótulos de las compañías y options\\start_menu.xml, con las fuentes, las
// texturas y la música de la copia del jugador (src/world/menu_tiles.h los lee y los pinta). Del motor solo son las
// palabras de las opciones, en español: en el juego vienen del ejecutable, no de los datos.
#pragma once
#include <GLES3/gl3.h>
#include <openxr/openxr.h>

#include <functional>
#include <future>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "vr_text.h"
#include "world/menu_tiles.h"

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
    void setData(const f3::EsmFile& esm, std::shared_ptr<f3::GameData> data);
    bool hasData() const { return haveData_; }
    // Texto de los créditos (Data\Credits.txt de la copia del jugador), si se puede leer
    void setCredits(std::string text);

    // Cada fotograma. stickY: arriba +1; select: A o gatillo; back: B.
    void update(const XrPosef& head, float stickY, bool select, bool back);
    // Lo elegido desde la última llamada (y la partida, con kLoad/kContinue)
    Choice take(std::string* save);

    void initGl();
    void draw(const float eyeVp[16]);

private:
    using Page = f3::StartMenuView::Page;
    void redraw();
    std::vector<int> mainItems() const;  // índices de kMainKeys que se ven (sin partidas no hay Continuar ni Cargar)

    bool open_ = false, haveData_ = false, dirty_ = true, gl_ = false;
    Page page_ = Page::kMain;
    int sel_ = 0, first_ = 0;
    bool selLatched_ = true, backLatched_ = true, stickLatched_ = false;
    bool anchored_ = false;
    float anchor_[3] = {0, 0, 0}, yaw_ = 0;
    std::vector<std::pair<std::string, std::string>> saves_;
    std::shared_ptr<f3::GameData> data_;
    std::vector<std::string> credits_;
    std::shared_ptr<f3::StartMenuView> view_;
    std::future<std::vector<uint8_t>> drawing_;  // se pinta en otro hilo: no se pierden fotogramas en las gafas
    int logo_ = 0, slide_ = 0;
    double pageTime_ = 0;  // reloj (s) del último rótulo o ilustración
    bool shown_ = false;
    Choice choice_ = Choice::kNone;
    std::string choiceSave_;
    vrtext::Canvas canvas_;
    vrtext::Panel panel_;
};
