// f3info terminales <datos_fallout3\Data> [--parte i/n]: los ordenadores del juego y de sus DLC.
//
// Usa todos los que hay puestos y recorre sus menús como el jugador: cada opción se elige, cada submenú se abre y se vuelve de él.
// Falla si alguno no se abre, si una opción que enseña un texto o una nota no lo enseña, si un submenú no sale o si «Back» no lleva al menú del que se venía.
//
// Y con cada uno que tiene un asiento delante: de pie al otro lado del asiento, en línea con los dos, mirando a la pantalla sale
// el ordenador, y mirando al asiento, el asiento.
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
#include "world/character.h"
#include "world/furniture.h"
#include "world/game_world.h"
#include "world/hooks.h"

using namespace f3;

bool openGameArchives(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);  // tools/f3info.cpp

namespace {
constexpr uint32_t P = QuestRuntime::kPlayerRef;

struct Game : GameView {
    const EsmFile& esm;
    const QuestDb& db;
    const GameData& data;
    std::unique_ptr<CharacterSystem> cs;
    std::unique_ptr<GameWorld> w;
    Game(const EsmFile& e, const QuestDb& d, const GameData& g) : esm(e), db(d), data(g) {}
    bool furnitureMarks(uint32_t base, std::vector<FurnitureMarker>& out) override { return f3::furnitureMarks(esm, data, base, out); }
    std::string who(uint32_t form) { return esm.byFormId(form) ? esm.editorId(*esm.byFormId(form)) : std::string("?"); }
    bool make(const std::string& cell) {
        w.reset();
        std::string err;
        cs = std::make_unique<CharacterSystem>(esm);
        if (!cs->load(&err)) return false;
        w = std::make_unique<GameWorld>(esm, db, *this);
        cs->attachQuests(&db, &w->objectivesShown(), &w->objectivesDone());
        GameHooks h;
        h.actors = cs.get(), h.character = cs.get();
        w->setHooks(h);
        return w->newGame(cell, "DialogueMegaton");
    }
};

struct Walk {
    Game& g;
    uint32_t ref;
    std::set<uint32_t> seen{};
    int options = 0, menus = 0, bad = 0, moved = 0, texts = 0, mute = 0;
    bool at(uint32_t term) const { return g.w->menuOpen() && g.w->menu().kind == MessageBox::kTerminal && g.w->menu().id == term; }
    void fail(const std::string& why) { ++bad, std::printf("MAL  %08X %s: %s\n", ref, g.who(g.w->baseOf(ref)).c_str(), why.c_str()); }
    // Vuelve a ese menú desde donde esté, abriéndolo otra vez si un guion lo ha cerrado
    bool reach(const std::vector<std::pair<uint32_t, std::string>>& path, uint32_t term) {
        if (at(term)) return true;
        while (g.w->menuOpen()) {
            const size_t n = g.w->menu().buttons.size();
            g.w->pressButton(int(n) - 1);
        }
        if (!g.w->activate(ref)) return false;
        for (const auto& [from, text] : path) {
            if (!at(from)) return false;
            const auto& b = g.w->menu().buttons;
            const auto it = std::find(b.begin(), b.end(), text);
            if (it == b.end()) return false;
            g.w->pressButton(int(it - b.begin()));
        }
        return at(term);
    }
    std::map<std::string, uint32_t> submenus(uint32_t term) {
        std::map<std::string, uint32_t> out;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        std::string text;
        std::map<std::string, int> same;  // la misma opción puede estar varias veces, según cómo vaya la misión
        if (const Record* r = g.esm.byFormId(term); r && g.esm.subRecords(*r, subs, scratch))
            for (const SubRecord& s : subs) {
                if (s.type == fourcc("ITXT")) text.assign(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size)), ++same[text];
                if (s.type == fourcc("TNAM") && s.size >= 4) {
                    uint32_t to;
                    std::memcpy(&to, s.data, 4);
                    if (to) out[text] = to;
                }
            }
        for (const auto& [t, n] : same) if (n > 1) out.erase(t);
        return out;
    }
    // Lo que debe leerse al elegir cada opción: las notas de texto y los resultados. Las repetidas, fuera
    std::map<std::string, std::string> shows(uint32_t term) {
        std::map<std::string, std::string> out;
        std::map<std::string, int> same;
        std::vector<SubRecord> subs, inside;
        std::vector<uint8_t> scratch, scratch2;
        std::string text;
        auto words = [](const SubRecord& s) { return std::string(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size)); };
        if (const Record* r = g.esm.byFormId(term); r && g.esm.subRecords(*r, subs, scratch))
            for (const SubRecord& s : subs) {
                if (s.type == fourcc("ITXT")) text = words(s), ++same[text];
                if (s.type == fourcc("RNAM") && out[text].empty()) out[text] = words(s);
                uint32_t note = 0;
                if (s.type == fourcc("INAM") && s.size >= 4) std::memcpy(&note, s.data, 4);
                if (const Record* n = note ? g.esm.byFormId(note) : nullptr; n && g.esm.subRecords(*n, inside, scratch2)) {
                    bool written = false;
                    for (const SubRecord& x : inside) {
                        if (x.type == fourcc("DATA") && x.size) written = x.data[0] == 1;
                        if (x.type == fourcc("TNAM") && written) out[text] = words(x);
                    }
                }
            }
        for (const auto& [t, n] : same) if (n > 1) out.erase(t);
        return out;
    }
    void menu(uint32_t term, std::vector<std::pair<uint32_t, std::string>> path) {
        if (!seen.insert(term).second) return;
        ++menus;
        if (!path.empty() && (g.w->menu().buttons.size() < 2 || g.w->menu().buttons[g.w->menu().buttons.size() - 2] != "Back")) fail("submenú sin «Back»: " + g.who(term));
        const std::map<std::string, uint32_t> subs = submenus(term);
        const std::map<std::string, std::string> say = shows(term);
        std::set<std::string> tried;
        // Elegir una puede cambiar las demás (encender, apagar): se vuelven a mirar cada vez
        for (int guard = 0; guard < 60; ++guard) {
            if (!reach(path, term)) { ++moved; return; }  // un guion lo ha cambiado: ya no se llega
            const std::vector<std::string> b = g.w->menu().buttons;
            const size_t own = b.size() - (path.empty() ? 1 : 2);
            size_t pick = own;
            for (size_t i = 0; i < own && pick == own; ++i) if (!tried.count(b[i])) pick = i;
            if (pick == own) break;
            tried.insert(b[pick]);
            ++options;
            g.w->pressButton(int(pick));
            const auto sub = subs.find(b[pick]);
            if (sub == subs.end()) {
                std::string must = say.count(b[pick]) ? say.at(b[pick]) : std::string();
                must = must.substr(0, std::min(must.find_first_of("\r\n"), size_t(40)));
                for (char c : must) if (static_cast<unsigned char>(c) >= 0x80) { must.clear(); break; }  // los acentos van de otra forma
                if (must.find_first_not_of(' ') == std::string::npos || !g.w->menuOpen() || g.w->menu().kind != MessageBox::kTerminal) { ++mute; continue; }
                ++texts;
                if (g.w->menu().text.find(must) == std::string::npos && !(path.size() && at(path.back().first))) fail("«" + b[pick] + "» no enseña «" + must + "»");
                if (!at(term) && g.w->menu().buttons.size() == 1) {
                    g.w->pressButton(0);
                    if (!at(term)) fail("de leer «" + b[pick] + "» no se vuelve al menú");
                }
                continue;
            }
            if (!at(sub->second)) {
                if (g.w->menuOpen() && g.w->menu().kind != MessageBox::kTerminal) continue;  // su guion pregunta algo
                fail("«" + b[pick] + "» no abre " + g.who(sub->second));
                continue;
            }
            auto deeper = path;
            deeper.push_back({term, b[pick]});
            menu(sub->second, deeper);
            if (at(sub->second)) {
                g.w->pressButton(int(g.w->menu().buttons.size()) - 2);
                if (!at(term)) fail("de " + g.who(sub->second) + " no se vuelve a " + g.who(term));
            }
        }
    }
};

// GameVr::mostCentered: solo hacia qué lado mira la cabeza
uint32_t flat(GameWorld& w, const std::vector<uint32_t>& all, const float feet[3], const float dir[3]) {
    uint32_t best = 0;
    float bestCos = std::cos(0.5f);
    const float l = std::hypot(dir[0], dir[1]);
    for (uint32_t id : all) {
        float p[3];
        if (!w.refPos(id, p)) continue;
        const float vx = p[0] - feet[0], vy = p[1] - feet[1], vz = p[2] - feet[2], dist = std::hypot(vx, vy);
        if (dist > 110 || vz < -80 || vz > 150) continue;
        const float c = dist < 1 ? 1 : (vx * dir[0] + vy * dir[1]) / dist / l;
        if (c > bestCos) bestCos = c, best = id;
    }
    return best;
}
}  // namespace

int terminalesCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    int part = 0, parts = 1;
    for (int i = 3; i < argc; ++i)
        if (std::string(argv[i]) == "--parte" && i + 1 < argc) std::sscanf(argv[++i], "%d/%d", &part, &parts);
        else return 2;
    std::string err, dir = argv[2];
    EsmFile esm;
    QuestDb db;
    if (!loadGame(esm, dir, &err) || !db.load(esm, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    GameData data;
    if (!openGameArchives(esm, dir, data, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    Game g(esm, db, data);
    if (!g.make("MegatonCommonHouse")) return 1;

    struct Spot { uint32_t term, seat; };
    std::vector<uint32_t> terms;
    std::map<uint32_t, std::vector<uint32_t>> seatsIn;  // por celda
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("REFR")) continue;
        const Record* b = esm.byFormId(g.w->baseOf(r.formId));
        if (b && b->type == fourcc("TERM")) terms.push_back(r.formId);
        if (b && b->type == fourcc("FURN")) seatsIn[g.w->refCell(r.formId)].push_back(r.formId);
    }
    int bad = 0, used = 0, off = 0, options = 0, menus = 0, moved = 0, texts = 0;
    std::map<std::string, std::vector<Spot>> near;
    std::map<std::string, int> instead;
    for (size_t i = 0; i < terms.size(); ++i) {
        const uint32_t t = terms[i], cell = g.w->refCell(t);
        float a[3], b[3];
        g.w->refPos(t, a);
        if (const Record* c = esm.byFormId(cell); c && !esm.worldOf(*c))
            for (uint32_t s : seatsIn[cell])
                if (g.w->refPos(s, b) && std::hypot(a[0] - b[0], a[1] - b[1]) < 90 && std::fabs(a[2] - b[2]) < 80) near[esm.editorId(*c)].push_back({t, s});
        if (int(i) % parts != part) continue;
        if (!g.w->enabled(t)) { ++off; continue; }
        if (g.w->terminalOf(t) >= 0) g.w->terminalDone(t, true);
        Walk k{g, t};
        const uint32_t base = g.w->baseOf(t);
        if (!g.w->activate(t) || !k.at(base)) {
            if (g.w->hasActivate(t)) { ++off; while (g.w->menuOpen()) g.w->pressButton(int(g.w->menu().buttons.size()) - 1); continue; }  // su guion aún no deja
            k.fail("no se abre");
        } else k.menu(base, {});
        while (g.w->menuOpen()) g.w->pressButton(int(g.w->menu().buttons.size()) - 1);
        ++used, bad += k.bad, options += k.options, texts += k.texts, menus += k.menus, moved += k.moved;
    }
    std::printf("menús: %zu ordenadores puestos; aquí %d usados y %d apagados o a la espera de su misión; %d menús, %d opciones (%d enseñan un texto), %d cambiados por su guion\n",
                terms.size(), used, off, menus, options, texts, moved);

    int views = 0, wasTerm = 0, isTerm = 0, seatViews = 0, wasSeat = 0, isSeat = 0, n = 0, never = 0;
    for (const auto& [cell, spots] : near) {
        if (n++ % parts != part || !g.make(cell)) continue;
        g.w->cellReady(true);
        for (const Spot& s : spots) {
            if (!g.w->enabled(s.term) || !g.w->enabled(s.seat)) continue;
            float a[3], b[3];
            g.w->refPos(s.term, a), g.w->refPos(s.seat, b);
            const float dx = b[0] - a[0], dy = b[1] - a[1], l = std::hypot(dx, dy);
            if (l < 15) continue;
            const std::vector<uint32_t> all = g.w->usables();
            if (std::find(all.begin(), all.end(), s.seat) == all.end() || std::find(all.begin(), all.end(), s.term) == all.end()) continue;
            int mine = 0, good = 0;
            for (float r = l + 15; r <= 108; r += 10)
                for (float turn : {-0.25f, 0.0f, 0.25f}) {
                    const float ux = (dx * std::cos(turn) - dy * std::sin(turn)) / l, uy = (dx * std::sin(turn) + dy * std::cos(turn)) / l;
                    const float feet[3] = {a[0] + ux * r, a[1] + uy * r, b[2]}, eye[3] = {feet[0], feet[1], b[2] + 112};
                    const float screen[3] = {a[0] - eye[0], a[1] - eye[1], a[2] + 14 - eye[2]}, seat[3] = {b[0] - eye[0], b[1] - eye[1], b[2] + 30 - eye[2]};
                    const uint32_t before = flat(*g.w, all, feet, screen);
                    const uint32_t now = g.w->pickUsable(before, eye, screen);
                    if (now != s.term) ++instead["por la pantalla: " + (g.esm.byFormId(g.w->baseOf(now)) ? fourccStr(g.esm.byFormId(g.w->baseOf(now))->type) + " " + g.who(g.w->baseOf(now)) : std::string("nada"))];
                    ++views, ++mine, wasTerm += before == s.term, isTerm += now == s.term, good += now && g.w->baseOf(now) == g.w->baseOf(s.term);  // dos iguales juntos: da lo mismo
                    const uint32_t before2 = flat(*g.w, all, feet, seat);
                    const uint32_t now2 = g.w->pickUsable(before2, eye, seat);
                    if (now2 != s.seat) ++instead["por el asiento: " + (g.esm.byFormId(g.w->baseOf(now2)) ? fourccStr(g.esm.byFormId(g.w->baseOf(now2))->type) : std::string("nada"))];
                    ++seatViews, wasSeat += before2 == s.seat, isSeat += now2 == s.seat;
                }
            if (mine && !good) ++never, std::printf("MAL  %s: %08X %s, con %s delante, no se puede elegir\n", cell.c_str(), s.term, g.who(g.w->baseOf(s.term)).c_str(), g.who(g.w->baseOf(s.seat)).c_str());
        }
    }
    std::printf("con un asiento delante: mirando a la pantalla sale el ordenador %d de %d veces (antes %d); mirando al asiento, el asiento %d de %d (antes %d)\n",
                isTerm, views, wasTerm, isSeat, seatViews, wasSeat);
    for (const auto& [what, c] : instead) std::printf("   sale %s, %d\n", what.c_str(), c);
    bad += never;
    std::printf("%s\n", bad ? "MAL" : "OK");
    return bad ? 1 : 0;
}
