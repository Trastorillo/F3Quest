// FaceGen: las caras de los personajes de Fallout 3 a partir de los datos del usuario.
//
// Cada NPC_ trae tres listas de coeficientes (FGGS: 50 modos simétricos de geometría, FGGA: 30 asimétricos y
// FGTS: 50 simétricos de textura). Junto a la malla de la cabeza (y de los ojos, el pelo y algunos sombreros)
// va un .egm con los desplazamientos de cada modo, y junto a la cabeza un .egt con los cambios de color de cada
// modo (256 × 256, en signed char). Formatos según las notas públicas de FaceGen (FREGM002, FREGT003, FRCTL001):
//
//   EGM: "FREGM002", nº de vértices, nº de modos simétricos, nº de asimétricos, versión de la base, 40 bytes
//        reservados (64 en total). Por modo: escala (float) y, por vértice, x y z en int16. Desplazamiento del
//        vértice = Σ coeficiente · escala · delta (en el espacio de los datos de la malla).
//   EGT: "FREGT003", filas, columnas, nº de modos simétricos, nº de asimétricos, versión, 36 bytes reservados.
//        Por modo: escala (float) y los tres canales (R, G y B) seguidos, filas × columnas int8 cada uno.
//   CTL: (facegen\si.ctl) "FRCTL001", versión de la geometría y de la textura, nº de modos (GS, GA, TS, TA) y,
//        por grupo, una lista de controles con nombre ("Nose - short / long"): un vector de coeficientes cada uno.
//        El valor del control es el producto escalar con las coordenadas.
//
// La textura: el juego pinta la cabeza con la textura de la raza multiplicada por un mapa de detalle (gris 128 =
// no cambia; el shader hace base · 2 · detalle). Ese mapa viene ya hecho para casi todos los NPC en
// textures\characters\facemods\<plugin>\[m|f<raza>_]<formID>_0.dds; si no está (el jugador, o un NPC sin él) se
// calcula con el EGT. Como las gafas pintan con una sola textura, aquí se hornea base · 2 · detalle en el
// procesador al montar el personaje, y el resultado se guarda en memoria como un DDS (DXT1) en GameData.
#pragma once
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "data/dds.h"

namespace f3 {

class EsmFile;
struct Record;
class GameData;
struct NifModel;

constexpr int kFaceGS = 50, kFaceGA = 30, kFaceTS = 50;
// El juego solo usa los 30 primeros modos de textura (medido contra sus facemods: a los demás les da peso 0). Con los 50 salían
// ojeras claras y labios muy rojos en quien no trae facemod (CG04Amata)
constexpr int kFaceTSUsed = 30;
constexpr uint32_t kFacePlayerNpc = 0x7;  // NPC_ "Player"

struct FaceGenCoords {
    float gs[kFaceGS] = {};
    float ga[kFaceGA] = {};
    float ts[kFaceTS] = {};
};

// Lo que decide la cabeza de un personaje: raza, sexo, pelo, ojos y cara
struct ActorLook {
    uint32_t race = 0;
    bool female = false;
    uint32_t hair = 0, eyes = 0;
    std::vector<uint32_t> headParts;  // PNAM: HDPT extra (barba, cejas...)
    bool hasHairColor = false;
    float hairColor[3] = {1, 1, 1};
    bool hasFace = false;  // trae FGGS/FGGA/FGTS (si no, se usan los de la raza)
    FaceGenCoords face;
    // ¿face.ts ya lleva dentro el tono de su raza? El NPC_ del ESM trae solo lo suyo; el jugador (editor, partida, red), todo
    bool withRace = false;
};
// Suma a face.ts el tono de la raza, como el juego, si no lo lleva ya
void addRaceTone(const EsmFile& esm, ActorLook& look);

// Rasgos de un NPC_ tal como los trae el ESM, con su plantilla (ACBS "usar rasgos")
bool readNpcLook(const EsmFile& esm, const Record& npc, ActorLook& out);

// Una raza (RACE): lo que necesita el editor de cara
struct RaceInfo {
    uint32_t id = 0;
    std::string editorId, name;
    bool playable = false;          // DATA, bit 0
    bool child = false;             // DATA, bit 2
    uint32_t older = 0, younger = 0;  // ONAM, YNAM (AgeRace)
    std::vector<uint32_t> hairs, eyes;  // HNAM, ENAM
    uint32_t defaultHair[2] = {0, 0};   // DNAM (hombre, mujer)
    bool hasFace[2] = {false, false};
    FaceGenCoords face[2];              // valores por defecto (MNAM / FNAM), hombre y mujer
};
bool readRace(const EsmFile& esm, uint32_t race, RaceInfo& out);
// Razas jugables (las que salen en el editor), en el orden del ESM
std::vector<uint32_t> playableRaces(const EsmFile& esm);
// Barbas: partes de la cabeza (HDPT) cuyo EDID empieza por "Beard" (las cejas de viejo con barba, "EyebrowOld...",
// son cejas). playableBeards: las que tienen DATA bit 0 (jugable), en el orden del ESM.
bool isBeard(const EsmFile& esm, uint32_t hdpt);
std::vector<uint32_t> playableBeards(const EsmFile& esm);
// Al cambiar de sexo: las partes con versión de hombre y de mujer (EDID acabado en M / F, como EyebrowM y
// EyebrowF) pasan a la del otro sexo
void swapSexParts(const EsmFile& esm, std::vector<uint32_t>& parts, bool female);

// ------------------------------------------------------------------ formatos

struct Egm {
    uint32_t nv = 0;
    int nSym = 0, nAsym = 0;
    std::vector<float> scale;   // por modo (simétricos y después asimétricos)
    std::vector<int16_t> delta; // [modo][vértice][3]
    bool load(const uint8_t* data, size_t size);
    // Suma a xyz (count × 3, espacio de los datos de la malla) el desplazamiento de las coordenadas. El EGM trae
    // primero los vértices de la malla (los del .nif, en su orden) y después los "de modificador" del .tri, que
    // aquí no se usan: count <= nv.
    void apply(const FaceGenCoords& c, float* xyz, size_t count) const;
};

struct Egt {
    int w = 0, h = 0, nSym = 0;
    std::vector<float> scale;  // por modo
    std::vector<int8_t> delta; // [modo][canal][fila][columna]
    bool load(const uint8_t* data, size_t size);
    // Σ ts · escala · delta por píxel y canal (RGB, w·h·3). flipRows: fila 0 del fichero abajo (como las imágenes
    // de FaceGen); con true sale con la fila 0 arriba, como las texturas DDS.
    void sum(const float* ts, std::vector<float>& rgb, bool flipRows = true) const;
};

struct FaceGenControl {
    std::string name;
    std::vector<float> coeff;
};
struct FaceGenControls {
    std::vector<FaceGenControl> gs, ga, ts;
    bool load(const uint8_t* data, size_t size);
    static float value(const FaceGenControl& c, const float* coords);
    // Mueve las coordenadas a lo largo del control hasta que valga v
    static void set(const FaceGenControl& c, float* coords, float v);
};

// ------------------------------------------------------------------ caché y horneado

// Ficheros de FaceGen leídos una vez (seguro entre hilos). Los EGT pesan ~10 MB: se guardan los dos últimos.
class FaceGenLibrary {
public:
    static FaceGenLibrary& get();
    // modelPath: el .nif (con o sin "meshes\"); busca el .egm / .egt de al lado. nullptr si no hay.
    std::shared_ptr<const Egm> egm(const GameData& gd, const std::string& modelPath);
    std::shared_ptr<const Egt> egt(const GameData& gd, const std::string& modelPath);
    std::shared_ptr<const FaceGenControls> controls(const GameData& gd);
    void clear();

private:
    std::mutex mu_;
    std::vector<std::pair<std::string, std::shared_ptr<const Egm>>> egm_;
    std::vector<std::pair<std::string, std::shared_ptr<const Egt>>> egt_;
    std::shared_ptr<const FaceGenControls> ctl_;
    bool ctlTried_ = false;
};

// Deforma con el EGM las formas de un modelo recién cargado (antes de posarlo): las que tienen tantos vértices
// como el EGM o menos (los del .tri sin los de modificador). Las normales giran con la superficie. Devuelve cuántas formas ha cambiado.
int applyFaceGeometry(const Egm& egm, const FaceGenCoords& c, NifModel& m);

// Ruta del .egm del pelo: los NIF de pelo traen dos formas ("NoHat" y "Hat") y cada una su .egm al lado
// (<pelo>nohat.egm, <pelo>hat.egm). Devuelve el .nif ficticio cuyo .egm toca (para FaceGenLibrary::egm).
std::string hairEgmModel(const std::string& hairModel, bool hat);

// Mapa de detalle de la cara (RGB, fila 0 arriba, 128 = sin cambio), del tamaño del EGT.
// Primero el ya hecho del juego (facemods) si npcFormId != 0 y existe; si no, con el EGT de la cabeza.
// source (opcional): "facemods <ruta>" o "egt".
// genericOk: vale el mapa general del NPC (<formID>_0.dds), que es de su raza del ESM; con otra raza, solo el
// específico (m|f<raza>_<formID>_0.dds).
bool faceDetailMap(const GameData& gd, const std::string& headModel, const FaceGenCoords& c, uint32_t npcFormId,
                   uint32_t race, bool female, Image& out, std::string* source = nullptr, bool genericOk = true);

// Lado mayor de las texturas de cara y piel horneadas: 512 o, con las texturas altas, las del juego (1024). Se fija al
// arrancar, antes de montar a nadie
inline int bakedSkinSize = 512;

// Textura de la cara horneada (base + 2 · (detalle - 128)), en DXT1 con mips, registrada en gd. Devuelve su ruta
// ("textures\facegen\<huella>.dds") o "" si no se pudo (entonces se queda la textura de la raza).
std::string bakeFaceTexture(const GameData& gd, const std::string& baseTexture, const std::string& headModel,
                            const FaceGenCoords& c, uint32_t npcFormId, uint32_t race, bool female,
                            int maxSize = 512, std::string* source = nullptr, bool genericOk = true);

// DDS DXT1 con todos sus mips a partir de una imagen RGBA (ancho y alto múltiplos de 4)
std::vector<uint8_t> encodeDxt1Dds(const Image& img);

// ------------------------------------------------------------------ estado de la partida

// Caras que cambian durante la partida (para guardarlas): la del jugador (editor de cara, AgeRace, SetPCYoung) y
// las de los NPC que la copian (MatchRace, MatchFaceGeometry). Global y seguro entre hilos: lo consulta
// ActorBuilder al montar a un personaje desde el hilo de carga.
class FaceState {
public:
    static FaceState& get();
    // Mientras viva lo que devuelve, este hilo tiene las suyas, vacías: para leer partidas sin tocar la que se juega (export_pc.cpp)
    static std::shared_ptr<void> apart();

    // Jugador. Sin nada puesto, playerLook() devuelve false y el jugador sale como en el ESM.
    bool playerLook(ActorLook& out) const;
    void setPlayerLook(const ActorLook& look);
    // Lo pone desde el ESM si aún no hay nada (lo llaman las funciones de abajo)
    void ensurePlayer(const EsmFile& esm);
    // AgeRace: steps < 0 a la raza más joven (YNAM), > 0 a la más vieja (ONAM). Devuelve false si no cambia.
    bool agePlayer(const EsmFile& esm, int steps);
    // SexChange: el jugador cambia de sexo, con la cara y el pelo por defecto de su raza para ese sexo.
    // Devuelve false si ya era de ese sexo.
    bool setPlayerFemale(const EsmFile& esm, bool female);
    // SetPCYoung: con 1, el jugador lleva el pelo por defecto de su raza (de niño y de adolescente)
    void setPlayerYoung(bool young);
    bool playerYoung() const;

    // MatchRace: npcBase pasa a tener la raza de src (no el sexo), con la edad del NPC: si el NPC es de una raza
    // "Old" (la ONAM de otra), la ONAM de la de src; si es de una de niño, la YNAM
    void matchRace(const EsmFile& esm, uint32_t npcBase, const ActorLook& src);
    // MatchFaceGeometry: la geometría de npcBase se mezcla con la de src (percent 0-100: cuánto de src)
    void matchFaceGeometry(const EsmFile& esm, uint32_t npcBase, const ActorLook& src, float percent);

    // Lo que usa ActorBuilder: el aspecto que manda para este NPC_ (jugador o NPC cambiado), si lo hay
    bool lookFor(const EsmFile& esm, uint32_t npcBase, ActorLook& out) const;
    // Sube cada vez que cambia algo (la vista puede volver a montar los personajes afectados)
    uint32_t revision() const;
    // NPC_ cambiados desde la revisión dada (el jugador incluido, como kFacePlayerNpc)
    std::vector<uint32_t> changedSince(uint32_t rev) const;

    // Para guardar y cargar la partida: texto de una línea por entrada
    std::string save() const;
    bool load(const std::string& text);
    // De visita en la partida de un amigo: la cara del jugador de mine y las demás de theirs
    static std::string visit(const std::string& theirs, const std::string& mine);
    void reset();

private:
    mutable std::mutex mu_;
    bool hasPlayer_ = false, young_ = false;
    ActorLook player_;
    struct Npc {
        uint32_t base = 0;
        bool hasRace = false;
        uint32_t race = 0;
        bool hasFace = false;
        FaceGenCoords face;
        uint32_t rev = 0;
    };
    std::vector<Npc> npcs_;
    uint32_t rev_ = 1, playerRev_ = 0;
    Npc& npc(uint32_t base);
};

// Texto legible de un aspecto (para la traza y f3info)
std::string describeLook(const EsmFile& esm, const ActorLook& l);

}  // namespace f3
