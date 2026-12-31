// Pantalla de carga en las gafas: las fichas del juego (src/world/load_screens.h) en un panel quieto, delante de donde se
// miraba al abrirse, sobre negro. Leer, descomprimir y pintar va en otro hilo; aquí se sube, como mucho, una textura por
// fotograma. Quien la usa la abre al empezar una carga y la cierra al acabar, o si falla.
#pragma once
#include <openxr/openxr.h>

#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include "title_gl.h"
#include "world/load_screens.h"
#include "world/menu_place.h"

class LoadScreenVr {
public:
    enum class Kind {
        kInterior,  // a un interior: solo la rueda
        kFull,      // a un exterior o una partida: fichas y datos del personaje (cuando se den, con setPlayer)
        kNewGame,   // fichas del menú principal
    };
    // Pasado este tiempo se quita sola aunque la carga no haya avisado: nunca se queda puesta para siempre
    static constexpr double kLimitSeconds = 120;
    // En un exterior, cuando ya se puede andar espera a que esté el horizonte, pero no más de esto
    static constexpr double kScenerySeconds = 6;

    void initGl() { gl_ = true; }
    // En cuanto estén el ESM y los BSA. Lo que hace falta siempre se lee aquí una vez
    void setData(std::shared_ptr<const f3::EsmFile> esm, std::shared_ptr<const f3::GameData> data);
    bool hasData() const { return data_ != nullptr; }
    void setSound(std::function<void(const std::string&)> play) { sound_ = std::move(play); }
    void setClock(std::function<double()> clock) { clock_ = std::move(clock); }  // para las pruebas del PC

    // place: celda interior o mundo al que se va (0: ninguno). Si ya está abierta, sigue la que hay, como en el original
    void open(Kind kind, uint32_t place, bool onlyPlace);
    bool active() const { return open_; }
    void close();
    bool wantsPlayer() const { return open_ && kind_ == Kind::kFull && !hasPlayer_; }
    void setPlayer(f3::LoadPlayer p);
    // En el mismo sitio que otro panel (el del menú de inicio), en vez de delante de donde se mire
    void placeAt(const float pos[3], float yaw);

    // Cada fotograma, fuera del dibujo de los ojos
    void update(const XrPosef& head);
    void draw(const float eyeVp[16]) const;
    void setMenus(const f3::MenuLook& look) { look_ = look; }  // el tamaño y la distancia del menú Ajustes

    // Para el registro y las pruebas
    const TitleGl& gl() const { return screen_; }
    const std::vector<f3::LoadCard>& cards() const { return cards_; }
    const f3::LoadShow& show() const { return show_; }
    Kind kind() const { return kind_; }
    bool shown() const { return visible_; }
    double seconds() const { return now() - openedAt_; }
    double worstFrame() const { return worst_; }  // s entre dos update seguidos mientras ha estado puesta

private:
    struct Kit {  // lo que no cambia de una carga a otra
        f3::LoadCards cards;
        f3::MenuSlides slides;
        f3::MenuWheel wheel;
        std::shared_ptr<f3::LoadView> view;  // solo la usa un hilo a la vez: el de painting_
        std::vector<f3::Image> slideImages, wheelImages;
    };
    struct Read { unsigned turn = 0; int card = 0, slot = 0; f3::Image image; };
    struct Painted { unsigned turn = 0; std::vector<uint8_t> px; };
    double now() const;
    bool uploadKit(bool slides);  // una textura por llamada; true cuando están todas (sin slides, las de la rueda)
    void askImage(int card, int slot);
    void pollImage();
    void pollPaint();
    void begin();
    void compose(double t);

    std::shared_ptr<const f3::GameData> data_;
    std::future<std::shared_ptr<Kit>> kitLoading_;
    std::shared_ptr<Kit> kit_;
    std::vector<unsigned> slideTex_, wheelTex_;
    std::future<Read> reading_;
    std::future<Painted> painting_;
    std::function<void(const std::string&)> sound_;
    std::function<double()> clock_;
    std::mt19937 rng_{std::random_device{}()};

    bool gl_ = false, open_ = false, begun_ = false, visible_ = false, dirtyText_ = false, hasPlayer_ = false;
    unsigned turn_ = 0;  // carga en curso: lo que llega de otra anterior se tira
    Kind kind_ = Kind::kInterior;
    uint32_t place_ = 0;
    bool onlyPlace_ = false;
    f3::LoadPlayer player_;
    std::vector<f3::LoadCard> cards_;
    std::vector<int> order_;
    f3::LoadShow show_;
    bool running_ = false;            // ya ha acabado el fundido y pasan las fichas
    int slotCard_[2] = {-1, -1};      // ficha leída en la textura de cada tira
    unsigned slotTex_[2] = {0, 0}, canvas_ = 0, dark_ = 0;
    float heard_ = -1;                // hasta qué segundo del pase se han soltado los sonidos
    double openedAt_ = 0, shownAt_ = 0, lastUpdate_ = 0, worst_ = 0;
    std::vector<f3::MenuSlides::Layer> layers_, wheelLayers_;
    TitleGl screen_;
    bool anchored_ = false;
    float anchor_[3] = {0, 0, 0}, yaw_ = 0;
    f3::MenuLook look_;
};
