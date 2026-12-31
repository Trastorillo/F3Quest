// Sonido del mundo a partir de los datos del usuario: qué suena en cada celda (espacio acústico,
// emisores colocados, actividades y luces con sonido en bucle, música) y los sonidos de las puertas.
//
// Hilos: SoundWorld se usa desde el hilo principal. Lo pesado (leer el ESM y decodificar) va en un hilo
// aparte por cada celda; update() recoge el resultado cuando está listo.
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

#include "audio/decode.h"
#include "audio/mixer.h"
#include "data/bsa.h"
#include "data/esm.h"

namespace f3::audio {

// Ficheros de sonido: los BSA de sonido y voces, y los ficheros sueltos de Data (la música).
class SoundFiles {
public:
    void addArchive(std::unique_ptr<BsaArchive> a);
    size_t archiveCount() const { return archives_.size(); }
    // Desde cualquier hilo
    bool readArchived(const std::string& path, std::vector<uint8_t>& out) const;
    bool hasArchived(const std::string& path) const;
    std::vector<std::string> listArchived(const std::string& dir) const;  // ficheros de sonido de esa carpeta

    // Ficheros sueltos (rutas relativas a Data, con '\'). Solo desde el hilo principal: en Android
    // pasan por Java. Si no se ponen, no hay música suelta.
    std::function<FILE*(const std::string& path)> openLoose;
    std::function<std::vector<std::string>(const std::string& dir)> listLoose;  // nombres, sin carpeta

private:
    std::vector<std::unique_ptr<BsaArchive>> archives_;
    mutable std::mutex mu_;  // los BSA comparten un FILE* cada uno
    mutable std::unordered_map<std::string, std::vector<std::string>> dirIndex_;
};

// Registro SOUN ya interpretado
struct SoundDef {
    uint32_t id = 0;
    std::string editorId;
    std::string file;  // ruta normalizada dentro de los BSA ("sound\fx\..."); si es carpeta, se elige al azar
    bool isDir = false;
    uint32_t flags = 0;
    float minDist = 100, maxDist = 2000;
    float pitch = 1, gain = 1;
    bool hasCurve = false;
    float curve[5] = {1, 1, 1, 1, 1};

    // Horas en que suena (SNDD: inicio y fin en pasos de 24/256 h). Iguales: a cualquier hora.
    float startHour = 0, stopHour = 0;
    bool hasHours() const { return startHour != stopHour; }
    bool activeAt(float hour) const {
        if (!hasHours() || hour < 0) return true;
        return startHour < stopHour ? hour >= startHour && hour < stopHour : hour >= startHour || hour < stopHour;
    }

    static constexpr uint32_t kRandomFreq = 0x01, kPlayAtRandom = 0x02, kRandomLocation = 0x08, kLoop = 0x10,
                              kMenu = 0x20, k2D = 0x40;
    bool loop() const { return (flags & kLoop) != 0; }
    bool is2D() const { return (flags & (k2D | kMenu)) != 0; }
};

bool readSoundDef(const EsmFile& esm, uint32_t formId, SoundDef& out);
VoiceParams voiceParams(const SoundDef& d, std::mt19937& rng);

// Lo que suena en una celda (lo prepara el hilo de carga)
struct CellSounds {
    struct Emitter {
        uint32_t refId = 0;
        float pos[3] = {0, 0, 0};
        SoundDef def;
        std::shared_ptr<const Pcm> pcm;
        std::string source;  // de dónde sale: "SOUN", "ACTI", "LIGH"... o "REGN"
        bool around = false;  // sonido de la región (exterior): suena en un punto al azar alrededor del oyente
        float chance = 1;     // región: probabilidad relativa (0..1); cuanto menor, más espaciado
        // Región (RDSD): con qué tiempo atmosférico suena (1 agradable, 2 nublado, 4 lluvioso, 8 nieve; 0: siempre)
        uint32_t weatherFlags = 0;
    };
    std::string cell;
    uint32_t cellFormId = 0;
    bool found = false;
    bool exterior = false;  // celda de un espacio de mundo: sin música propia suena la de explorar
    SoundDef ambientDef;  // espacio acústico (XCAS -> ASPC): bucle 2D
    int environment = 0;  // tipo de acústica del ASPC (ANAM): 0 ninguna, 4 habitación, 14 pasillo, 10 cueva...
    std::shared_ptr<const Pcm> ambient;
    std::string musicPath;  // MUSC (XCMO), relativo a Data: carpeta o fichero
    std::string musicEditorId;
    bool hasMusicRecord = false;  // la celda elige música (XCMO), aunque sea "sin música"
    std::vector<Emitter> emitters;
    struct DoorSounds {
        SoundDef open, close;
        std::shared_ptr<const Pcm> openPcm, closePcm;
    };
    std::map<uint32_t, DoorSounds> doors;  // por forma base de la puerta
    std::vector<std::string> problems;     // ficheros que faltan o no se decodifican
};

// Caché de sonidos decodificados (compartida entre celdas, protegida para el hilo de carga)
// Reverberación de un tipo de acústica (el ANAM de los ASPC, la lista de entornos de siempre: 0 ninguno,
// 1 por defecto, 2 genérico, 3 celda acolchada, 4 habitación, 5 baño, 6 salón, 7 sala de piedra, 8 auditorio,
// 9 sala de conciertos, 10 cueva, 11 estadio, 12 hangar, 13 pasillo enmoquetado, 14 pasillo, 15 corredor de
// piedra, 16 callejón, 17 bosque, 18 ciudad, 19 montañas, 20 cantera, 21 llanura, 22 aparcamiento, 23 cloaca,
// 24 bajo el agua, 25-27 habitación pequeña, mediana y grande, 28-29 sala mediana y grande, 30 placa).
// Los tiempos de caída son los publicados de esos entornos; el nivel, a oído.
void reverbPreset(int environment, float& wet, float& decaySeconds);

class PcmCache {
public:
    std::shared_ptr<const Pcm> get(const SoundFiles& files, const std::string& path, std::string* error = nullptr);
    void trim(size_t maxBytes);  // suelta los que nadie usa si se pasa de maxBytes

private:
    std::mutex mu_;
    std::unordered_map<std::string, std::shared_ptr<const Pcm>> map_;
};

// Elige un fichero concreto de un SoundDef (al azar si es una carpeta) y lo decodifica
std::shared_ptr<const Pcm> loadSound(const SoundFiles& files, PcmCache& cache, const SoundDef& d, std::mt19937& rng,
                                     std::string* error = nullptr);

// Lee la celda del ESM y decodifica todo lo que va a sonar en ella. Sin hilos: lo usa también f3info.
bool gatherCellSounds(const EsmFile& esm, const SoundFiles& files, PcmCache& cache, const std::string& cellEditorId,
                      CellSounds& out, uint32_t seed = 1);
// Lo mismo para una celda exterior (por formID: casi ninguna tiene EditorID). Además de lo de la celda (XCAS,
// XCMO, emisores de sus referencias temporales), los sonidos y la música de sus regiones (XCLR -> REGN, datos de
// tipo 7: RDSD y RDMO).
bool gatherExteriorSounds(const EsmFile& esm, const SoundFiles& files, PcmCache& cache, uint32_t cellFormId,
                          CellSounds& out, uint32_t seed = 1);

class SoundWorld {
public:
    SoundWorld(Mixer& mixer, SoundFiles& files);
    SoundWorld(Mixer& mixer, std::shared_ptr<SoundFiles> files);
    ~SoundWorld();

    // Carpeta de música para los interiores sin música propia (vacío: silencio)
    std::string fallbackInteriorMusic = "music\\dungeon";
    // Y para los exteriores sin música en la celda ni en sus regiones
    std::string fallbackExteriorMusic = "music\\explore";
    float musicGain = 0.45f, ambientGain = 0.8f, effectsGain = 1.0f, regionGain = 0.7f;

    void enterCell(std::shared_ptr<const EsmFile> esm, const std::string& cellEditorId);
    void leaveCell();  // funde todo (al cruzar una puerta, mientras carga la siguiente)
    // Exterior: al entrar y cada vez que el jugador cambia de celda (el mismo formID no hace nada). El ambiente y
    // la música siguen sonando si la celda nueva tiene los mismos.
    void enterExteriorCell(std::shared_ptr<const EsmFile> esm, uint32_t cellFormId);
    void update(float dt);
    void playDoor(uint32_t doorBaseId, const float pos[3], bool opening);
    void playSound(uint32_t sounFormId, const float* pos /* nullptr: 2D */);
    void playSound(const EsmFile& esm, uint32_t sounFormId, const float* pos);  // sin haber entrado en ninguna celda
    // En bucle, hasta Mixer::stop. gain: su volumen de siempre, para Mixer::setGain. 0 si no suena
    int startLoop(const EsmFile& esm, uint32_t sounFormId, const float pos[3], float& gain);
    // Exterior: hora del juego (0-24; negativa: sin hora, suena todo) y clase del tiempo atmosférico (indicadores
    // de WTHR: 1 agradable, 2 nublado, 4 lluvioso, 8 nieve). Los sonidos que no tocan a esa hora o con ese tiempo
    // esperan.
    void setSky(float hour, uint32_t weatherClass);
    // Bucle 2D del tiempo atmosférico (viento, lluvia: SNAM del WTHR). 0: ninguno. Se funde al cambiar.
    void setWeatherLoop(uint32_t sounFormId);

    // PlayMusic de un guion: suena esa música (MUSC) hasta cambiar de celda
    void setScriptMusic(const EsmFile& esm, uint32_t muscFormId);

    const CellSounds* current() const { return cur_.get(); }

private:
    struct Running {
        size_t emitter;
        int voice = 0;
        float wait = 0;  // sonidos sueltos que se repiten al azar: segundos hasta el siguiente
        bool loop = false;  // suena en bucle desde que entra en la celda
    };
    void startCell();
    // Monta en otro hilo lo que suena (fn llama a gather*Sounds) y lo deja en el buzón
    void gatherAsync(std::shared_ptr<const EsmFile> esm,
                     std::function<void(const EsmFile&, const SoundFiles&, PcmCache&, CellSounds&, uint32_t)> fn);
    void stopLoops(float fade);
    void updateMusic(float dt);
    std::string pickMusicFile(const std::string& path);

    // Buzón de los hilos de carga (compartido: puede sobrevivir a SoundWorld si un hilo sigue vivo)
    struct Inbox {
        // En Android los hilos de carga pueden terminar después de cerrar la actividad.
        std::shared_ptr<SoundFiles> keepFiles;
        std::mutex mu;
        std::unique_ptr<CellSounds> cell;
        uint32_t generation = 0;
        std::unique_ptr<Stream> music;
        bool musicDone = false;
    };

    Mixer& mixer_;
    SoundFiles& files_;
    std::shared_ptr<PcmCache> cache_;
    std::shared_ptr<Inbox> inbox_;
    std::mt19937 rng_{12345};
    std::shared_ptr<const EsmFile> esm_;

    std::unique_ptr<CellSounds> cur_;
    uint32_t exteriorCell_ = 0;  // celda exterior pedida (o sonando); 0 en interiores
    int ambientVoice_ = 0;
    std::shared_ptr<const Pcm> ambientPcm_;  // lo que suena en ambientVoice_
    float skyHour_ = -1;
    uint32_t skyClass_ = 0;
    uint32_t weatherSound_ = 0;
    int weatherVoice_ = 0;
    bool mayPlay(const CellSounds::Emitter& e) const;
    std::vector<Running> running_;

    // Música
    std::string musicDir_;
    float musicWait_ = 0;
    bool musicLoading_ = false;
    std::unordered_map<std::string, std::vector<std::string>> looseDirs_;
    std::string lastTrack_;
};

}  // namespace f3::audio
