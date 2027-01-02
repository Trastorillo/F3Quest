// Ajustes del juego (Partida, Pantalla, Audio, Controles y V.A.T.S. del menú Ajustes): valores, filas del menú y fichero donde se
// guardan. Sin GL ni Android: en las gafas los aplica main.cpp y en el PC los comprueba f3info ajustes.
#pragma once
#include <string>
#include <vector>

#include "world/free_hands.h"
#include "world/menu_place.h"

namespace f3 {

struct GameOptions {
    enum Volume { kMaster, kMusic, kFoot, kVoice, kEffects, kRadio, kVolumes };
    // Los de fábrica, los de FalloutPrefs.ini del original (subtítulos generales aparte: allí vienen quitados)
    int difficulty = 2;  // 0 muy fácil ... 4 muy difícil
    bool saveOnRest = true, saveOnWait = true, saveOnTravel = true;
    bool rescueFlight = false;  // solo vuelo, sin permisos de Port Dev
    int newsSeen = 0;           // las últimas novedades leídas (world/whats_new.h)
    bool vertibird = false;     // el que se pilota (world/vertibird.h), de prueba: se apaga al cerrar el juego
    bool solidNpcs = true;                    // peleando no atraviesan paredes ni muebles (CombatWorld::preciseMoves)
    bool moreGestures = false;                // todos los gestos del original, a cambio de memoria (GameWorld::moreGestures)
    float brightness = 0.5f, hudOpacity = 1;  // 0 a 1; el brillo, 0,5 es sin tocar
    int hudColor = 0, pipColor = 0;           // kColors
    bool handHealth = false;                  // la salud, junto a la mano izquierda en vez de en el visor
    bool dialogueSubs = true, generalSubs = true;
    int subtitleHeight = 1;  // Original, Low, Lower. Metros desde la mirada a 1,5 m de distancia.
    float subtitleY() const { return subtitleHeight == 0 ? -0.38f : subtitleHeight == 1 ? -0.84f : -0.96f; }
    // Los menús que se abren delante: si siguen a la cabeza o se quedan quietos, lo grandes que son y a qué distancia
    bool menusFixed = false;
    int menuSize = 1, menuDistance = 1;
    MenuLook menuLook() const {
        static constexpr float kSize[4] = {0.8f, 1, 1.25f, 1.5f}, kAway[3] = {0.8f, 1, 1.4f};
        return {menusFixed, kSize[menuSize], kAway[menuDistance]};
    }
    float volume[kVolumes] = {1, 0.4f, 0.5f, 0.75f, 1, 0.5f};
    float turnSpeed = 0.5f;                   // giro suave; 0,5 es el de siempre
    // V.A.T.S.: 0 apuntando con el arma a las partes, 1 como en el original, con el blanco flotando delante
    int vatsMode = 1;
    int vatsSize = 1, vatsDistance = 1;       // del blanco que flota: de pequeño a grande y de cerca a lejos
    int bulletCamera = 0;                     // cámara que sigue la bala: nunca, el tiro que mata o todos
    float vatsScale() const { return vatsSize == 0 ? 0.8f : vatsSize == 1 ? 1.0f : 1.2f; }
    float vatsMetres() const { return vatsDistance == 0 ? 0.9f : vatsDistance == 1 ? 1.2f : 1.6f; }
    // Texturas: 0 normales; 1 altas, las del exterior a su tamaño (hasta 1024) y con más filtrado de lado. Se aplica al arrancar
    int textures = 0;
    bool ownTextures = false;                 // las que tenga el jugador en Data/Textures (data/own_textures.h). Al arrancar
    bool highTextures() const { return textures || highAnyway(); }
    bool highAnyway() const { return ownTextures || renderMode == Quality; }  // Quality y las propias las piden altas
    int objectTextureSize() const { return highTextures() ? 1024 : 512; }
    float anisotropy() const { return highTextures() ? 8.0f : 4.0f; }
    // BothEyes: como Performance, con los dos ojos de una vez. Quality: como BothEyes, con relieve y brillo en las superficies
    // (world/relief.h) y las texturas altas
    enum { Custom = 0, Performance = 1, BothEyes = 2, Quality = 3 };
    int renderMode = Performance;  // se aplica al arrancar, antes de compilar los shaders
    int refresh = 0;                          // la pantalla de las gafas, a 72 o a 90 Hz. Se aplica al momento
    float refreshRate() const { return refresh ? 90.0f : 72.0f; }
    bool spaceWarp = false;                   // SpaceWarp: se pinta uno de cada dos fotogramas (android/space_warp.h)
    int antialias = 2;                        // suavizado de bordes: no, 2x o 4x (android/stereo.h)
    int samples() const { return antialias == 0 ? 1 : antialias == 1 ? 2 : 4; }
    bool dynamicResolution = true;            // la resolución baja sola cuando la gráfica va justa (render_scale.h)
    bool laserDot = false;                    // punto rojo donde va a dar el tiro
    // Gestos con las manos (vr_hands.h) y la mira de las armas que la llevan
    bool holsters = true, chestStimpak = true, twoHands = true, scopes = true;
    bool gripStow = true;                     // el agarre derecho, lejos de las fundas, guarda y saca el arma (VrHandsInput::toggle)
    bool running = false;                     // si se iba corriendo: cada partida empieza como se dejó
    bool holsterTold = false;                 // ya se ha dicho, o ya sabe, cómo se guarda el arma en el cuerpo
    bool handHints = true;                    // pistas junto a las manos al jugar sin mandos (world/hand_hints.h)
    HandRest rest;                            // la postura de descanso de las manos, y por dónde va la calibración (HandCalibration::Step)
    int restStep = 0;
    int handsKnown = 0;                       // y los gestos que ya se ha visto hacer, un bit cada uno
    bool pipFront = false;                    // el Pip-Boy, en grande delante del jugador en vez de en la muñeca
    bool snapTurn = false, seated = true;     // de las gafas: los guarda Android con lo demás de la app

    static constexpr int kColors = 4;
    static const float* color(int i);         // sRGB, 0-255: verde, azul, ámbar y blanco

    // Cuánto se multiplica cada cosa
    float volumeGain(Volume v) const;         // respecto a los de fábrica, que suenan como hasta ahora
    float brightnessGain() const;             // en luz lineal
    float turnGain() const { return 0.25f + 1.5f * turnSpeed; }
    float damageByPlayer() const;             // el daño que hace el jugador y el que recibe, según la dificultad
    float damageToPlayer() const;

    bool load(const std::string& path);       // false: no está (quedan los de fábrica)
    bool save(const std::string& path) const;
};

// Una fila de un submenú: barra (lb_meter_template) o valor con flechas (lb_toggle_template)
struct OptionRow {
    std::string label, value;                 // UTF-8
    bool meter = false;
    float amount = 0;                         // barra, 0 a 1
    bool less = true, more = true;            // qué flechas se ven
    bool info = false;                        // solo se lee
    std::string about;                        // lo que sale debajo de la lista con ella elegida
};

enum class OptionsPage { kGameplay, kDisplay, kAudio, kControls, kHands, kVats, kFlight, kCount };
const char* optionsPageName(OptionsPage p);
std::vector<OptionRow> optionRows(const GameOptions& o, OptionsPage p);
// Mueve la fila un paso (dir -1 o 1). true: ha cambiado
bool changeOption(GameOptions& o, OptionsPage p, int row, int dir);
void resetOptions(GameOptions& o, OptionsPage p);

}  // namespace f3
