// Mezclador de sonido: voces en memoria (efectos, ambientes en bucle) con sonido 3D respecto a la cabeza,
// y una pista de música por trozos. No depende de la plataforma: el backend (AAudio en las Quest, un
// fichero WAV en la herramienta de PC) le pide muestras con render().
//
// Hilos: todo se llama desde el hilo principal, salvo render(), que lo llama el hilo de audio.
#pragma once
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include "audio/decode.h"

namespace f3::audio {

struct VoiceParams {
    float gain = 1;           // lineal
    float pitch = 1;          // 1 = velocidad original
    bool loop = false;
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

    // Devuelve un identificador (> 0) o 0 si no hay hueco.
    int play(std::shared_ptr<const Pcm> pcm, const VoiceParams& p);
    void stop(int id, float fadeSeconds = 0.05f);
    void stopAll(float fadeSeconds = 0.3f);
    void setPosition(int id, const float pos[3]);
    void setGain(int id, float gain);
    bool playing(int id) const;
    size_t activeVoices() const;

    // Música (2D). La anterior se funde mientras entra la nueva.
    void playMusic(std::unique_ptr<Stream> s, float gain, float fadeSeconds = 2.0f);
    void stopMusic(float fadeSeconds = 2.0f);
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
        std::unique_ptr<Stream> s;
        std::vector<float> fifo;  // estéreo entrelazado, ya a la frecuencia del origen
        size_t head = 0;          // lectura (en floats)
        bool ended = false;
        double pos = 0, step = 1;
        float gain = 1, fade = 0, fadeTarget = 1, fadeRate = 1;
    };

    void spatialize(const Voice& v, float& gl, float& gr, float& kl, float& kr, float& itd) const;
    void mixVoice(Voice& v, float* out, size_t frames);
    void mixMusic(Music& m, float* out, size_t frames);

    int rate_;
    mutable std::mutex mu_;
    std::vector<Voice> voices_;
    int nextId_ = 1;
    float master_ = 1;
    float lpos_[3] = {0, 0, 0}, lfwd_[3] = {0, 1, 0}, lup_[3] = {0, 0, 1}, lright_[3] = {1, 0, 0};
    Music music_[2];  // [0] actual, [1] la que se va
    std::vector<int16_t> pumpBuf_;
};

}  // namespace f3::audio
