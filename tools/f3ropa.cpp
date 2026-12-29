// f3info ropa <Data> lista: las formas de piel que traen las ropas (ARMO) dentro de su NIF, con su textura
// f3info ropa <Data> gente: monta a todos los NPC_ del juego y sus DLC y mira que la piel que enseña su ropa sea la de su raza con su
//   tono, y no la genérica; y cuánto se separa de la de la cara
// f3info ropa <Data> foto <carpeta> <NPC>...: cada uno de medio cuerpo, con la piel genérica (_antes) y con la suya (_despues)
// f3info ropa <Data> jugador: el cuerpo del jugador (y el del otro del cooperativo, que es el mismo) con cada raza, sexo y ropa que enseña piel
// f3info ropa <Data> celdas: monta las celdas interiores y cuenta las texturas de piel que añade la ropa y lo que ocupan
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "data/nif.h"
#include "data/dds.h"
#include "preview.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/esm_text.h"
#include "world/facegen.h"
#include "world/player_body.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {
constexpr int kSkinShader = 14;
std::string low(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
// Brillo medio de una textura (0-255), sin lo negro de fuera de la malla
struct Tones {
    const GameData& gd;
    std::map<std::string, float> known;
    float of(const std::string& path) {
        auto [it, fresh] = known.try_emplace(path, -1.0f);
        if (!fresh) return it->second;
        std::vector<uint8_t> b;
        Image img;
        if (!gd.read(path, b) || !decodeDds(b.data(), b.size(), img, 128)) return -1;
        double sum = 0;
        size_t n = 0;
        for (size_t i = 0; i + 3 < img.rgba.size(); i += 4) {
            const int l = img.rgba[i] + img.rgba[i + 1] + img.rgba[i + 2];
            if (l > 24) sum += l / 3.0, ++n;
        }
        return it->second = n ? float(sum / double(n)) : 0;
    }
};
}  // namespace

int ropaCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    if (std::string(argv[3]) == "lista") {
        std::map<std::string, std::pair<int, std::set<std::string>>> uses;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch, bytes;
        for (const Record& r : esm.records()) {
            if (r.type != fourcc("ARMO") || !esm.subRecords(r, subs, scratch)) continue;
            uint32_t slots = 0;
            std::string m[2];
            for (const SubRecord& s : subs) {
                if (s.type == fourcc("BMDT") && s.size >= 4) std::memcpy(&slots, s.data, 4);
                if (s.type == fourcc("MODL")) m[0] = zstring(s);
                if (s.type == fourcc("MOD3")) m[1] = zstring(s);
            }
            for (int f = 0; f < 2; ++f) {
                NifModel n;
                if (m[f].empty() || !gd.read(BsaArchive::normalize("meshes\\" + m[f]), bytes) || !loadNif(bytes.data(), bytes.size(), n)) continue;
                for (const NifShape& s : n.shapes) {
                    char k[300];
                    std::snprintf(k, sizeof k, "%d %2d %05X %s", f, s.shaderType, unsigned(s.shaderFlags & 0xFFFFF), s.diffuse.c_str());
                    if (s.shaderType != 14 && s.diffuse.find("characters\\") == std::string::npos) continue;
                    auto& u = uses[k];
                    ++u.first;
                    u.second.insert(esm.editorId(r) + ":" + std::to_string(slots) + ":" + s.name);
                }
            }
        }
        for (const auto& [k, u] : uses) std::printf("%4d  %s  (%s)\n", u.first, k.c_str(), u.second.begin()->c_str());
        return 0;
    }
    if (std::string(argv[3]) == "gente") {
        Tones tones{gd, {}};
        int people = 0, dressed = 0, shapes = 0, bad = 0, failed = 0, darker = 0;
        float worst = 1, worstBefore = 1;
        std::string who, whoBefore;
        std::map<std::string, int> whys;
        std::set<std::string> baked;
        std::map<std::string, std::array<float, 5>> races;  // gente, cara, ropa ahora, ropa antes
        for (const Record& r : esm.records()) {
            if (r.type != fourcc("NPC_")) continue;
            ActorBuilder ab(esm, gd);
            NifModel m, plain;
            std::string key, why;
            float scale = 1;
            ActorRig rig;
            ++people;
            if (!ab.build(r, m, key, scale, rig, &why)) { ++failed, ++whys[why]; continue; }
            ab.setFaceGen(false);
            std::string k2;
            if (!ab.build(r, plain, k2, scale, rig, &why) || plain.shapes.size() != m.shapes.size()) { ++failed, ++whys["otras formas"]; continue; }
            float face = -1, body = -1;
            for (const NifShape& s : m.shapes)
                if (s.shaderType == kSkinShader && face < 0 && low(s.name).find("head") != std::string::npos) face = tones.of(s.diffuse);
            bool skin = false;
            for (size_t i = 0; i < m.shapes.size(); ++i) {
                const NifShape& s = m.shapes[i];
                if (key.find("|piel" + std::to_string(i) + "#") == std::string::npos) {
                    // Nada de piel puede quedarse con la genérica
                    if (s.shaderType == kSkinShader && low(s.diffuse).find("characters\\male\\upperbody") != std::string::npos) ++bad, std::printf("MAL %s: %s sin tono\n", esm.editorId(r).c_str(), s.name.c_str());
                    continue;
                }
                ++shapes, skin = true;
                if (low(s.diffuse).find("textures\\facegen\\") != 0 || !gd.exists(s.diffuse)) {
                    ++bad, std::printf("MAL %s: %s lleva %s\n", esm.editorId(r).c_str(), s.name.c_str(), s.diffuse.c_str());
                    continue;
                }
                baked.insert(s.diffuse);
                if (s.alphaTest || s.alphaBlend) std::printf("ojo %s: %s usa el alfa (%d %d %d)\n", esm.editorId(r).c_str(), s.name.c_str(), s.alphaTest, s.alphaBlend, s.alphaRef);
                if (body < 0) body = tones.of(s.diffuse);
            }
            if (!skin) continue;
            ++dressed;
            ActorLook look;
            readNpcLook(esm, r, look);
            const Record* race = esm.byFormId(look.race);
            if (face <= 0 || body <= 0 || !race) continue;
            const float before = tones.of(look.female ? "textures\\characters\\female\\upperbodyfemale.dds" : "textures\\characters\\male\\upperbodymale.dds");
            auto& a = races[esm.editorId(*race) + (look.female ? " (mujer)" : " (hombre)")];
            ++a[0], a[1] += face, a[2] += body, a[3] += before;
            const auto off = [](float x, float y) { return std::max(x / y, y / x); };
            if (off(body, face) > worst) worst = off(body, face), who = esm.editorId(r);
            if (off(before, face) > worstBefore) worstBefore = off(before, face), whoBefore = esm.editorId(r);
            darker += off(before, face) > off(body, face) + 0.02f;
        }
        for (const auto& [n, a] : races) std::printf("   %-34s %4.0f  cara %3.0f  ropa %3.0f  antes %3.0f\n", n.c_str(), a[0], a[1] / a[0], a[2] / a[0], a[3] / a[0]);
        std::printf("== %d personas (%d sin montar), %d con ropa que enseña piel, %d formas, %zu texturas: %d mal\n", people, failed, dressed, shapes, baked.size(), bad);
        for (const auto& [w, n] : whys) std::printf("   sin montar: %s, %d\n", w.c_str(), n);
        std::printf("   cara y ropa: como mucho %.2f veces (%s); antes, %.2f (%s); mejoran %d\n", worst, who.c_str(), worstBefore, whoBefore.c_str(), darker);
        return bad ? 1 : 0;
    }
    if (std::string(argv[3]) == "celdas") {
        size_t most = 0, all = 0, cells = 0, mostAll = 0;
        std::string where;
        double slow = 0;
        for (const Record& r : esm.records()) {
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch, bytes;
            if (r.type != fourcc("CELL") || !esm.subRecords(r, subs, scratch)) continue;
            bool inside = false;
            for (const SubRecord& s : subs) inside |= s.type == fourcc("DATA") && s.size && (s.data[0] & 1);
            const std::string id = esm.editorId(r);
            if (!inside || id.empty()) continue;
            CellScene sc;
            const auto t0 = std::chrono::steady_clock::now();
            if (!buildCell(esm, gd, id, sc, &err)) continue;
            slow = std::max(slow, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
            std::set<std::string> extra, total;
            for (const std::string& k : sc.modelKeys)
                for (size_t at = 0; (at = k.find("textures\\facegen\\", at)) != std::string::npos; ++at) {
                    const std::string t = k.substr(at, k.find('|', at) - at);
                    total.insert(t);
                    if (const size_t p = k.rfind('|', at); p != std::string::npos && k.compare(p, 5, "|piel") == 0) extra.insert(t);
                }
            size_t size = 0, sizeAll = 0;
            for (const std::string& t : extra) if (gd.read(t, bytes)) size += bytes.size();
            for (const std::string& t : total) if (gd.read(t, bytes)) sizeAll += bytes.size();
            ++cells, all += size;
            if (size > most) most = size, mostAll = sizeAll, where = id + ", " + std::to_string(extra.size()) + " texturas";
        }
        std::printf("== %zu celdas; como mucho %.2f MB de piel de ropa (%s), de %.2f MB de caras y piel; de media, %.2f MB. La más lenta, %.2f s\n", cells, double(most) / 1048576, where.c_str(),
                    double(mostAll) / 1048576, double(all) / 1048576 / double(std::max<size_t>(cells, 1)), slow);
        return 0;
    }
    if (std::string(argv[3]) == "foto" && argc > 5) {
        for (int i = 5; i < argc; ++i) {
            const Record* r = esm.byEditorId(argv[i]);
            if (!r || r->type != fourcc("NPC_")) { std::printf("%s: no es un NPC_\n", argv[i]); continue; }
            for (const bool now : {false, true}) {
                ActorBuilder ab(esm, gd);
                NifModel m;
                std::string key, why;
                float scale = 1, top = -1e9f;
                ActorRig rig;
                if (!ab.build(*r, m, key, scale, rig, &why)) { std::printf("%s: %s\n", argv[i], why.c_str()); break; }
                ActorLook look;
                readNpcLook(esm, *r, look);
                CellScene sc;
                std::vector<Image> images;
                std::vector<int> slots;
                for (size_t si = 0; si < m.shapes.size(); ++si) {
                    NifShape& s = m.shapes[si];
                    if (!now && key.find("|piel" + std::to_string(si) + "#") != std::string::npos)
                        s.diffuse = look.female ? "textures\\characters\\female\\upperbodyfemale.dds" : "textures\\characters\\male\\upperbodymale.dds";
                    for (size_t v = 2; v < s.positions.size(); v += 3) top = std::max(top, s.positions[v]);
                    std::string t = BsaArchive::normalize(s.diffuse);
                    if (!t.empty() && t.rfind("textures\\", 0) != 0) t = "textures\\" + t;
                    slots.push_back(t.empty() ? -1 : int(sc.textures.size()));
                    if (t.empty()) continue;
                    sc.textures.push_back(t);
                    Image im;
                    std::vector<uint8_t> b;
                    if (gd.read(t, b)) decodeDds(b.data(), b.size(), im, 1024);
                    images.push_back(std::move(im));
                }
                sc.models.push_back(std::move(m)), sc.modelKeys.push_back(key), sc.shapeTexture.push_back(slots), sc.modelRig.push_back(-1);
                Placement p{};
                p.model = 0, p.radius = 1e6f;
                for (int k = 0; k < 16; ++k) p.m[k] = k % 5 == 0 ? 1.0f : 0.0f;
                sc.placements.push_back(p);
                for (float& a : sc.ambient) a = 0.45f;
                for (float& a : sc.directional) a = 0.8f;
                sc.directionalDir[0] = 0.3f, sc.directionalDir[1] = 1, sc.directionalDir[2] = 0.5f, sc.hasCellLighting = true;
                const PreviewCamera cam{{0, 85, top - 28}, 3.14159265f, 0, 50};
                renderPreview(sc, images, cam, 480, 480, std::string(argv[4]) + "/" + argv[i] + (now ? "_despues.png" : "_antes.png"));
            }
        }
        return 0;
    }
    if (std::string(argv[3]) == "jugador") {
        std::vector<const Record*> clothes;
        std::set<std::string> seen;
        for (const Record& r : esm.records()) {
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            if (r.type != fourcc("ARMO") || !esm.subRecords(r, subs, scratch)) continue;
            for (const SubRecord& s : subs)
                if (s.type == fourcc("MODL") && seen.insert(low(zstring(s))).second) { clothes.push_back(&r); break; }
        }
        int bad = 0, bodies = 0, shapes = 0;
        double slow = 0;
        for (const uint32_t race : playableRaces(esm))
            for (const bool female : {false, true}) {
                FaceState& fs = FaceState::get();
                fs.reset(), fs.ensurePlayer(esm);
                ActorLook l;
                fs.playerLook(l);
                l.race = race, l.female = female;
                RaceInfo ri;
                if (readRace(esm, race, ri)) l.face = ri.face[female], l.hasFace = true, l.withRace = true;
                for (const Record* c : clothes) {
                    PlayerBody b;
                    std::string why;
                    const auto t0 = std::chrono::steady_clock::now();
                    if (!buildPlayerBody(esm, gd, b, {c->formId}, &why, true, &l)) { ++bad, std::printf("MAL %s: %s\n", esm.editorId(*c).c_str(), why.c_str()); continue; }
                    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                    slow = std::max(slow, ms);
                    if (++bodies; bodies % int(clothes.size()) == 1) std::printf("   la primera, %s: %.0f ms\n", esm.editorId(*c).c_str(), ms);
                    for (const NifShape& s : b.model.shapes)
                        if (s.shaderType == kSkinShader) {
                            ++shapes;
                            if (low(s.diffuse).find("textures\\facegen\\") != 0) ++bad, std::printf("MAL %s: %s lleva %s\n", esm.editorId(*c).c_str(), s.name.c_str(), s.diffuse.c_str());
                        }
                }
            }
        {
            // Lo que cuesta hornear la piel del cuerpo, que solo pasa una vez por cara
            ActorLook l;
            FaceState::get().playerLook(l);
            for (const int size : {512, 1024}) {
                l.face.ts[0] += 0.01f;
                const auto t0 = std::chrono::steady_clock::now();
                bakeFaceTexture(gd, "characters\\male\\upperbodymale.dds", "characters\\_male\\upperbodyhumanmale.egt", l.face, 0, l.race, false, size);
                std::printf("   hornear a %d: %.0f ms\n", size, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            }
        }
        std::printf("== %d cuerpos (%zu ropas), %d formas de piel: %d mal; el más lento, %.0f ms\n", bodies, clothes.size(), shapes, bad, slow);
        return bad ? 1 : 0;
    }
    return 2;
}
