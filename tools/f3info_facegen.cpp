// Órdenes de f3info para FaceGen (caras).
//   f3info facegen <Data> <NPC_ EditorID>...   monta cada NPC con y sin FaceGen y dice de dónde sale la textura
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <vector>

#include "data/dds.h"
#include "preview.h"
#include <memory>
#include <string>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/face_editor.h"
#include "world/facegen.h"
#include "world/leveled.h"
#include "world/face_anim.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);  // tools/f3info.cpp

namespace {

bool openFace(const std::string& dir, EsmFile& esm, GameData& gd) {
    std::string err;
    if (!esm.load(dir + "/Fallout3.esm", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return false; }
    for (const char* n : {"Fallout - Meshes.bsa", "Fallout - Textures.bsa", "Fallout - Misc.bsa"}) {
        auto a = std::make_unique<BsaArchive>();
        if (!a->open(dir + "/" + n, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return false; }
        gd.addArchive(std::move(a));
    }
    return true;
}

// f3info facegen-egt <Data> <NPC>...: compara el mapa de detalle del juego (facemods) con Σ FGTS·EGT, con y sin
// voltear las filas y restando o no la cara media de la raza. Ajusta detalle = a + b·suma (recta) por canal.
int egtCheck(int argc, char** argv) {
    if (argc < 4) return 2;
    EsmFile esm;
    GameData gd;
    if (!openFace(argv[2], esm, gd)) return 1;
    for (int i = 3; i < argc; ++i) {
        const Record* r = esm.byEditorId(argv[i]);
        ActorLook l;
        if (!r || !readNpcLook(esm, *r, l)) { std::printf("%s: no\n", argv[i]); continue; }
        RaceInfo ri;
        readRace(esm, l.race, ri);
        Image fm;
        std::string src;
        if (!faceDetailMap(gd, "characters\\head\\headhuman.nif", l.face, r->formId, l.race, l.female, fm, &src) ||
            src == "egt") { std::printf("%s: sin facemods\n", argv[i]); continue; }
        std::string head = l.female ? "characters\\head\\headfemale.nif" : "characters\\head\\headhuman.nif";
        auto egt = FaceGenLibrary::get().egt(gd, head);
        if (!egt || egt->w != fm.width) { std::printf("%s: EGT %dx%d, facemods %dx%d\n", argv[i], egt ? egt->w : 0, egt ? egt->h : 0, fm.width, fm.height); continue; }
        std::printf("== %s (%s)\n", argv[i], src.c_str());
        for (int rel = 0; rel < 2; ++rel)
            for (int flip = 0; flip < 2; ++flip) {
                float ts[kFaceTS];
                for (int k = 0; k < kFaceTS; ++k) ts[k] = l.face.ts[k] - (rel ? ri.face[l.female ? 1 : 0].ts[k] : 0.0f);
                std::vector<float> s;
                egt->sum(ts, s, flip != 0);
                std::printf("  %s, %s:", rel ? "menos la raza" : "absoluto", flip ? "filas volteadas" : "filas tal cual");
                for (int c = 0; c < 3; ++c) {
                    double n = 0, sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0;
                    for (size_t p = 0; p < size_t(fm.width) * size_t(fm.height); ++p) {
                        double x = s[p * 3 + size_t(c)], y = fm.rgba[p * 4 + size_t(c)];
                        n += 1; sx += x; sy += y; sxx += x * x; syy += y * y; sxy += x * y;
                    }
                    double cov = sxy / n - sx / n * sy / n, vx = sxx / n - sx / n * sx / n, vy = syy / n - sy / n * sy / n;
                    double b = vx > 0 ? cov / vx : 0, a = sy / n - b * sx / n;
                    double corr = vx > 0 && vy > 0 ? cov / std::sqrt(vx * vy) : 0;
                    std::printf("  %c r=%.3f a=%.1f b=%.3f", "RGB"[c], corr, a, b);
                }
                std::printf("\n");
            }
    }
    return 0;
}

}  // namespace

int faceCommand(const std::string& cmd, int argc, char** argv) {
    if (const char* s = std::getenv("F3_PIEL")) bakedSkinSize = std::atoi(s);  // 1024: como con las texturas altas
    if (cmd == "facegen-egt") return egtCheck(argc, argv);
    if (cmd == "caraeditor") {
        // f3info caraeditor <Data>: abre el editor con el jugador, cambia unas filas, lo guarda en FaceState,
        // vuelve a montar al jugador, prueba AgeRace, SetPCYoung, MatchRace y guardar/cargar
        EsmFile esm;
        GameData gd;
        if (!openFace(argv[2], esm, gd)) return 1;
        FaceState& fs = FaceState::get();
        fs.reset();
        fs.ensurePlayer(esm);
        ActorLook pl;
        fs.playerLook(pl);
        std::printf("jugador del ESM: %s\n", describeLook(esm, pl).c_str());
        FaceEditor ed(esm, gd);
        ed.begin(pl);
        std::printf("%zu filas\n", ed.rows().size());
        const bool allRows = argc > 3 && std::string(argv[3]) == "--filas";  // todas las filas, no solo las primeras
        for (size_t i = 0; i < ed.rows().size() && (allRows || i < 12); ++i)
            std::printf("  %s %-32s %s\n", int(i) == ed.selected() ? ">" : " ", ed.rows()[i].label.c_str(), ed.valueText(i).c_str());
        // Raza siguiente, mujer, cara al azar 3, otro pelo, color 2, nariz +1
        ed.change(+1);                    // raza
        ed.move(+1); ed.change(+1);       // sexo
        ed.move(+1); for (int k = 0; k < 3; ++k) ed.change(+1);  // cara
        ed.move(+1); ed.change(+1);       // pelo
        ed.move(+1); ed.change(+1); ed.change(+1);  // color
        for (int k = 0; k < 60 && ed.rows()[size_t(ed.selected())].label.find("Nariz - corta") == std::string::npos; ++k) ed.move(+1);
        for (int k = 0; k < 4; ++k) ed.change(+1);
        std::printf("fila %s = %s\n", ed.rows()[size_t(ed.selected())].label.c_str(), ed.valueText(size_t(ed.selected())).c_str());
        // Colores de pelo (los de los NPC del juego) y barba
        std::printf("colores de pelo:");
        for (const HairTone& t : hairTones(esm))
            std::printf(" %s (%d,%d,%d; %d NPC)", t.name.c_str(), int(t.rgb[0] * 255 + 0.5f), int(t.rgb[1] * 255 + 0.5f),
                        int(t.rgb[2] * 255 + 0.5f), t.npcs);
        std::printf("\n");
        {
            FaceEditor eb(esm, gd);
            ActorLook man;
            fs.playerLook(man);
            ActorLook esmPlayer;
            if (const Record* pr = esm.byFormId(kFacePlayerNpc)) readNpcLook(esm, *pr, esmPlayer);
            eb.begin(esmPlayer);
            for (int k = 0; k < 20 && eb.rows()[size_t(eb.selected())].kind != FaceEditor::Kind::kBeard; ++k) eb.move(+1);
            for (int k = 0; k < 3; ++k) eb.change(+1);
            std::printf("barba +3: %s -> %s\n", eb.valueText(size_t(eb.selected())).c_str(), describeLook(esm, eb.look()).c_str());
        }
        fs.setPlayerLook(ed.look());
        fs.playerLook(pl);
        std::printf("tras el editor: %s\n", describeLook(esm, pl).c_str());
        const Record* player = esm.byFormId(kFacePlayerNpc);
        ActorBuilder ab(esm, gd);
        NifModel m;
        std::string key, why;
        float scale = 1;
        ActorRig rig;
        bool ok = ab.build(*player, m, key, scale, rig, &why);
        std::printf("montar al jugador: %s, %zu formas, altura %.2f, textura: %s\n", ok ? "bien" : why.c_str(),
                    m.shapes.size(), scale, ab.lastFaceSource().c_str());
        uint32_t rev = fs.revision();
        std::printf("AgeRace -1: %s", fs.agePlayer(esm, -1) ? "cambia" : "no cambia");
        fs.playerLook(pl);
        std::printf(" -> %s\n", describeLook(esm, pl).c_str());
        fs.setPlayerYoung(true);
        ActorLook young;
        fs.lookFor(esm, kFacePlayerNpc, young);
        std::printf("SetPCYoung 1: %s\n", describeLook(esm, young).c_str());
        ok = ab.build(*player, m, key, scale, rig, &why);
        std::printf("montar al jugador niño: %s, altura %.2f\n", ok ? "bien" : why.c_str(), scale);
        std::printf("AgeRace 1: %s\n", fs.agePlayer(esm, 1) ? "cambia" : "no cambia");
        if (const Record* dad = esm.byEditorId("MQDad")) {
            fs.matchRace(esm, dad->formId, pl);
            fs.matchFaceGeometry(esm, dad->formId, pl, 50);
            ActorLook dl;
            fs.lookFor(esm, dad->formId, dl);
            std::printf("MatchRace/MatchFaceGeometry de MQDad: %s\n", describeLook(esm, dl).c_str());
            ab.build(*dad, m, key, scale, rig, &why);
            std::printf("  textura de MQDad: %s\n", ab.lastFaceSource().c_str());
        }
        {
            // Rehacer en una celda los personajes cambiados (el jugador no está en ella; los Papás de CG sí)
            CellScene sc;
            std::string e2;
            if (buildCell(esm, gd, "Vault101d", sc, &e2)) {
                std::vector<uint32_t> bases;
                for (const Placement& p : sc.placements)
                    if (p.actor) {
                        const Record* b = esm.byFormId(p.baseId);
                        if (b && esm.editorId(*b).find("Dad") != std::string::npos &&
                            std::find(bases.begin(), bases.end(), p.baseId) == bases.end()) {
                            bases.push_back(p.baseId);
                            fs.matchRace(esm, p.baseId, pl);
                        }
                    }
                size_t t0 = 0, models = sc.models.size();
                auto changed = refreshActors(esm, gd, sc, bases, &t0);
                std::printf("Vault101d: %zu Papás, %zu modelos nuevos (había %zu), %zu texturas nuevas\n", bases.size(),
                            changed.size(), models, sc.textures.size() - t0);
            }
        }
        std::printf("cambiados desde la revisión %u:", rev);
        for (uint32_t b : fs.changedSince(rev)) std::printf(" %08X", b);
        std::string saved = fs.save();
        fs.reset();
        bool loaded = fs.load(saved);
        std::printf("\nguardar y cargar: %zu bytes, %s, igual: %s\n", saved.size(), loaded ? "bien" : "MAL",
                    fs.save() == saved ? "sí" : "NO");
        return 0;
    }
    if (cmd == "razas") {
        // f3info razas <Data> [celda...]: con cada raza del jugador, ¿cambia de aspecto alguien que no deba? Solo pueden
        // cambiar los que nombra MatchRace (aquí, los "Dad" de cada celda)
        EsmFile esm;
        GameData gd;
        if (!openFace(argv[2], esm, gd)) return 1;
        std::vector<std::string> cells(argv + 3, argv + argc);
        if (cells.empty()) cells = {"Vault101a", "Vault101d", "MegatonPlayerHouse", "MegatonMoriartys"};
        FaceState& fs = FaceState::get();
        const auto edid = [&](uint32_t id) {
            const Record* r = esm.byFormId(id);
            return r ? esm.editorId(*r) : std::string("?");
        };
        int bad = 0;
        for (const std::string& name : cells) {
            fs.reset();
            CellScene plain;
            std::string why;
            if (!buildCell(esm, gd, name, plain, &why)) { std::printf("%s: %s\n", name.c_str(), why.c_str()); ++bad; continue; }
            std::map<std::string, int> census;
            for (const Placement& p : plain.placements)
                if (ActorLook l; p.actor)
                    if (const Record* r = esm.byFormId(p.baseId); r && r->type == fourcc("NPC_")) {
                        LeveledScope scope(p.refId);
                        if (readNpcLook(esm, *r, l)) ++census[edid(l.race)];
                    }
            std::printf("%s, razas del ESM:", name.c_str());
            for (const auto& [r, n] : census) std::printf(" %s=%d", r.c_str(), n);
            std::printf("\n");
            for (uint32_t race : playableRaces(esm)) {
                fs.reset();
                fs.ensurePlayer(esm);
                ActorLook me;
                fs.playerLook(me);
                me.race = race;
                fs.setPlayerLook(me);
                for (const Placement& p : plain.placements)
                    if (p.actor && edid(p.baseId).find("Dad") != std::string::npos) fs.matchRace(esm, p.baseId, me);
                CellScene now;
                if (!buildCell(esm, gd, name, now, &why)) { ++bad; continue; }
                int actors = 0, dads = 0, others = 0;
                std::map<uint32_t, std::string> before;
                for (const Placement& p : plain.placements)
                    if (p.actor) before[p.refId] = plain.modelKeys[size_t(p.model)];
                for (const Placement& p : now.placements) {
                    if (!p.actor) continue;
                    ++actors;
                    if (before[p.refId] == now.modelKeys[size_t(p.model)]) continue;
                    if (edid(p.baseId).find("Dad") != std::string::npos) {
                        ActorLook l;
                        fs.lookFor(esm, p.baseId, l);
                        std::printf("    %s: %s\n", edid(p.baseId).c_str(), describeLook(esm, l).c_str());
                        ++dads;
                    } else {
                        std::printf("    MAL, cambia %s\n", edid(p.baseId).c_str());
                        ++others;
                    }
                }
                bad += others;
                std::printf("  jugador %s: %d actores, cambian %d padres y %d más\n", edid(race).c_str(), actors, dads, others);
            }
        }
        fs.reset();
        std::printf(bad ? "MAL: %d\n" : "bien\n", bad);
        return bad ? 1 : 0;
    }
    if (cmd == "piel") {
        // f3info piel <Data> [carpeta]: el tono de la raza se suma una sola vez. El jugador con cada raza, sexo y cara (media y al
        // azar) sale del editor, se guarda, se carga y no cambia; Papá toma el de la raza nueva. Con carpeta, sus imágenes
        EsmFile esm;
        GameData gd;
        if (!openFace(argv[2], esm, gd)) return 1;
        const std::string out = argc > 3 ? argv[3] : "";
        FaceState& fs = FaceState::get();
        int bad = 0;
        const auto check = [&](bool ok, const std::string& what) { std::printf("%s %s\n", ok ? "  bien" : "  MAL ", what.c_str()), bad += !ok; };
        const auto draw = [&](const char* who, const std::string& name) {
            if (out.empty()) return;
            const std::string dir = out + "/" + name;
            std::filesystem::create_directories(dir);
            for (const bool body : {false, true}) {
                std::vector<std::string> a = {"f3info", "facegen", argv[2], who, "--png", dir};
                if (body) a.push_back("--cuerpo");
                std::vector<char*> p;
                for (std::string& s : a) p.push_back(s.data());
                faceCommand("facegen", int(p.size()), p.data());
            }
        };
        const auto edid = [&](uint32_t id) { const Record* r = esm.byFormId(id); return r ? esm.editorId(*r) : std::string("?"); };
        const auto off = [](const FaceGenCoords& a, const FaceGenCoords& b) {
            float m = 0;
            for (int k = 0; k < kFaceTS; ++k) m = std::max(m, std::fabs(a.ts[k] - b.ts[k]));
            return m;
        };
        for (uint32_t race : playableRaces(esm))
            for (const bool female : {false, true})
                for (const int preset : {0, 3}) {
                    fs.reset();
                    fs.ensurePlayer(esm);
                    ActorLook l, back;
                    fs.playerLook(l);
                    FaceEditor ed(esm, gd);
                    ed.begin(l);
                    for (int i = 0; i < 8 && ed.look().race != race; ++i) ed.change(+1);
                    ed.move(+1);
                    if (ed.look().female != female) ed.change(+1);
                    ed.move(+1);
                    ed.change(+1), ed.change(-1);  // media de la raza
                    for (int i = 0; i < preset; ++i) ed.change(+1);
                    fs.setPlayerLook(ed.look());
                    RaceInfo ri;
                    readRace(esm, race, ri);
                    const std::string name = edid(race) + (female ? "_mujer" : "_hombre") + (preset ? "_azar" : "_media");
                    if (!preset) check(off(ed.look().face, ri.face[female]) < 1e-4f, name + ": la media es la de la raza, una vez");
                    const std::string saved = fs.save();
                    fs.reset();
                    const bool ok = fs.load(saved) && fs.lookFor(esm, kFacePlayerNpc, back);
                    addRaceTone(esm, back);  // lo que hace ActorBuilder
                    check(ok && back.race == race && off(back.face, ed.look().face) < 1e-4f, name + ": igual tras guardar y cargar");
                    draw("Player", name);
                }
        for (uint32_t race : playableRaces(esm)) {
            fs.reset();
            fs.ensurePlayer(esm);
            ActorLook me, dad, own;
            fs.playerLook(me);
            me.race = race;
            const Record* r = esm.byEditorId("MQDad");
            if (!r) return 1;
            fs.matchRace(esm, r->formId, me);
            fs.matchFaceGeometry(esm, r->formId, me, 50);
            const std::string saved = fs.save();
            fs.reset();
            const bool ok = fs.load(saved) && fs.lookFor(esm, r->formId, dad) && readNpcLook(esm, *r, own);
            RaceInfo ri;
            readRace(esm, dad.race, ri);
            for (int k = 0; k < kFaceTS; ++k) own.face.ts[k] += ri.face[0].ts[k];
            addRaceTone(esm, dad);
            check(ok && off(dad.face, own.face) < 1e-4f, "Papá " + edid(dad.race) + ": lo suyo más la raza nueva, tras cargar");
            draw("MQDad", "Papa_" + edid(race));
        }
        fs.reset();
        std::printf(bad ? "MAL: %d\n" : "bien\n", bad);
        return bad ? 1 : 0;
    }
    if (cmd == "facegen-nif") {
        // f3info facegen-nif <Data> <ruta.nif>...: vértices de cada forma y del .egm de al lado
        EsmFile esm;
        GameData gd;
        if (!openFace(argv[2], esm, gd)) return 1;
        for (int i = 3; i < argc; ++i) {
            std::string k = BsaArchive::normalize(argv[i]);
            if (k.rfind("meshes\\", 0) != 0) k = "meshes\\" + k;
            std::vector<uint8_t> b;
            NifModel m;
            if (!gd.read(k, b) || !loadNif(b.data(), b.size(), m)) { std::printf("%s: no\n", k.c_str()); continue; }
            auto egm = FaceGenLibrary::get().egm(gd, k);
            std::printf("%s: egm %u vértices\n", k.c_str(), egm ? egm->nv : 0);
            for (const NifShape& sh : m.shapes) {
                const std::vector<float>& p = sh.rawPositions.empty() ? sh.positions : sh.rawPositions;
                float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
                for (size_t v = 0; v + 2 < p.size(); v += 3)
                    for (int k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], p[v + k]); hi[k] = std::max(hi[k], p[v + k]); }
                std::printf("  %s: %zu vértices (%zu crudos), %s, caja (%.1f %.1f %.1f)-(%.1f %.1f %.1f)\n", sh.name.c_str(),
                            sh.positions.size() / 3, sh.rawPositions.size() / 3, sh.skinned ? "con piel" : "rígida",
                            lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);
            }
        }
        return 0;
    }
    if (cmd == "caras") {
        // caras <Data> <parte> <partes>: todos los NPC que pueden hablar, montados: ¿mueve la boca su cabeza, y parpadea? Y que la
        // piel de esa forma quepa en la GPU, que es donde se mueve
        if (argc < 5) return 2;
        const size_t part = size_t(std::atoi(argv[3])), parts = size_t(std::max(1, std::atoi(argv[4])));
        EsmFile esm;
        GameData gd;
        std::string err;
        if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        ActorBuilder ab(esm, gd);
        size_t i = 0, n = 0, mute = 0, still = 0, big = 0, none = 0;
        std::map<std::string, int> why;
        for (const Record& rec : esm.records()) {
            const Record* r = &rec;
            if (rec.type != fourcc("NPC_") || i++ % parts != part) continue;
            NifModel m;
            std::string key, w;
            float scale = 1;
            ActorRig rig;
            if (!ab.build(*r, m, key, scale, rig, &w)) { ++none; continue; }
            ++n;
            const auto fr = FaceRigs::get().find(key);
            bool mouth = false, blink = false, fits = true;
            for (const FaceShapeRig& s : fr ? fr->shapes : std::vector<FaceShapeRig>()) {
                const bool aah = !s.idx[kFmAah].empty();
                mouth = mouth || aah, blink = blink || !s.idx[kFmBlinkLeft].empty();
                if (aah && m.shapes[size_t(s.shape)].skin.bones.size() > 64) fits = false;
            }
            if (mouth && blink && fits) continue;
            mute += !mouth, still += !blink, big += !fits;
            std::string models;
            for (size_t p = 0; (p = key.find('|', p)) != std::string::npos && models.size() < 160;) {
                const size_t e = key.find_first_of("#|", ++p);
                const std::string x = key.substr(p, e == std::string::npos ? std::string::npos : e - p);
                if (x.find("head") != std::string::npos || x.find("mask") != std::string::npos || x.find("helmet") != std::string::npos) models += " " + x;
            }
            if (why[(mouth ? "" : "sin boca ") + std::string(blink ? "" : "sin parpadeo ") + (fits ? "" : "no cabe ") + models]++ == 0)
                std::printf("  %08X %s%s%s%s:%s\n", r->formId, esm.editorId(*r).c_str(), mouth ? "" : ", sin boca", blink ? "" : ", sin parpadeo", fits ? "" : ", no cabe", models.c_str());
        }
        for (const auto& [k, c] : why) std::printf("total %d: %s\n", c, k.c_str());
        std::printf("%zu montados (%zu no): %zu no mueven la boca, %zu no parpadean, %zu no caben\n", n, none, mute, still, big);
        return 0;
    }
    if (cmd != "facegen") return -1;
    if (argc < 4) return 2;
    std::string dir = argv[2], err, outDir;
    // --png <carpeta>: además, una imagen de la cara con y sin FaceGen
    // --gesto Nombre=peso,...: la cara con esos gestos del .tri (Aah=1,BlinkLeft=1...)
    // --cuerpo: la imagen es de la cabeza y el pecho, sin ropa (para ver si el cuerpo tiene el tono de la cara)
    // --giro <grados>: la imagen, desde ese lado (0 de frente, 180 por detrás)
    float turn = 0;
    float gesture[kFaceMorphs] = {};
    bool anyGesture = false, wholeBody = false;
    for (int i = 3; i < argc; ++i) {
        std::string a = argv[i];
        int used = 0;
        if (a == "--png" && i + 1 < argc) { outDir = argv[i + 1]; used = 2; }
        else if (a == "--giro" && i + 1 < argc) { turn = float(std::atof(argv[i + 1])) * 3.14159265f / 180; used = 2; }
        else if (a == "--cuerpo") { wholeBody = true; used = 1; }
        else if (a == "--gesto" && i + 1 < argc) {
            std::string g = argv[i + 1];
            for (size_t p = 0; p < g.size();) {
                size_t c = g.find(',', p);
                std::string item = g.substr(p, c == std::string::npos ? std::string::npos : c - p);
                size_t eq = item.find('=');
                std::string n = item.substr(0, eq);
                for (char& ch : n) ch = char(std::tolower(static_cast<unsigned char>(ch)));
                float w = eq == std::string::npos ? 1.0f : std::strtof(item.c_str() + eq + 1, nullptr);
                for (int m = 0; m < kFaceMorphs; ++m)
                    if (n == faceMorphName(m)) { gesture[m] = w; anyGesture = true; }
                if (c == std::string::npos) break;
                p = c + 1;
            }
            used = 2;
        }
        if (used) {
            for (int j = i; j + used < argc; ++j) argv[j] = argv[j + used];
            argc -= used;
            --i;
        }
    }
    EsmFile esm;
    if (!esm.load(dir + "/Fallout3.esm", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    GameData gd;
    for (const char* n : {"Fallout - Meshes.bsa", "Fallout - Textures.bsa", "Fallout - Misc.bsa"}) {
        auto a = std::make_unique<BsaArchive>();
        if (!a->open(dir + "/" + n, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        gd.addArchive(std::move(a));
    }
    if (auto c = FaceGenLibrary::get().controls(gd))
        std::printf("si.ctl: %zu controles de geometría simétrica, %zu asimétrica, %zu de textura\n", c->gs.size(),
                    c->ga.size(), c->ts.size());
    for (int i = 3; i < argc; ++i) {
        const Record* r = esm.byEditorId(argv[i]);
        if (!r || r->type != fourcc("NPC_")) { std::printf("%s: no es un NPC_\n", argv[i]); continue; }
        ActorLook look;
        readNpcLook(esm, *r, look);
        std::printf("== %s %08X: %s\n", argv[i], r->formId, describeLook(esm, look).c_str());
        for (int fg = 0; fg < 2; ++fg) {
            ActorBuilder ab(esm, gd);
            ab.setFaceGen(fg != 0);
            NifModel m;
            std::string key, why;
            float scale = 1;
            ActorRig rig;
            if (!ab.build(*r, m, key, scale, rig, &why)) { std::printf("  sin montar: %s\n", why.c_str()); continue; }
            std::printf("  %s: %zu formas, textura de la cara: %s\n", fg ? "con FaceGen" : "por defecto", m.shapes.size(),
                        fg ? (ab.lastFaceSource().empty() ? "(ninguna)" : ab.lastFaceSource().c_str()) : "la de la raza");
            if (!outDir.empty()) {
                // Vista previa de la cara: solo la cabeza, la cámara delante (el actor mira a +Y)
                ActorBuilder hb(esm, gd);
                hb.setFaceGen(fg != 0);
                hb.onlyExtraItems = wholeBody;  // sin ropa: se ve la piel del cuerpo
                NifModel hm;
                if (!hb.build(*r, hm, key, scale, rig, &why, nullptr, nullptr, !wholeBody)) continue;
                if (anyGesture) {
                    // Gestos: los deltas están en el espacio de los datos; se posan con la piel de cada vértice
                    auto fr = FaceRigs::get().find(key);
                    std::vector<NifXform> world, pal;
                    rigWorld(rig, 0, world);
                    int moved = 0;
                    for (const FaceShapeRig& r2 : fr ? fr->shapes : std::vector<FaceShapeRig>()) {
                        NifShape& sh = hm.shapes[size_t(r2.shape)];
                        skinPalette(sh.skin, world, pal);
                        for (int k = 0; k < kFaceMorphs; ++k) {
                            if (gesture[k] == 0) continue;
                            for (size_t i2 = 0; i2 < r2.idx[k].size(); ++i2) {
                                uint32_t v = r2.idx[k][i2];
                                float out[3] = {0, 0, 0};
                                for (int q = 0; q < 4; ++q) {
                                    float wt = sh.skin.vWeight[v * 4 + q];
                                    if (wt <= 0) continue;
                                    const NifXform& x = pal[sh.skin.vBone[v * 4 + q]];
                                    float o[3];
                                    x.applyDir(&r2.d[k][i2 * 3], o);
                                    for (int a2 = 0; a2 < 3; ++a2) out[a2] += wt * o[a2] * x.s;
                                }
                                for (int a2 = 0; a2 < 3; ++a2) sh.positions[v * 3 + a2] += gesture[k] * out[a2];
                            }
                            ++moved;
                        }
                    }
                    std::printf("    gestos: %zu formas con .tri, %d morphs aplicados\n", fr ? fr->shapes.size() : 0, moved);
                }
                CellScene sc;
                float zmin = 1e9f, zmax = -1e9f;
                for (const NifShape& sh : hm.shapes)
                    for (size_t v = 2; v < sh.positions.size(); v += 3) {
                        zmin = std::min(zmin, sh.positions[v]);
                        zmax = std::max(zmax, sh.positions[v]);
                    }
                std::vector<int> st;
                std::vector<Image> imgs;
                for (const NifShape& sh : hm.shapes) {
                    std::string t = BsaArchive::normalize(sh.diffuse);
                    if (!t.empty() && t.rfind("textures\\", 0) != 0) t = "textures\\" + t;
                    st.push_back(int(sc.textures.size()));
                    sc.textures.push_back(t);
                    Image im;
                    std::vector<uint8_t> b;
                    if (gd.read(t, b)) decodeDds(b.data(), b.size(), im, 1024);
                    imgs.push_back(std::move(im));
                }
                sc.models.push_back(std::move(hm));
                sc.modelKeys.push_back(key);
                sc.shapeTexture.push_back(st);
                sc.modelRig.push_back(-1);
                Placement pl{};
                pl.model = 0;
                for (int k = 0; k < 16; ++k) pl.m[k] = (k % 5 == 0) ? 1.0f : 0.0f;
                pl.radius = 1e6f;
                sc.placements.push_back(pl);
                sc.ambient[0] = sc.ambient[1] = sc.ambient[2] = 0.45f;
                sc.directional[0] = sc.directional[1] = sc.directional[2] = 0.8f;
                sc.directionalDir[0] = 0.3f; sc.directionalDir[1] = 1.0f; sc.directionalDir[2] = 0.5f;
                sc.hasCellLighting = true;
                float zc = zmax - 0.45f * (zmax - zmin < 40 ? zmax - zmin : 30.0f);
                PreviewCamera cam{{0, 38, zc}, 3.14159265f, 0, 40};
                if (wholeBody) cam = PreviewCamera{{0, 75, zmax - 30}, 3.14159265f, 0, 60};  // cara, cuello y pecho
                if (turn != 0) {
                    const float d = cam.pos[1];
                    cam.pos[0] = d * std::sin(turn), cam.pos[1] = d * std::cos(turn), cam.heading += turn;
                }
                std::string png = outDir + "/" + argv[i] + (fg ? "_facegen" : "_defecto") + (anyGesture ? "_gesto" : "") +
                                  (wholeBody ? "_cuerpo" : "") + ".png";
                if (renderPreview(sc, imgs, cam, 640, 640, png)) std::printf("    -> %s\n", png.c_str());
            }
        }
    }
    return 0;
}
