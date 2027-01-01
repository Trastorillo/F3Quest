// Arranque y menú de inicio en las gafas: los rótulos de las compañías y options\\start_menu.xml, con las fuentes, las
// texturas y la música de la copia del jugador (src/world/menu_tiles.h los lee y los pinta). Del motor solo son las
// palabras de las opciones, en inglés: en el juego vienen del ejecutable, no de los datos.
#pragma once
#include <openxr/openxr.h>

#include <functional>
#include <future>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "title_screen.h"
#include "world/menu_tiles.h"
#include "world/text_depth.h"
#include "world/whats_new.h"

namespace f3 {
class EsmFile;
class GameData;
}

class TitleMenuVr {
public:
    enum class Choice { kNone, kContinue, kNew, kNewOutside, kLoad, kImport, kExport, kSettings, kUpdate, kReport, kQuit, kClosed };

    // saves: (nombre, texto) de las partidas guardadas, la última primero
    // Los del menú Ajustes: se cambian aquí mismo
    void setOptions(f3::GameOptions* o) { options_ = o; }
    void redrawOptions() { dirty_ = true; }  // ha cambiado un ajuste desde fuera
    bool takeOptionsChanged() { const bool c = optionsChanged_; optionsChanged_ = false; return c; }
    // Solo Ajustes, delante de la partida parada. Al volver atrás del todo, take() da kClosed
    void openSettings();
    bool inGame() const { return open_ && inGame_; }
    // En la pausa el mundo se ve detrás: lo que ocupa y hasta dónde puede estar (sin cambiar lo grande que se ve)
    f3::TextPanel panel() const;
    const float* anchor() const { return anchor_; }  // dónde está puesta, para seguir ahí al cargar
    float yaw() const { return yaw_; }
    void setDistance(float metres) { dist_ = metres; }
    void recentered() { anchored_ = false; }  // el jugador ha centrado la vista
    // details: lo que enseña Load de cada una, en el mismo orden
    void open(std::vector<std::pair<std::string, std::string>> saves, std::vector<f3::StartMenuView::State::Save> details = {});
    // Para Load: la foto de una partida (se pide desde otro hilo) y borrarla
    void setSaves(std::function<std::shared_ptr<const f3::Image>(const std::string&)> picture, std::function<bool(const std::string&)> remove) {
        picture_ = std::move(picture), remove_ = std::move(remove);
    }
    // Sonidos del menú y del lector de microfichas, por su EditorID (UIMenuOK, UILoadScreenMicroFiche01...)
    void setSound(std::function<void(const std::string&)> play) { sound_ = std::move(play); }
    // Reloj propio, para las pruebas del PC (en segundos)
    void setClock(std::function<double()> clock) { clock_ = std::move(clock); }
    const TitleScreen& screen() const { return screen_; }
    bool active() const { return open_; }
    void close();
    // En cuanto estén el ESM y los BSA: rótulos e imagen del título de los datos del jugador
    void setData(const f3::EsmFile& esm, std::shared_ptr<f3::GameData> data);
    bool hasData() const { return haveData_; }
    // Texto de los créditos (Data\Credits.txt de la copia del jugador), si se puede leer
    void setCredits(std::string text);
    const std::vector<std::string>& credits() const { return credits_; }

    // Hay una versión más nueva publicada: se dice una vez, al llegar al menú principal (Yes da kUpdate)
    void offerUpdate(const std::string& version) { if (!inGame_) offer_ = version; }

    // Un aviso con su OK, al llegar al menú principal. Con saves, han cambiado las partidas (se acaban de traer de un PC)
    void tell(const std::string& warning, const std::string& more);
    void setList(std::vector<std::pair<std::string, std::string>> saves, std::vector<f3::StartMenuView::State::Save> details);

    // Cada fotograma. stickX: derecha +1; stickY: arriba +1; select: A o gatillo; back: B; more: Y.
    void update(const XrPosef& head, float stickX, float stickY, bool select, bool back, bool more);
    // Lo elegido desde la última llamada (y la partida, con kLoad/kContinue)
    Choice take(std::string* save);

    // Con un puntero (world/menu_pointer.h)
    bool pointPanel(f3::MenuPointer::Panel& p) const;
    void point(const f3::MenuPointer::Out& o);
    void initGl();
    void draw(const float eyeVp[16]);

private:
    using Page = f3::StartMenuView::Page;
    void redraw();
    void model(float m[16]) const;
    void backToMain();
    void confirm(bool yes);
    bool newsDue() const { return !inGame_ && options_ && options_->newsSeen < f3::kNews; }
    void closeNews();
    double now() const;
    void play(const char* edid) const { if (sound_) sound_(edid); }
    void updateSettings(int moveX, int moveY, bool pick, bool goBack, bool reset);
    std::vector<std::string> categories() const;
    int step(int& held, double& again, float v, double now);  // -1, 0 o 1, con repetición al mantener el stick
    std::vector<int> mainItems() const;  // índices de kMainKeys que se ven (sin partidas no hay Continuar ni Cargar)

    bool open_ = false, haveData_ = false, dirty_ = true, gl_ = false;
    Page page_ = Page::kMain;
    int sel_ = 0, first_ = 0;
    bool selLatched_ = true, backLatched_ = true, moreLatched_ = true, stickLatched_ = false;
    f3::GameOptions* options_ = nullptr;
    bool optionsChanged_ = false, inGame_ = false;
    int category_ = 0, option_ = 0;
    int heldX_ = 0, heldY_ = 0;
    double againX_ = 0, againY_ = 0;
    f3::MenuHits hits_;  // de lo que se ve
    bool pointing_ = false, pointPick_ = false, pointBack_ = false, pointMore_ = false;
    int dragged_ = 0;
    f3::KeptScroll kept_;
    mutable float model_[16] = {};
    bool anchored_ = false;
    static constexpr float kDist = 2.5f, kWidth = 2.4f;  // metros
    float dist_ = kDist;
    float anchor_[3] = {0, 0, 0}, yaw_ = 0;
    std::vector<std::pair<std::string, std::string>> saves_;
    std::vector<f3::StartMenuView::State::Save> details_;
    std::shared_ptr<f3::GameData> data_;
    std::vector<std::string> credits_;
    std::shared_ptr<f3::StartMenuView> view_;
    std::future<std::vector<uint8_t>> drawing_;  // se pinta en otro hilo: no se pierden fotogramas en las gafas
    int logo_ = 0, slide_ = 0;
    double pageTime_ = 0;  // reloj (s) del último rótulo o ilustración
    bool shown_ = false;
    std::string offer_, newVersion_;  // la que falta por decir y la que se está diciendo
    std::string told_[2], telling_[2];  // el aviso que falta por dar y el que se está dando
    int mainSel_ = 0;
    std::future<std::shared_ptr<const f3::Image>> photo_;  // la foto de las novedades, haciéndose en otro hilo
    std::shared_ptr<const f3::Image> news_;
    std::function<std::shared_ptr<const f3::Image>(const std::string&)> picture_;
    std::function<bool(const std::string&)> remove_;
    bool starting_ = false;  // el de por dónde empezar: en el Refugio o ya fuera
    bool deleting_ = false;  // el cuadro de confirmar es para borrar la partida elegida (mainSel_)
    Choice choice_ = Choice::kNone;
    std::string choiceSave_;
    std::function<void(const std::string&)> sound_;
    std::function<double()> clock_;
    TitleScreen screen_;
    Page drawnPage_ = Page::kLogo, shownPage_ = Page::kLogo;  // la del lienzo que se está pintando y la del que se ve
    int drawnLogo_ = 0, shownLogo_ = -1;
};
