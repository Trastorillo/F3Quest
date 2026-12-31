#include "mixer.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <cstring>

namespace f3::audio {
namespace {

constexpr size_t kMaxVoices = 64;
constexpr size_t kDialogueReserve = 4;
constexpr float kPi = 3.14159265f;
constexpr float kHeadRadiusSeconds = 0.00066f;  // retardo interaural máximo (~0,66 ms)
constexpr float kNearField = 30.0f;             // por debajo de ~40 cm el sonido "está en la cabeza": sin dirección
constexpr double kMusicAhead = 0.75;            // segundos de música decodificados por adelantado

float dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

void normalize(float* v) {
    float l = std::sqrt(dot(v, v));
    if (l > 1e-6f) for (int i = 0; i < 3; ++i) v[i] /= l;
}

bool finite3(const float v[3]) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }

// Coeficiente de un filtro paso bajo de un polo para la frecuencia de corte fc
float onePole(float fc, int rate) { return 1.0f - std::exp(-2.0f * kPi * fc / float(rate)); }

// Muestra (mezclada a mono) en una posición fraccionaria, con interpolación lineal
float monoAt(const Pcm& p, double t, bool loop) {
    size_t n = p.frames();
    if (n == 0) return 0;
    if (loop) {
        t = std::fmod(t, double(n));
        if (t < 0) t += double(n);
    } else if (t < 0 || t >= double(n)) {
        return 0;
    }
    size_t i = size_t(t);
    float f = float(t - double(i));
    size_t j = i + 1;
    if (j >= n) j = loop ? 0 : i;
    const int16_t* s = p.samples.data();
    if (p.channels == 1) return (s[i] * (1 - f) + s[j] * f) * (1.0f / 32768.0f);
    float a = (s[i * 2] + s[i * 2 + 1]) * 0.5f, b = (s[j * 2] + s[j * 2 + 1]) * 0.5f;
    return (a * (1 - f) + b * f) * (1.0f / 32768.0f);
}

void stereoAt(const Pcm& p, double t, bool loop, float& l, float& r) {
    size_t n = p.frames();
    l = r = 0;
    if (n == 0) return;
    if (loop) t = std::fmod(t, double(n));
    else if (t < 0 || t >= double(n)) return;
    size_t i = size_t(t);
    float f = float(t - double(i));
    size_t j = i + 1;
    if (j >= n) j = loop ? 0 : i;
    const int16_t* s = p.samples.data();
    if (p.channels == 1) {
        l = r = (s[i] * (1 - f) + s[j] * f) * (1.0f / 32768.0f);
        return;
    }
    l = (s[i * 2] * (1 - f) + s[j * 2] * f) * (1.0f / 32768.0f);
    r = (s[i * 2 + 1] * (1 - f) + s[j * 2 + 1] * f) * (1.0f / 32768.0f);
}

}  // namespace

Mixer::Mixer(int outRate) : rate_(outRate) {
    voices_.reserve(kMaxVoices + kDialogueReserve);
    reverb_.setup(rate_);
}

void Mixer::Reverb::setup(int rate) {
    // Retardos (ms) de los peines y los pasatodo: números primos entre sí para que los ecos no coincidan
    static const float combMs[4] = {29.7f, 37.1f, 41.1f, 43.7f}, apMs[2] = {5.0f, 1.7f};
    for (int ch = 0; ch < 2; ++ch) {
        const float extra = ch ? 0.5f : 0.0f;
        for (int i = 0; i < 4; ++i) comb[ch][i].assign(size_t((combMs[i] + extra) * 0.001f * float(rate)), 0.0f);
        for (int i = 0; i < 2; ++i) allpass[ch][i].assign(size_t((apMs[i] + extra) * 0.001f * float(rate)), 0.0f);
    }
}

void Mixer::Reverb::clear() {
    for (int ch = 0; ch < 2; ++ch) {
        for (auto& b : comb[ch]) std::fill(b.begin(), b.end(), 0.0f);
        for (auto& b : allpass[ch]) std::fill(b.begin(), b.end(), 0.0f);
        for (float& s : combStore[ch]) s = 0;
    }
}

void Mixer::Reverb::setDecay(float seconds, int rate) {
    decay = seconds;
    // Cada vuelta por un peine de d segundos baja 60 dB * d / T60
    for (int i = 0; i < 4; ++i) {
        float d = float(comb[0][i].size()) / float(rate);
        feedback[i] = seconds > 0.01f ? std::min(0.97f, std::pow(10.0f, -3.0f * d / seconds)) : 0.0f;
    }
}

void Mixer::Reverb::process(const float* in, float* out, size_t frames) {
    if (wet <= 0.0001f && wetTarget <= 0.0001f) return;
    const float k = 1.0f / 2048;  // cambio suave del nivel
    for (size_t f = 0; f < frames; ++f) {
        wet += (wetTarget - wet) * k;
        const float x = (in[f * 2] + in[f * 2 + 1]) * 0.5f;
        for (int ch = 0; ch < 2; ++ch) {
            float y = 0;
            for (int i = 0; i < 4; ++i) {
                std::vector<float>& b = comb[ch][i];
                size_t& p = combPos[ch][i];
                float o = b[p];
                combStore[ch][i] = o * (1 - damp) + combStore[ch][i] * damp;
                b[p] = x + combStore[ch][i] * feedback[i];
                if (++p >= b.size()) p = 0;
                y += o;
            }
            for (int i = 0; i < 2; ++i) {
                std::vector<float>& b = allpass[ch][i];
                size_t& p = apPos[ch][i];
                float o = b[p];
                b[p] = y + o * 0.5f;
                if (++p >= b.size()) p = 0;
                y = o - y * 0.5f;
            }
            out[f * 2 + size_t(ch)] += y * wet * 0.25f;
        }
    }
}

void Mixer::setReverb(float wet, float decaySeconds) {
    std::lock_guard<std::mutex> lk(mu_);
    reverb_.wetTarget = std::clamp(wet, 0.0f, 1.0f);
    decaySeconds = std::clamp(decaySeconds, 0.0f, 6.0f);
    if (std::fabs(decaySeconds - reverb_.decay) > 0.01f) reverb_.setDecay(decaySeconds, rate_);
}

void Mixer::setUnderwater(bool on) {
    std::lock_guard<std::mutex> lk(mu_);
    // Paso bajo de un polo: k = 1 - e^(-2π fc / fs), a unos 500 Hz bajo el agua
    uwTarget_ = on ? 1.0f - std::exp(-6.2831853f * 500.0f / float(rate_)) : 1.0f;
}

void Mixer::fadeEffects(float to, float seconds) {
    std::lock_guard<std::mutex> lk(mu_);
    fxTarget_ = std::clamp(to, 0.0f, 1.0f);
    fxStep_ = seconds > 0.01f ? std::fabs(fxTarget_ - fxGain_) / (seconds * float(rate_)) : 1.0f;
}

void Mixer::listenerPosition(float out[3]) const {
    std::lock_guard<std::mutex> lk(mu_);
    std::memcpy(out, lpos_, sizeof(lpos_));
}

void Mixer::setListener(const float pos[3], const float forward[3], const float up[3]) {
    // Un sitio que no es un número dejaría mudos los filtros para siempre: se queda el de antes
    if (!finite3(pos) || !finite3(forward) || !finite3(up)) return;
    float f[3] = {forward[0], forward[1], forward[2]}, u[3] = {up[0], up[1], up[2]};
    normalize(f);
    normalize(u);
    // derecha = adelante × arriba (Z arriba, sistema dextrógiro)
    float r[3] = {f[1] * u[2] - f[2] * u[1], f[2] * u[0] - f[0] * u[2], f[0] * u[1] - f[1] * u[0]};
    normalize(r);
    std::lock_guard<std::mutex> lk(mu_);
    std::memcpy(lpos_, pos, sizeof(lpos_));
    std::memcpy(lfwd_, f, sizeof(lfwd_));
    std::memcpy(lup_, u, sizeof(lup_));
    std::memcpy(lright_, r, sizeof(lright_));
}

void Mixer::setMasterGain(float g) {
    std::lock_guard<std::mutex> lk(mu_);
    master_ = g;
}

void Mixer::setBusGain(Bus b, float g) {
    std::lock_guard<std::mutex> lk(mu_);
    bus_[b] = g;
}

int Mixer::play(std::shared_ptr<const Pcm> pcm, const VoiceParams& p) {
    if (!pcm || pcm->frames() == 0 || pcm->rate <= 0) return 0;
    if (!finite3(p.pos) || !std::isfinite(p.gain) || !std::isfinite(p.pitch)) return 0;
    Voice v;
    v.pcm = std::move(pcm);
    v.p = p;
    if (v.p.maxDist <= v.p.minDist) v.p.maxDist = v.p.minDist + 1;
    v.step = double(v.pcm->rate) / rate_ * std::max(0.05f, p.pitch);
    std::lock_guard<std::mutex> lk(mu_);
    // Con todos los canales ocupados por bucles aún pueden entrar cuatro frases.
    // Los pasos, disparos, etc. no deben cortar una conversación en curso.
    if (voices_.size() >= kMaxVoices + (p.dialogue ? kDialogueReserve : 0)) {
        auto victim = voices_.end();
        double best = -1;
        for (auto it = voices_.begin(); it != voices_.end(); ++it)
            if (!it->p.loop && !it->p.dialogue && it->pos / double(it->pcm->frames()) > best) {
                best = it->pos / double(it->pcm->frames());
                victim = it;
            }
        if (victim == voices_.end()) return 0;
        voices_.erase(victim);
    }
    v.id = nextId_++;
    if (nextId_ <= 0) nextId_ = 1;
    voices_.push_back(std::move(v));
    return voices_.back().id;
}

void Mixer::stop(int id, float fadeSeconds) {
    std::lock_guard<std::mutex> lk(mu_);
    for (Voice& v : voices_)
        if (v.id == id && !v.stopping) {
            v.stopping = true;
            v.fadeStep = 1.0f / std::max(1.0f, fadeSeconds * float(rate_));
        }
}

void Mixer::stopAll(float fadeSeconds) {
    std::lock_guard<std::mutex> lk(mu_);
    for (Voice& v : voices_)
        if (!v.stopping) {
            v.stopping = true;
            v.fadeStep = 1.0f / std::max(1.0f, fadeSeconds * float(rate_));
        }
}

void Mixer::setPosition(int id, const float pos[3]) {
    if (!finite3(pos)) return;
    std::lock_guard<std::mutex> lk(mu_);
    for (Voice& v : voices_)
        if (v.id == id) std::memcpy(v.p.pos, pos, sizeof(v.p.pos));
}

void Mixer::setGain(int id, float gain) {
    std::lock_guard<std::mutex> lk(mu_);
    for (Voice& v : voices_)
        if (v.id == id) v.p.gain = gain;
}

float Mixer::takePeak() {
    std::lock_guard<std::mutex> lk(mu_);
    return std::exchange(peak_, 0.0f);
}

float Mixer::effectsLevel() const {
    std::lock_guard<std::mutex> lk(mu_);
    return fxGain_;
}

bool Mixer::playing(int id) const {
    std::lock_guard<std::mutex> lk(mu_);
    for (const Voice& v : voices_)
        if (v.id == id) return true;
    return false;
}

size_t Mixer::activeVoices() const {
    std::lock_guard<std::mutex> lk(mu_);
    return voices_.size();
}

// ---------------------------------------------------------------- música
int Mixer::playMusic(std::unique_ptr<Stream> s, float gain, float fadeSeconds) {
    if (!s || s->rate() <= 0 || s->channels() <= 0) return 0;
    std::lock_guard<std::mutex> lk(mu_);
    float rate = 1.0f / std::max(0.01f, fadeSeconds);
    // La actual pasa a irse (si había otra yéndose, se corta: el hilo principal la libera en pumpMusic)
    std::swap(music_[0], music_[1]);
    music_[1].fadeTarget = 0;
    music_[1].fadeRate = rate;
    Music& m = music_[0];
    m.fifo.clear();
    m.head = 0;
    m.ended = false;
    m.pos = 0;
    m.step = double(s->rate()) / rate_;
    m.gain = gain;
    m.fade = 0;
    m.fadeTarget = 1;
    m.fadeRate = rate;
    m.s = std::move(s);  // si había una tercera, se libera aquí (hilo principal)
    return m.id = ++lastMusic_;
}

void Mixer::stopMusic(float fadeSeconds, int id) {
    std::lock_guard<std::mutex> lk(mu_);
    for (Music& m : music_) {
        if (id && m.id != id) continue;
        m.fadeTarget = 0;
        m.fadeRate = 1.0f / std::max(0.01f, fadeSeconds);
    }
}

bool Mixer::musicPlaying() const {
    std::lock_guard<std::mutex> lk(mu_);
    const Music& m = music_[0];
    return m.s && !(m.ended && m.head >= m.fifo.size()) && m.fadeTarget > 0;
}

void Mixer::pumpMusic() {
    for (int k = 0; k < 2; ++k) {
        Music& m = music_[k];
        size_t have, want;
        Stream* s;
        {
            std::lock_guard<std::mutex> lk(mu_);
            s = m.s.get();
            if (!s) continue;
            bool done = (m.ended && m.head >= m.fifo.size()) || (m.fadeTarget == 0 && m.fade <= 0);
            if (done) {
                // Liberarla aquí (hilo principal), no en el hilo de audio
                std::unique_ptr<Stream> old = std::move(m.s);
                m.fifo.clear();
                m.head = 0;
                m.ended = true;
                m.fade = 0;
                continue;
            }
            if (m.ended) continue;
            have = (m.fifo.size() - m.head) / 2;
            want = size_t(kMusicAhead * s->rate());
        }
        if (have >= want) continue;
        size_t need = want - have;
        int ch = s->channels();
        pumpBuf_.resize(need * size_t(ch));
        size_t got = s->read(pumpBuf_.data(), need);
        std::lock_guard<std::mutex> lk(mu_);
        if (m.s.get() != s) continue;  // cambió mientras se decodificaba
        if (m.head > 0 && m.head * 2 > m.fifo.size()) {  // compactar
            m.fifo.erase(m.fifo.begin(), m.fifo.begin() + long(m.head));
            m.head = 0;
        }
        for (size_t i = 0; i < got; ++i) {
            float l = pumpBuf_[i * size_t(ch)] * (1.0f / 32768.0f);
            float r = ch > 1 ? pumpBuf_[i * size_t(ch) + 1] * (1.0f / 32768.0f) : l;
            m.fifo.push_back(l);
            m.fifo.push_back(r);
        }
        if (got < need) m.ended = true;
    }
}

void Mixer::mixMusic(Music& m, float* out, size_t frames) {
    if (!m.s || m.fifo.size() <= m.head) return;
    float fadeDelta = m.fadeRate / float(rate_);
    for (size_t i = 0; i < frames; ++i) {
        size_t avail = (m.fifo.size() - m.head) / 2;
        size_t idx = size_t(m.pos);
        if (idx + 1 >= avail) {
            if (m.ended) {  // se acabó la pista: fuera lo que quede
                m.head = m.fifo.size();
                m.pos = 0;
                return;
            }
            break;  // sin datos: se espera al hilo principal
        }
        float f = float(m.pos - double(idx));
        const float* a = &m.fifo[m.head + idx * 2];
        float l = a[0] + (a[2] - a[0]) * f, r = a[1] + (a[3] - a[1]) * f;
        if (m.fade < m.fadeTarget) m.fade = std::min(m.fadeTarget, m.fade + fadeDelta);
        else if (m.fade > m.fadeTarget) m.fade = std::max(m.fadeTarget, m.fade - fadeDelta);
        float g = m.gain * bus_[kBusMusic] * m.fade * m.fade;  // curva cuadrática: el fundido suena más natural
        out[i * 2] += l * g;
        out[i * 2 + 1] += r * g;
        m.pos += m.step;
    }
    // Lo consumido sale de la cola
    size_t used = size_t(m.pos);
    m.head += used * 2;
    m.pos -= double(used);
}

// ---------------------------------------------------------------- 3D
// Ganancias por oído, filtros de sombra de la cabeza y retardo interaural para una voz posicional.
void Mixer::spatialize(const Voice& v, float& gl, float& gr, float& kl, float& kr, float& itd) const {
    const VoiceParams& p = v.p;
    float d[3] = {p.pos[0] - lpos_[0], p.pos[1] - lpos_[1], p.pos[2] - lpos_[2]};
    float dist = std::sqrt(dot(d, d));

    // Atenuación por distancia
    float g;
    if (dist <= p.minDist) {
        g = 1;
    } else if (dist >= p.maxDist) {
        g = 0;
    } else if (p.hasCurve) {
        float t = (dist - p.minDist) / (p.maxDist - p.minDist) * 4.0f;
        int i = std::min(3, int(t));
        float f = t - float(i);
        g = p.curve[i] + (p.curve[i + 1] - p.curve[i]) * f;
    } else {
        g = p.minDist / dist;  // ley de la inversa de la distancia
        float edge = (p.maxDist - dist) / (0.25f * (p.maxDist - p.minDist));
        g *= std::clamp(edge, 0.0f, 1.0f);  // y se apaga del todo al llegar a maxDist
    }
    g *= p.gain * bus_[p.bus];

    // Dirección en los ejes de la cabeza
    float x = 0, y = 1;
    if (dist > 1e-3f) {
        x = dot(d, lright_) / dist;
        y = dot(d, lfwd_) / dist;
    }
    float near = std::clamp(dist / kNearField, 0.0f, 1.0f);
    x *= near;
    y = y * near + (1 - near);

    // Diferencia de nivel: panorama de igual potencia, sin llegar a anular el oído lejano
    float a = (x * 0.8f + 1.0f) * (kPi * 0.25f);
    gl = g * std::cos(a) * 1.41421356f;
    gr = g * std::sin(a) * 1.41421356f;

    // Sombra de la cabeza: el oído lejano oye menos agudos; detrás, los dos un poco menos
    float fcL = 18000.0f - 15000.0f * std::max(0.0f, x);
    float fcR = 18000.0f - 15000.0f * std::max(0.0f, -x);
    if (y < 0) {
        float back = 1.0f + 0.6f * y;  // hasta un 40 % de la frecuencia de corte
        fcL *= back;
        fcR *= back;
    }
    kl = onePole(fcL, rate_);
    kr = onePole(fcR, rate_);

    itd = kHeadRadiusSeconds * x * float(v.pcm->rate);
}

void Mixer::mixVoice(Voice& v, float* out, size_t frames) {
    const Pcm& pcm = *v.pcm;
    bool loop = v.p.loop;
    if (!v.p.positional) {
        float g = v.p.gain * bus_[v.p.bus];
        for (size_t i = 0; i < frames; ++i) {
            float l, r;
            stereoAt(pcm, v.pos, loop, l, r);
            float f = v.fade;
            out[i * 2] += l * g * f;
            out[i * 2 + 1] += r * g * f;
            v.pos += v.step;
            if (v.stopping) v.fade = std::max(0.0f, v.fade - v.fadeStep);
        }
        return;
    }
    float gl, gr, kl, kr, itd;
    spatialize(v, gl, gr, kl, kr, itd);
    if (!v.primed) {
        v.gl = gl;
        v.gr = gr;
        v.itd = itd;
        v.primed = true;
    }
    v.lpKL = kl;
    v.lpKR = kr;
    // Las ganancias y el retardo se interpolan a lo largo del bloque para que no haya chasquidos
    float inv = 1.0f / float(frames);
    float dgl = (gl - v.gl) * inv, dgr = (gr - v.gr) * inv, ditd = (itd - v.itd) * inv;
    bool silent = v.gl == 0 && v.gr == 0 && gl == 0 && gr == 0;
    if (silent) {  // lejos: no se oye, pero el sonido sigue avanzando
        v.pos += v.step * double(frames);
        if (loop) v.pos = std::fmod(v.pos, double(pcm.frames()));
        if (v.stopping) v.fade = std::max(0.0f, v.fade - v.fadeStep * float(frames));
        return;
    }
    for (size_t i = 0; i < frames; ++i) {
        v.gl += dgl;
        v.gr += dgr;
        v.itd += ditd;
        double tl = v.pos - std::max(0.0f, v.itd), tr = v.pos - std::max(0.0f, -v.itd);
        float sl = monoAt(pcm, tl, loop), sr = monoAt(pcm, tr, loop);
        v.lpL += (sl - v.lpL) * v.lpKL;
        v.lpR += (sr - v.lpR) * v.lpKR;
        out[i * 2] += v.lpL * v.gl * v.fade;
        out[i * 2 + 1] += v.lpR * v.gr * v.fade;
        v.pos += v.step;
        if (v.stopping) v.fade = std::max(0.0f, v.fade - v.fadeStep);
    }
    if (loop) v.pos = std::fmod(v.pos, double(pcm.frames()));
}

void Mixer::setLive(int who, std::function<void(int16_t*, size_t)> pull, int rate) {
    std::lock_guard<std::mutex> lk(mu_);
    Live& l = live_[who];
    l.pull = std::move(pull);
    l.pcm = std::make_shared<Pcm>();
    l.pcm->rate = std::max(1, rate), l.pcm->channels = 1;
    l.voice = Voice();
    l.voice.pcm = l.pcm;
    l.voice.p.bus = kBusVoice;
    l.voice.p.minDist = 1e9f, l.voice.p.maxDist = 2e9f;  // lo que se oye de lejos lo dice gain
    l.voice.step = double(l.pcm->rate) / rate_;
}

void Mixer::setLivePlace(int who, const float* pos, float gain) {
    std::lock_guard<std::mutex> lk(mu_);
    Voice& v = live_[who].voice;
    if (pos && !(std::isfinite(pos[0]) && std::isfinite(pos[1]) && std::isfinite(pos[2]))) pos = nullptr;
    if (pos) std::copy(pos, pos + 3, v.p.pos);
    if (v.p.positional != (pos != nullptr)) v.primed = false;
    v.p.positional = pos != nullptr;
    v.p.gain = gain;
}

void Mixer::mixLive(float* out, size_t frames) {
    constexpr size_t kBehind = 64;       // para el retardo entre los oídos
    for (Live& l : live_) {
        if (!l.pull) continue;
        std::vector<int16_t>& s = l.pcm->samples;
        Voice& v = l.voice;
        if (const size_t used = size_t(v.pos); used > kBehind) {
            s.erase(s.begin(), s.begin() + long(std::min(used - kBehind, s.size())));
            v.pos -= double(used - kBehind);
        }
        const size_t need = size_t(v.pos + v.step * double(frames)) + 2;
        if (const size_t had = s.size(); had < need) s.resize(need), l.pull(s.data() + had, need - had);
        mixVoice(v, out, frames);
    }
}

void Mixer::render(float* out, size_t frames) {
    std::memset(out, 0, frames * 2 * sizeof(float));
    std::lock_guard<std::mutex> lk(mu_);
    // Las voces, aparte: las que tienen posición van también a la reverberación
    flat_.assign(frames * 2, 0.0f);
    placed_.assign(frames * 2, 0.0f);
    for (Voice& v : voices_) mixVoice(v, v.p.positional ? placed_.data() : flat_.data(), frames);
    for (size_t i = 0; i < frames * 2; ++i) flat_[i] += placed_[i];
    reverb_.process(placed_.data(), flat_.data(), frames);
    // Bajo el agua (paso bajo) y FadeSFX, y a la salida
    for (size_t f = 0; f < frames; ++f) {
        uwK_ += (uwTarget_ - uwK_) * (1.0f / 1024);
        uwL_ += (flat_[f * 2] - uwL_) * uwK_;
        uwR_ += (flat_[f * 2 + 1] - uwR_) * uwK_;
        if (fxGain_ != fxTarget_)
            fxGain_ = fxGain_ < fxTarget_ ? std::min(fxTarget_, fxGain_ + fxStep_) : std::max(fxTarget_, fxGain_ - fxStep_);
        out[f * 2] = uwL_ * fxGain_;
        out[f * 2 + 1] = uwR_ * fxGain_;
    }
    // Lo que no es un número se quedaría dando vueltas en los filtros y en la reverberación: se empieza de cero
    if (!std::isfinite(uwL_) || !std::isfinite(uwR_) || !std::isfinite(uwK_)) {
        uwL_ = uwR_ = 0, uwK_ = uwTarget_;
        reverb_.clear();
        std::memset(out, 0, frames * 2 * sizeof(float));
        voices_.erase(std::remove_if(voices_.begin(), voices_.end(),
                                     [](const Voice& v) {
                                         return !std::isfinite(v.gl + v.gr + v.lpL + v.lpR + v.itd + v.fade) || !std::isfinite(v.pos);
                                     }),
                      voices_.end());
    }
    // Fuera las que han acabado o se han fundido
    voices_.erase(std::remove_if(voices_.begin(), voices_.end(),
                                 [](const Voice& v) {
                                     if (v.stopping && v.fade <= 0) return true;
                                     double tail = std::abs(v.itd) + 2;
                                     return !v.p.loop && v.pos >= double(v.pcm->frames()) + tail;
                                 }),
                  voices_.end());
    for (Music& m : music_) mixMusic(m, out, frames);
    mixLive(out, frames);
    // Volumen general y un limitador suave para que la suma de muchas voces no sature
    for (size_t i = 0; i < frames * 2; ++i) {
        float x = out[i] * master_, ax = std::abs(x);
        if (ax > 0.8f) x = std::copysign(0.8f + 0.2f * std::tanh((ax - 0.8f) * 5.0f), x);
        out[i] = x;
        peak_ = std::max(peak_, std::fabs(x));
    }
}

}  // namespace f3::audio
