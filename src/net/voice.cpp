#include "net/voice.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace f3net {
namespace {
constexpr int kSteps = 89;
constexpr int kStep[kSteps] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
    337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
    5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
constexpr int kMove[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
constexpr int kHang = 20;          // tramos que se sigue enviando al callar: no corta las palabras
constexpr size_t kBefore = 3;      // tramos de antes de empezar
constexpr float kQuiet = 130;      // por debajo de esto no hay voz (valor eficaz, de 32768)
constexpr float kLoud = 3200;      // a lo que se lleva la voz
constexpr float kLeastGain = 0.7f, kMostGain = 6;
constexpr int kGapMost = 5;        // tramos perdidos seguidos que se disimulan

int16_t clip(float v) { return int16_t(std::lround(std::clamp(v, -32000.0f, 32000.0f))); }

int advance(int& pred, int& step, int code) {
    const int s = kStep[step];
    int d = s >> 3;
    if (code & 4) d += s;
    if (code & 2) d += s >> 1;
    if (code & 1) d += s >> 2;
    pred = std::clamp(code & 8 ? pred - d : pred + d, -32768, 32767);
    step = std::clamp(step + kMove[code & 7], 0, kSteps - 1);
    return pred;
}
}  // namespace

VoicePcm decodeVoice(const VoiceFrame& f) {
    VoicePcm out;
    int pred = f.first, step = std::min<int>(f.step, kSteps - 1);
    for (size_t i = 0; i < out.size(); ++i) out[i] = int16_t(advance(pred, step, f.bits[i / 2] >> (i % 2 * 4) & 15));
    return out;
}

// ------------------------------------------------------------------ enviar

void VoiceSender::reset() {
    const uint32_t seq = seq_ + 1000;    // para el otro, otra frase
    *this = VoiceSender();
    seq_ = seq;
}

VoiceFrame VoiceSender::encode(const VoicePcm& s) {
    VoiceFrame f;
    f.first = int16_t(pred_), f.step = uint8_t(step_);
    for (size_t i = 0; i < s.size(); ++i) {
        int d = s[i] - pred_, code = 0, k = kStep[step_];
        if (d < 0) code = 8, d = -d;
        if (d >= k) code |= 4, d -= k;
        if (d >= k >> 1) code |= 2, d -= k >> 1;
        if (d >= k >> 2) code |= 1;
        advance(pred_, step_, code);
        f.bits[i / 2] = uint8_t(f.bits[i / 2] | code << (i % 2 * 4));
    }
    return f;
}

// Cada muestra de salida es la media de las de entrada que le tocan: al bajar de 48 a 16 kHz no deja ruidos
void VoiceSender::feed(const int16_t* mono, size_t n, int rate) {
    if (rate < 8000) return;
    const double step = double(kVoiceRate) / rate;
    for (size_t i = 0; i < n; ++i) {
        double left = step;
        while (left > 0) {
            const double part = std::min(left, 1 - at_);
            sum_ += mono[i] * part, weight_ += part, at_ += part, left -= part;
            if (at_ < 1 - 1e-9) break;
            in_.push_back(int16_t(std::lround(sum_ / weight_)));
            at_ = sum_ = weight_ = 0;
            if (left < 1e-9) left = 0;
        }
        if (in_.size() >= kVoiceSamples) frame();
    }
}

void VoiceSender::frame() {
    // Sin los graves del roce y del aire
    VoicePcm s;
    float power = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        low_ += (float(in_[i]) - low_) * 0.035f;   // ~90 Hz
        const float v = float(in_[i]) - low_;
        s[i] = clip(v), power += v * v;
    }
    in_.erase(in_.begin(), in_.begin() + long(kVoiceSamples));
    const float level = std::sqrt(power / float(kVoiceSamples));
    // El ruido de fondo: baja deprisa y sube despacio, para que hablar no lo suba
    floor_ += (level - floor_) * (level < floor_ ? 0.2f : 0.004f);
    const bool voice = level > std::max(kQuiet, floor_ * 2.5f);
    if (voice) {
        gain_ += (std::clamp(kLoud / level, kLeastGain, kMostGain) - gain_) * 0.05f;
        if (!hang_) {                    // empieza: lo de justo antes también
            pred_ = step_ = 0;
            const std::vector<VoicePcm> early = std::exchange(before_, {});
            uint32_t q = seq_ - uint32_t(early.size());
            for (const VoicePcm& b : early) out_.push_back(encode(b)), out_.back().seq = q++;
        }
        hang_ = kHang;
    } else if (hang_) {
        --hang_;
    }
    for (size_t i = 0; i < s.size(); ++i) {
        applied_ += (gain_ - applied_) * 0.003f;
        s[i] = clip(float(s[i]) * applied_);
    }
    if (hang_) {
        VoiceFrame f = encode(s);
        f.seq = seq_;
        out_.push_back(f);
        if (out_.size() > 50) out_.erase(out_.begin(), out_.begin() + 25);   // nadie los recoge
    } else {
        before_.push_back(s);
        if (before_.size() > kBefore) before_.erase(before_.begin());
    }
    ++seq_;
}

std::vector<VoiceFrame> VoiceSender::take() {
    std::vector<VoiceFrame> r;
    if (out_.empty() || (out_.size() < 2 && hang_)) return r;
    if (hasLast_ && last_.seq + 1 == out_[0].seq) r.push_back(last_);
    const size_t n = std::min(out_.size(), kVoicePacket - r.size());
    r.insert(r.end(), out_.begin(), out_.begin() + long(n));
    out_.erase(out_.begin(), out_.begin() + long(n));
    last_ = r.back(), hasLast_ = true;
    return r;
}

// ------------------------------------------------------------------ recibir

void VoicePlayer::reset() {
    std::lock_guard<std::mutex> lk(mu_);
    frames_.clear();
    playing_ = started_ = false;
    used_ = kVoiceSamples, target_ = kLeast;
    gap_ = waited_ = calm_ = 0;
}

void VoicePlayer::push(const VoiceFrame& f) {
    const VoicePcm pcm = decodeVoice(f);
    std::lock_guard<std::mutex> lk(mu_);
    if (started_ && int32_t(f.seq - want_) < 0) {
        // El repetido de cada paquete no llega tarde: es que ya ha sonado
        if (int32_t(want_ - f.seq) < 500) { ++stats_.late; return; }
        frames_.clear(), playing_ = started_ = false;   // el otro ha empezado de nuevo
    }
    if (!frames_.empty() && uint32_t(std::abs(int32_t(f.seq - frames_.rbegin()->first))) > 500) frames_.clear(), playing_ = false;
    // Se había quedado sin nada a media frase: la red va a tirones, y desde ahora se espera algo más
    if (started_ && !playing_ && frames_.empty() && f.seq - want_ < 10 && target_ < kMost) ++target_, calm_ = 0;
    frames_[f.seq] = pcm;
    // Han llegado muchos de golpe: se salta lo viejo, para no hablar con retraso
    if (frames_.size() > kTooMany) {
        while (frames_.size() > target_) frames_.erase(frames_.begin()), ++stats_.skipped;
        want_ = frames_.begin()->first;
    }
}

// Con mu_ tomado: deja en now_ el tramo siguiente
void VoicePlayer::next() {
    used_ = 0;
    if (!playing_) {
        now_.fill(0);
        waited_ = frames_.empty() ? 0 : waited_ + 1;
        if (frames_.size() < target_ && waited_ <= int(target_)) return;
        playing_ = started_ = true;
        want_ = frames_.begin()->first;
        gap_ = waited_ = 0;
    }
    auto at = frames_.find(want_);
    if (at == frames_.end() && !frames_.empty() && frames_.begin()->first - want_ > uint32_t(kGapMost)) want_ = frames_.begin()->first, at = frames_.begin();
    if (at != frames_.end()) {
        now_ = at->second;
        if (gap_)                         // sin chasquido al volver
            for (size_t i = 0; i < 64; ++i) now_[i] = int16_t(now_[i] * int(i) / 64);
        frames_.erase(frames_.begin(), std::next(at));
        gap_ = 0, ++want_, ++stats_.played;
        if (++calm_ > 1500 && target_ > kLeast) --target_, calm_ = 0;   // 30 s sin cortes: menos espera
        return;
    }
    // Falta: se repite el de antes, cada vez más bajo
    if (++gap_ > kGapMost || (gap_ > 2 && frames_.empty())) {
        now_.fill(0);
        playing_ = false;
        return;
    }
    for (size_t i = 0; i < now_.size(); ++i) now_[i] = int16_t(float(now_[i]) * 0.6f * (1 - 0.5f * float(i) / float(now_.size())));
    ++want_, ++stats_.guessed;
}

void VoicePlayer::pull(int16_t* out, size_t n) {
    std::lock_guard<std::mutex> lk(mu_);
    while (n) {
        if (used_ >= kVoiceSamples) next();
        const size_t k = std::min(n, kVoiceSamples - used_);
        std::memcpy(out, now_.data() + used_, k * sizeof(int16_t));
        out += k, n -= k, used_ += k;
    }
}

bool VoicePlayer::talking() const {
    std::lock_guard<std::mutex> lk(mu_);
    return playing_;
}

VoicePlayer::Stats VoicePlayer::stats() const {
    std::lock_guard<std::mutex> lk(mu_);
    return stats_;
}

}  // namespace f3net
