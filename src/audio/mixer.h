// Mezclador de sonido: voces en memoria (efectos, ambientes en bucle) con sonido 3D respecto a la cabeza,
// y una pista de música por trozos. No depende de la plataforma: el backend (AAudio en las Quest, un
// fichero WAV en la herramienta de PC) le pide muestras con render().
//
// Hilos: todo se llama desde el hilo principal, salvo render(), que lo llama el hilo de audio.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include "audio/decode.h"

namespace f3::audio {

// Cada clase de sonido con su volumen (menú Ajustes > Audio)
enum Bus { kBusEffects, kBusFoot, kBusVoice, kBusRadio, kBusMusic, kBuses };

struct VoiceParams {
    Bus bus = kBusEffects;
    float gain = 1;           // lineal
    float pitch = 1;          // 1 = velocidad original
    bool loop = false;
    bool dialogue = false;    // las frases de los personajes tienen canales reservados
    bool positional = false;  // false: sonido 2D (ambiente, interfaz)
    float pos[3] = {0, 0, 0}; // en el mundo del juego (unidades, Z arriba)
    float minDist = 100;      // hasta aquí suena a tope
    float maxDist = 2000;     // a partir de aquí no se oye
    // Curva de atenuación opcional (SNDD): ganancia en 5 puntos repartidos entre minDist y maxDist
    bool hasCurve = false;
    float curve[5] = {1, 0.5f, 0.25f, 0.1f, 0};
};

class Mixer {
public:
    explicit Mixer(int outRate = 48000);
    int outputRate() const { return rate_; }

    // Oyente: posición de la cabeza y sus ejes adelante y arriba, en el mundo del juego.
    void setListener(const float pos[3], const float forward[3], const float up[3]);
    void listenerPosition(float out[3]) const;
    void setMasterGain(float g);
    void setBusGain(Bus b, float g);  // vale también para lo que ya suena

    // Reverberación de los sonidos con posición (no la música ni el ambiente 2D): cuánto se oye (0: nada) y
    // cuánto tarda en apagarse (s, a -60 dB). Cambia poco a poco.
    void setReverb(float wet, float decaySeconds);
    // Bajo el agua: los efectos suenan apagados (paso bajo)
    void setUnderwater(bool on);
    // FadeSFX: los efectos (todo menos la música) a 0 o de vuelta a 1 en esos segundos
    void fadeEffects(float to, float seconds);

    // Devuelve un identificador (> 0) o 0 si no hay hueco.
    int play(std::shared_ptr<const Pcm> pcm, const VoiceParams& p);
    void stop(int id, float fadeSeconds = 0.05f);
    void stopAll(float fadeSeconds = 0.3f);
    void setPosition(int id, const float pos[3]);
    void setGain(int id, float gain);
    bool playing(int id) const;
    size_t activeVoices() const;
    // Para el registro: lo más alto que ha salido desde la última vez, y si los efectos están apagados (FadeSFX)
    float takePeak();
    float effectsLevel() const;

    // Las voces de los amigos, en directo (who: cuál, de kLive que caben): pull da siempre las muestras que se le piden (mono, a rate), desde el hilo de audio. Vacío: nadie.
    // No la apagan ni FadeSFX ni el agua. pos: de dónde viene (nullptr: de ningún sitio, en los dos oídos)
    static constexpr int kLive = 2;
    void setLive(int who, std::function<void(int16_t* out, size_t n)> pull, int rate);
    void setLivePlace(int who, const float* pos, float gain);

    // Música (2D). La anterior se funde mientras entra la nueva.
    int playMusic(std::unique_ptr<Stream> s, float gain, float fadeSeconds = 2.0f);  // número de la pista, 0 si no se puede
    void stopMusic(float fadeSeconds = 2.0f, int id = 0);                             // id: solo esa pista, si sigue sonando
    bool musicPlaying() const;
    // Decodifica música por adelantado (hilo principal) para que render() no tenga que hacerlo.
    void pumpMusic();

    // Hilo de audio: mezcla `frames` tramos estéreo en coma flotante entrelazada.
    void render(float* out, size_t frames);

private:
    struct Voice {
        int id = 0;
        std::shared_ptr<const Pcm> pcm;
        VoiceParams p;
        double pos = 0;          // posición de lectura en tramos del origen
        double step = 1;         // tramos del origen por tramo de salida
        float fade = 1, fadeStep = 0;  // fundido de salida (stop)
        bool stopping = false;
        // Estado del sonido 3D (se recalcula cada bloque y se interpola)
        float gl = 0, gr = 0;    // ganancia por oído en el último bloque
        float lpL = 0, lpR = 0;  // filtros paso bajo (sombra de la cabeza)
        float lpKL = 1, lpKR = 1;
        float itd = 0;           // retardo interaural en tramos del origen (+: el izquierdo llega tarde)
        bool primed = false;
    };
    struct Music {
        int id = 0;
        std::unique_ptr<Stream> s;
        std::vector<float> fifo;  // estéreo entrelazado, ya a la frecuencia del origen
        size_t head = 0;          // lectura (en floats)
        bool ended = false;
        double pos = 0, step = 1;
        float gain = 1, fade = 0, fadeTarget = 1, fadeRate = 1;
    };

    // Reverberación de Schroeder: por oído, 4 peines en paralelo (con un paso bajo en la realimentación) y 2
    // pasatodo en serie. Los retardos del oído derecho son algo más largos, para que no suene en el centro.
    struct Reverb {
        std::vector<float> comb[2][4], allpass[2][2];
        size_t combPos[2][4] = {}, apPos[2][2] = {};
        float combStore[2][4] = {};
        float feedback[4] = {}, damp = 0.3f;
        float wet = 0, wetTarget = 0, decay = 0;
        void setup(int rate);
        void clear();
        void setDecay(float seconds, int rate);
        void process(const float* in, float* out, size_t frames);  // estéreo entrelazado; suma en out
    } reverb_;
    std::vector<float> flat_, placed_;  // mezcla de las voces 2D y de las que tienen posición
    float uwK_ = 1, uwTarget_ = 1, uwL_ = 0, uwR_ = 0;  // paso bajo de bajo el agua (1: sin filtrar)
    float fxGain_ = 1, fxTarget_ = 1, fxStep_ = 0;

    void spatialize(const Voice& v, float& gl, float& gr, float& kl, float& kr, float& itd) const;
    void mixVoice(Voice& v, float* out, size_t frames);
    void mixMusic(Music& m, float* out, size_t frames);
    void mixLive(float* out, size_t frames);
    struct Live {
        std::function<void(int16_t*, size_t)> pull;
        std::shared_ptr<Pcm> pcm;         // un poco de lo ya oído, y lo siguiente
        Voice voice;
    } live_[kLive];

    int rate_;
    mutable std::mutex mu_;
    std::vector<Voice> voices_;
    int nextId_ = 1;
    float master_ = 1, peak_ = 0;
    float bus_[kBuses] = {1, 1, 1, 1, 1};
    float lpos_[3] = {0, 0, 0}, lfwd_[3] = {0, 1, 0}, lup_[3] = {0, 0, 1}, lright_[3] = {1, 0, 0};
    int lastMusic_ = 0;
    Music music_[2];  // [0] actual, [1] la que se va
    std::vector<int16_t> pumpBuf_;
};

}  // namespace f3::audio
