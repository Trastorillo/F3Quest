// Editor de cara en las gafas (ShowRaceMenu): un panel delante de la cabeza con las filas de f3::FaceEditor y, a
// su derecha, la cabeza del jugador en 3D (gira despacio para verla de perfil). Al cerrarlo, el aspecto pasa a
// f3::FaceState (el jugador se monta con él: espejos, tercera persona, Papá con MatchRace...).
//
// Cómo se enchufa (lo hace quien tiene GameWorld, android/game_vr.cpp):
//   RaceMenuVr raceMenu;                       // vive lo mismo que el mundo
//   raceMenu.setData(esm, gameData);           // shared_ptr<const EsmFile>, const GameData* (de main.cpp)
//   hooks.race = &raceMenu;                    // f3::GameHooks, antes de GameWorld::setHooks
//   raceMenu.onSexChanged = [&](bool female) { ...el sexo del jugador en el mundo (GetPCIsSex)... };
//   cada fotograma: raceMenu.update(dt, head, in);   (in: sticks, A/gatillo, B)
//   al pintar cada ojo: raceMenu.draw(eyeVp);        (con initGl() una vez, con el contexto de GL)
//   mientras raceMenu.isOpen(): el stick no anda ni gira y A no abre puertas.
#pragma once
#include <openxr/openxr.h>

#include <cstdint>
#include <functional>
#include <memory>

#include "world/hooks.h"
#include "world/menu_pointer.h"

namespace f3 {
class EsmFile;
class GameData;
}  // namespace f3

struct RaceMenuInput {
    float stickX = 0, stickY = 0;  // stick (izquierdo o derecho), derecha y arriba +1
    bool select = false;           // A o gatillo derecho (pulsado ahora)
    bool back = false;             // B: cerrar sin cambiar nada
};

class RaceMenuVr : public f3::MenuHooks {
public:
    RaceMenuVr();
    ~RaceMenuVr() override;

    void setData(std::shared_ptr<const f3::EsmFile> esm, const f3::GameData* data);
    // f3::MenuHooks: solo GameMenu::kRace. done() se llama al cerrar.
    bool open(f3::GameMenu menu, int arg, std::function<void()> done) override;
    // Abrirlo sin guion (pruebas); onClose como el done de open()
    bool show(std::function<void()> onClose);
    bool isOpen() const;
    void drop();  // la partida ha pasado a ser otra: se quita sin tocar nada

    // El jugador ha cambiado de sexo en el editor (el mundo debe saberlo para GetPCIsSex y las voces)
    std::function<void(bool female)> onSexChanged;

    void initGl();
    void update(float dt, const XrPosef& head, const RaceMenuInput& in);
    // eyeVp: proyección · vista del ojo en el espacio STAGE
    void draw(const float eyeVp[16]);
    // Con un puntero (world/menu_pointer.h)
    bool pointPanel(f3::MenuPointer::Panel& p) const;
    void point(const f3::MenuPointer::Out& o);
    void setMenus(float size, float distance) { size_ = size, distance_ = distance; }  // menú Ajustes

private:
    struct Impl;
    std::unique_ptr<Impl> d;
    void panelModel(float m[16]) const;
    float size_ = 1, distance_ = 1;
    mutable float model_[16] = {};
};
