#include "world/map_border.h"

#include <cmath>
#include <cstring>

#include "data/charset.h"
#include "data/esm.h"

namespace f3 {

bool MapBorder::load(const EsmFile& esm, uint32_t world) {
    points_.clear();
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("REGN") || !(r.flags & 0x40) || !esm.subRecords(r, subs, scratch)) continue;
        uint32_t where = 0;
        std::vector<float> p;
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("WNAM") && s.size >= 4) std::memcpy(&where, s.data, 4);
            if (s.type == fourcc("RPLD") && p.empty() && s.size >= 24) p.resize(s.size / 8 * 2), std::memcpy(p.data(), s.data, p.size() * 4);
        }
        if (where == world && !p.empty()) points_ = std::move(p);
    }
    return any();
}

void MapBorder::box(float x0, float y0, float x1, float y1) { points_ = {x0, y0, x1, y0, x1, y1, x0, y1}; }

bool MapBorder::inside(float x, float y) const {
    bool in = !any();
    for (size_t n = points_.size(), i = 0, j = n - 2; i + 1 < n; j = i, i += 2) {
        const float ax = points_[j], ay = points_[j + 1], bx = points_[i], by = points_[i + 1];
        if ((ay > y) != (by > y) && x < (bx - ax) * (y - ay) / (by - ay) + ax) in = !in;
    }
    return in;
}

float MapBorder::gap(float x, float y, float inward[2]) const {
    if (inward) inward[0] = inward[1] = 0;
    if (!any()) return 1e9f;
    float best = 1e30f, at[2] = {0, 0}, edge[2] = {0, 1};
    for (size_t n = points_.size(), i = 0, j = n - 2; i + 1 < n; j = i, i += 2) {
        const float a[2] = {points_[j], points_[j + 1]}, d[2] = {points_[i] - a[0], points_[i + 1] - a[1]};
        const float l = d[0] * d[0] + d[1] * d[1];
        if (l <= 0) continue;
        const float t = std::fmin(1.0f, std::fmax(0.0f, ((x - a[0]) * d[0] + (y - a[1]) * d[1]) / l));
        const float q[2] = {a[0] + t * d[0], a[1] + t * d[1]}, far = std::hypot(x - q[0], y - q[1]);
        if (far < best) best = far, at[0] = q[0], at[1] = q[1], edge[0] = d[0] / std::sqrt(l), edge[1] = d[1] / std::sqrt(l);
    }
    const bool in = inside(x, y);
    if (inward) {
        const float sign = in ? 1.0f : -1.0f;
        if (best > 1) {
            inward[0] = sign * (x - at[0]) / best, inward[1] = sign * (y - at[1]) / best;
        } else {  // encima de la raya: el lado de dentro
            inward[0] = -edge[1], inward[1] = edge[0];
            if (!inside(at[0] + inward[0] * 4, at[1] + inward[1] * 4)) inward[0] = -inward[0], inward[1] = -inward[1];
        }
    }
    return in ? best : -best;
}

bool MapBorder::hold(const float from[2], float to[2]) const {
    if (inside(to[0], to[1])) return false;
    // Un palmo fuera no es estar fuera: la cabeza también se mueve por la sala, sin pasar por aquí
    if (gap(from[0], from[1]) < -150) {
        if (gap(to[0], to[1]) < gap(from[0], from[1])) to[0] = from[0], to[1] = from[1];
        return true;
    }
    // Lo que iba hacia fuera se pierde; lo demás sigue a lo largo del borde
    const float step = std::hypot(to[0] - from[0], to[1] - from[1]);
    for (int i = 0; i < 2 && !inside(to[0], to[1]); ++i) {
        float in[2];
        const float g = gap(to[0], to[1], in);
        to[0] += in[0] * (2 - g), to[1] += in[1] * (2 - g);
    }
    // En un rincón, mejor quieto que de un salto al otro lado
    if (inside(from[0], from[1]) && (!inside(to[0], to[1]) || std::hypot(to[0] - from[0], to[1] - from[1]) > step + 3)) to[0] = from[0], to[1] = from[1];
    return true;
}

std::string borderMessage(const EsmFile& esm) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (const Record* r = esm.byEditorId("sPlayerLeavingBorderRegion"); r && esm.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("DATA") && s.size > 1) return gameTextToUtf8(std::string(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size)));
    return "You cannot proceed in that direction. Please turn back.";
}

}  // namespace f3
