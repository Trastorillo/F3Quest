// Chat de voz con el amigo: 16 kHz, mono, en tramos de 20 ms comprimidos a 4 bits por muestra (ADPCM, el algoritmo público de la IMA).
// Aquí no hay micrófono ni altavoz: el primero lo da android/audio_android y al segundo lo lleva audio/mixer. En las pruebas, ninguno.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <vector>

namespace f3net {

constexpr int kVoiceRate = 16000;
constexpr size_t kVoiceSamples = 320;    // 20 ms
constexpr size_t kVoicePacket = 4;       // tramos por paquete, como mucho

// Un tramo se entiende solo: si se pierde el de antes, este suena igual
struct VoiceFrame {
    uint32_t seq = 0;                    // cuenta también los que no se envían por estar callado
    int16_t first = 0;
    uint8_t step = 0;                    // 0 a 88
    std::array<uint8_t, kVoiceSamples / 2> bits{};
};
using VoicePcm = std::array<int16_t, kVoiceSamples>;
VoicePcm decodeVoice(const VoiceFrame& f);

// Del micrófono a la red. Solo da algo mientras se habla
class VoiceSender {
public:
    void reset();
    void feed(const int16_t* mono, size_t n, int rate);
    // Los del siguiente paquete, con el último del anterior por si se ha perdido; vacío: aún no
    std::vector<VoiceFrame> take();
    bool talking() const { return hang_ > 0; }

private:
    void frame();
    VoiceFrame encode(const VoicePcm& s);
    std::vector<int16_t> in_;            // a 16 kHz
    double at_ = 0, sum_ = 0, weight_ = 0;  // cambio de frecuencia
    float low_ = 0, floor_ = 300, gain_ = 1.5f, applied_ = 1.5f;
    int hang_ = 0;
    int pred_ = 0, step_ = 0;
    uint32_t seq_ = 0;
    std::vector<VoicePcm> before_;       // lo de justo antes de empezar a hablar: el principio de la palabra
    std::vector<VoiceFrame> out_;
    VoiceFrame last_;
    bool hasLast_ = false;
};

// De la red al altavoz. push() desde el hilo del juego; pull(), desde el del sonido
class VoicePlayer {
public:
    void reset();
    void push(const VoiceFrame& f);
    void pull(int16_t* out, size_t n);   // siempre da n muestras: silencio, si no hay nada
    bool talking() const;
    struct Stats { uint32_t played = 0, guessed = 0, late = 0, skipped = 0; };
    Stats stats() const;

private:
    void next();
    static constexpr size_t kLeast = 3, kMost = 8, kTooMany = 14;  // tramos de espera antes de sonar, y a partir de cuántos se salta
    mutable std::mutex mu_;
    std::map<uint32_t, VoicePcm> frames_;
    VoicePcm now_{};
    size_t used_ = kVoiceSamples, target_ = kLeast;
    uint32_t want_ = 0;
    int gap_ = 0, waited_ = 0, calm_ = 0;
    bool playing_ = false, started_ = false;
    Stats stats_;
};

}  // namespace f3net
