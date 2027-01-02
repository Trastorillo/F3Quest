// f3info animaciones <Data> [filtro de EditorID, DLC05 si no se pide] [--detalle] [--objetos]: inventario de lo que se mueve en un DLC (o
//   en lo que lleve ese filtro). De cada personaje y criatura, que su reposo exista y mueva huesos de su esqueleto (si no, se
//   queda como una estatua o con los brazos en cruz); de cada animación suelta (IDLE), que el fichero exista, se lea y mueva los
//   huesos de quien la usa; de cada objeto, las secuencias de su modelo que no se leen o no mueven nada.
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
#include "world/actor.h"
#include "world/cell.h"
#include "world/combat_anim.h"
#include "world/door_anim.h"
#include "world/furniture.h"
#include "world/idle.h"

using namespace f3;

bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);  // f3info.cpp

namespace {

std::string low(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}

std::string modl(const EsmFile& esm, const Record& r) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (esm.subRecords(r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("MODL")) {
                const char* p = reinterpret_cast<const char*>(s.data);
                std::string k = BsaArchive::normalize(std::string(p, strnlen(p, s.size)));
                return k.rfind("meshes\\", 0) == 0 ? k : "meshes\\" + k;
            }
    return {};
}

struct Moves { int tracks = 0, lost = 0; float turn = 0, slide = 0; std::string lostNames; };

// Cuánto mueve una animación los huesos de un esqueleto: pistas sin hueso, y lo más que gira y se desplaza alguno
Moves moves(const NifModel& skel, const KfAnim& a) {
    Moves m;
    std::set<std::string> bones;
    for (const NifNode& n : skel.nodes) bones.insert(low(n.name));
    std::map<std::string, KfKey> first, now;
    a.sample(0, first);
    for (const auto& [bone, k] : first) {
        ++m.tracks;
        if (!bones.count(low(bone))) ++m.lost, m.lostNames += " " + bone;
    }
    for (int i = 1; i <= 16; ++i) {
        a.sample(a.duration * float(i) / 16, now);
        for (const auto& [bone, k] : now) {
            const auto f = first.find(bone);
            if (f == first.end() || !bones.count(low(bone))) continue;
            float d = 0;
            for (int c = 0; c < 4; ++c) d += k.q[c] * f->second.q[c];
            if (k.hasR) m.turn = std::max(m.turn, 2 * std::acos(std::min(1.0f, std::fabs(d))) * 57.3f);
            if (k.hasT) m.slide = std::max(m.slide, std::hypot(k.t[0] - f->second.t[0], k.t[1] - f->second.t[1], k.t[2] - f->second.t[2]));
        }
    }
    return m;
}

// Los PlayGroup de los guiones (por su texto): a qué objeto, y si su modelo trae esa secuencia y se le ve hacerla en la celda
int scriptGroups(const EsmFile& esm, const GameData& gd, const std::string& filter, bool detail) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch, buf;
    std::map<uint32_t, std::vector<const Record*>> owners;  // guion -> objetos que lo llevan
    std::set<uint32_t> placed;
    std::map<uint32_t, std::set<std::string>> cells;  // objeto -> celdas interiores en las que está
    std::map<std::string, const Record*> named;             // referencias por EditorID, en minúsculas -> objeto
    for (const Record& r : esm.records()) {
        const bool ref = r.type == fourcc("REFR") || r.type == fourcc("ACHR") || r.type == fourcc("ACRE");
        if (!esm.subRecords(r, subs, scratch)) continue;
        const std::string id = ref ? low(esm.editorId(r)) : std::string();
        for (const SubRecord& s : subs) {
            uint32_t v = 0;
            if (s.size >= 4) std::memcpy(&v, s.data, 4);
            if (!ref && s.type == fourcc("SCRI")) owners[v].push_back(&r);
            if (ref && s.type == fourcc("NAME")) {
                placed.insert(v);
                if (const Record* c = esm.cellOf(r); c && !esm.worldOf(*c)) cells[v].insert(esm.editorId(*c));
                if (!id.empty()) named[id] = esm.byFormId(v);
            }
        }
    }
    struct Use { std::string scripts, says, group; uint32_t base = 0; int n = 0; bool moves = false, bad = false; };
    std::map<std::string, Use> uses;  // por objeto y grupo
    int unknown = 0, gestures = 0, lost = 0;
    for (const Record& r : esm.records()) {
        const std::string id = esm.editorId(r);
        if (r.type == fourcc("SCPT") && low(id).find(filter) == std::string::npos) continue;
        std::vector<SubRecord> rs;
        std::vector<uint8_t> hold;
        if (!esm.subRecords(r, rs, hold)) continue;
        for (const SubRecord& s : rs) {
            if (s.type != fourcc("SCTX")) continue;
            const std::string text = low(std::string(reinterpret_cast<const char*>(s.data), s.size));
            for (size_t at = 0; at < text.size();) {
                size_t end = text.find_first_of("\r\n", at);
                if (end == std::string::npos) end = text.size();
                std::string line = text.substr(at, text.find(';', at) < end ? text.find(';', at) - at : end - at);
                at = end + 1;
                if (const size_t play = line.find("playidle "); play != std::string::npos && (r.type != fourcc("SCPT") ? line.find(filter) != std::string::npos : true)) {
                    const size_t a = line.find_first_not_of(' ', play + 9), b = a == std::string::npos ? a : line.find_first_of(" \t", a);
                    const std::string idle = a == std::string::npos ? "" : line.substr(a, b == std::string::npos ? b : b - a);
                    IdlePlayer one;
                    one.init(&esm, &gd);
                    ++gestures;
                    if (one.play(1, idle, 0) <= 0) ++lost, std::printf("  MAL   el gesto %s de %s no se carga\n", idle.c_str(), id.c_str());
                }
                const size_t call = line.find("playgroup ");
                if (call == std::string::npos) continue;
                size_t a = line.find_first_not_of(' ', call + 10), b = a == std::string::npos ? a : line.find_first_of(" \t", a);
                if (a == std::string::npos) continue;
                const std::string group = line.substr(a, b == std::string::npos ? b : b - a);
                std::vector<const Record*> bases;
                std::string who;
                if (call && line[call - 1] == '.') {
                    const size_t from = line.find_last_of(" \t(", call - 1);
                    who = line.substr(from == std::string::npos ? 0 : from + 1, call - 1 - (from == std::string::npos ? 0 : from + 1));
                    if (const auto n = named.find(who); n != named.end() && n->second) bases = {n->second};
                }
                if (who.empty() || who == "myself")
                    for (const Record* o : owners[r.formId])
                        if (placed.count(o->formId)) bases.push_back(o);
                if (r.type != fourcc("SCPT") && who.find(filter) == std::string::npos) continue;
                if (bases.empty()) { ++unknown; if (detail) std::printf("        sin saber a quién: %s: %s\n", id.c_str(), line.c_str()); continue; }
                for (const Record* base : bases) {
                    const std::string path = modl(esm, *base);
                    const char type[5] = {char(base->type), char(base->type >> 8), char(base->type >> 16), char(base->type >> 24), 0};
                    Use& u = uses[esm.editorId(*base) + " " + type + " " + group];
                    if (u.n++ == 0) {
                        u.base = base->formId, u.group = group;
                        NifSequences q;
                        if (path.empty() || !gd.read(path, buf)) u.says = "sin modelo";
                        else {
                            loadNifSequences(buf.data(), buf.size(), q);
                            const NifSequence* any = q.findAny(group);
                            if (!any) u.says = "su modelo no trae esa secuencia (en el original tampoco se mueve)";
                            else if (!q.find(group)) u.says = "solo luces y materiales";
                            else u.says = "mueve", u.moves = true;
                            if (any) {
                                char t[40];
                                std::snprintf(t, sizeof t, ", %.1f s", any->anim.duration), u.says += t;
                            }
                        }
                        u.says += " " + path;
                    }
                    if (u.scripts.find(id) == std::string::npos) u.scripts += " " + id;
                }
            }
        }
    }
    // Y en su celda, montada como en las gafas: que se le vea hacerla, y que no se deje de pintar por salirse de la esfera con
    // la que se mira si está a la vista
    std::map<std::string, std::vector<Use*>> byCell;
    for (auto& [what, u] : uses)
        if (u.moves && cells.count(u.base)) byCell[*cells[u.base].begin()].push_back(&u);
    for (auto& [cell, list] : byCell) {
        CellScene sc;
        if (!buildCell(esm, gd, cell, sc)) { std::printf("  la celda %s no se monta\n", cell.c_str()); continue; }
        for (Use* u : list)
            for (size_t i = 0; i < sc.placements.size(); ++i) {
                const Placement& p = sc.placements[i];
                if (p.baseId != u->base || p.model < 0) continue;
                DoorAnimator anim;
                const float d = anim.playSequence(sc, int(i), u->group.c_str());
                if (d < 0) { u->bad = true, u->says = "NO SE MUEVE en " + cell + "; " + u->says; break; }
                float out = 0;
                const NifModel& m = sc.models[size_t(p.model)];
                const float step = std::max(0.02f, std::min(d, 60.0f) / 40);
                for (int k = 0; k <= 41; ++k, anim.update(sc, step)) {
                    const std::vector<NifXform>* at = anim.shapeDeltas(int(i));
                    for (size_t g = 0; at && g < m.shapes.size() && g < at->size(); ++g) {
                        if ((*at)[g].s == 0) continue;  // escondida (hideShapes)
                        for (size_t v = 0; v + 2 < m.shapes[g].positions.size(); v += 3 * 7) {
                            float a[3], w[3];
                            const float* q = &m.shapes[g].positions[v];
                            const NifXform& x = (*at)[g];
                            for (int c = 0; c < 3; ++c) a[c] = x.s * (x.r[c * 3] * q[0] + x.r[c * 3 + 1] * q[1] + x.r[c * 3 + 2] * q[2]) + x.t[c];
                            for (int c = 0; c < 3; ++c) w[c] = p.m[c] * a[0] + p.m[4 + c] * a[1] + p.m[8 + c] * a[2] + p.m[12 + c] - p.center[c];
                            out = std::max(out, std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]));
                        }
                    }
                }
                if (out > p.radius * 1.2f + 20) {
                    char t[120];
                    std::snprintf(t, sizeof t, "SE SALE de su esfera (llega a %.0f, radio %.0f); ", out, p.radius);
                    u->bad = true, u->says = t + u->says;
                }
                break;
            }
    }
    std::printf("PlayGroup de los guiones\n");
    std::printf("  %d gestos de guion (PlayIdle), %d sin cargar\n", gestures, lost);
    int bad = lost;
    for (const auto& [what, u] : uses) {
        bad += u.bad;
        if (u.bad || detail) std::printf("  %s %s: %s [%s]\n", u.bad ? "MAL  " : "bien ", what.c_str(), u.says.c_str(), u.scripts.c_str());
    }
    std::printf("  %d objetos y grupos, %d órdenes a una variable\n", int(uses.size()), unknown);
    return bad;
}

}  // namespace

int animacionesCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    std::string filter = "dlc05";
    bool detail = false, objects = false;  // --objetos: solo las secuencias de los modelos
    for (int i = 3; i < argc; ++i)
        if (std::string(argv[i]) == "--detalle") detail = true;
        else if (std::string(argv[i]) == "--objetos") objects = true;
        else filter = low(argv[i]);
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    int bad = 0;
    ActorBuilder builder(esm, gd);
    std::set<uint32_t> placed;  // lo que está puesto en alguna celda: lo demás son restos del desarrollo
    for (const Record& r : esm.records()) {
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        if ((r.type != fourcc("REFR") && r.type != fourcc("ACHR") && r.type != fourcc("ACRE")) || !esm.subRecords(r, subs, scratch)) continue;
        for (const SubRecord& s : subs)
            if (s.type == fourcc("NAME") && s.size >= 4) { uint32_t v; std::memcpy(&v, s.data, 4); placed.insert(v); }
    }
    std::vector<uint8_t> buf;

    // Personajes y criaturas, por esqueleto y reposo
    struct Kind { std::string first; int n = 0; Moves m; bool anim = false; float s = 0; };
    std::map<std::pair<std::string, const KfAnim*>, Kind> kinds;
    for (const Record& r : esm.records()) {
        const bool crea = r.type == fourcc("CREA");
        if (objects || (!crea && r.type != fourcc("NPC_"))) continue;
        const std::string id = esm.editorId(r);
        if (low(id).find(filter) == std::string::npos) continue;
        NifModel m;
        std::string key, why;
        float scale;
        ActorRig rig;
        if (!(crea ? builder.buildCreature(r, m, key, scale, rig, &why) : builder.build(r, m, key, scale, rig, &why))) {
            const bool used = placed.count(r.formId) != 0;
            bad += used;
            if (used || detail) std::printf("  %s %s no se monta: %s%s\n", used ? "MAL  " : "aviso", id.c_str(), why.c_str(), used ? "" : " (no está puesto en ningún sitio)");
            continue;
        }
        Kind& k = kinds[{low(crea ? modl(esm, r) : "persona"), rig.anim.get()}];
        if (!k.n++) {
            k.first = id;
            k.anim = rig.anim != nullptr;
            if (rig.anim) k.m = moves(*rig.skeleton, *rig.anim), k.s = rig.anim->duration;
        }
        if (detail) std::printf("        %s: %s\n", id.c_str(), key.c_str());
    }
    std::printf("personajes y criaturas\n");
    for (const auto& [key, k] : kinds) {
        const bool ok = k.anim;  // las torretas traen un reposo sin movimiento
        bad += !ok;
        std::printf("  %s %-60s %3d (%s): reposo %.1f s, %d pistas (%d sin hueso), gira %.0f, mueve %.1f\n", ok ? "bien " : "MAL  ",
                    key.first.c_str(), k.n, k.first.c_str(), k.s, k.m.tracks, k.m.lost, k.m.turn, k.m.slide);
    }

    // Andar, correr, atacar y morir de cada criatura
    std::printf("andar y pelear de las criaturas\n");
    CombatAnimLibrary library(gd);
    std::set<std::string> folders;
    for (const auto& [key, k] : kinds) {
        const size_t cut = key.first.find_last_of('\\');
        if (key.first == "persona" || cut == std::string::npos || !folders.insert(key.first.substr(0, cut + 1)).second || key.first.find("creatures\\") == std::string::npos) continue;
        const auto set = library.creatureSet(key.first.substr(0, cut + 1), nullptr);
        // Sin andar, teniendo ficheros de andar: se desliza como una estatua
        std::string has;
        for (const std::string& f : gd.list(key.first.substr(0, cut + 1), ".kf"))
            if (f.find("\\hurt\\") == std::string::npos && f.find("sneak") == std::string::npos && f.find("forward") != std::string::npos && f.find("attack") == std::string::npos)
                has += " " + f.substr(cut + 1);
        const bool slides = !(set && set->walk) && !has.empty();
        bad += slides;
        std::printf("  %s %s: andar %s, correr %s, golpe %s, ataques %zu, muertes %zu%s%s\n", slides ? "MAL  " : "bien ", key.first.substr(0, cut).c_str(), set && set->walk ? "sí" : "NO",
                    set && set->run ? "sí" : "NO", set && set->hit ? "sí" : "NO", set ? set->attacks.size() : 0, set ? set->deaths.size() : 0,
                    slides ? "; se desliza, y tiene" : "", slides ? has.c_str() : "");
    }

    // Animaciones sueltas
    std::map<std::string, std::unique_ptr<NifModel>> skeletons;
    auto skeletonOf = [&](std::string path) -> const NifModel* {
        if (path.find("characters\\") != std::string::npos) path = "meshes\\characters\\_male\\x";
        for (;;) {
            const size_t cut = path.find_last_of('\\');
            if (cut == std::string::npos) return nullptr;
            path.resize(cut);
            auto& s = skeletons[path];
            if (!s) {
                s = std::make_unique<NifModel>();
                if (gd.read(path + "\\skeleton.nif", buf)) loadNif(buf.data(), buf.size(), *s);
            }
            if (!s->nodes.empty()) return s.get();
        }
    };
    std::printf("animaciones sueltas\n");
    int idles = 0;
    for (const Record& r : esm.records()) {
        if (objects || r.type != fourcc("IDLE")) continue;
        const std::string id = esm.editorId(r), path = modl(esm, r);
        if (path.empty() || path.size() < 3 || path.compare(path.size() - 3, 3, ".kf")) continue;
        if (low(id).find(filter) == std::string::npos && path.find(filter) == std::string::npos) continue;
        ++idles;
        KfAnim a;
        std::string why;
        if (!gd.read(path, buf)) why = "no está el fichero";
        else if (std::string e; !loadKf(buf.data(), buf.size(), a, &e)) why = "no se lee: " + e;
        else if (a.duration <= 0) why = "dura cero";
        Moves m;
        if (const NifModel* skel = skeletonOf(path); why.empty()) {
            if (!skel) why = "sin esqueleto";
            else m = moves(*skel, a);
            if (skel && m.lost * 2 > m.tracks) why = "la mayoría de sus pistas no tienen hueso:" + m.lostNames;
            else if (skel && !m.tracks) why = "sin pistas";
        }
        if (!why.empty()) ++bad;
        if (!why.empty() || detail)
            std::printf("  %s %s (%s)%s%s: %.1f s, %d pistas (%d sin hueso:%s), gira %.0f, mueve %.0f\n", why.empty() ? "bien " : "MAL  ", id.c_str(), path.c_str(),
                        why.empty() ? "" : ": ", why.c_str(), a.duration, m.tracks, m.lost, m.lostNames.c_str(), m.turn, m.slide);
    }
    std::printf("  %d animaciones\n", idles);

    // Objetos: las secuencias de sus modelos
    std::printf("objetos\n");
    std::map<std::string, std::string> models;
    for (const Record& r : esm.records()) {
        if (r.type == fourcc("IDLE") || r.type == fourcc("CREA") || r.type == fourcc("NPC_") || r.type == fourcc("RACE")) continue;
        const std::string id = esm.editorId(r);
        if (low(id).find(filter) == std::string::npos) continue;
        if (const std::string p = modl(esm, r); p.size() > 4 && !p.compare(p.size() - 4, 4, ".nif")) models.emplace(p, id);
    }
    int moving = 0;
    for (const auto& [path, id] : models) {
        if (!gd.read(path, buf)) {
            const Record* r = esm.byEditorId(id);
            const bool used = r && placed.count(r->formId);
            bad += used;
            if (used || detail) std::printf("  %s %s (%s): no está el modelo%s\n", used ? "MAL  " : "aviso", id.c_str(), path.c_str(), used ? "" : " (no está puesto en ningún sitio)");
            continue;
        }
        const std::string raw(buf.begin(), buf.end());
        NifSequences q;
        std::string e;
        const bool read = loadNifSequences(buf.data(), buf.size(), q, &e);
        const bool has = raw.find("NiControllerSequence") != std::string::npos;
        if (!has) continue;
        ++moving;
        if (!read || q.sequences.empty() + q.still.empty() == 2) std::printf("  MAL   %s (%s): trae secuencias y no se leen %s\n", id.c_str(), path.c_str(), e.c_str()), ++bad;
        if (detail) {
            std::printf("        %s (%s):", id.c_str(), path.c_str());
            for (const NifSequence& s : q.sequences) std::printf(" %s %.1f s%s", s.name.c_str(), s.anim.duration, s.anim.cycle == 0 ? " en bucle" : "");
            for (const NifSequence& s : q.still) std::printf(" (%s %.1f s, sin nodos)", s.name.c_str(), s.anim.duration);
            std::printf("\n");
            for (const NifSequence& s : q.sequences)  // lo que se esconde y se enseña
                for (const KfVis& v : s.anim.vis) {
                    std::printf("          ve %s %s:", s.name.c_str(), v.node.c_str());
                    for (size_t k = 0; k < v.times.size(); ++k) std::printf(" %.2f=%d", v.times[k] - s.anim.start, int(v.values[k]));
                    std::printf("\n");
                }
        }
    }
    std::printf("  %d modelos, %d con secuencias\n", int(models.size()), moving);
    bad += scriptGroups(esm, gd, filter, detail);
    std::printf("%d mal\n", bad);
    return bad ? 1 : 0;
}
