// f3info casquillos <Data> [--ver PNG] [--celda C]: el casquillo de cada arma de fuego, disparándola de verdad en una celda. Lo que
//   dicen los datos (la ficha del arma nombra uno, y su modelo tiene por dónde sacarlo) y lo que sale; y cómo queda en el suelo:
//   tumbado y sin hundirse. --ver: los posados, en fila
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "data/nif.h"
#include "preview.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/combat.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {
constexpr float kBig = 10;  // la cámara del PC no se acerca tanto: todo, diez veces más grande

struct Lying { std::string model; float m[16]; float ground; };

bool draw(const GameData& gd, const std::vector<Lying>& all, const std::string& png) {
    CellScene sc;
    std::vector<Image> imgs;
    std::vector<uint8_t> buf;
    const auto add = [&](NifModel&& m, const std::string& key, const float at[16]) {
        sc.shapeTexture.emplace_back();
        for (const NifShape& s : m.shapes) {
            sc.shapeTexture.back().push_back(s.diffuse.empty() ? -1 : int(imgs.size()));
            if (s.diffuse.empty()) continue;
            sc.textures.push_back(s.diffuse), imgs.emplace_back();
            if (gd.read(s.diffuse, buf)) decodeSceneTexture(s.diffuse, buf, imgs.back(), 256);
        }
        m.fx.reset();
        Placement p{};
        p.model = int(sc.models.size());
        std::memcpy(p.m, at, sizeof p.m);
        std::memcpy(p.center, &at[12], sizeof p.center);
        p.radius = 100;
        sc.models.push_back(std::move(m)), sc.modelKeys.push_back(key), sc.modelRig.push_back(-1), sc.fxTexture.emplace_back(), sc.placements.push_back(p);
    };
    const float wide = float(all.size()) * 12 * kBig;
    NifModel floor;
    floor.shapes.emplace_back();
    floor.shapes[0].positions = {-200, -300, 0, wide + 100, -300, 0, wide + 100, 300, 0, -200, 300, 0};
    floor.shapes[0].normals = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
    floor.shapes[0].indices = {0, 1, 2, 0, 2, 3};
    const float still[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    add(std::move(floor), "suelo", still);
    for (size_t i = 0; i < all.size(); ++i) {
        NifModel m;
        if (!gd.read("meshes\\" + all[i].model, buf) || !loadNif(buf.data(), buf.size(), m)) return false;
        float at[16];
        for (int k = 0; k < 12; ++k) at[k] = all[i].m[k] * kBig;
        at[12] = float(i) * 12 * kBig, at[13] = 0, at[14] = (all[i].m[14] - all[i].ground) * kBig, at[15] = 1;
        for (int k : {3, 7, 11}) at[k] = 0;
        add(std::move(m), all[i].model, at);
    }
    for (float& v : sc.ambientG) v = 0.75f;
    PreviewCamera cam;
    cam.heading = 0, cam.pitch = -0.45f, cam.fovDeg = 60;
    cam.pos[0] = wide / 2 - 6 * kBig, cam.pos[1] = -wide * 0.8f, cam.pos[2] = wide * 0.4f;
    return renderPreview(sc, imgs, cam, 1200, 500, png);
}
}  // namespace

int casquillosCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    std::string png, cell = "SpringvaleSchool01", err;
    for (int i = 3; i + 1 < argc; ++i)
        if (std::string(argv[i]) == "--ver") png = argv[++i];
        else if (std::string(argv[i]) == "--celda") cell = argv[++i];
    EsmFile esm;
    GameData gd;
    CellScene sc;
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err) || !buildCell(esm, gd, cell, sc, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    CollisionWorld cw;
    cw.build(sc);
    float ground = sc.spawn[2];
    cw.groundHeight(sc.spawn[0], sc.spawn[1], sc.spawn[2] + 60, sc.spawn[2] - 200, ground);

    int bad = 0, guns = 0, given = 0;
    std::vector<Lying> lying;
    std::map<std::string, int> kinds;
    for (const Record& r : esm.records()) {
        WeaponStats ws;
        if (r.type != fourcc("WEAP") || esm.byFormId(r.formId) != &r || !readWeapon(esm, r.formId, ws) || ws.anim < kAnimPistolBallistic || ws.anim > kAnimLauncher || ws.model.empty()) continue;
        ++guns;
        // Los datos
        std::string says;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch, raw;
        esm.subRecords(r, subs, scratch);
        for (const SubRecord& s : subs)
            if (s.type == fourcc("MOD2")) says.assign(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
        NifModel gun;
        const bool node = gd.read(BsaArchive::normalize("meshes\\" + ws.model), raw) && loadNif(raw.data(), raw.size(), gun) && gun.findNode("ShellCasingNode") >= 0;
        const std::string want = node && !says.empty() ? BsaArchive::normalize(says) : "";
        // Lo que sale
        CombatWorld w(esm, gd);
        w.setScene(&sc, &cw);
        PlayerCombatInput in;
        std::memcpy(in.feet, sc.spawn, sizeof(in.feet)), std::memcpy(in.eye, sc.spawn, sizeof(in.eye));
        in.eye[2] += 112;
        w.playerInput(in);
        w.equipPlayerWeapon(r.formId);
        const float from[3] = {sc.spawn[0], sc.spawn[1], ground + 90}, dir[3] = {0, 1, 0};
        w.playerFired(r.formId, from, dir);
        const auto casing = [&](HeldWeapon& out) {
            std::vector<HeldWeapon> held;
            w.heldWeapons(held);
            for (HeldWeapon& h : held)
                if (BsaArchive::normalize(h.model).find("casing") != std::string::npos) return out = h, true;
            return false;
        };
        HeldWeapon h;
        const std::string got = casing(h) ? BsaArchive::normalize(h.model) : "";
        const bool ok = got == want;
        bad += !ok, given += !got.empty();
        std::printf("%s %08X %-38s ficha: %-52s %-9s sale: %s\n", ok ? "bien" : "MAL ", r.formId, ws.edid.c_str(), says.empty() ? "-" : says.c_str(), node ? "con nodo" : "sin nodo", got.empty() ? "-" : got.c_str());
        if (got.empty() || kinds[got]++) continue;
        for (int i = 0; i < 72 * 4; ++i) w.tick(1.0f / 72);
        if (!casing(h)) { ++bad, std::printf("MAL   no se queda en el suelo\n"); continue; }
        NifModel m;
        if (!gd.read("meshes\\" + got, raw) || !loadNif(raw.data(), raw.size(), m)) { ++bad, std::printf("MAL   no está su modelo\n"); continue; }
        float lo = 1e30f, hi = -1e30f, local[2][3] = {{1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f}}, z = h.m[14];
        for (const NifShape& s : m.shapes)
            for (size_t v = 0; v + 2 < s.positions.size(); v += 3) {
                const float at = h.m[2] * s.positions[v] + h.m[6] * s.positions[v + 1] + h.m[10] * s.positions[v + 2] + h.m[14];
                lo = std::min(lo, at), hi = std::max(hi, at);
                for (size_t k = 0; k < 3; ++k) local[0][k] = std::min(local[0][k], s.positions[v + k]), local[1][k] = std::max(local[1][k], s.positions[v + k]);
            }
        cw.groundHeight(h.m[12], h.m[13], h.m[14] + 10, h.m[14] - 10, z);
        float size[3];
        for (size_t k = 0; k < 3; ++k) size[k] = local[1][k] - local[0][k];
        std::sort(size, size + 3);
        const bool flat = hi - lo < size[1] * 1.3f, rests = std::fabs(lo - z) < 0.15f;
        bad += !flat || !rests;
        std::printf("%s   posado: mide %.1f x %.1f x %.1f; alto %.1f (%s), su punto más bajo a %+.2f del suelo\n", flat && rests ? "bien" : "MAL ", size[0], size[1], size[2], hi - lo, flat ? "tumbado" : "de pie", lo - z);
        Lying l;
        l.model = got, l.ground = z;
        std::memcpy(l.m, h.m, sizeof l.m);
        lying.push_back(l);
    }
    std::printf("%d armas de fuego con modelo, %d sacan casquillo (%zu distintos), %d mal\n", guns, given, lying.size(), bad);
    if (!png.empty() && !lying.empty() && !draw(gd, lying, png)) return std::fprintf(stderr, "no se pudo pintar\n"), 1;
    return bad ? 1 : 0;
}
