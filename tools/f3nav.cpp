// f3info nav <Fallout3.esm>: comprueba la navegación (src/world/navmesh). En cada interior, caminos entre sus puertas;
// en el Yermo, caminos entre puertas cercanas. Cuenta los que llegan y mira que no se salgan de la malla.
// f3info nav <Fallout3.esm> <referencia A> <referencia B>: un camino concreto (EditorID o formID).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "world/exterior.h"
#include "world/navmesh.h"

using namespace f3;

namespace {

bool refPlace(const EsmFile& esm, const Record& r, float pos[3]) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(r, subs, scratch)) return false;
    for (const SubRecord& s : subs)
        if (s.type == fourcc("DATA") && s.size >= 24) {
            std::memcpy(pos, s.data, 12);
            return true;
        }
    return false;
}

// Lo más que se aparta el camino de la malla (en horizontal), mirando cada 32 unidades
float worstOff(NavWorld& nav, const std::vector<uint32_t>& cells, NavPoint a, const std::vector<NavPoint>& path) {
    float worst = 0;
    for (const NavPoint& b : path) {
        float l = std::hypot(b[0] - a[0], b[1] - a[1]);
        for (float t = 32; t < l; t += 32) {
            float p[3];
            for (int k = 0; k < 3; ++k) p[k] = a[size_t(k)] + (b[size_t(k)] - a[size_t(k)]) * t / l;
            NavWorld::Spot s = nav.locate(cells, p, 400);
            worst = std::max(worst, s ? std::hypot(s.p[0] - p[0], s.p[1] - p[1]) : 400.0f);
        }
        a = b;
    }
    return worst;
}

}  // namespace

int navCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    EsmFile esm;
    std::string err;
    if (!esm.load(argv[2], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    NavWorld nav(esm);
    std::printf("%zu mallas\n", nav.meshCount());
    std::map<uint32_t, std::shared_ptr<Worldspace>> worlds;
    auto cellsAround = [&](const Record& ref, const float p[3]) {
        std::vector<uint32_t> out;
        const Record* c = esm.cellOf(ref);
        if (!c) return out;
        uint32_t w = esm.worldOf(*c);
        if (!w) return std::vector<uint32_t>{c->formId};
        auto& ws = worlds[w];
        if (!ws) {
            ws = std::make_shared<Worldspace>();
            ws->open(esm, w);
        }
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x)
                if (const auto* ci = ws->cell(cellCoord(p[0]) + x, cellCoord(p[1]) + y); ci && ci->cell) out.push_back(ci->cell->formId);
        return out;
    };
    if (argc >= 5) {
        const Record* r[2];
        float p[2][3];
        NavWorld::Spot s[2];
        for (int i = 0; i < 2; ++i) {
            r[i] = esm.byEditorId(argv[3 + i]);
            if (!r[i]) r[i] = esm.byFormId(uint32_t(std::strtoul(argv[3 + i], nullptr, 16)));
            if (!r[i] || !refPlace(esm, *r[i], p[i])) { std::printf("%s: no está\n", argv[3 + i]); return 1; }
            s[i] = nav.locate(cellsAround(*r[i], p[i]), p[i], 600);
            std::printf("%s (%.0f, %.0f, %.0f): malla %08X, triángulo %d, a %.0f\n", argv[3 + i], p[i][0], p[i][1], p[i][2],
                        s[i] ? s[i].mesh->id : 0, s[i].tri, s[i].off);
        }
        std::vector<NavPoint> path;
        bool done;
        auto t0 = std::chrono::steady_clock::now();
        bool ok = nav.path(s[0], s[1], path, done, 200000);
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("%s, %zu puntos, %d triángulos mirados, %.1f ms\n", !ok ? "sin camino" : done ? "llega" : "no llega", path.size(), nav.lastNodes(), ms);
        for (const NavPoint& q : path) std::printf("  (%.0f, %.0f, %.0f)\n", q[0], q[1], q[2]);
        return 0;
    }
    struct Stat { int pairs = 0, ok = 0, noMesh = 0, off = 0; double ms = 0, maxMs = 0; long nodes = 0; } in, out;
    int noNav = 0, cells = 0;
    std::vector<std::string> bad;
    std::map<uint32_t, std::vector<const Record*>> doors;  // por celda (o por casilla del mundo)
    std::map<uint32_t, bool> ext;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("REFR") || !(r.flags & 0x400)) continue;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        bool tele = false;
        if (esm.subRecords(r, subs, scratch))
            for (const SubRecord& s : subs) tele |= s.type == fourcc("XTEL");
        if (!tele) continue;
        const Record* c = esm.cellOf(r);
        if (!c) continue;
        uint32_t key = c->formId;
        if (esm.worldOf(*c)) {
            float p[3];
            refPlace(esm, r, p);
            auto around = cellsAround(r, p);
            key = around.size() > 4 ? around[4] : key;
            ext[key] = true;
        }
        doors[key].push_back(&r);
    }
    for (auto& [cell, list] : doors) {
        bool e = ext.count(cell) != 0;
        Stat& st = e ? out : in;
        ++cells;
        if (!e && nav.ofCell(cell).empty()) { ++noNav; continue; }
        for (size_t i = 1; i < list.size(); ++i) {
            float a[3], b[3];
            if (!refPlace(esm, *list[0], a) || !refPlace(esm, *list[i], b)) continue;
            auto ca = cellsAround(*list[0], a), cb = cellsAround(*list[i], b);
            NavWorld::Spot sa = nav.locate(ca, a, 400), sb = nav.locate(cb, b, 400);
            ++st.pairs;
            if (!sa || !sb) { ++st.noMesh; continue; }
            std::vector<NavPoint> path;
            bool done;
            auto t0 = std::chrono::steady_clock::now();
            bool ok = nav.path(sa, sb, path, done);
            double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            st.ms += ms;
            st.maxMs = std::max(st.maxMs, ms);
            st.nodes += nav.lastNodes();
            if (ok && done) {
                ++st.ok;
                ca.insert(ca.end(), cb.begin(), cb.end());
                if (!e && worstOff(nav, ca, sa.p, path) > 20) ++st.off;
            } else if (bad.size() < 12) {
                char t[160];
                std::snprintf(t, sizeof t, "%s: %08X -> %08X", esm.editorId(*esm.byFormId(cell)).c_str(), list[0]->formId, list[i]->formId);
                bad.push_back(t);
            }
        }
    }
    std::printf("%d sitios con puertas, %d interiores sin malla\n", cells, noNav);
    for (const Stat* s : {&in, &out})
        std::printf("%s: %d caminos, %d llegan, %d sin malla en un extremo, %d se apartan de la malla; %.2f ms de media, %.1f como mucho, %ld triángulos\n",
                    s == &in ? "interiores" : "exteriores", s->pairs, s->ok, s->noMesh, s->off, s->ms / std::max(1, s->pairs), s->maxMs, s->nodes / std::max(1, s->pairs));
    for (const std::string& b : bad) std::printf("  no llega %s\n", b.c_str());
    return 0;
}
