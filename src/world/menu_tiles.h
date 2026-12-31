// Menús del juego: lee los XML de menus\ de la copia del jugador (tiles con rasgos que se calculan unos a partir de
// otros), sus fuentes .fnt/.tex y sus texturas, y pinta el resultado en un lienzo RGBA. Aquí no hay ningún diseño:
// posiciones, tamaños, letra y dibujos salen de esos ficheros. Sin GL: sirve igual en las gafas y en el PC.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "data/charset.h"
#include "data/dds.h"
#include "world/game_options.h"
#include "world/menu_font.h"
#include "world/menu_pointer.h"

namespace f3 {
class GameData;

struct MenuOp {
    std::string op, src, trait, text;
    std::vector<MenuOp> sub;
};

struct MenuTile {
    std::string type, name;
    MenuTile* parent = nullptr;
    std::vector<std::unique_ptr<MenuTile>> kids;
    std::map<std::string, MenuOp> traits;
    std::map<std::string, int> busy;  // rasgos que se están calculando (corta los ciclos)
    // Rasgos ya calculados en este dibujo (MenuDoc::draw): se tiran al cambiar de tanda
    struct Known { float n; std::string s; bool str; };
    std::unordered_map<std::string, Known> known;
    uint32_t knownRound = 0;
    MenuTile* find(const std::string& wanted);  // por nombre, él o sus descendientes
};

class MenuDoc {
public:
    static constexpr int kW = 1280, kH = 960;  // pantalla 4:3 en las unidades de los menús
    explicit MenuDoc(const GameData& data) : data_(data) {}
    // Lienzo de otro tamaño (el Pip-Boy). consoleHints: los menús enseñan los botones del mando, como en la consola
    MenuDoc(const GameData& data, int w, int h, const float rgb[3], bool consoleHints)
        : data_(data), w_(w), h_(h), color_{rgb[0], rgb[1], rgb[2]}, console_(consoleHints) {}
    // El lienzo empieza transparente y así se queda donde no se pinta (para ponerlo encima del mundo)
    void setTransparent(bool on) { transparent_ = on; }
    const float* color() const { return color_; }
    void setColor(const float rgb[3]) { color_[0] = rgb[0], color_[1] = rgb[1], color_[2] = rgb[2]; }
    // Rótulos del programa (&-sNombre;), en UTF-8. No están en los XML ni en el ESM: los pone quien usa el menú
    std::function<std::string(const std::string& name)> label;
    // Textura hecha en memoria (el mapa local): se usa por su nombre como las demás
    void putTexture(const std::string& name, int w, int h, std::vector<uint8_t> rgba);
    bool hasTexture(const std::string& file) { return texture(file) != nullptr; }
    // path: dentro de menus\, p. ej. "options\\start_menu.xml"
    bool load(const std::string& path, std::string* error = nullptr);
    MenuTile* find(const std::string& name) { return root_ ? root_->find(name) : nullptr; }
    // Copia de una <template> del menú como hijo de parent. nullptr si no está
    MenuTile* instance(const std::string& templ, MenuTile* parent);
    void removeKids(MenuTile* parent, const std::string& name);
    // Renglones en que se parte un texto (con las letras del juego, utf8ToGameText) a ese ancho
    std::vector<std::string> wrap(int font, const std::string& s, float width) { return lines(font, s, width); }
    int lineCount(int font, const std::string& s, float width) { return int(lines(font, s, width).size()); }
    static void set(MenuTile* t, const std::string& trait, float v);
    static void set(MenuTile* t, const std::string& trait, const std::string& v);
    float number(MenuTile* t, const std::string& trait);
    std::string string(MenuTile* t, const std::string& trait);

    // Olvida lo calculado: hay que llamarlo si se leen medidas después de cambiar rasgos
    void changed() { ++round_; }
    // Lienzo que se pone encima de otra cosa: el alfa va contando lo tapado (color ya multiplicado por él)
    void setOverlay(bool on) { overlay_ = on; }
    // El menú entero encima de out (RGBA, del tamaño del lienzo)
    void draw(std::vector<uint8_t>& out);
    // Dónde ha quedado en el último dibujo, recortado por su ventana (x0, y0, x1, y1 en el lienzo). false: no se ve
    bool where(MenuTile* t, float out[4]);
    // Una textura del juego estirada a toda la pantalla / una línea de texto suelta con una de sus fuentes
    bool drawTexture(std::vector<uint8_t>& out, const std::string& path);
    void drawText(std::vector<uint8_t>& out, int font, float x, float y, const std::string& s);
    float textWidth(int font, const std::string& s);
    float lineHeight(int font);
    // ¿Están todas las letras del texto (en la codificación del juego) en esa fuente? Con textos rusos, además, que sean las cirílicas
    bool hasLetters(int font, const std::string& s);

private:
    struct Value { float n = 0; std::string s; bool str = false; };
    using Glyph = FontGlyph;
    struct Clip { float x0, y0, x1, y1; };
    using Font = MenuFont;
    bool parse(const std::string& xml, MenuTile* into, int depth);
    Value trait(MenuTile* t, const std::string& name);
    Value operand(MenuTile* t, const MenuOp& op);
    Value literal(const std::string& s) const;
    MenuTile* source(MenuTile* t, const std::string& src);
    const Image* texture(const std::string& file);
    void readAtlas();
    std::vector<std::string> lines(int font, const std::string& s, float width);  // partido por palabras
    const Font* font(int id);
    void text(std::vector<uint8_t>& out, const Font& f, float x, float y, const std::string& s, const float rgb[3], float a,
              const Clip& clip);

    const GameData& data_;
    int w_ = kW, h_ = kH;
    float color_[3] = {199, 255, 165};  // color de interfaz (el del menú principal; ajuste del juego, no está en los XML)
    bool console_ = false, overlay_ = false, transparent_ = false;
    uint32_t round_ = 1;
    bool memo_ = false;
    struct Placed { float x, y; Clip clip; };
    std::unordered_map<const MenuTile*, Placed> placed_;
    std::unordered_map<std::string, MenuTile*> byName_;  // solo mientras se dibuja
    struct Piece { std::string file; float u, v, w, h; };
    std::unordered_map<std::string, Piece> atlas_;  // por nombre de fichero, sin carpeta (InterfaceShared.tai)
    bool atlasRead_ = false;
    std::unique_ptr<MenuTile> root_, globals_;
    std::map<std::string, std::unique_ptr<MenuTile>> templates_;
    std::map<std::string, Image> images_;
    std::string lastFull_;
    std::map<int, std::unique_ptr<Font>> fonts_;
};

// Menú de inicio (options\start_menu.xml) sobre las ilustraciones de carga de la copia del jugador
class StartMenuView {
public:
    enum class Page { kLogo, kMain, kLoad, kCredits, kSettings, kOptions, kConfirm, kNews };
    struct State {
        Page page = Page::kMain;
        int logo = 0, slide = 0, selected = 0, first = 0;
        std::vector<std::string> items;  // UTF-8
        // Ajustes: los apartados (el elegido, category) y las filas del que está abierto (kOptions)
        std::vector<std::string> categories;
        int category = 0;
        std::vector<OptionRow> options;
        int optionFirst = -1;            // la primera a la vista (-1: la de siempre)
        // En Ajustes, la fila Ajustes del menú principal
        int settingsItem = 0;
        int mainSelected() const { return page == Page::kMain ? selected : page == Page::kLoad ? loadItem : settingsItem; }
        bool plain = false;              // sobre negro, sin ilustración ni título (en plena partida)
        bool overlay = false;            // solo el menú, transparente: el fondo lo pone world/menu_slides.h
        // Cargar partida: una fila por partida y, arriba, los datos de la elegida
        struct Save { std::string prefix, place, when, level, played, player = {}; };
        std::vector<Save> saves;
        std::shared_ptr<const Image> picture;  // la foto de la elegida, si la tiene
        bool greet = false;              // kNews: con la felicitación de Año Nuevo. picture es la del Vertibird
        int loadItem = 0;                // en Cargar, la fila Load del menú principal
        std::string warning, question;   // kConfirm: el aviso y la pregunta; items son las respuestas
    };
    static constexpr int kLogos = 3, kRows = 9, kCreditRows = 20;
    static constexpr float kPhotoW = 400;  // la foto de la partida
    static constexpr int kNewsW = 560, kNewsH = 340;  // la foto de las novedades
    static constexpr int kLoadRows = 5;  // saveload_container en el menú principal
    // slides: texturas de fondo (los ICON de los LSCR del ESM)
    StartMenuView(const GameData& data, std::vector<std::string> slides) : doc_(data), slides_(std::move(slides)) {}
    bool load(std::string* error = nullptr) { return doc_.load("options\\start_menu.xml", error); }
    void render(const State& s, std::vector<uint8_t>& out);
    const MenuHits& hits() const { return hits_; }  // las zonas de lo último pintado
    float fadeSeconds() { return doc_.number(doc_.find("StartMenu"), "explorefade"); }  // el fundido de sus listas

private:
    void saves(const State& s);
    void list(const char* box, const std::vector<std::string>& items, int selected, int first, int rows, bool enabled);
    void options(const State& s);
    void confirm(const State& s);
    void news(const State& s, std::vector<uint8_t>& out);
    void collect(const State& s);
    MenuHits hits_;
    MenuDoc doc_;
    std::vector<std::string> slides_;
};

class EsmFile;
std::vector<std::string> menuSlides(const EsmFile& esm, const GameData& data);

}  // namespace f3
