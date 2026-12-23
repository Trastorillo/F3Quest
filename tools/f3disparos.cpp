// Órdenes de f3info para los efectos que aparecen al momento (disparos, impactos, explosiones y sangre):
//   f3info disparos <Data> inventario     qué modelos, luces, sonidos y marcas piden PROJ, EXPL, IPDS/IPCT, BPTD y EFSH, cuántos
//                                         registros los usan y qué trae dentro cada modelo
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "data/nif.h"
#include "data/nif_fx.h"
#include "world/cell.h"
#include "world/combat_body.h"
#include "world/weapon.h"

using namespace f3;

namespace {

bool openAll(const std::string& dir, EsmFile& esm, GameData& gd) {
    std::string err;
    if (!esm.load(dir + "/Fallout3.esm", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return false; }
    for (const char* dlc : {"Anchorage.esm", "ThePitt.esm", "BrokenSteel.esm", "PointLookout.esm", "Zeta.esm"})
        if (!esm.addPlugin(dir + "/" + dlc, &err)) std::fprintf(stderr, "aviso: %s\n", err.c_str());
    for (const std::string& pl : esm.plugins())
        for (const std::string& n : pluginArchives(pl)) {
            auto a = std::make_unique<BsaArchive>();
            if (!a->open(dir + "/" + n, &err)) { std::fprintf(stderr, "aviso: %s\n", err.c_str()); continue; }
            gd.addArchive(std::move(a));
        }
    return true;
}
uint32_t u32(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }
float f32(const uint8_t* p) { float v; std::memcpy(&v, p, 4); return v; }
std::string zstr(const SubRecord& s) {
    const char* c = reinterpret_cast<const char*>(s.data);
    return std::string(c, strnlen(c, s.size));
}
std::string meshKey(const std::string& m) {
    std::string k = BsaArchive::normalize(m);
    return k.rfind("meshes\\", 0) == 0 ? k : "meshes\\" + k;
}

int inventory(const std::string& dir) {
    EsmFile esm;
    GameData gd;
    if (!openAll(dir, esm, gd)) return 1;
    auto name = [&](uint32_t id) { const Record* r = id ? esm.byFormId(id) : nullptr; return r ? esm.editorId(*r) : std::string("-"); };
    std::map<std::string, std::map<std::string, int>> models;  // modelo -> para qué y cuántas veces
    std::vector<SubRecord> ss;
    std::vector<uint8_t> sc;
    std::printf("== PROJ (tipo 1 misil 2 granada 4 rayo 8 llama)\n");
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("PROJ") || !esm.subRecords(r, ss, sc)) continue;
        std::string model, flash;
        const uint8_t* d = nullptr;
        for (const SubRecord& s : ss) {
            if (s.type == fourcc("MODL")) model = zstr(s);
            else if (s.type == fourcc("NAM1")) flash = zstr(s);
            else if (s.type == fourcc("DATA") && s.size >= 52) d = s.data;
        }
        if (!d) continue;
        const uint32_t fl = u32(d) & 0xffff, type = u32(d) >> 16;
        std::printf("  %-34s ind %04x tipo %u vel %.0f alc %.0f luz %s destello-luz %s traz %.2f dur %.3f fund %.2f expl %s | %s | %s\n", esm.editorId(r).c_str(), fl, type,
                    double(f32(d + 8)), double(f32(d + 12)), name(u32(d + 16)).c_str(), name(u32(d + 20)).c_str(), double(f32(d + 24)), double(f32(d + 44)), double(f32(d + 48)), name(u32(d + 36)).c_str(), model.c_str(), flash.c_str());
        if (!model.empty()) ++models[meshKey(model)][type == 4 ? "rayo" : type == 8 ? "llama" : "proyectil"];
        if (!flash.empty()) ++models[meshKey(flash)]["fogonazo"];
    }
    std::printf("== EXPL\n");
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("EXPL")) continue;
        ExplosionStats x;
        if (!readExplosion(esm, r.formId, x)) continue;
        uint32_t place = 0;
        esm.subRecords(r, ss, sc);
        for (const SubRecord& s : ss) if (s.type == fourcc("INAM") && s.size >= 4) place = u32(s.data);
        std::printf("  %-34s ind %02x radio %.0f luz %s impactos %s deja %s | %s\n", x.edid.c_str(), x.flags, double(x.radius), name(x.light).c_str(), name(x.impactData).c_str(), name(place).c_str(), x.model.c_str());
        if (!x.model.empty()) ++models[meshKey(x.model)]["explosión"];
    }
    static const char* mats[] = {"piedra", "tierra", "hierba", "cristal", "metal", "madera", "orgánico", "tela", "agua", "metal hueco", "bicho", "brillante"};
    std::printf("== IPDS\n");
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("IPDS")) continue;
        std::printf("  %s:", esm.editorId(r).c_str());
        esm.subRecords(r, ss, sc);
        for (const SubRecord& s : ss)
            if (s.type == fourcc("DATA"))
                for (uint32_t i = 0; i * 4 + 4 <= s.size && i < 12; ++i) std::printf(" %s=%s", mats[i], name(u32(s.data + i * 4)).c_str());
        std::printf("\n");
    }
    std::printf("== IPCT\n");
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("IPCT") || !esm.subRecords(r, ss, sc)) continue;
        std::string model;
        std::printf("  %-34s", esm.editorId(r).c_str());
        for (const SubRecord& s : ss) {
            if (s.type == fourcc("MODL")) model = zstr(s), std::printf(" | %s", model.c_str());
            else if (s.type == fourcc("DATA") && s.size >= 24)
                std::printf(" | dur %.2f orient %u áng %.0f radio %.0f nivel %u ind %u", double(f32(s.data)), u32(s.data + 4), double(f32(s.data + 8)), double(f32(s.data + 12)), u32(s.data + 16), u32(s.data + 20));
            else if (s.type == fourcc("DODT") && s.size >= 36)
                std::printf(" | marca %.0f-%.0f x %.0f-%.0f prof %.0f brillo %.0f par %.2f pasos %u ind %02x col %02x%02x%02x", double(f32(s.data)), double(f32(s.data + 4)), double(f32(s.data + 8)), double(f32(s.data + 12)),
                            double(f32(s.data + 16)), double(f32(s.data + 20)), double(f32(s.data + 24)), s.data[28], s.data[29], s.data[32], s.data[33], s.data[34]);
            else if (s.type == fourcc("DNAM") && s.size >= 4) {
                std::vector<SubRecord> ts;
                std::vector<uint8_t> t2;
                if (const Record* tx = esm.byFormId(u32(s.data)); tx && esm.subRecords(*tx, ts, t2))
                    for (const SubRecord& t : ts) if (t.type == fourcc("TX00")) std::printf(" | %s", zstr(t).c_str());
            } else if (s.type == fourcc("SNAM") && s.size >= 4) std::printf(" | son %s", name(u32(s.data)).c_str());
        }
        std::printf("\n");
        if (!model.empty()) ++models[meshKey(model)]["impacto"];
    }
    std::printf("== BPTD\n");
    std::map<std::string, int> bits;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("BPTD")) continue;
        if (auto b = readBodyParts(esm, r.formId))
            for (const BodyPartDef& p : b->parts)
                ++bits["cortar: " + name(p.severExplosion) + " / " + name(p.severImpact) + " / " + name(p.severDebris)], ++bits["reventar: " + name(p.explodeExplosion) + " / " + name(p.explodeImpact) + " / " + name(p.explodeDebris)];
    }
    for (auto& [k, n] : bits) std::printf("  x%d %s\n", n, k.c_str());
    // EFSH: velos y partículas sobre el cuerpo (fuego, hielo, desintegrar). Solo la cuenta: van con la malla del personaje
    std::printf("== EFSH\n");
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("EFSH") || !esm.subRecords(r, ss, sc)) continue;
        std::printf("  %-34s", esm.editorId(r).c_str());
        for (const SubRecord& s : ss)
            if (s.type == fourcc("ICON") || s.type == fourcc("ICO2")) std::printf(" | %s %s", s.type == fourcc("ICON") ? "velo" : "partículas", zstr(s).c_str());
        std::printf("\n");
    }
    std::printf("== Modelos\n");
    for (auto& [k, use] : models) {
        std::printf("  %s:", k.c_str());
        for (auto& [u, n] : use) std::printf(" %s x%d", u.c_str(), n);
        std::vector<uint8_t> b;
        NifModel m;
        NifFx fx;
        NifSequences sq;
        std::string err;
        if (!gd.read(k, b)) { std::printf(" | NO ESTÁ\n"); continue; }
        if (!loadNif(b.data(), b.size(), m, &err, true)) { std::printf(" | no se lee: %s\n", err.c_str()); continue; }
        loadNifFx(b.data(), b.size(), m, fx);
        loadNifSequences(b.data(), b.size(), sq);
        size_t tris = 0;
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (const NifShape& s : m.shapes) {
            tris += s.indices.size() / 3;
            for (size_t i = 0; i < s.positions.size(); ++i) lo[i % 3] = std::min(lo[i % 3], s.positions[i]), hi[i % 3] = std::max(hi[i % 3], s.positions[i]);
        }
        std::printf(" | formas %zu (%zu tri) sistemas %zu nodos %zu", m.shapes.size(), tris, fx.systems.size(), fx.nodes.size());
        if (tris) std::printf(" caja (%.0f %.0f %.0f)-(%.0f %.0f %.0f)", double(lo[0]), double(lo[1]), double(lo[2]), double(hi[0]), double(hi[1]), double(hi[2]));
        for (const NifSequence& s : sq.sequences) std::printf(" [%s %.2f s]", s.name.c_str(), double(s.anim.duration));
        for (const std::string& s : fx.skipped) std::printf(" -%s", s.c_str());
        std::printf("\n");
    }
    return 0;
}

}  // namespace

int disparosCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    const std::string what = argv[3];
    if (what == "inventario") return inventory(argv[2]);
    return 2;
}
