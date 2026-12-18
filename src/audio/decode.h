// Decodificadores de sonido para los ficheros del usuario: WAV (efectos, en "Fallout - Sound.bsa"),
// OGG Vorbis (voces y radio) y MP3 (música suelta en Data\Music).
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace f3::audio {

// Sonido entero en memoria: muestras de 16 bits entrelazadas (1 o 2 canales).
struct Pcm {
    int rate = 0;
    int channels = 0;
    std::vector<int16_t> samples;
    size_t frames() const { return channels ? samples.size() / size_t(channels) : 0; }
    double seconds() const { return rate ? double(frames()) / rate : 0; }
};

// Formato según la cabecera (no la extensión, que a veces miente).
enum class Format { Unknown, Wav, Ogg, Mp3 };
Format detect(const uint8_t* data, size_t size);

// WAV: PCM de 8, 16, 24 y 32 bits, coma flotante e IMA ADPCM.
bool decodeWav(const uint8_t* data, size_t size, Pcm& out, std::string* error = nullptr);
// Cualquiera de los tres formatos, entero.
bool decode(const uint8_t* data, size_t size, Pcm& out, std::string* error = nullptr);
// Duración en segundos sin decodificar el sonido (OGG: de la cabecera y la última página; MP3: recorre las
// tramas). -1 si no se sabe. Para dar la duración de una voz mientras se decodifica en otro hilo.
double soundSeconds(const uint8_t* data, size_t size);

// Decodificación por trozos, para la música (un MP3 de 4 minutos ocupa ~45 MB descomprimido).
class Stream {
public:
    virtual ~Stream() = default;
    virtual int rate() const = 0;
    virtual int channels() const = 0;
    // Hasta `frames` tramos entrelazados en out. Devuelve los leídos (0 al acabar).
    virtual size_t read(int16_t* out, size_t frames) = 0;
};
// Se queda con los bytes del fichero. nullptr si no se reconoce.
std::unique_ptr<Stream> openStream(std::vector<uint8_t> bytes, std::string* error = nullptr);

}  // namespace f3::audio
