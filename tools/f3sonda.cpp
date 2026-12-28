// f3info sonda <Data> [fps...] [--mesa] [--cabeza 0-2] [--traza]: la abducción de Mothership Zeta (DLC05MZ1), desde el rayo de la baliza hasta que
//   Somah habla y se puede andar. Un jugador como el de las gafas (VrPlayer: choques y altura de android/main.cpp), con
//   la cabeza centrada, descentrada o girada, y a varios fps (72 y 10 si no se piden), con la celda de verdad. Mide en cada
//   paso los pies frente al suelo de la colisión, y al final que esté sobre el suelo, fuera de las paredes y que pueda andar.
//   Mientras lo lleva la cámara de una animación (la mesa de la sonda), que el cuerpo de pie que cuelga de los ojos no se
//   pinte hundido en el suelo. El jugador juega sentado (de serie, como en las gafas) o --depie, y con EyeHeight. Pruebas
//   (--solo lisa | guardar | postura | pausa): guardar y cargar en el rayo, en la mesa y nada más llegar; cambiar de sentado a de
//   pie y al revés en la mesa, también con el ajuste de la pausa; y 10 s de pausa en el rayo y en la mesa. --mesa: solo esa parte (acaba 5 s después de empezar la animación).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "coop_player.h"
#include "f3jugador.h"
#include "world/collision.h"
#include "world/eye_height.h"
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
    EyeHeight height;
    float headY = 1.15f, units = 0, wanted = 0;  // la cabeza de verdad (m), la altura de los ojos y la que pide la animación (z)
    bool seated = true, outside = true;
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
        if (cam < 0 || !idles.playing(P) || !idles.pose(P, skel, t, x)) return cine = moved = false;
        float feet[3];
        w->refPos(P, feet);
        if (!cine || moved) camera.begin(marker, markerYaw, moved ? marker : feet, 0);
        cine = true, moved = false;
        camera.eye(x[size_t(cam)], out);
        wanted = out[2];
        out[2] = camera.stand(out[2], units) + units;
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
            ready = true, outside = false;
        }
        std::memcpy(marker, p, sizeof(marker)), markerYaw = yaw, moved = true;
        if (vr) vr->moved(p, yaw);
    }
    void loadCell(uint32_t cell, const std::string& edid, const float p[3], float yaw) override {
        scene = CellScene(), ready = false, outside = true;
        movePlayer(cell, edid, p, yaw);
    }
    void animSince(uint32_t ref, float s) override { idles.since(ref, s); }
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
        if (ref == P && a.empty()) return idles.forget(P), 0.0f;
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

namespace {

// Una vuelta entera, desde el rayo hasta andar en la celda de Somah
struct Trip {
    float fps = 10;
    const char* head = "";      // paso "cabeza" del jugador de prueba
    bool seated = true, trace = false, table = false;
    std::string test;           // lisa, guardar, postura o pausa
};

struct Span { float lo = 1e9f, hi = -1e9f; void add(float v) { lo = std::min(lo, v), hi = std::max(hi, v); } };

void travel(const EsmFile& esm, const QuestDb& db, const GameData& gd, const Trip& trip) {
    auto F = [&](const char* e) { const Record* r = esm.byEditorId(e); return r ? r->formId : 0u; };
    const uint32_t quest = F("DLC05MZ1"), beacon = F("AlienRadioBeaconREF"), cellMark = F("DLC05PlayerHoldingCellMarker");
    std::printf("a %.0f fps, %s, %s, prueba %s\n", trip.fps, trip.seated ? "sentado" : "de pie", trip.head, trip.test.c_str());
    constexpr float kTarget = 120, kSit = 1.15f, kStand = 1.65f;
    ProbeView v(esm, db, gd);
    v.trace = trip.trace;
    v.seated = trip.seated, v.headY = trip.seated ? kSit : kStand;
    if (!v.start()) { check(false, "empieza la partida"); return; }
    v.w->setQuestStage(quest, 10);
    v.vr = std::make_unique<VrPlayer>(esm, db, *v.w, std::string(trip.head) + ";esperar 900");
    v.vr->scene = [&v] { return v.ready ? &v.scene : nullptr; };
    v.vr->collision = [&v] { return v.ready ? &v.collision : nullptr; };
    v.ready = false, v.outside = true, v.scene = CellScene();
    v.call(0x109E, beacon);
    const float dt = 1 / trip.fps;
    enum { kBefore, kBeam, kTable, kCell };
    int where = kBefore, saves = 0, stops = 0, turns = 0;
    float since = 0, cineTime = 0, idle = 0, freeAt = -1, settle = 0, lying = 0, sunk = 0, off = 0, jump = 0, worst = 0, arrived = -1;
    float beamStart = -1, beamTop = 0, tableEye = 0;
    Span eyesAt[4], feetAt[4];
    std::function<void()> resume;
    float frozen = 0, drift = 0, held[3] = {0, 0, 0};  // lo que se mueve la vista con el mundo parado
    for (; v.t < 320 && freeAt < 0; v.t += dt) {
        // La vista: EyeHeight y la cabeza, y luego los choques; con el mundo parado no anda la escena
        v.units = v.headY * EyeHeight::kUnitsPerMeter + v.height.update(v.headY, dt, v.seated, kTarget);
        if (v.w->frozen()) v.idles.hold(dt);
        else v.vr->frame(v.t, dt);
        v.w->setPlayerCamera(v.cine && !v.moved ? v.camera.base : nullptr, v.camera.yaw);
        v.doors.update(v.scene, dt, &v.collision);
        v.tick(dt);
        if (frozen > 0 && (frozen -= dt) <= 0 && resume) resume(), resume = nullptr;
        float p[3], m[3], eye[3];
        v.w->refPos(P, p);
        const bool led = v.eyes(eye);
        if (led && v.w->frozen()) drift = std::max(drift, std::hypot(eye[0] - held[0], eye[1] - held[1], eye[2] - held[2]));
        else if (led) std::memcpy(held, eye, sizeof(held));
        const int before = where;
        if (v.outside) where = led || where == kBeam ? kBeam : kBefore;
        else if (v.w->refPos(cellMark, m) && std::hypot(m[0] - p[0], m[1] - p[1]) < 200) where = kCell;
        else where = kTable;
        if (where != before) {
            since = cineTime = 0;
            if (where == kCell) arrived = v.t;
            if (where == kBeam) beamStart = v.t;
        }
        if (!v.w->frozen()) since += dt, cineTime += led ? dt : 0, idle += (where == kBeam || (where == kTable && cineTime > 0)) && !led ? dt : 0;
        settle = std::max(0.0f, settle - dt);
        // Los ojos y los pies del cuerpo, frente al suelo de verdad (fuera, el del sitio del que sale)
        float floor = led ? v.camera.base[2] : p[2], z;
        if (!v.outside && v.collision.groundHeight(led ? eye[0] : p[0], led ? eye[1] : p[1], (led ? eye[2] : p[2] + 28), p[2] - 2000, z)) floor = z;
        const float eyeZ = led ? eye[2] : p[2] + v.units, feet = led ? v.camera.base[2] : p[2];
        if (where != kBefore && since > 0.2f) {
            eyesAt[where].add(eyeZ - floor), feetAt[where].add(feet - floor);
            if (std::fabs(feet - floor) > std::fabs(worst)) worst = feet - floor;
            if (led && settle <= 0) off = std::max(off, std::fabs(eyeZ - v.wanted));
        }
        if (where == kBeam) beamTop = std::max(beamTop, eyeZ - floor);
        if (where == kTable && led) tableEye = eyeZ - floor;
        if (led && v.camera.lying) lying += dt;
        else if (led) sunk = std::max(sunk, v.camera.base[2] - (eyeZ - v.units));
        if (trip.table && where == kTable && since > 5) break;
        // Lo que se prueba
        const bool now = !v.w->frozen() && ((where == kBeam && cineTime > 12) || (where == kTable && cineTime > 20) || (where == kCell && since > 0.5f));
        if (trip.test == "guardar" && now && saves <= where - kBeam && v.w->canSave()) {
            ++saves;
            const std::vector<uint8_t> b = v.w->saveGame();
            float was[3], is[3];
            const bool on = v.eyes(was);
            v.idles.forget(P), v.cine = false;
            std::string why;
            if (!check(v.w->loadGame(b, &why), "carga la partida guardada " + std::string(where == kBeam ? "en el rayo" : where == kTable ? "en la mesa" : "al llegar") + why)) return;
            v.vr->frame(v.t, dt), v.tick(dt);
            const bool still = v.eyes(is);
            if (on) {
                const float d = still ? std::hypot(is[0] - was[0], is[1] - was[1], is[2] - was[2]) : 9999;
                char c[120];
                std::snprintf(c, sizeof c, "y la vista sigue por donde iba (a %.1f de donde estaba)", d);
                check(d < 25, c), jump = std::max(jump, d);
            } else check(!still, "y no vuelve a empezar ninguna animación");
        }
        if (trip.test == "postura" && where == kTable && ((turns == 0 && cineTime > 10) || (turns == 1 && cineTime > 20) || (turns == 2 && cineTime > 30) || (turns == 3 && cineTime > 40))) {
            // Se levanta y se sienta: las dos primeras con el ajuste de la pausa; las otras, sin tocar nada
            const bool up = v.headY < 1.4f;
            v.headY = up ? kStand : kSit;
            if (turns < 2) v.seated = !up, v.height.recenter();
            else v.seated = true;
            ++turns, settle = 4;
        }
        if (trip.test == "pausa" && now && where != kCell && stops <= where - kBeam) {
            ++stops, frozen = 10;
            v.w->holdMenu([&](std::function<void()> done) { return resume = std::move(done), true; });
        }
        if (where == kCell && v.heard && v.w->controlsEnabled()) freeAt = v.t;
    }
    char c[240];
    const char* names[] = {"", "rayo", "mesa", "celda"};
    for (int i = kBeam; i <= kCell; ++i)
        if (eyesAt[i].lo < 1e8f) std::printf("        %s: ojos de %.0f a %.0f sobre el suelo, pies de %.1f a %.1f\n", names[i], eyesAt[i].lo, eyesAt[i].hi, feetAt[i].lo, feetAt[i].hi);
    check(where >= kTable, "entra en la nave");
    if (trip.test == "pausa") {
        std::snprintf(c, sizeof c, "en %d pausas de 10 s la vista no se mueve (%.1f)", stops, drift);
        check(stops == 2 && drift < 20, c);
    }
    std::snprintf(c, sizeof c, "los ojos, donde los lleva la animación (a %.1f como mucho); %.1f s tumbado sin cuerpo y, pintado, %.0f bajo el suelo", off, lying, sunk);
    check(off < 8 && sunk < 28 && eyesAt[kTable].lo > 12, c);
    std::snprintf(c, sizeof c, "la animación dura lo que la escena (%.1f s de pie a medias)", idle);
    check(idle < 1.5f, c);
    std::snprintf(c, sizeof c, "el rayo lo sube (%.0f unidades)", beamTop);
    check(beamTop > 2800, c);
    if (trip.table) return;
    check(freeAt > 0, "llega a la celda de Somah y se puede andar" + (freeAt > 0 ? " a los " + std::to_string(int(freeAt)) + " s" : std::string()));
    std::snprintf(c, sizeof c, "los pies, siempre en el suelo (lo peor: %.1f)", worst);
    check(std::fabs(worst) < 30, c);
    if (freeAt < 0) return;
    // Andar: desde donde ha quedado, en ocho direcciones, con los choques de las gafas
    float p[3], z, best = 0;
    v.w->refPos(P, p);
    for (int k = 0; k < 8; ++k) {
        float q[3] = {p[0], p[1], p[2]}, vel = 0;
        for (float s = 0; s < 1; s += dt) v.collision.move(q, std::sin(k * 0.7854f) * 150 * dt, std::cos(k * 0.7854f) * 150 * dt, vel, dt);
        best = std::max(best, std::hypot(q[0] - p[0], q[1] - p[1]));
    }
    std::snprintf(c, sizeof c, "sobre el suelo de la celda, los ojos a %.0f, y con sitio para andar (%.0f, %.0f, %.0f; %.0f en un segundo)", v.units, p[0], p[1], p[2], best);
    check(v.collision.groundHeight(p[0], p[1], p[2] + 28, p[2] - 28, z) && std::fabs(p[2] - z) < 3 && std::fabs(v.units - kTarget) < 8 && best > 90, c);
}

}  // namespace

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
    std::vector<std::string> tests = {"lisa", "guardar", "postura", "pausa"};
    Trip trip;
    int only = -1;  // --cabeza 0-2: solo una (a 72 fps tarda casi un minuto cada una)
    for (int i = 3; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--traza") trip.trace = true;
        else if (a == "--mesa") trip.table = true;
        else if (a == "--depie") trip.seated = false;
        else if (a == "--cabeza" && i + 1 < argc) only = std::atoi(argv[++i]);
        else if (a == "--solo" && i + 1 < argc) tests = {argv[++i]};
        else if (std::atof(argv[i]) >= 5) rates.push_back(float(std::atof(argv[i])));
        else return std::fprintf(stderr, "no entiendo %s\n", argv[i]), 2;
    }
    if (rates.empty()) rates = {72, 10};
    // x y z de la cabeza en la zona de juego (m) y su giro: en el centro, descentrada y girada, y al otro lado
    const char* heads[] = {"cabeza 0 0 0", "cabeza 0.9 -0.7 130", "cabeza -1.2 0.8 -75"};
    for (float fps : rates)
        for (int h = 0; h < 3; ++h)
            for (const std::string& test : tests) {
                if (only >= 0 && only != h) continue;
                trip.fps = fps, trip.head = heads[h], trip.test = test;
                travel(esm, db, gd, trip);
            }
    std::printf("%d mal\n", failures);
    return failures ? 1 : 0;
}
