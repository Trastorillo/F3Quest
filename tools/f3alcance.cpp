// f3info alcance <Data> <mundo|celda interior> <referencia>...
// Si el jugador puede ponerse donde alcance a usar cada una (EditorID o formID): prueba los sitios con suelo y hueco a su
// alrededor, mirándola. "antes": con la regla de siempre, hasta su punto de referencia; "ahora": también por su cuerpo.
// Con la bomba de Megatón, además, lo que contesta según la habilidad y lo que se lleva.
#include <set>

#include "coop_player.h"
#include "world/collision.h"
#include "world/exterior.h"
#include "world/navmesh.h"

namespace {

struct Site {
    std::vector<std::unique_ptr<ExteriorCell>> cells;
    std::map<std::pair<int, int>, ExteriorCell*> at;
    bool ground(float x, float y, float top, float bottom, float& z) const {
        bool any = false;
        float g;
        for (const auto& c : cells) if (c->collision.groundHeight(x, y, top, bottom, g) && (!any || g > z)) z = g, any = true;
        if (auto i = at.find({cellCoord(x), cellCoord(y)}); i != at.end() && i->second->hasLand) {
            g = i->second->terrain.heightAt(x, y);
            if (g <= top && g >= bottom && (!any || g > z)) z = g, any = true;
        }
        return any;
    }
    bool fits(const float p[3]) const {
        for (const auto& c : cells) {
            float q[3] = {p[0], p[1], p[2]};
            c->collision.pushOut(q);
            if (std::hypot(q[0] - p[0], q[1] - p[1]) > 2) return false;
        }
        return true;
    }
};

struct Reader : Player {
    using Player::Player;
    std::string text;
    void showMessage(const MessageBox& m) override { text = m.text; }
};

void bomb(Reader& p, uint32_t ref) {
    const auto F = [&](const char* e) { const Record* r = p.esm.byEditorId(e); return r ? r->formId : 0u; };
    const uint32_t quest = F("MS11");
    auto use = [&](int button) {
        p.text.clear();
        p.w->activate(ref);
        p.tick(0.05f);
        const std::string first = p.text;
        if (button >= 0) p.w->pressButton(button), p.tick(0.05f), p.tick(0.05f);
        else if (p.w->menuOpen()) p.w->pressButton(0);
        const std::string last = p.text;
        for (int i = 0; i < 4 && p.w->menuOpen(); ++i) p.w->pressButton(0), p.tick(0.05f);
        std::printf("    \"%.70s\"\n", last.c_str());
        return first + "|" + last;
    };
    const auto start = p.w->saveGame();
    std::string err;
    auto again = [&](double skill) { p.w->loadGame(start, &err), p.w->cellReady(true), p.tick(0.1f), p.cs.setAV(P, av::Explosives, skill); };
    again(15);
    check(use(-1).find("(Explosives 25 or higher required)") != std::string::npos, "con Explosivos 15: hace falta más habilidad");
    again(30);
    check(use(1).find("successfully disarmed") != std::string::npos && p.w->quests().stageDone(quest, 30), "con 30: se desactiva, y la misión lo sabe");
    check(use(-1).find("has been disarmed") != std::string::npos, "y luego ya está desactivada");
    again(30);
    check(use(2).find("specialized equipment") != std::string::npos, "armarla sin la carga: hace falta");
    p.cs.addItem(P, F("FusionPulseCharge"), 1, true);
    check(use(2).find("successfully insert") != std::string::npos && p.w->quests().stageDone(quest, 40), "con la carga: queda armada");
}

}  // namespace

int alcanceCommand(int argc, char** argv) {
    if (argc < 5) return 2;
    const std::string dir = argv[2], where = argv[3];
    EsmFile esm;
    GameData gd;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, dir, &err) || !db.load(esm, &err) || !openGameData(esm, dir, gd, &err)) { std::puts(err.c_str()); return 1; }
    const Record* place = esm.byEditorId(where);
    if (!place) { std::printf("no está %s\n", where.c_str()); return 1; }
    const bool inside = place->type == fourcc("CELL");
    Worldspace ws;
    if (!inside && !ws.open(esm, where, &err)) { std::puts(err.c_str()); return 1; }
    LandTextures tex(esm, gd);
    Reader p(esm, db, "Alice");
    if (!p.start()) return 1;
    for (int a = 4; a < argc; ++a) {
        const Record* named = esm.byEditorId(argv[a]);
        const uint32_t ref = named ? named->formId : uint32_t(std::strtoul(argv[a], nullptr, 16));
        p.call(0x109E, ref);  // MoveTo
        p.w->cellReady(true);
        p.tick(0.1f);
        float o[3];
        if (!p.w->refPos(ref, o)) { check(false, std::string(argv[a]) + " no existe"); continue; }
        Site s;
        if (inside) {
            auto c = std::make_unique<ExteriorCell>();
            if (!buildCell(esm, gd, where, c->scene, &err)) { std::puts(err.c_str()); return 1; }
            c->collision.build(c->scene);
            s.cells.push_back(std::move(c));
        } else {
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int cx = cellCoord(o[0]) + dx, cy = cellCoord(o[1]) + dy;
                    auto c = std::make_unique<ExteriorCell>();
                    if (!buildExteriorCell(esm, gd, ws, tex, cx, cy, true, *c, &err)) continue;
                    c->collision.build(c->scene);
                    if (c->terrainPlacement >= 0) c->collision.setEnabled(c->terrainPlacement, false);
                    s.at[{cx, cy}] = c.get();
                    s.cells.push_back(std::move(c));
                }
        }
        const std::vector<uint32_t> all = p.w->usables();
        const bool listed = std::find(all.begin(), all.end(), ref) != all.end();
        float m[3] = {o[0], o[1], o[2]};  // el centro de su cuerpo
        for (const auto& c : s.cells)
            for (const Placement& q : c->scene.placements) if (q.refId == ref) std::memcpy(m, q.center, sizeof m);
        if (std::fabs(m[2] - o[2]) < 80) m[2] = o[2];
        int spots = 0, before = 0, now = 0;
        float nearest = 1e9f;
        for (float r = 0; r <= 500; r += 10)
            for (int k = 0; k < (r > 0 ? 48 : 1); ++k) {
                const float t = float(k) * 0.1309f;
                float f[3] = {m[0] + std::sin(t) * r, m[1] + std::cos(t) * r, 0};
                if (!s.ground(f[0], f[1], m[2] + 100, m[2] - 300, f[2]) || !s.fits(f)) continue;
                ++spots;
                const float up = o[2] - f[2], away = std::hypot(o[0] - f[0], o[1] - f[1]), eye[3] = {f[0], f[1], f[2] + 112}, l = std::max(r, 1.0f);
                if (up >= -80 && up <= 150) nearest = std::min(nearest, away), before += away <= 110;
                bool any = false;
                for (float pitch = -1.2f; pitch < 1.3f && !any; pitch += 0.1f)
                    for (float yaw = -1.0f; yaw < 1.05f && !any; yaw += 0.1f) {
                        const float x = (m[0] - f[0]) / l, y = (m[1] - f[1]) / l, c = std::cos(yaw), n = std::sin(yaw), h = std::cos(pitch);
                        const float look[3] = {(x * c - y * n) * h, (x * n + y * c) * h, std::sin(pitch)};
                        any = p.w->usableAhead(eye, look) == ref;
                    }
                now += any;
            }
        std::printf("%s (%s): %d sitios donde caber; antes se alcanzaba desde %d (el más cercano, a %.0f), ahora desde %d%s\n", p.w->editorIdOf(ref).c_str(),
                    p.w->useText(ref).c_str(), spots, before, nearest, now, listed ? "" : "; NO SE PUEDE USAR");
        // Andando de verdad: desde 48 lados, derecho hacia el objeto (y rodeando un poco lo que estorbe)
        int walked = 0, oldRule = 0, newRule = 0;
        for (int k = 0; k < 48; ++k) {
            const float t = float(k) * 0.1309f;
            float f[3] = {m[0] + std::sin(t) * 450, m[1] + std::cos(t) * 450, 0}, r = 450;
            if (!s.ground(f[0], f[1], m[2] + 300, m[2] - 400, f[2]) || !s.fits(f)) continue;
            ++walked;
            float side = k % 2 ? 0.5f : -0.5f;
            int stuck = 0;
            bool a = false, b = false;
            for (int n = 0; n < 600 && stuck < 60; ++n) {
                const float dx = m[0] - f[0], dy = m[1] - f[1], l = std::max(1.0f, std::hypot(dx, dy)), turn = stuck > 5 ? side * 2.4f : 0, c = std::cos(turn), sn = std::sin(turn);
                float q[3] = {f[0] + (dx * c - dy * sn) / l * 5, f[1] + (dx * sn + dy * c) / l * 5, f[2]}, z;
                for (const auto& cell : s.cells) cell->collision.pushOut(q);
                if (!s.ground(q[0], q[1], f[2] + 28, f[2] - 200, z)) break;
                q[2] = z;
                std::memcpy(f, q, sizeof f);
                const float now2 = std::hypot(m[0] - f[0], m[1] - f[1]);
                if (now2 < r - 1) r = now2, stuck = 0;
                else ++stuck;
                const float up = o[2] - f[2];
                a = a || (std::hypot(o[0] - f[0], o[1] - f[1]) <= 110 && up >= -80 && up <= 150);
                const float eye[3] = {f[0], f[1], f[2] + 112}, look[3] = {(m[0] - f[0]) / std::max(1.0f, now2) * 0.97f, (m[1] - f[1]) / std::max(1.0f, now2), std::clamp((m[2] - f[2] - 112) / std::max(1.0f, now2), -1.5f, 1.5f)};
                b = b || p.w->usableAhead(eye, look) == ref;
            }
            oldRule += a, newRule += a || b;
        }
        std::printf("    andando desde %d lados: antes se llegaba por %d, ahora por %d\n", walked, oldRule, newRule);
        if (inside) {
            // Y desde sitios por donde se anda de verdad (la malla de navegación de la celda)
            static NavWorld nav(esm);
            int near = 0, ok = 0, old = 0;
            float closest = 1e9f;
            std::set<std::pair<int, int>> tried;
            for (uint32_t i = 1; i < 4000; ++i) {
                NavPoint q;
                if (!nav.randomNear({place->formId}, m, 250, i, q) || std::fabs(q[2] - m[2]) > 250 || !tried.insert({int(q[0] / 8), int(q[1] / 8)}).second) continue;
                const float eye[3] = {q[0], q[1], q[2] + 112}, look[3] = {m[0] - eye[0], m[1] - eye[1], m[2] - eye[2]};
                if (std::hypot(look[0], look[1]) > 250) continue;
                closest = std::min(closest, std::hypot(look[0], look[1]));
                old += std::hypot(o[0] - q[0], o[1] - q[1]) <= 110 && o[2] - q[2] >= -80 && o[2] - q[2] <= 150;
                ++near, ok += p.w->usableAhead(eye, look) == ref;
            }
            std::printf("    por la malla de navegación: %d sitios a menos de 250 (el más cercano, a %.0f); antes se usaba desde %d, ahora desde %d\n", near, closest, old, ok);
        }
        check(listed && (before > 0 || now > 0), "se puede usar");
        if (p.w->refBase(ref) == 0x3BC8) bomb(p, ref);
    }
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}
