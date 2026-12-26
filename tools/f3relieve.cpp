// f3info relieve <Data>
// El modo Quality: los mapas de relieve del juego y las tangentes de sus modelos encajan (hacia dónde crecen la u y la v, y de qué
// lado va el verde del mapa), nada se sale de sitio y las luces que parpadean se quedan en su margen.
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

#include "data/esm.h"
#include "data/game_files.h"
#include "world/cell.h"
#include "world/exterior.h"
#include "world/light_flicker.h"
#include "world/relief.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

int relieveCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    int bad = 0;
    auto check = [&](bool ok, const char* what) { std::printf("%s %s\n", ok ? "bien" : "MAL ", what); bad += !ok; };

    // Las luces
    PointLight L{};
    for (int k = 0; k < 3; ++k) L.pos[k] = 100.0f * float(k + 1);
    check(lightLevel(L, 12.3) == 1, "una luz normal no cambia");
    for (uint32_t flag : {kLightFlickers, kLightFlickersSlow, kLightPulses, kLightPulsesSlow}) {
        L.flags = flag;
        float lo = 9, hi = 0, step = 0;
        for (int i = 0; i < 72 * 120; ++i) {
            const float v = lightLevel(L, i / 72.0);
            lo = std::min(lo, v), hi = std::max(hi, v), step = std::max(step, std::fabs(v - lightLevel(L, (i + 1) / 72.0)));
        }
        std::printf("   indicador %03x: de %.2f a %.2f, como mucho %.3f por fotograma\n", flag, double(lo), double(hi), double(step));
        const bool pulse = flag >= kLightPulses;
        check(hi <= 1.0001f && hi > 0.95f && (pulse ? std::fabs(lo - 0.25f) < 0.01f : lo >= 0.55f && lo < 0.65f) && step < 0.05f, "se queda en su margen, sin saltos");
    }

    std::string err;
    const std::string dir = argv[2];
    EsmFile esm;
    GameData gd;
    if (!loadGame(esm, dir, &err) || !openGameData(esm, dir, gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }

    // Los modelos. Sin el modo, ni rastro
    const std::vector<std::string> nifs = gd.list("meshes\\", ".nif");
    std::vector<uint8_t> bytes;
    size_t shapes = 0, withMap = 0, shiny = 0, off = 0, verts = 0, flat = 0, missing = 0, read = 0;
    double alongU = 0, alongV = 0, total = 0;
    std::set<std::string> maps;
    std::map<int, size_t> gloss;
    for (size_t f = 0; f < nifs.size(); f += 3) {
        if (nifs[f].find("\\lod\\") != std::string::npos || !gd.read(nifs[f], bytes)) continue;
        NifModel m;
        nifRelief = false;
        if (loadNif(bytes.data(), bytes.size(), m)) for (const NifShape& s : m.shapes) off += !s.relief.empty() + !s.tangents.empty() + (s.gloss != 0);
        nifRelief = true;
        if (!loadNif(bytes.data(), bytes.size(), m)) continue;
        ++read;
        for (const NifShape& s : m.shapes) {
            ++shapes;
            if (s.relief.empty()) continue;
            ++withMap, shiny += s.gloss > 0;
            if (s.gloss > 0) ++gloss[int(s.gloss)];
            if (maps.insert(s.relief).second) missing += !gd.exists(s.relief);
            const size_t nv = s.positions.size() / 3;
            if (s.tangents.size() != nv * 4) { ++bad; continue; }
            verts += nv;
            for (size_t v = 0; v < nv; ++v) flat += !s.tangents[v * 4] && !s.tangents[v * 4 + 1] && !s.tangents[v * 4 + 2];
            // Hacia dónde crecen de verdad la u y la v, con los triángulos
            for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
                const size_t a = s.indices[t], b = s.indices[t + 1], c = s.indices[t + 2];
                float e1[3], e2[3];
                for (size_t k = 0; k < 3; ++k) e1[k] = s.positions[b * 3 + k] - s.positions[a * 3 + k], e2[k] = s.positions[c * 3 + k] - s.positions[a * 3 + k];
                const float u1 = s.uvs[b * 2] - s.uvs[a * 2], v1 = s.uvs[b * 2 + 1] - s.uvs[a * 2 + 1];
                const float u2 = s.uvs[c * 2] - s.uvs[a * 2], v2 = s.uvs[c * 2 + 1] - s.uvs[a * 2 + 1];
                const float det = u1 * v2 - u2 * v1;
                if (std::fabs(det) < 1e-7f) continue;
                float du[3], dv[3], lu = 0, lv = 0;
                for (int k = 0; k < 3; ++k) du[k] = (e1[k] * v2 - e2[k] * v1) / det, dv[k] = (e2[k] * u1 - e1[k] * u2) / det, lu += du[k] * du[k], lv += dv[k] * dv[k];
                lu = std::sqrt(lu), lv = std::sqrt(lv);
                if (!(lu > 0) || !(lv > 0) || !std::isfinite(lu + lv)) continue;
                const int8_t* T = &s.tangents[a * 4];
                const float* n = &s.normals[a * 3];
                const float tv[3] = {T[0] / 127.0f, T[1] / 127.0f, T[2] / 127.0f}, side = T[3] < 0 ? -1.0f : 1.0f;
                const float B[3] = {(n[1] * tv[2] - n[2] * tv[1]) * side, (n[2] * tv[0] - n[0] * tv[2]) * side, (n[0] * tv[1] - n[1] * tv[0]) * side};
                alongU += double(tv[0] * du[0] + tv[1] * du[1] + tv[2] * du[2]) / double(lu);
                alongV += double(B[0] * dv[0] + B[1] * dv[1] + B[2] * dv[2]) / double(lv);
                ++total;
            }
        }
    }
    std::printf("   %zu modelos, %zu formas, %zu con relieve (%zu brillan), %zu mapas, %zu no están; %zu de %zu vértices sin tangente\n", read, shapes, withMap, shiny,
                maps.size(), missing, flat, verts);
    std::printf("   tangente con la u: %.3f; la otra, con la v: %.3f (1: iguales)\n", alongU / total, alongV / total);
    std::printf("   exponente del brillo:");
    for (auto& [g, n] : gloss) if (n > withMap / 50) std::printf(" %d (%zu)", g, n);
    std::printf("\n");
    check(off == 0, "sin el modo Quality no se lee nada de esto");
    check(withMap > shapes / 3, "la mayoría de las superficies traen relieve");
    check(alongU / total > 0.85, "las tangentes van con la u de la textura");
    check(alongV / total > 0.85, "y la otra dirección, con la v");

    // De qué lado va el verde: el relieve de una superficie de verdad no gira sobre sí mismo (d/dv de la x = d/du de la y)
    size_t same = 0, against = 0;  // mapas en los que gira menos con el verde hacia la v, y al revés
    size_t n = 0;
    double avg[3] = {0, 0, 0}, texels = 0, alpha = 0;
    for (const std::string& path : maps) {
        Image im;
        if (n >= 300 || !gd.read(path, bytes) || !decodeSceneTexture(path, bytes, im, 256) || im.rgba.empty() || im.width < 32 || im.height < 32) continue;
        bad += !im.linear;
        ++n;
        const size_t w = size_t(im.width), h = size_t(im.height);
        auto slope = [&](size_t x, size_t y, int c) {
            const uint8_t* p = &im.rgba[((y % h) * w + x % w) * 4];
            return -(p[c] / 127.5f - 1) / std::max(p[2] / 127.5f - 1, 0.2f);
        };
        double withV = 0, awayV = 0;
        for (size_t y = 0; y < h; y += 2)
            for (size_t x = 0; x < w; x += 2) {
                const float xv = slope(x, y + 2, 0) - slope(x, y, 0) + slope(x + 2, y + 2, 0) - slope(x + 2, y, 0);
                const float yu = slope(x + 2, y, 1) - slope(x, y, 1) + slope(x + 2, y + 2, 1) - slope(x, y + 2, 1);
                withV += double((xv - yu) * (xv - yu)), awayV += double((xv + yu) * (xv + yu));
                const uint8_t* p = &im.rgba[(y * w + x) * 4];
                for (int k = 0; k < 3; ++k) avg[k] += p[k];
                alpha += p[3], ++texels;
            }
        ++(withV < awayV ? same : against);
    }
    std::printf("   %zu mapas mirados: el verde va hacia la v en %zu y al revés en %zu; media (%.0f, %.0f, %.0f), brillo medio %.2f\n", n, same, against, avg[0] / texels,
                avg[1] / texels, avg[2] / texels, alpha / texels / 255);
    check(same > against * 2, "el verde del mapa va hacia la v de la textura");

    // La cuenta: con un mapa plano y sin brillo es la de siempre
    CellScene sc;
    sc.lights.push_back({{0, 0, 100}, {1, 1, 1}, {0.8f, 0.7f, 0.6f}, 300, 0, 0});
    Placement p{};
    p.lights[0] = 0, p.lightCount = 1;
    const float world[3] = {20, 10, 0}, up[3] = {0, 0, 1}, t[3] = {1, 0, 0}, plain[4] = {0.5f, 0.5f, 1, 1}, none[3] = {0, 0, 0}, eye[3] = {0, 0, 1};
    float was[3], now[3], shine[3];
    pixelLight(sc, p, world, up, none, was);
    reliefLight(sc, p, world, ReliefPoint(up, t, 1, plain, 1), eye, 20, none, now, shine);
    check(std::fabs(was[0] - now[0]) < 1e-4f && std::fabs(was[2] - now[2]) < 1e-4f, "un mapa plano da la luz de siempre");
    check(shine[0] > 0.05f && shine[0] <= 1, "y brilla hacia la luz");
    const float slanted[4] = {1, 0.5f, 0.6f, 0};
    reliefLight(sc, p, world, ReliefPoint(up, t, 1, slanted, 0), eye, 20, none, now, shine);
    check(std::fabs(was[0] - now[0]) < 1e-4f && shine[0] == 0, "a lo lejos se apaga del todo");
    std::printf("relieve: %d fallos\n", bad);
    return bad ? 1 : 0;
}
