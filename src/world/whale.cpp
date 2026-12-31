#include "world/whale.h"

#include "data/own_records.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "audio/decode.h"
#include "net/scene.h"
#include "world/game_world.h"
#include "world/origami.h"
#include "world/wanderer.h"

namespace f3 {
namespace {
constexpr float kPi = 3.14159265f;
constexpr float kNoseDown = 12 * kPi / 180;  // la figura está con el morro en alto: así nada tendida
constexpr float kTogether = 20;              // s al aire libre, con los dos bebidos, antes de que asome
constexpr float kToastNear = 1000;           // 14 m: beber juntos
float smooth(float a, float b, float x) {
    x = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return x * x * (3 - 2 * x);
}
}  // namespace

void WhaleFlight::begin(const float eye[3], float yaw, bool left, int number) {
    on = true, t = 0, digit = number;
    near[0] = eye[0] + std::sin(yaw) * kAside, near[1] = eye[1] + std::cos(yaw) * kAside, near[2] = eye[2] + kUp;
    heading = yaw + (left ? -kPi / 2 : kPi / 2);
}

void WhaleFlight::place(float pos[3]) const {
    const float along = (t / kSeconds * 2 - 1) * kReach;
    pos[0] = near[0] + std::sin(heading) * along, pos[1] = near[1] + std::cos(heading) * along;
    pos[2] = near[2] + 500 * std::sin(t * 2 * kPi / 40);  // sube y baja un poco
}

void WhaleFlight::matrix(float m[16]) const {
    float at[3];
    place(at);
    const float pitch = kNoseDown + 0.05f * std::cos(t * 2 * kPi / 40 + kPi), s = std::sin(heading), c = std::cos(heading);
    const float cp = std::cos(pitch), sp = std::sin(pitch);
    const float x[3] = {s * cp, c * cp, -sp}, y[3] = {-c, s, 0}, z[3] = {s * sp, c * sp, cp};
    for (int i = 0; i < 3; ++i) m[i] = x[i] * kLength, m[4 + i] = y[i] * kLength, m[8 + i] = z[i] * kLength, m[12 + i] = at[i];
    m[3] = m[7] = m[11] = 0, m[15] = 1;
}

float WhaleFlight::haze() const {
    return on ? 0.88f * smooth(0, 38, t) * (1 - smooth(kSeconds - 38, kSeconds, t)) : 0;
}

void whaleSwim(const float p[3], float t, float out[3]) {
    const float w = t * 2 * kPi / 11;  // un coletazo cada 11 s
    const float tail = std::clamp(0.12f - p[0], 0.0f, 0.7f), fin = std::clamp(std::fabs(p[1]) - 0.10f, 0.0f, 0.25f) * smooth(-0.05f, 0.10f, p[0]);
    out[0] = p[0], out[1] = p[1];
    out[2] = p[2] + 0.22f * tail * tail * std::sin(w + p[0] * 3) + 0.45f * fin * std::sin(w * 0.5f);
}

void whalePaint(const float p[3], int side, float uv[2]) {
    constexpr float kX = -0.035f, kZ = 0.190f, kHigh = 0.19f, kWide = kHigh * 320 / 448;
    uv[0] = (side > 0 ? kX - p[0] : p[0] - kX) / kWide + 0.5f, uv[1] = 0.5f - (p[2] - kZ) / kHigh;
}

namespace {
std::vector<uint8_t>& numbers() {
    static std::vector<uint8_t> v;
    return v;
}
}  // namespace

bool loadWhaleNumbers(std::vector<uint8_t> bytes) {
    if (bytes.size() != size_t(kNumberWide) * kNumberHigh * 10) return false;
    numbers() = std::move(bytes);
    return true;
}
const uint8_t* whaleNumber(int digit) {
    return numbers().empty() || digit < 0 || digit > 9 ? nullptr : numbers().data() + size_t(digit) * kNumberWide * kNumberHigh;
}

std::shared_ptr<const audio::Pcm> whaleSong() {
    static const std::shared_ptr<const audio::Pcm> song = [] {
        // Tres notas largas y graves que resbalan, con su eco
        constexpr int kRate = 22050;
        const size_t n = size_t(kRate * 11);
        struct Note { float from, len, a, b, c, gain; };  // de a a b Hz, y acaba en c
        const Note notes[] = {{0, 3.6f, 95, 170, 120, 1}, {3.9f, 2.4f, 210, 330, 250, 0.7f}, {6.0f, 3.2f, 150, 88, 70, 0.9f}};
        std::vector<float> s(n);
        for (const Note& k : notes) {
            double phase = 0;
            for (size_t i = size_t(k.from * kRate); i < n && float(i) / kRate < k.from + k.len; ++i) {
                const float u = (float(i) / kRate - k.from) / k.len, v = float(i) / kRate;
                const float hz = (u < 0.5f ? k.a + (k.b - k.a) * smooth(0, 0.5f, u) : k.b + (k.c - k.b) * smooth(0.5f, 1, u)) * (1 + 0.012f * std::sin(v * 31));
                phase += 2 * kPi * hz / kRate;
                const float p = float(std::fmod(phase, 2.0 * kPi));
                s[i] += k.gain * smooth(0, 0.18f, u) * (1 - smooth(0.6f, 1, u)) * (std::sin(p) + 0.45f * std::sin(2 * p) + 0.18f * std::sin(3 * p));
            }
        }
        const float delays[] = {0.31f, 0.47f, 0.73f};
        for (float d : delays)
            for (size_t i = size_t(d * kRate); i < n; ++i) s[i] += 0.36f * s[i - size_t(d * kRate)];
        float top = 1e-3f;
        for (size_t i = 0; i < n; ++i) s[i] *= std::min(1.0f, float(n - i) / (kRate * 1.5f)), top = std::max(top, std::fabs(s[i]));
        auto out = std::make_shared<audio::Pcm>();
        out->rate = kRate, out->channels = 1;
        for (float x : s) out->samples.push_back(int16_t(x / top * 26000));
        return out;
    }();
    return song;
}

// ---------------------------------------------------------------- en la partida

// Del anfitrión, mientras ve al amigo cerca: cuánto llevan juntos por el Yermo. Una sola vez en cada partida
void GameWorld::whaleTogether(float dt, float apart, int seat) {
    if (!friendDrunk_[seat] || !hooks_.actors->drunk()) toast_ = false, whaleWait_ = 0;  // se les ha pasado a uno de los dos
    else if (apart < kToastNear) toast_ = true;
    if (!toast_ || visiting_ || whale_.on || whaleSecret_.stage != WhaleSecret::kNone || !trade || !origamiHas("whale")) return;
    if (player().world != kWasteland || menuOpen() || hookMenu_ || conversation_ || inCharGen_ || hooks_.combat->isInCombat(QuestRuntime::kPlayerRef)) return;
    if ((whaleWait_ += std::min(dt, 0.1f)) < kTogether) return;
    whaleWait_ = 0;
    const int mine = int(dice_() % 10), theirs = (mine + 1 + int(dice_() % 9)) % 10;  // nunca la misma
    f3net::SceneNews n;
    n.what = f3net::SceneNews::What::kWhale, n.place = kWasteland;
    n.value = uint32_t(theirs) | uint32_t(mine) << 8 | uint32_t(dice_() % 2) << 16;
    std::memcpy(n.pos, player().pos, sizeof n.pos), n.rot[2] = player().rot[2];
    trade->whale(n);
    whaleComes(n, true);
}

// host: el anfitrión; si no, el invitado, que ve la otra cifra
void GameWorld::whaleComes(const f3net::SceneNews& n, bool host) {
    const int a = int(n.value & 0xFF), b = int(n.value >> 8 & 0xFF);
    whaleNumbers_ = host ? WhaleSecret{WhaleSecret::kSeen, b, a} : WhaleSecret{WhaleSecret::kSeen, a, b};
    whale_.begin(n.pos, n.rot[2], (n.value >> 16 & 1) != 0, whaleNumbers_.mine);
    log("  asoma la ballena, con un " + std::to_string(whaleNumbers_.mine));
}

void GameWorld::openMuseum() {
    if (RefState* s = ref(kMuseumHatch); s && !s->enabled) setEnabled(kMuseumHatch, true);
}

void GameWorld::runWhale(float dt) {
    if (visiting_ && trade)
        if (const int now = hooks_.actors->drunk() ? 1 : 0; now != saidDrunk_) trade->toast(now != 0), saidDrunk_ = now;
    if (!whale_.on) return;
    const float was = whale_.t;
    whale_.advance(std::min(dt, 0.25f));
    for (float at : {1.0f, 62.0f, 118.0f})
        if (was < at && whale_.t >= at) {
            float p[3];
            whale_.place(p);
            view_.whaleSings(p);
        }
    if (was >= WhaleFlight::kSeen || whale_.t < WhaleFlight::kSeen) return;
    // Ya ha pasado por delante. El invitado se lo lleva a su partida (carryHome); si no tiene o ya la había visto, nada
    if (visiting_) whaleTaken_ = whaleNumbers_;
    else whaleSecret_ = whaleNumbers_;
}

// Las adivinanzas de quien no vio la cifra
std::string whaleRiddle(int digit) {
    static const char* const k[10] = {
        "It has no beginning and no end. Like my to-do list.",
        "One straight fold, and nothing else. As lonely as a lighthouse.",
        "As many as the eyes you're looking at me with.",
        "As many as the figures you find to earn one of my kits.",
        "As many as the corners of the paper, before the first fold.",
        "As many as the fingers on one hand. A normal hand. This is the wasteland, so I have to say it.",
        "As many as the legs of a radroach. Count them quickly.",
        "As many as the days in a week. I work on all of them.",
        "As many as the legs of a spider. Or two brahmin, if nobody is standing in between.",
        "The last one, before you need two numbers to go on."};
    return k[std::clamp(digit, 0, 9)];
}

}  // namespace f3
