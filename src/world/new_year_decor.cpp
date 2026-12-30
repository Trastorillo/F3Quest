#include "world/new_year_decor.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace f3 {
namespace {

constexpr uint32_t kMegaton = 0x00000A74, kSaloon = 0x00003A35;
constexpr float kTiny = 0.235f;  // más pequeñas que esto, solo las ristras de la estrella
struct Spot {
    uint32_t place, base;
    float pos[3], rot[3], scale;
};
const Spot kSpots[] = {
#include "world/new_year_spots.inc"
};

std::vector<RefPlace> build(uint32_t place) {
    std::vector<Spot> spots(std::begin(kSpots), std::end(kSpots));
#ifndef __ANDROID__
    // F3_ADORNOS=<fichero>: otros sitios, para colocarlos sin volver a compilar
    if (const char* path = std::getenv("F3_ADORNOS"))
        if (FILE* f = std::fopen(path, "r")) {
            spots.clear();
            Spot s;
            while (std::fscanf(f, "%x %x %f %f %f %f %f %f %f", &s.place, &s.base, &s.pos[0], &s.pos[1], &s.pos[2], &s.rot[0], &s.rot[1], &s.rot[2], &s.scale) == 9) spots.push_back(s);
            std::fclose(f);
        }
#endif
    std::vector<RefPlace> v;
    for (size_t i = 0; i < spots.size(); ++i) {
        if (spots[i].place != place) continue;
        RefPlace p;
        p.ref = kFestiveRef + uint32_t(i) + 1, p.base = spots[i].base, p.scale = spots[i].scale, p.ghost = true;
        for (int k = 0; k < 3; ++k) p.pos[k] = spots[i].pos[k], p.rot[k] = spots[i].rot[k];
        v.push_back(p);
    }
    return v;
}

}  // namespace

const std::vector<RefPlace>& festivePlaces(uint32_t place) {
    static const std::vector<RefPlace> none, megaton = build(kMegaton), saloon = build(kSaloon);
    return place == kMegaton ? megaton : place == kSaloon ? saloon : none;
}

void festiveHalos(CellScene& scene) {
    size_t kept = 0;
    int turn = 0;
    for (const Halo& h : scene.halos) {
        const Placement& p = scene.placements[size_t(h.placement)];
        const float scale = std::sqrt(p.m[0] * p.m[0] + p.m[1] * p.m[1] + p.m[2] * p.m[2]);
        Halo now = h;
        if (p.ghost && scale < kTiny) {
            if (turn++ % 5) continue;
            now.radius = std::max(h.radius, 14 / scale), now.strength = 1;
        }
        scene.halos[kept++] = now;
    }
    scene.halos.resize(kept);
}

const RefPlace* festiveRef(uint32_t place, uint32_t ref) {
    for (const RefPlace& p : festivePlaces(place))
        if (p.ref == ref) return &p;
    return nullptr;
}

}  // namespace f3
