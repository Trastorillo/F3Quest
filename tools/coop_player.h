// Jugadores de mentira para probar el cooperativo entre partidas (f3baliza.cpp, f3visita.cpp): cada uno con su mundo, su
// personaje y su baliza, como en unas gafas, sin pintar nada
#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <set>
#include <vector>

#include "data/game_files.h"
#include "preview.h"
#include "world/cell.h"
#include "world/character.h"
#include "world/game_world.h"
#include "world/help_signal.h"
#include "world/pipboy_view.h"
#include "world/savegame.h"

using namespace f3;
using f3net::Beacons;

bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {

constexpr uint32_t P = CharacterSystem::kPlayerRef;
int failures = 0;
bool check(bool ok, const std::string& what) {
    std::printf("  %s  %s\n", ok ? "bien" : "MAL ", what.c_str());
    failures += !ok;
    return ok;
}
void nap(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
uint16_t freePort() {
    f3net::Udp u;
    return u.open(0, nullptr) ? u.port() : 0;
}

// Una partida con su baliza: como las gafas, sin pintar nada
struct Player : GameView {
    const EsmFile& esm;
    std::string name;
    CharacterSystem cs;
    std::unique_ptr<GameWorld> w;
    HelpSignal help;
    std::vector<std::string> told;
    std::vector<uint32_t> sounds;
    std::vector<SpeechLine> lines;   // lo que ha sonado por la radio
    uint32_t lastSound = 0;
    int stops = 0, repaints = 0;
    uint32_t movedTo = 0;            // la última celda a la que lo ha mandado su partida
    int moves = 0, fullLoads = 0;
    int guests = 1;                  // para cuántos son sus balizas; 0: no contesta
    bool campaign = false;           // y si son para su campaña

    Player(const EsmFile& e, const QuestDb& db, const std::string& who) : esm(e), name(who), cs(e) {
        std::string err;
        cs.load(&err);
        fresh(db);
        help.attach(cs);
        help.tell = [this](const std::string& s) { told.push_back(s); };
        help.changed = [this] { ++repaints, cs.menus().friendsChanged(); };
        cs.holdWorld = [this](const std::function<bool(std::function<void()>)>& open) { return w->holdMenu(open); };
    }
    ~Player() override { help.close(); }
    void fresh(const QuestDb& db) {
        w = std::make_unique<GameWorld>(esm, db, *this);
        cs.attachQuests(&db, &w->objectivesShown(), &w->objectivesDone());
        GameHooks h;
        h.actors = &cs, h.character = &cs;
        w->setHooks(h);
    }
    bool start() {
        if (!w->newGame("MegatonCratersideSupply", "DialogueMegaton")) return false;
        w->cellReady(true);
        for (int i = 0; i < 20; ++i) tick(0.1f);
        for (int i = 0; i < 8 && w->menuOpen(); ++i) w->pressButton(0), tick(0.1f);
        return true;
    }
    void tick(float dt) { w->tick(dt), cs.tick(dt); }
    void call(uint16_t op, uint32_t form) {
        ScriptCall c;
        c.op = op, c.target = P, c.explicitTarget = true;
        if (form) {
            ScriptArg a;
            a.kind = ScriptArg::kForm, a.form = form;
            c.args.push_back(a);
        }
        w->call(c);
    }
    void baptize() { call(0x11E1, 0); }          // GetPlayerName
    bool go(uint32_t space) {                    // MoveTo a algo de esa celda o mundo
        const Record* s = esm.byFormId(space);
        if (!s) return false;
        uint32_t to = 0;
        if (s->type == fourcc("CELL")) {
            for (const Record* r : esm.cellChildren(*s))
                if (r->type == fourcc("REFR")) { to = r->formId; break; }
        } else {
            for (const Record& r : esm.records())
                if (r.type == fourcc("REFR") && (r.flags & 0x400) && esm.worldOf(r) == space) { to = r.formId; break; }
        }
        if (!to) return false;
        call(0x109E, to);
        w->cellReady(true);
        float at[3];
        return w->playerSpace(at) == space;
    }
    // Una línea de la pausa, con los botones
    bool pause(const std::string& line) {
        if (!cs.openPauseMenu()) return false;
        CharacterMenus& m = cs.menus();
        for (int i = 0; i < 20; ++i) {
            const MenuScreen s = m.screen();
            if (s.selected >= 0 && s.lines[size_t(s.selected)].text == line) {
                m.input(MenuInput::Accept);
                if (w->menuOpen() && w->menu().text == help_text::kMode) w->pressButton(campaign);
                if (guests && askedHowMany()) w->pressButton(guests - 1);
                return true;
            }
            m.input(MenuInput::Down);
        }
        cs.closeMenu();
        return false;
    }
    bool askedHowMany() const { return w->menuOpen() && !w->hookMenuOpen() && w->menu().text == help_text::kHowMany; }
    bool said(const std::string& s) const { return std::find(told.begin(), told.end(), s) != told.end(); }
    bool heard(const char* edid) const {
        const Record* r = esm.byEditorId(edid);
        return r && std::find(sounds.begin(), sounds.end(), r->formId) != sounds.end();
    }
    // Las que salen dibujadas; all, también las que solo están en la lista (el amigo, en otro mapa)
    std::vector<WorldServices::FriendMark> all() { return w->friendMarks(true); }
    std::vector<WorldServices::FriendMark> marks(bool big = true) {
        std::vector<WorldServices::FriendMark> out;
        for (const auto& m : w->friendMarks(big))
            if (m.onMap) out.push_back(m);
        return out;
    }

    void log(const std::string&) override {}
    bool askName(const std::string&, std::function<void(const std::string&)> done) override { return done(name), true; }
    void movePlayer(uint32_t cell, const std::string&, const float*, float) override { movedTo = cell, ++moves; }
    void loadCell(uint32_t cell, const std::string&, const float*, float) override { movedTo = cell, ++fullLoads; }
    void playSound(uint32_t s, const float*) override { sounds.push_back(s); }
    // El escenario, tal como lo tendría puesto la vista
    std::map<uint32_t, int> played;
    std::map<uint32_t, bool> shown;
    std::map<uint32_t, std::array<float, 3>> put;
    int plays = 0;
    float animGroup(uint32_t ref, int group, float) override { return played[ref] = group, ++plays, 3.0f; }
    std::set<uint32_t> arrived;            // lo que se ha puesto sin ser de la celda
    void placed(uint32_t ref, uint32_t, const float*, const float*) override { arrived.insert(ref); }
    void enableRef(uint32_t ref, bool on) override { shown[ref] = on; }
    void moveRef(uint32_t ref, const float at[3], const float*) override { put[ref] = {at[0], at[1], at[2]}; }
    float radio(const SpeechLine& l, uint32_t soun) override {
        lines.push_back(l), lastSound = soun;
        return 1;
    }
    void radioStop() override { ++stops; }
    std::vector<SpeechLine> spoken;        // lo que han dicho los personajes
    std::vector<std::string> hushed;       // y las voces que se han callado a medias
    float speak(const SpeechLine& l) override { return spoken.push_back(l), -1.0f; }
    std::string shownText;                 // el último aviso, o caja
    void showMessage(const MessageBox& m) override { shownText = m.title + m.text; }
    void hush(const SpeechLine& l) override { hushed.push_back(l.voiceSuffix); }
};

// Las secciones de la partida, menos la cabecera (lleva la fecha)
std::vector<uint8_t> body(const std::vector<uint8_t>& save) {
    std::vector<SaveSection> s;
    std::vector<uint8_t> out;
    if (!unpackSave(save, s)) return out;
    for (const SaveSection& x : s)
        if (fourccStr(x.tag) != "HEAD") out.insert(out.end(), x.data, x.data + x.size);
    return out;
}
bool contains(const std::vector<uint8_t>& in, const std::string& what) {
    return std::search(in.begin(), in.end(), what.begin(), what.end()) != in.end();
}

}  // namespace
