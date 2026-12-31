#include "world/magic_shader.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"

namespace f3 {

float MagicLayer::at(float age, float stopped) const {
    const auto level = [&](float t) {
        if (t < in) return t / in;
        t -= in + full;
        if (t <= 0) return 1.0f;
        return t < out ? 1 + (rest - 1) * t / out : rest;
    };
    float a = level(age);
    if (stopped >= 0) a = out > 0 ? level(age - stopped) * std::max(0.0f, 1 - stopped / out) : 0;
    if (pulse > 0) a *= 1 - std::min(pulse, 1.0f) * (0.5f - 0.5f * std::cos(age * rate * 6.2831853f));
    return std::clamp(a, 0.0f, 1.0f) * most;
}

bool loadMagicShader(const EsmFile& esm, uint32_t id, MagicShader& out) {
    const Record* r = esm.byFormId(id);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!r || r->type != fourcc("EFSH") || !esm.subRecords(*r, subs, scratch)) return false;
    out = {};
    bool any = false;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("ICON") || s.type == fourcc("NAM7")) {
            const char* c = reinterpret_cast<const char*>(s.data);
            const std::string path(c, strnlen(c, s.size));
            if (!path.empty()) (s.type == fourcc("ICON") ? out.fillMap : out.holeMap) = BsaArchive::normalize("textures\\" + path);
        } else if (s.type == fourcc("DATA") && s.size >= 96) {
            any = true;
            const auto f = [&](uint32_t at, float other = 0.0f) {
                float v = other;
                if (at + 4 <= s.size) std::memcpy(&v, s.data + at, 4);
                return std::isfinite(v) ? v : other;
            };
            const auto layer = [&](MagicLayer& l, uint32_t color, uint32_t times, uint32_t most) {
                for (int k = 0; k < 3; ++k) l.color[k] = float(s.data[color + uint32_t(k)]) / 255.0f;
                l.in = f(times), l.full = f(times + 4), l.out = f(times + 8), l.rest = f(times + 12), l.pulse = f(times + 16), l.rate = f(times + 20);
                l.most = f(most, 1);
            };
            layer(out.fill, 16, 20, 84);
            layer(out.edge, 56, 60, 88);
            out.membrane = !(s.data[0] & 1);
            out.speed[0] = f(44), out.speed[1] = f(48), out.falloff = f(52);
            uint32_t dst;
            std::memcpy(&dst, s.data + 92, 4);
            out.additive = dst == 2;  // D3DBLEND_ONE
            if (s.size >= 264) out.holeIn = f(248), out.holeOut = f(252), out.holeFrom = f(256) / 255, out.holeTo = f(260) / 255;
        }
    }
    return any;
}

void MagicShaders::play(const EsmFile& esm, uint32_t ref, uint32_t shader, float seconds) {
    auto it = shaders_.find(shader);
    if (it == shaders_.end()) {
        MagicShader s;
        if (!loadMagicShader(esm, shader, s)) return;
        it = shaders_.emplace(shader, std::move(s)).first;
    }
    if (!it->second.membrane && it->second.holeMap.empty()) return;  // solo partículas
    Playing p;
    p.shader = shader;
    if (seconds > 0) p.ends = seconds;
    on_[ref] = p;
}

void MagicShaders::stop(uint32_t ref, uint32_t shader) {
    const auto it = on_.find(ref);
    if (it != on_.end() && it->second.shader == shader && it->second.stopped < 0) it->second.stopped = 0;
}

void MagicShaders::update(float dt) {
    for (auto it = on_.begin(); it != on_.end();) {
        Playing& p = it->second;
        p.age += dt;
        if (p.stopped >= 0) p.stopped += dt;
        else if (p.ends > 0 && p.age >= p.ends) p.stopped = 0;
        if (p.stopped >= 0 && p.stopped >= shaders_.at(p.shader).lingers()) it = on_.erase(it);
        else ++it;
    }
}

bool MagicShaders::look(uint32_t ref, MagicLook& out) const {
    const auto it = on_.find(ref);
    if (it == on_.end()) return false;
    const Playing& p = it->second;
    const MagicShader& s = shaders_.at(p.shader);
    out = {};
    out.shader = &s;
    if (s.membrane) out.fill = s.fill.at(p.age, p.stopped), out.edge = s.edge.at(p.age, p.stopped);
    for (int k = 0; k < 2; ++k) out.shift[k] = std::remainder(s.speed[k] * p.age, 1.0f);
    if (!s.holeMap.empty()) {  // al quitarlo sigue abriéndose mientras se va
        const float t = s.holeOut > s.holeIn ? std::clamp((p.age - s.holeIn) / (s.holeOut - s.holeIn), 0.0f, 1.0f) : 1.0f;
        out.hole = s.holeFrom + (s.holeTo - s.holeFrom) * t;
    }
    return true;
}

}  // namespace f3
