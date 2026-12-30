#include "world/new_year_decor.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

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

const char* const kFiles[2] = {"textures\\f3quest\\new_year_sign.dds", "textures\\f3quest\\new_year_wreath.dds"};
std::vector<uint8_t> images[2];  // se cargan una vez, al arrancar, y luego solo se leen

void corner(NifShape& s, float x, float y, float z, float nx, float ny, float nz, float u, float v) {
    s.positions.insert(s.positions.end(), {x, y, z}), s.normals.insert(s.normals.end(), {nx, ny, nz}), s.uvs.insert(s.uvs.end(), {u, v});
}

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

bool loadFestive(const std::vector<uint8_t>& b) {
    if (b.size() < 4 || std::memcmp(b.data(), "F3NY", 4)) return false;
    std::vector<uint8_t> read[2];
    size_t at = 4;
    for (std::vector<uint8_t>& im : read) {
        uint32_t n = 0;
        if (b.size() - at < 4) return false;
        std::memcpy(&n, b.data() + at, 4), at += 4;
        if (!n || n > b.size() - at) return false;
        im.assign(b.begin() + long(at), b.begin() + long(at + n)), at += n;
    }
    for (int i = 0; i < 2; ++i) images[i] = std::move(read[i]);
    return true;
}

bool festiveFile(const std::string& path, std::vector<uint8_t>* out) {
    if (path.find("f3quest") == std::string::npos) return false;
    for (int i = 0; i < 2; ++i)
        if (!images[i].empty() && path == kFiles[i]) {
            if (out) *out = images[i];
            return true;
        }
    return false;
}

bool festiveModel(uint32_t base, NifModel& out) {
    const int which = int(base - kFestiveSign);
    if ((base != kFestiveSign && base != kFestiveWreath) || images[which].empty()) return false;
    NifShape s;
    s.name = which ? "NewYearWreath" : "NewYearSign";
    s.diffuse = kFiles[which];
    // Quien lo mira de frente ve +Y a su izquierda
    if (!which) {  // una chapa: el dibujo por delante; los cantos y la espalda, de una chapa vieja del juego
        constexpr float x = 0.008f, h = 0.5f;
        for (int i = 0; i < 4; ++i) corner(s, -x, i & 1 ? -h : h, i & 2 ? -h : h, -1, 0, 0, float(i & 1), float(i >> 1));
        NifShape back;
        back.name = "NewYearSignBack";
        back.diffuse = "textures\\architecture\\megaton\\megatonsignscrap03.dds";
        for (int i = 0; i < 4; ++i) corner(back, x, i & 1 ? h : -h, i & 2 ? -h : h, 1, 0, 0, i & 1 ? 0.98f : 0.44f, i & 2 ? 0.7f : 0.32f);  // el trozo sin letras
        for (int side = 0; side < 4; ++side) {
            const float a = float(side) * 1.5707963f, ny = std::round(std::cos(a)), nz = std::round(std::sin(a));
            for (int i = 0; i < 4; ++i) {
                const float w = i & 1 ? h : -h;
                corner(back, i & 2 ? x : -x, ny * h - nz * w, nz * h + ny * w, 0, ny, nz, i & 1 ? 0.98f : 0.44f, i & 2 ? 0.5f : 0.48f);
            }
        }
        s.doubleSided = back.doubleSided = true;
        for (int q = 0; q < 6; ++q)
            for (int k : {0, 2, 1, 1, 2, 3}) (q ? back : s).indices.push_back(uint16_t((q ? q - 1 : 0) * 4 + k));
        out.shapes.push_back(std::move(back));
    } else {  // la corona: abombada, para que tenga cuerpo
        constexpr int n = 14;
        const auto out3 = [](float y, float z) { const float d = (std::hypot(y, z) - 0.33f) / 0.2f; return 0.09f * std::max(0.0f, 1 - d * d); };
        for (int r = 0; r <= n; ++r)
            for (int c = 0; c <= n; ++c) {
                const float u = float(c) / n, v = float(r) / n, y = 0.5f - u, z = 0.5f - v, e = 0.02f;
                const float dy = (out3(y + e, z) - out3(y - e, z)) / (2 * e), dz = (out3(y, z + e) - out3(y, z - e)) / (2 * e), l = std::sqrt(1 + dy * dy + dz * dz);
                corner(s, -out3(y, z), y, z, -1 / l, -dy / l, -dz / l, u, v);
            }
        for (int r = 0; r < n; ++r)
            for (int c = 0; c < n; ++c)
                for (int k : {0, n + 1, 1, 1, n + 1, n + 2}) s.indices.push_back(uint16_t(r * (n + 1) + c + k));
        s.alphaTest = true, s.doubleSided = true;
    }
    for (float& e : s.emissive) e = which ? 0.05f : 0.07f;  // el bar es muy oscuro: que se lea desde la puerta
    out.shapes.push_back(std::move(s));
    return true;
}

const RefPlace* festiveRef(uint32_t place, uint32_t ref) {
    for (const RefPlace& p : festivePlaces(place))
        if (p.ref == ref) return &p;
    return nullptr;
}

}  // namespace f3
