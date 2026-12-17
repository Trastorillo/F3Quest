// Menús del personaje, sin pintar nada: el libro S.P.E.C.I.A.L., las habilidades destacadas, el Pip-Boy (ESTADO,
// OBJETOS, DATOS) y los contenedores. Cada menú da una pantalla de texto (MenuScreen) que pintan las gafas
// (android/pipboy.cpp) o la consola (f3info), y recibe pulsaciones (MenuInput).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace f3 {

class CharacterSystem;

enum class MenuInput { Up, Down, Left, Right, Accept, Back, NextTab, PrevTab };

struct MenuLine {
    std::string text;    // izquierda
    std::string value;   // derecha (número, peso...)
    bool selectable = true;
    bool mark = false;   // marcado (habilidad destacada, objeto puesto, objetivo cumplido)
    bool dim = false;    // apagado (objetivo cumplido, opción que aún no se puede elegir)
    int indent = 0;
};

struct MenuScreen {
    std::string title;
    std::vector<std::string> tabs;     // pestañas de arriba (Pip-Boy) o vacío
    int tab = -1;
    std::vector<std::string> subtabs;  // pestañas de abajo
    int subtab = -1;
    std::vector<MenuLine> lines;
    int selected = -1;                 // índice en lines
    std::vector<std::string> info;     // texto de la derecha o de debajo: descripción, peso, valor...
    std::string footer;                // ayuda de los botones / puntos que quedan
};

class CharacterMenus {
public:
    enum Kind { kNone, kPipBoy, kSpecial, kTags, kContainer };
    explicit CharacterMenus(CharacterSystem& cs) : cs_(cs) {}

    Kind kind() const { return kind_; }
    bool open() const { return kind_ != kNone; }
    uint32_t container() const { return kind_ == kContainer ? container_ : 0; }
    // Modales: el libro, las habilidades y los contenedores no se cierran hasta terminar (el contenedor sí, con Back)
    bool modal() const { return kind_ == kSpecial || kind_ == kTags || kind_ == kContainer; }

    void openPipBoy();
    void openSpecial(int totalPoints);              // SetSPECIALPoints / Ssbmp
    void openTags(int count, bool keepCurrent);     // SetTagSkills
    void openContainer(uint32_t ref);
    void close();

    void input(MenuInput in);
    MenuScreen screen() const;
    // Cambia cada vez que lo que se ve puede haber cambiado (para no repintar el panel sin hacer falta)
    uint32_t revision() const { return revision_; }
    void touch() { ++revision_; }

private:
    struct Row { int kind = 0; uint32_t id = 0; int index = 0; };  // qué hay en cada línea seleccionable
    void build(MenuScreen& s, std::vector<Row>* rows) const;
    void buildPipBoy(MenuScreen& s, std::vector<Row>* rows) const;
    void buildSpecial(MenuScreen& s, std::vector<Row>* rows) const;
    void buildTags(MenuScreen& s, std::vector<Row>* rows) const;
    void buildContainer(MenuScreen& s, std::vector<Row>* rows) const;
    void clampSelection();
    int selectableCount() const;

    CharacterSystem& cs_;
    Kind kind_ = kNone;
    int tab_ = 0, subtab_[3] = {0, 0, 0};
    int sel_ = 0;
    uint32_t revision_ = 1;
    // Libro S.P.E.C.I.A.L.
    int special_[7] = {5, 5, 5, 5, 5, 5, 5};
    int specialTotal_ = 40;
    // Habilidades destacadas
    int tagCount_ = 3;
    std::vector<int> tagPick_;
    // Contenedor
    uint32_t container_ = 0;
    int side_ = 0;  // 0 el contenedor, 1 el jugador
};

}  // namespace f3
