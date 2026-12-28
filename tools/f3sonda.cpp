// f3info sonda <Data> [fps...] [--mesa] [--cabeza 0-2] [--traza]: la abducción de Mothership Zeta (DLC05MZ1), desde el rayo de la baliza hasta que
//   Somah habla y se puede andar. Un jugador como el de las gafas (VrPlayer: choques y altura de android/main.cpp), con
//   la cabeza centrada, descentrada o girada, y a varios fps (72 y 10 si no se piden), con la celda de verdad. Mide en cada
//   paso los pies frente al suelo de la colisión, y al final que esté sobre el suelo, fuera de las paredes y que pueda andar.
//   Mientras lo lleva la cámara de una animación (la mesa de la sonda), que el cuerpo de pie que cuelga de los ojos no se
//   pinte hundido en el suelo. --mesa: solo esa parte (acaba 5 s después de empezar la animación).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "coop_player.h"
#include "f3jugador.h"
#include "world/collision.h"
#include "world/door_anim.h"
#include "world/furniture.h"
#include "world/idle.h"

namespace {

struct ProbeView : Player {
    const GameData& gd;
    CellScene scene;
    CollisionWorld collision;
    DoorAnimator doors;
    IdlePlayer idles;
    bool ready = false, trace = false, heard = false;
    float t = 0;
    std::unique_ptr<VrPlayer> vr;
    NifModel skel;        // el de primera persona, con la cámara
    PlayerCamera camera;  // como updateCine en android/main.cpp
    bool cine = false, moved = false;
    float marker[3] = {0, 0, 0}, markerYaw = 0;
    std::vector<std::string> notes;

    ProbeView(const EsmFile& e, const QuestDb& db, const GameData& g) : Player(e, db, "Sonda"), gd(g) { 
        idles.init(&esm, &gd);
        std::vector<uint8_t> buf;
        if (!gd.read("meshes\\characters\\_1stperson\\skeleton.nif", buf) || !loadNif(buf.data(), buf.size(), skel)) std::printf("falta el esqueleto de primera persona\n");
    }
    // Los ojos, si ahora los lleva una animación
    bool eyes(float out[3]) {
        std::vector<NifXform> x;
        const int cam = skel.findNode("Camera1st");
        if (!ready || cam < 0 || !idles.playing(P) || !idles.pose(P, skel, t, x)) return cine = moved = false;
        float feet[3];
        w->refPos(P, feet);
        if (!cine || moved) camera.begin(marker, markerYaw, moved ? marker : feet, 0);
        cine = true, moved = false;
        camera.eye(x[size_t(cam)], out);
        return true;
    }
    void note(const std::string& s) {
        if (trace) std::printf("  [%6.2f] %s\n", t, s.c_str());
    }
    void log(const std::string& s) override { note(s); }
    int at(uint32_t ref) const {
        for (size_t i = 0; i < scene.placements.size(); ++i)
            if (scene.placements[i].refId == ref) return int(i);
        return -1;
    }
    void movePlayer(uint32_t cell, const std::string& edid, const float p[3], float yaw) override {
        const Record* c = esm.byFormId(cell);
        char b[200];
        std::snprintf(b, sizeof b, "jugador -> %s (%.1f, %.1f, %.1f)", edid.c_str(), p[0], p[1], p[2]);
        note(b);
        if (c && !esm.worldOf(*c) && edid != scene.cellEditorId) {
            scene = CellScene(), collision = CollisionWorld(), doors = DoorAnimator();
            std::string err;
            if (!buildCell(esm, gd, edid, scene, &err)) std::printf("celda %s: %s\n", edid.c_str(), err.c_str());
            collision.build(scene);
            placeActorsOnGround(scene, collision);
            collision.setActors(scene);
            ready = true;
        }
        std::memcpy(marker, p, sizeof(marker)), markerYaw = yaw, moved = true;
        if (vr) vr->moved(p, yaw);
    }
    void enableRef(uint32_t ref, bool on) override {
        const int i = at(ref);
        if (i < 0) return;
        Placement& p = scene.placements[size_t(i)];
        p.hidden = p.disabled = !on;
        if (p.actor) collision.setActors(scene);
        else collision.setEnabled(i, on);
    }
    void moveRef(uint32_t ref, const float to[3], const float* rot) override {
        const int i = at(ref);
        if (i < 0) return;
        const float none[3] = {0, 0, 0};
        movePlacement(scene.placements[size_t(i)], to, rot ? rot : none);
        collision.setActors(scene);
    }
    float animGroup(uint32_t ref, int group, float since) override {
        const int i = at(ref);
        float d = i < 0 ? modelGroupTime(esm, gd, w->baseOf(ref), group) : doors.playGroup(scene, i, group, since, &collision);
        char b[120];
        std::snprintf(b, sizeof b, "PlayGroup %08X %d: %.2f s%s", ref, group, d, i < 0 ? " (sin colocación)" : "");
        note(b);
        return d;
    }
    int restGroup(uint32_t base) override { return modelRestGroup(esm, gd, base); }
    float playAnim(uint32_t ref, const std::string& a) override {
        const float d = idles.play(ref, a, t);
        char b[200];
        std::snprintf(b, sizeof b, "%s anima %s: %.1f s", w->editorIdOf(ref).c_str(), a.c_str(), d);
        note(b);
        return d;
    }
    float sit(uint32_t ref, SitPhase phase, const SeatClips& c) override {
        if (ref == P && vr) vr->sat(phase), note("el jugador se sienta o se levanta");
        return ref == P ? 0 : idles.sit(ref, phase, c, t);
    }
    bool furnitureMarks(uint32_t base, std::vector<FurnitureMarker>& out) override { return f3::furnitureMarks(esm, gd, base, out); }
    float speak(const SpeechLine& l) override {
        note(w->editorIdOf(l.speaker) + ": " + l.text.substr(0, 60));
        heard = heard || w->editorIdOf(l.speaker) == "DLC05SomahREF";
        return 1.5f;
    }
};

}  // namespace

// f3info sonda <Data> --camara IDLE...: por dónde va la cámara del jugador (nodo Camera1st) en una animación suya
static int cameraPath(int argc, char** argv, const EsmFile& esm, const GameData& gd) {
    std::vector<uint8_t> buf;
    NifModel skel;
    if (!gd.read("meshes\\characters\\_1stperson\\skeleton.nif", buf) || !loadNif(buf.data(), buf.size(), skel)) return 1;
    const int cam = skel.findNode("Camera1st");
    for (int n = cam; n >= 0; n = skel.nodes[size_t(n)].parent)
        std::printf("nodo %s (%.1f %.1f %.1f)\n", skel.nodes[size_t(n)].name.c_str(), skel.nodes[size_t(n)].local.t[0], skel.nodes[size_t(n)].local.t[1], skel.nodes[size_t(n)].local.t[2]);
    for (int i = 4; i < argc; ++i) {
        IdlePlayer idles;
        idles.init(&esm, &gd);
        const float d = idles.play(P, argv[i], 0);
        std::printf("%s: %.1f s\n", argv[i], d);
        std::string path = argv[i];
        if (const Record* r = esm.byEditorId(argv[i])) {
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            esm.subRecords(*r, subs, scratch);
            for (const SubRecord& s : subs)
                if (s.type == fourcc("MODL")) path = BsaArchive::normalize("meshes\\" + std::string(reinterpret_cast<const char*>(s.data)));
        }
        KfAnim a;
        if (gd.read(path, buf) && loadKf(buf.data(), buf.size(), a)) {
            for (const KfTrack& k : a.tracks) std::printf(" %s", k.node.c_str());
            std::printf("\n");
            for (const auto& [at, mark] : a.textKeys) std::printf("  marca %.2f %s\n", at, mark.c_str());
        }
        for (float t = 0; t < d; t += std::max(0.5f, d / 30)) {
            std::vector<NifXform> w;
            if (!idles.pose(P, skel, t, w)) break;
            const NifXform& x = w[size_t(cam)];
            std::printf("  %5.1f s: (%.1f %.1f %.1f) mira (%.2f %.2f %.2f) arriba (%.2f %.2f %.2f)\n", t, x.t[0], x.t[1], x.t[2], x.r[1], x.r[4], x.r[7], x.r[2], x.r[5], x.r[8]);
        }
    }
    return 0;
}

int sondaCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    EsmFile esm;
    GameData gd;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err) || !openGameData(esm, argv[2], gd, &err)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return 1;
    }
    if (argc > 4 && std::string(argv[3]) == "--camara") return cameraPath(argc, argv, esm, gd);
    std::vector<float> rates;
    bool trace = false, table = false;
    int only = -1;  // --cabeza 0-2: solo una (a 72 fps tarda casi un minuto cada una)
    for (int i = 3; i < argc; ++i)
        if (std::string(argv[i]) == "--traza") trace = true;
        else if (std::string(argv[i]) == "--mesa") table = true;
        else if (std::string(argv[i]) == "--cabeza" && i + 1 < argc) only = std::atoi(argv[++i]);
        else if (std::atof(argv[i]) >= 5) rates.push_back(float(std::atof(argv[i])));
        else return std::fprintf(stderr, "no entiendo %s\n", argv[i]), 2;
    if (rates.empty()) rates = {72, 10};
    auto F = [&](const char* e) { const Record* r = esm.byEditorId(e); return r ? r->formId : 0u; };
    const uint32_t quest = F("DLC05MZ1"), beacon = F("AlienRadioBeaconREF"), cellMark = F("DLC05PlayerHoldingCellMarker");
    struct Head { const char* name; const char* steps; };
    // x y z de la cabeza en la zona de juego (m) y su giro
    const Head heads[] = {{"en el centro", "cabeza 0 0 0"}, {"descentrada y girada", "cabeza 0.9 -0.7 130"}, {"al otro lado", "cabeza -1.2 0.8 -75"}};
    for (float fps : rates)
        for (const Head& head : heads) {
            if (only >= 0 && &head != &heads[only]) continue;
            std::printf("a %.0f fps, la cabeza %s\n", fps, head.name);
            ProbeView v(esm, db, gd);
            v.trace = trace;
            if (!v.start()) { check(false, "empieza la partida"); continue; }
            v.w->setQuestStage(quest, 10);
            v.vr = std::make_unique<VrPlayer>(esm, db, *v.w, std::string(head.steps) + ";esperar 900");
            v.vr->scene = [&v] { return v.ready ? &v.scene : nullptr; };
            v.vr->collision = [&v] { return v.ready ? &v.collision : nullptr; };
            v.ready = false, v.scene = CellScene();
            v.call(0x109E, beacon);
            const float dt = 1 / fps;
            float worst = 0, worstAt = 0, inScene[3] = {0, 0, 0};
            bool there = false, holding = false, spoke = false;
            float freeAt = -1, cineFrom = -1, lying = 0, sunk = 0, eyeLow = 1e9f;
            std::string was;
            for (; v.t < 260 && freeAt < 0; v.t += dt) {
                if (table && cineFrom >= 0 && v.t > cineFrom + 5) break;
                v.vr->frame(v.t, dt);
                v.doors.update(v.scene, dt, &v.collision);
                v.tick(dt);
                if (!v.ready) continue;
                float p[3], m[3], z;
                v.w->refPos(P, p);
                there = true;
                if (float eye[3]; v.eyes(eye)) {
                    if (cineFrom < 0) cineFrom = v.t;
                    if (float under; v.collision.groundHeight(eye[0], eye[1], eye[2], eye[2] - 2000, under)) eyeLow = std::min(eyeLow, eye[2] - under);
                    // Los pies del cuerpo de pie, colgado de esos ojos (118 es la altura de la cámara del juego)
                    if (v.camera.lying) lying += dt;
                    else sunk = std::max(sunk, v.camera.base[2] - (eye[2] - 118));
                }
                if (v.w->refPos(cellMark, m) && std::hypot(m[0] - p[0], m[1] - p[1]) < 200) holding = true;
                const bool floor = v.collision.groundHeight(p[0], p[1], p[2] + 28, p[2] - 2000, z);
                const float off = floor ? p[2] - z : -9999;
                if (std::fabs(off) > std::fabs(worst)) worst = off, worstAt = v.t;
                char b[160];
                std::snprintf(b, sizeof b, "pies %.0f sobre el suelo%s", off, v.collision.roomToWalk(p) ? "" : ", encajado");
                if (trace && b != was) {
                    was = b;
                    std::printf("  [%6.2f] (%.1f, %.1f, %.1f) %s\n", v.t, p[0], p[1], p[2], b);
                }
                if (!holding) std::memcpy(inScene, p, sizeof(p));
                if (holding && v.heard && v.w->controlsEnabled()) freeAt = v.t;
            }
            check(there, "entra en la nave");
            char c[160];
            std::snprintf(c, sizeof c, "en la mesa no se pinta el cuerpo hundido (ojos a %.0f del suelo, %.1f s tumbado sin cuerpo; pintado, %.0f bajo el suelo)", eyeLow, lying, sunk);
            check(cineFrom >= 0 && sunk < 28, c);
            if (table) continue;
            check(holding, "llega a la celda de Somah");
            check(freeAt > 0, "y se puede andar" + (freeAt > 0 ? " a los " + std::to_string(int(freeAt)) + " s" : std::string()));
            char b[120];
            std::snprintf(b, sizeof b, "siempre sobre el suelo (lo peor: %.1f, a los %.1f s)", worst, worstAt);
            check(std::fabs(worst) < 30, b);
            if (freeAt < 0) continue;
            // Andar: desde donde ha quedado, en ocho direcciones, con los choques de las gafas
            float p[3], z;
            v.w->refPos(P, p);
            float best = 0;
            for (int k = 0; k < 8; ++k) {
                float q[3] = {p[0], p[1], p[2]}, vel = 0;
                for (float s = 0; s < 1; s += dt) v.collision.move(q, std::sin(k * 0.7854f) * 150 * dt, std::cos(k * 0.7854f) * 150 * dt, vel, dt);
                best = std::max(best, std::hypot(q[0] - p[0], q[1] - p[1]));
            }
            std::snprintf(b, sizeof b, "sobre el suelo de la celda y con sitio para andar (%.0f, %.0f, %.0f; %.0f en un segundo)", p[0], p[1], p[2], best);
            check(v.collision.groundHeight(p[0], p[1], p[2] + 28, p[2] - 28, z) && std::fabs(p[2] - z) < 3 && best > 90, b);
        }
    std::printf("%d mal\n", failures);
    return failures ? 1 : 0;
}
