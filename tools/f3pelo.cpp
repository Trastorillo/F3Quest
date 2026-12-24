// f3info pelo <carpeta Data> [prefijo de celda]: pelos, cejas y barbas de los personajes de esas celdas (Vault101 de serie):
// mezcla, recorte, alfa de los vértices en el fichero y reparto del alfa de su textura, también en los mipmaps
// f3info pelo <carpeta Data> ranuras [prefijo de celda]: qué pelo se le ve a cada personaje según las ranuras de lo que lleva,
// con la regla de antes y con la de ahora; sin prefijo, todos los NPC_ y solo el recuento
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/dds.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "data/nif.h"
#include "world/actor.h"
#include "world/cell.h"

using namespace f3;

namespace {

uint32_t id32(const SubRecord& s) {
    uint32_t v = 0;
    if (s.size >= 4) std::memcpy(&v, s.data, 4);
    return v;
}

// Cuánto de la textura pasa cada umbral, y cuánto queda a medias
void coverage(const std::vector<uint8_t>& a, int ref, const char* what) {
    size_t zero = 0, soft = 0, half = 0, pass = 0, full = 0;
    for (uint8_t v : a) zero += v < 8, soft += v >= 8 && v < 248, half += v >= 128, pass += v >= ref, full += v >= 248;
    const double n = double(a.size()) / 100;
    std::printf("      %-9s nada %3.0f%%, a medias %3.0f%%, lleno %3.0f%%; pasa el recorte (%d) %3.0f%%, pasa 128 %3.0f%%\n", what,
                zero / n, soft / n, full / n, ref, pass / n, half / n);
}

int hairSlots(const EsmFile& esm, const GameData& gd, const std::string& prefix) {
    std::vector<SubRecord> ss;
    std::vector<uint8_t> a;
    std::map<uint32_t, int> armo;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("ARMO") || !esm.subRecords(r, ss, a)) continue;
        for (const SubRecord& s : ss)
            if (s.type == fourcc("BMDT")) ++armo[id32(s) & 0x403];
    }
    std::printf("ARMO por ranuras (1 cabeza, 2 pelo, 400 sombrero):\n");
    for (const auto& [slots, n] : armo) std::printf("  %03x: %d\n", slots, n);
    std::map<uint32_t, std::string> who;  // base -> celda
    for (const Record& r : esm.records()) {
        if (prefix.empty()) {
            if (r.type == fourcc("NPC_")) who[r.formId] = "";
        } else if (r.type == fourcc("CELL") && BsaArchive::normalize(esm.editorId(r)).rfind(prefix, 0) == 0) {
            for (const Record* c : esm.cellChildren(r))
                if (c->type == fourcc("ACHR") && esm.subRecords(*c, ss, a))
                    for (const SubRecord& s : ss)
                        if (s.type == fourcc("NAME")) who[id32(s)] = esm.editorId(r);
        }
    }
    ActorBuilder ab(esm, gd);
    ab.setFaceGen(false);
    std::map<std::string, std::pair<int, std::string>> changes;
    for (const auto& [id, cell] : who) {
        const Record* npc = esm.byFormId(id);
        NifModel m;
        std::string key;
        float scale;
        ActorRig rig;
        if (!npc || npc->type != fourcc("NPC_") || !ab.build(*npc, m, key, scale, rig, nullptr, nullptr, nullptr, true)) continue;
        const uint32_t s = ab.lastSlots();
        const std::string now = key.find("@hat") != std::string::npos ? "Hat" : key.find("@nohat") != std::string::npos ? "NoHat" : "nada";
        std::string was = s & 2 ? "nada" : s & 0x400 ? "Hat" : "NoHat";
        if (now == "nada") {  // ¿calvo de por sí?
            ab.onlyExtraItems = true;
            if (ab.build(*npc, m, key, scale, rig, nullptr, nullptr, nullptr, true) && key.find("@") == std::string::npos) was = "calvo";
            ab.onlyExtraItems = false;
        }
        char k[80];
        std::snprintf(k, sizeof k, "ranuras %05x: antes %-5s ahora %s", s & ~0x3cu, was.c_str(), now.c_str());
        auto& c = changes[k];
        ++c.first;
        if (c.first <= 4 || (was != now && was != "calvo")) c.second += " " + esm.editorId(*npc);
        if (!prefix.empty()) std::printf("%-12s %-28s %s\n", cell.c_str(), esm.editorId(*npc).c_str(), k);
    }
    for (const auto& [k, c] : changes) std::printf("%5d  %s  p. ej.%s\n", c.first, k.c_str(), c.second.c_str());
    return 0;
}

}  // namespace

int peloCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    const std::string dir = argv[2], prefix = BsaArchive::normalize(argc > 3 ? argv[3] : "Vault101");
    std::string err;
    EsmFile esm;
    GameData gd;
    if (!loadGame(esm, dir, &err) ) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    for (const char* n : {"Fallout - Meshes.bsa", "Fallout - Textures.bsa"}) {
        auto bsa = std::make_unique<BsaArchive>();
        if (!bsa->open(dir + "/" + n, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        gd.addArchive(std::move(bsa));
    }
    if (argc > 3 && std::string(argv[3]) == "ranuras") return hairSlots(esm, gd, argc > 4 ? BsaArchive::normalize(argv[4]) : "");
    std::map<std::string, std::set<std::string>> used;  // modelo -> quién lo lleva
    std::vector<SubRecord> ss, bs;
    std::vector<uint8_t> a, b;
    auto addModel = [&](uint32_t id, const std::string& who) {
        const Record* r = esm.byFormId(id);
        if (!r || !esm.subRecords(*r, bs, b)) return;
        for (const SubRecord& s : bs)
            if (s.type == fourcc("MODL")) {
                const char* p = reinterpret_cast<const char*>(s.data);
                used["meshes\\" + BsaArchive::normalize(std::string(p, strnlen(p, s.size)))].insert(who);
                return;
            }
    };
    for (const Record& cell : esm.records()) {
        if (cell.type != fourcc("CELL") || BsaArchive::normalize(esm.editorId(cell)).rfind(prefix, 0) != 0) continue;
        for (const Record* r : esm.cellChildren(cell)) {
            if (r->type != fourcc("ACHR") || !esm.subRecords(*r, ss, a)) continue;
            uint32_t base = 0;
            for (const SubRecord& s : ss)
                if (s.type == fourcc("NAME")) base = id32(s);
            const Record* npc = esm.byFormId(base);
            if (!npc || !esm.subRecords(*npc, ss, a)) continue;
            for (const SubRecord& s : ss)
                if (s.type == fourcc("HNAM") || s.type == fourcc("PNAM")) addModel(id32(s), esm.editorId(*npc));
        }
    }
    std::vector<uint8_t> buf;
    std::map<std::string, int> kinds;
    for (const auto& [path, who] : used) {
        NifModel m;
        if (!gd.read(path, buf) || !loadNif(buf.data(), buf.size(), m, &err)) { std::printf("%s: no se pudo leer\n", path.c_str()); continue; }
        std::printf("%s (%zu personajes, p. ej. %s)\n", path.c_str(), who.size(), who.begin()->c_str());
        for (const NifShape& s : m.shapes) {
            int lo = 255, hi = 255;
            for (size_t i = 3; i < s.colors.size(); i += 4) lo = std::min(lo, int(s.colors[i])), hi = i == 3 ? s.colors[i] : std::max(hi, int(s.colors[i]));
            std::printf("   %-8s mezcla %d (%d/%d), recorte %d (%d), dos caras %d, alfa material %.2f, alfa vértices %s%d-%d, flags %llx tipo %d, %zu triángulos, %s\n",
                        s.name.c_str(), s.alphaBlend, s.blendSrc, s.blendDst, s.alphaTest, s.alphaRef, s.doubleSided, double(s.materialAlpha),
                        s.colors.empty() ? "(sin) " : "", lo, hi, (unsigned long long)s.shaderFlags, s.shaderType, s.indices.size() / 3, s.diffuse.c_str());
            // Triángulos que están dos veces, una por cada cara: pintarlos sin descartar la de atrás los hace pelearse
            std::map<std::array<std::array<float, 3>, 3>, int> sides;
            size_t twice = 0;
            for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
                std::array<std::array<float, 3>, 3> tri;
                for (size_t c = 0; c < 3; ++c)
                    for (size_t q = 0; q < 3; ++q) tri[c][q] = s.positions[size_t(s.indices[t + c]) * 3 + q];
                std::sort(tri.begin(), tri.end());
                twice += ++sides[tri] == 2;
            }
            std::printf("      triángulos repetidos por la otra cara: %zu\n", twice);
            char k[96];
            std::snprintf(k, sizeof k, "mezcla %d (%d/%d) recorte %d (%d) dos caras %d", s.alphaBlend, s.blendSrc, s.blendDst, s.alphaTest, s.alphaRef, s.doubleSided);
            ++kinds[k];
            std::string t = BsaArchive::normalize(s.diffuse);
            if (t.rfind("textures\\", 0) != 0) t = "textures\\" + t;
            Image im;
            if (!gd.read(t, buf) || !decodeDds(buf.data(), buf.size(), im, 1024)) { std::printf("      sin textura\n"); continue; }
            std::vector<uint8_t> al(im.rgba.size() / 4);
            for (size_t i = 0; i < al.size(); ++i) al[i] = im.rgba[i * 4 + 3];
            int w = im.width, h = im.height;
            for (int level = 0; level < 5 && w > 1 && h > 1; ++level) {
                char n[32];
                std::snprintf(n, sizeof n, "%dx%d", w, h);
                if (level != 1 && level != 3) coverage(al, s.alphaRef, n);
                std::vector<uint8_t> next(size_t(w / 2) * size_t(h / 2));  // como glGenerateMipmap
                for (int y = 0; y < h / 2; ++y)
                    for (int x = 0; x < w / 2; ++x) {
                        const size_t p = size_t(y * 2) * size_t(w) + size_t(x * 2);
                        next[size_t(y) * size_t(w / 2) + size_t(x)] = uint8_t((al[p] + al[p + 1] + al[p + size_t(w)] + al[p + size_t(w) + 1] + 2) / 4);
                    }
                al.swap(next), w /= 2, h /= 2;
            }
        }
    }
    std::printf("resumen, en formas:\n");
    for (const auto& [k, n] : kinds) std::printf("  %3d  %s\n", n, k.c_str());
    return 0;
}
