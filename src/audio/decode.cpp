#include "decode.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

// Decodificadores de terceros, de dominio público (ver third_party/*/LICENSE)
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-value"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wtype-limits"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#include "../../third_party/stb_vorbis/stb_vorbis.c"
#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO
#include "../../third_party/dr_mp3/dr_mp3.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif
// stb_vorbis deja definidas macros de una letra (L, C, R) que chocan con cualquier cosa
#undef L
#undef C
#undef R

namespace f3::audio {
namespace {

uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }

void setErr(std::string* e, const std::string& m) {
    if (e) *e = m;
}

// IMA ADPCM (formato 0x11): bloques con cabecera por canal y nibbles de 4 en 4 bytes por canal.
const int kImaStep[89] = {
    7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,    25,    28,
    31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,    88,    97,    107,   118,
    130,   143,   157,   173,   190,   209,   230,   253,   279,   307,   337,   371,   408,   449,   494,
    544,   598,   658,   724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,
    2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,
    9493,  10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
const int kImaIndex[16] = {-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};

struct ImaState {
    int pred, index;
    int16_t next(int nib) {
        int step = kImaStep[index];
        int diff = step >> 3;
        if (nib & 1) diff += step >> 2;
        if (nib & 2) diff += step >> 1;
        if (nib & 4) diff += step;
        pred += (nib & 8) ? -diff : diff;
        pred = std::clamp(pred, -32768, 32767);
        index = std::clamp(index + kImaIndex[nib], 0, 88);
        return int16_t(pred);
    }
};

bool decodeIma(const uint8_t* d, size_t n, int ch, int blockAlign, Pcm& out) {
    if (ch < 1 || ch > 2 || blockAlign <= 4 * ch) return false;
    size_t perBlock = size_t(blockAlign - 4 * ch) * 2 / size_t(ch) + 1;
    out.samples.reserve(n / size_t(blockAlign) * perBlock * size_t(ch));
    std::vector<int16_t> tmp(perBlock * size_t(ch));
    for (size_t off = 0; off + size_t(4 * ch) <= n; off += size_t(blockAlign)) {
        size_t len = std::min(size_t(blockAlign), n - off);
        const uint8_t* b = d + off;
        ImaState st[2];
        for (int c = 0; c < ch; ++c) {
            st[c].pred = int16_t(rd16(b + 4 * c));
            st[c].index = std::clamp(int(b[4 * c + 2]), 0, 88);
            tmp[size_t(c)] = int16_t(st[c].pred);
        }
        size_t frames = 1;
        // Tras las cabeceras: grupos de 4 bytes (8 muestras) por canal, alternando canales
        size_t p = size_t(4 * ch);
        while (p + size_t(4 * ch) <= len) {
            for (int c = 0; c < ch; ++c) {
                const uint8_t* g = b + p + size_t(4 * c);
                for (int i = 0; i < 8; ++i) {
                    int nib = (g[i / 2] >> ((i & 1) * 4)) & 15;
                    tmp[(frames + size_t(i)) * size_t(ch) + size_t(c)] = st[c].next(nib);
                }
            }
            frames += 8;
            p += size_t(4 * ch);
        }
        out.samples.insert(out.samples.end(), tmp.begin(), tmp.begin() + long(frames * size_t(ch)));
    }
    return !out.samples.empty();
}

// ---------------------------------------------------------------- flujos
class OggStream : public Stream {
public:
    explicit OggStream(std::vector<uint8_t> b) : bytes_(std::move(b)) {}
    ~OggStream() override {
        if (v_) stb_vorbis_close(v_);
    }
    bool open() {
        int err = 0;
        v_ = stb_vorbis_open_memory(bytes_.data(), int(bytes_.size()), &err, nullptr);
        if (!v_) return false;
        stb_vorbis_info i = stb_vorbis_get_info(v_);
        rate_ = int(i.sample_rate);
        ch_ = std::min(i.channels, 2);
        return rate_ > 0 && ch_ > 0;
    }
    int rate() const override { return rate_; }
    int channels() const override { return ch_; }
    size_t read(int16_t* out, size_t frames) override {
        int got = stb_vorbis_get_samples_short_interleaved(v_, ch_, out, int(frames) * ch_);
        return got > 0 ? size_t(got) : 0;
    }

private:
    std::vector<uint8_t> bytes_;
    stb_vorbis* v_ = nullptr;
    int rate_ = 0, ch_ = 0;
};

class Mp3Stream : public Stream {
public:
    explicit Mp3Stream(std::vector<uint8_t> b) : bytes_(std::move(b)) {}
    ~Mp3Stream() override {
        if (ok_) drmp3_uninit(&mp3_);
    }
    bool open() {
        ok_ = drmp3_init_memory(&mp3_, bytes_.data(), bytes_.size(), nullptr) != 0;
        return ok_ && mp3_.channels >= 1 && mp3_.sampleRate > 0;
    }
    int rate() const override { return int(mp3_.sampleRate); }
    int channels() const override { return std::min(int(mp3_.channels), 2); }
    size_t read(int16_t* out, size_t frames) override {
        if (mp3_.channels <= 2) return size_t(drmp3_read_pcm_frames_s16(&mp3_, frames, out));
        // Más de dos canales (no debería pasar): se queda con los dos primeros
        std::vector<int16_t> tmp(frames * mp3_.channels);
        size_t got = size_t(drmp3_read_pcm_frames_s16(&mp3_, frames, tmp.data()));
        for (size_t i = 0; i < got; ++i) {
            out[i * 2] = tmp[i * mp3_.channels];
            out[i * 2 + 1] = tmp[i * mp3_.channels + 1];
        }
        return got;
    }

private:
    std::vector<uint8_t> bytes_;
    drmp3 mp3_{};
    bool ok_ = false;
};

// Un WAV también puede ir por trozos (la música de algunos mods lo es): se decodifica entero y se reparte.
class PcmStream : public Stream {
public:
    explicit PcmStream(Pcm p) : pcm_(std::move(p)) {}
    int rate() const override { return pcm_.rate; }
    int channels() const override { return pcm_.channels; }
    size_t read(int16_t* out, size_t frames) override {
        size_t n = std::min(frames, pcm_.frames() - pos_);
        std::memcpy(out, &pcm_.samples[pos_ * size_t(pcm_.channels)], n * size_t(pcm_.channels) * 2);
        pos_ += n;
        return n;
    }

private:
    Pcm pcm_;
    size_t pos_ = 0;
};

}  // namespace

Format detect(const uint8_t* d, size_t n) {
    if (n >= 12 && std::memcmp(d, "RIFF", 4) == 0 && std::memcmp(d + 8, "WAVE", 4) == 0) return Format::Wav;
    if (n >= 4 && std::memcmp(d, "OggS", 4) == 0) return Format::Ogg;
    if (n >= 3 && std::memcmp(d, "ID3", 3) == 0) return Format::Mp3;
    if (n >= 2 && d[0] == 0xFF && (d[1] & 0xE0) == 0xE0) return Format::Mp3;  // sincronía de trama MPEG
    return Format::Unknown;
}

bool decodeWav(const uint8_t* d, size_t n, Pcm& out, std::string* error) {
    if (detect(d, n) != Format::Wav) { setErr(error, "no es un WAV"); return false; }
    int fmt = 0, ch = 0, rate = 0, bits = 0, blockAlign = 0;
    const uint8_t* data = nullptr;
    size_t dataLen = 0;
    for (size_t p = 12; p + 8 <= n;) {
        uint32_t len = rd32(d + p + 4);
        const uint8_t* body = d + p + 8;
        size_t avail = std::min<size_t>(len, n - p - 8);
        if (std::memcmp(d + p, "fmt ", 4) == 0 && avail >= 16) {
            fmt = rd16(body);
            ch = rd16(body + 2);
            rate = int(rd32(body + 4));
            blockAlign = rd16(body + 12);
            bits = rd16(body + 14);
            if (fmt == 0xFFFE && avail >= 26) fmt = rd16(body + 24);  // WAVE_FORMAT_EXTENSIBLE: subformato
        } else if (std::memcmp(d + p, "data", 4) == 0) {
            data = body;
            dataLen = avail;
        }
        p += 8 + size_t(len) + (len & 1);
    }
    if (!data || ch < 1 || rate <= 0) { setErr(error, "WAV sin 'fmt ' o sin 'data'"); return false; }
    int outCh = std::min(ch, 2);
    out = Pcm{};
    out.rate = rate;
    out.channels = outCh;
    if (fmt == 0x11) {
        if (!decodeIma(data, dataLen, ch, blockAlign, out)) { setErr(error, "IMA ADPCM no válido"); return false; }
        return true;
    }
    if (fmt != 1 && fmt != 3) { setErr(error, "formato de WAV no soportado: " + std::to_string(fmt)); return false; }
    int bps = bits / 8;
    if (bps < 1 || bps > 4 || (fmt == 3 && bps != 4)) { setErr(error, "bits por muestra no soportados"); return false; }
    size_t frames = dataLen / size_t(bps * ch);
    out.samples.resize(frames * size_t(outCh));
    for (size_t f = 0; f < frames; ++f)
        for (int c = 0; c < outCh; ++c) {
            const uint8_t* s = data + (f * size_t(ch) + size_t(c)) * size_t(bps);
            int v;
            if (fmt == 3) {
                float x;
                std::memcpy(&x, s, 4);
                v = int(std::clamp(x, -1.0f, 1.0f) * 32767.0f);
            } else if (bps == 1) v = (int(s[0]) - 128) << 8;
            else if (bps == 2) v = int16_t(rd16(s));
            else if (bps == 3) v = int16_t(rd16(s + 1));
            else v = int16_t(rd16(s + 2));
            out.samples[f * size_t(outCh) + size_t(c)] = int16_t(v);
        }
    return true;
}

bool decode(const uint8_t* d, size_t n, Pcm& out, std::string* error) {
    switch (detect(d, n)) {
    case Format::Wav:
        return decodeWav(d, n, out, error);
    case Format::Ogg: {
        int ch = 0, rate = 0;
        short* buf = nullptr;
        int frames = stb_vorbis_decode_memory(d, int(n), &ch, &rate, &buf);
        if (frames <= 0 || !buf) { setErr(error, "OGG no válido"); return false; }
        out = Pcm{};
        out.rate = rate;
        out.channels = std::min(ch, 2);
        out.samples.resize(size_t(frames) * size_t(out.channels));
        for (size_t f = 0; f < size_t(frames); ++f)
            for (int c = 0; c < out.channels; ++c)
                out.samples[f * size_t(out.channels) + size_t(c)] = buf[f * size_t(ch) + size_t(c)];
        std::free(buf);
        return true;
    }
    case Format::Mp3: {
        drmp3_config cfg{};
        drmp3_uint64 frames = 0;
        drmp3_int16* buf = drmp3_open_memory_and_read_pcm_frames_s16(d, n, &cfg, &frames, nullptr);
        if (!buf || frames == 0) { setErr(error, "MP3 no válido"); return false; }
        out = Pcm{};
        out.rate = int(cfg.sampleRate);
        out.channels = std::min(int(cfg.channels), 2);
        out.samples.resize(size_t(frames) * size_t(out.channels));
        for (size_t f = 0; f < size_t(frames); ++f)
            for (int c = 0; c < out.channels; ++c)
                out.samples[f * size_t(out.channels) + size_t(c)] = buf[f * cfg.channels + size_t(c)];
        drmp3_free(buf, nullptr);
        return true;
    }
    default:
        setErr(error, "formato de sonido desconocido");
        return false;
    }
}

double soundSeconds(const uint8_t* d, size_t n) {
    switch (detect(d, n)) {
    case Format::Wav: {
        Pcm p;
        return decodeWav(d, n, p) ? p.seconds() : -1;
    }
    case Format::Ogg: {
        // Directo de las páginas: la frecuencia en la cabecera de identificación de Vorbis (primera página) y el
        // número de muestras en la posición (granule) de la última página. Si algo no cuadra, stb_vorbis.
        if (n > 27 + 30 && d[26] > 0 && size_t(27) + d[26] + 16 <= n) {
            const uint8_t* id = d + 27 + d[26];
            if (id[0] == 1 && std::memcmp(id + 1, "vorbis", 6) == 0) {
                uint32_t rate = uint32_t(id[12]) | uint32_t(id[13]) << 8 | uint32_t(id[14]) << 16 | uint32_t(id[15]) << 24;
                for (size_t i = n - 27; rate > 0 && i > 0; --i)
                    if (d[i] == 'O' && d[i + 1] == 'g' && d[i + 2] == 'g' && d[i + 3] == 'S') {
                        uint64_t gp = 0;
                        for (int k = 7; k >= 0; --k) gp = gp << 8 | d[i + 6 + size_t(k)];
                        if (gp && gp != ~uint64_t(0)) return double(gp) / rate;
                        break;
                    }
            }
        }
        int err = 0;
        stb_vorbis* v = stb_vorbis_open_memory(d, int(n), &err, nullptr);
        if (!v) return -1;
        double s = stb_vorbis_stream_length_in_seconds(v);
        stb_vorbis_close(v);
        return s > 0 ? s : -1;
    }
    case Format::Mp3: {
        drmp3 m;
        if (!drmp3_init_memory(&m, d, n, nullptr)) return -1;
        drmp3_uint64 frames = drmp3_get_pcm_frame_count(&m);
        double s = m.sampleRate ? double(frames) / m.sampleRate : -1;
        drmp3_uninit(&m);
        return s > 0 ? s : -1;
    }
    default:
        return -1;
    }
}

std::unique_ptr<Stream> openStream(std::vector<uint8_t> bytes, std::string* error) {
    switch (detect(bytes.data(), bytes.size())) {
    case Format::Ogg: {
        auto s = std::make_unique<OggStream>(std::move(bytes));
        if (s->open()) return s;
        break;
    }
    case Format::Mp3: {
        auto s = std::make_unique<Mp3Stream>(std::move(bytes));
        if (s->open()) return s;
        break;
    }
    case Format::Wav: {
        Pcm p;
        if (decodeWav(bytes.data(), bytes.size(), p, error)) return std::make_unique<PcmStream>(std::move(p));
        return nullptr;
    }
    default:
        break;
    }
    setErr(error, "no se puede abrir como música");
    return nullptr;
}

}  // namespace f3::audio
