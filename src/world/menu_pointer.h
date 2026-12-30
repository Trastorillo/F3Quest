// Los menús con un puntero: el rayo que sale de los dedos cuando se juega sin mandos (free_hands.h). Cada menú dice, al pintarse,
// qué zonas suyas se pueden pulsar (MenuHits) y aquí se ve a cuál se señala, si se pulsa y si se arrastra. Solo cuentas, sin GL ni
// Android: en las gafas lo une android/pointer_vr.cpp y en el PC lo comprueba f3info puntero.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace f3 {

struct MenuHit {
    enum Kind {
        kRow,     // un renglón: señalarlo lo elige y pulsarlo lo acepta
        kPick,    // pulsarlo solo lo elige (CND, RAD, EFF)
        kButton,  // lo mismo que un botón; index: MenuInput
        kTab,     // pestañas de arriba y de abajo; index: cuántas hay que pasar, con signo
        kSub,
        kLess,    // las flechas de un renglón con valor; index: el renglón
        kMore,
        kKey,     // tecla del teclado del nombre; index: fila * 16 + columna
        kPage,    // pasar página; index: -1 o 1
        kLimb,    // parte del cuerpo
        kDot,     // marca de un mapa; index: su renglón
        kText,    // texto que se arrastra
        kSlide,   // regla: se pone donde se pulsa o se arrastra (la ganzúa)
    };
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // de 0 a 1 en el panel, desde arriba a la izquierda
    int kind = kRow, index = 0;
};

struct MenuHits {
    std::vector<MenuHit> all;
    float step = 0;                 // alto de un renglón: arrastrando se pasa uno cada tanto. 0: la lista cabe entera
    float map[2] = {0, 0};          // lo que mide en el panel el dibujo entero del mapa (0: no hay)
    uint32_t revision = 0;          // de lo que se pintó
    void add(float x0, float y0, float x1, float y1, int kind, int index);
    // Las de "A: ACEPTAR   B: VOLVER": cada botón, hasta el siguiente. x(i): por dónde va la letra i
    template <class F> void footer(const std::string& s, float y0, float y1, F x);
    const MenuHit* at(float x, float y) const;  // la más pequeña que hay ahí; entre marcas, la más cercana
};

// Lista que se queda donde está mientras lo elegido se vea: con las que lo centran, señalar un renglón lo quitaría de debajo
struct KeptScroll {
    int first = 0, seen = 0;
    std::string of;
    // usual: la primera a la vista de siempre. asked: renglones pasados arrastrando (cuenta que solo crece o baja)
    int place(const std::string& list, int selected, int rows, int count, int asked, int usual);
};

class MenuPointer {
public:
    struct Ray {
        bool valid = false, press = false;  // press: pellizco
        float from[3] = {0, 0, 0}, dir[3] = {0, 0, -1};
        // El índice, para lo que se tiene al alcance: de cerca apunta él y tocar es pulsar
        bool finger = false;
        float tip[3] = {0, 0, 0}, point[3] = {0, 0, -1};
    };
    struct Panel {
        const void* id = nullptr;   // de quién es: al cambiar se empieza de nuevo
        const float* model = nullptr;  // panel -> espacio del rayo, en columnas; mira a +Z
        float halfW = 0.5f, halfH = 0.5f;
        const MenuHits* hits = nullptr;
        bool near = false;          // va en la muñeca
        bool busy = false;          // lo que se ve es de antes de la última pulsación: hasta que cambie no se pulsa nada
    };
    struct Out {
        bool on = false;            // señala el panel
        float u = 0, v = 0;
        float at[3] = {0, 0, 0}, normal[3] = {0, 0, 1}, away = 0;
        bool hover = false, click = false, down = false, close = false;  // close: con el dedo, sin rayo que pintar
        MenuHit hit;                // la que se señala o, con click, la pulsada
        int settled = -1;           // el renglón que lleva un momento señalado: se elige
        int scroll = 0;             // renglones que se arrastra la lista
        bool text = false;          // el arrastre es de un texto
        float slide = -1;           // por dónde de la regla, de 0 a 1
        float pan[2] = {0, 0};      // arrastre del mapa, en partes de su dibujo
    };
    Out update(float dt, const Ray& ray, const Panel& panel);
    void reset() { *this = MenuPointer(); }

private:
    static constexpr float kNear = 0.30f, kTouch = 0.008f, kUntouch = 0.02f, kDrag = 0.035f;
    const void* id_ = nullptr;
    bool seen_ = false, was_ = true, touching_ = false, dragging_ = false, down_ = false, late_ = false;
    float u_ = 0, v_ = 0, fromU_ = 0, fromV_ = 0, lastU_ = 0, lastV_ = 0;
    int stepped_ = 0;
    MenuHit hover_, steady_, pressed_;
    bool hasHover_ = false, hasSteady_ = false, hasPressed_ = false;
    float hoverTime_ = 0, steadyAge_ = 1, again_ = 0;
};

template <class F> void MenuHits::footer(const std::string& s, float y0, float y1, F x) {
    static const char kLetters[] = "ABXY";
    static const int kInputs[] = {4, 5, 9, 8};  // MenuInput: Accept, Back, Map, Alt
    size_t from = 0;
    int in = -1;
    const auto end = [&](size_t to) {
        while (to > from && s[to - 1] == ' ') --to;
        if (in >= 0) add(x(from), y0, x(to), y1, MenuHit::kButton, in);
    };
    for (size_t i = 0; i + 1 < s.size(); ++i) {
        if (s[i + 1] != ':' || (i && s[i - 1] != ' ')) {
            // Otra cosa que no es un botón ("STICK: MOVE"): ahí acaba el de antes
            if (s[i] == ':' && i && in >= 0 && i > from + 1) {
                size_t w = i;
                while (w > from && s[w - 1] != ' ') --w;
                if (w > from) end(w), in = -1, from = i;
            }
            continue;
        }
        for (int k = 0; k < 4; ++k)
            if (s[i] == kLetters[k]) end(i), from = i, in = kInputs[k];
    }
    end(s.size());
}

}  // namespace f3
