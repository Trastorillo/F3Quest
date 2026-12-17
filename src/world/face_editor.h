// Editor de cara (ShowRaceMenu) sin pantalla: la lista de filas, sus valores y lo que cambian en el aspecto del
// jugador. Lo pinta android/race_menu (en las gafas) y lo prueba "f3info caraeditor" en el PC.
//
// Filas: raza, sexo, cara (media de la raza o al azar), pelo, color del pelo, ojos y, por grupos, los controles con
// nombre de facegen\si.ctl (forma de la cara, asimetría y tono de la piel). Con el stick: arriba y abajo eligen
// fila, izquierda y derecha cambian el valor. "Hecho" termina.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "world/facegen.h"
#include "world/hooks.h"

namespace f3 {

class EsmFile;
class GameData;

class FaceEditor {
public:
    enum class Kind { kHeader, kRace, kSex, kPreset, kHair, kHairColor, kEyes, kGeoSym, kGeoAsym, kTexSym, kDone };
    struct Row {
        Kind kind;
        int control = -1;  // índice del control de si.ctl (kGeoSym, kGeoAsym, kTexSym)
        std::string label;
    };

    FaceEditor(const EsmFile& esm, const GameData& gd);
    // Empieza con este aspecto (el del jugador)
    void begin(const ActorLook& look);
    const ActorLook& look() const { return look_; }
    const std::vector<Row>& rows() const { return rows_; }
    int selected() const { return sel_; }
    // Texto del valor de una fila ("Caucasian", "Mujer", "+1.25"...)
    std::string valueText(size_t row) const;

    void move(int dRow);      // elige otra fila (se salta las cabeceras)
    // Cambia el valor de la fila elegida (dir -1 o +1). Devuelve true si cambia el aspecto.
    bool change(int dir);
    // A o gatillo: en "Hecho" devuelve true (terminar); en "Cara", vuelve a aplicar el valor
    bool accept();
    // Sube cada vez que cambia el aspecto (para rehacer la vista previa)
    uint32_t revision() const { return rev_; }

private:
    void buildRows();
    void resetFace();                 // cara media de la raza y el sexo
    void fixHairAndEyes();            // pelo y ojos que valgan para la raza y el sexo
    std::vector<uint32_t> hairsFor() const;
    std::string nameOf(uint32_t form) const;

    const EsmFile& esm_;
    const GameData& gd_;
    std::shared_ptr<const FaceGenControls> ctl_;
    std::vector<uint32_t> races_;
    ActorLook look_;
    std::vector<Row> rows_;
    int sel_ = 0;
    int preset_ = 0;    // 0: media de la raza; 1..: al azar con esa semilla
    int hairColor_ = 0;
    uint32_t rev_ = 1;
};

// ShowRaceMenu sin pantalla (f3info partida en el PC): se cierra en el acto (o a los hold s). Si preset > 0, el jugador sale con
// una cara al azar (la de esa fila "Cara"); si no, con la que ya tenía.
class RaceMenuAuto : public MenuHooks {
public:
    RaceMenuAuto(const EsmFile& esm, const GameData& gd, int preset = 0) : esm_(esm), gd_(gd), preset_(preset) {}
    bool open(GameMenu menu, int arg, std::function<void()> done) override;
    std::function<void(const std::string&)> log;
    // Segundos que tarda en cerrarse (tick los cuenta), para que corran los MenuMode como con una persona delante
    float hold = 0;
    void tick(float dt) {
        if (!done_ || (left_ -= dt) > 0) return;
        auto d = std::move(done_);
        done_ = nullptr;
        d();
    }

private:
    const EsmFile& esm_;
    const GameData& gd_;
    int preset_;
    float left_ = 0;
    std::function<void()> done_;
};

// Colores de pelo que ofrece el editor (RGB 0-1)
int hairColorCount();
void hairColor(int i, float out[3], const char** name = nullptr);

}  // namespace f3
