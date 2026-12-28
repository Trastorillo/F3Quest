// f3info vagabundo <Data>: Trastorillo (world/wanderer.h). Aparece en Megaton una sola vez, pasea, va diciendo lo suyo, da los
// kits de las figuras encontradas y las pistas de las que faltan, y abre la página del autor solo si se le dice que sí
#include <set>

#include "coop_player.h"
#include "data/own_records.h"
#include "world/origami.h"

namespace {
struct Megaton : Player {
    using Player::Player;
    std::vector<SpeechLine> said, replies;
    uint32_t conversationWith = 0;
    int pages = 0, ports = 0;
    float speak(const SpeechLine& l) override {
        if (l.speaker == kWandererRef || conversationWith == l.speaker) said.push_back(l);
        else if (l.target == kWandererRef) replies.push_back(l);
        return -1;
    }
    void openCoffeePage() override { ++pages; }
    void openPortsPage() override { ++ports; }
    const MessageBox& menu() { return w->menu(); }
    bool choosing() { return w->menuOpen() && menu().kind == MessageBox::kDialogue; }
    // Hasta el siguiente menú, o hasta que se acabe la charla
    std::vector<std::string> listen(size_t from, bool show = true, int most = 1200) {
        std::vector<std::string> out;
        for (int i = 0; i < most && !choosing(); ++i) tick(0.1f);
        for (size_t i = from; i < said.size(); ++i) {
            out.push_back(said[i].text);
            if (show) std::printf("      \"%s\"\n", said[i].text.c_str());
        }
        return out;
    }
    std::vector<std::string> choose(const std::string& what) {
        if (choosing())
            for (size_t i = 0; i < menu().buttons.size(); ++i)
                if (menu().buttons[i] == what) {
                    std::printf("    > %s\n", what.c_str());
                    const size_t from = said.size();
                    w->pressButton(int(i));
                    return listen(from);
                }
        check(false, "no está la opción: " + what);
        return {};
    }
    void bye() { if (choosing()) w->pressButton(int(menu().buttons.size()) - 1); tick(0.1f); }
    std::vector<std::string> greet() {
        size_t from = said.size();
        for (int i = 0; i < 200 && !w->talkTo(kWandererRef); ++i) tick(0.1f), from = said.size();
        return listen(from);
    }
};
bool has(const std::vector<std::string>& v, const std::string& what) {
    return std::any_of(v.begin(), v.end(), [&](const std::string& s) { return s.find(what) != std::string::npos; });
}
}  // namespace

int vagabundoCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    EsmFile esm;
    std::string err;
    if (!loadGame(esm, argv[2], &err)) return std::printf("%s\n", err.c_str()), 1;
    QuestDb db;
    if (!db.load(esm, &err)) return std::printf("%s\n", err.c_str()), 1;
    programVersion() = "2.0.0";
    check(esm.byFormId(kWandererBase) && esm.byFormId(kWandererWalk), "hay persona y paseo");

    Megaton p(esm, db, "Uno");
    if (!check(p.start(), "empieza una partida")) return 1;
    std::vector<std::string> names;
    for (const OrigamiSpot& s : origamiSpots()) names.push_back(s.figure);
    const auto kits = [&] { return p.cs.itemCount(P, kRepairKit); };
    p.w->foundOrigami(names[0]);
    check(!p.w->baseOf(kWandererRef), "fuera de Megaton aún no está");
    p.call(0x109E, 0x00055470);  // junto a la bomba
    p.w->cellReady(true);
    for (int i = 0; i < 25; ++i) p.tick(0.1f);
    float at[3], was[3];
    check(p.w->baseOf(kWandererRef) == kWandererBase && p.w->refPos(kWandererRef, at), "al llegar, está");

    // Cinco minutos de paseo
    float walked = 0, lo = 1e9f, hi = -1e9f, away = 0;
    std::memcpy(was, at, sizeof was);
    std::set<std::string> lines;
    std::set<uint32_t> to;
    int still = 0, longest = 0;
    for (int i = 0; i < 3000; ++i) {
        p.tick(0.1f);
        if (p.w->menuOpen()) p.w->pressButton(0);
        p.w->refPos(kWandererRef, at);
        const float d = std::hypot(at[0] - was[0], at[1] - was[1]);
        still = d < 0.5f ? still + 1 : 0, longest = std::max(longest, still);
        walked += d, lo = std::min(lo, at[2]), hi = std::max(hi, at[2]);
        away = std::max(away, std::hypot(at[0] + 2760, at[1] + 25876));
        std::memcpy(was, at, sizeof was);
    }
    for (const SpeechLine& l : p.said) lines.insert(l.text), to.insert(l.target);
    std::printf("    anda %.0f m en 5 minutos, a %.0f m como mucho de la bomba; alturas de %.0f a %.0f; parado %.0f s como mucho; dice %zu cosas (%zu distintas) a %zu\n", walked / 70, away / 70, lo, hi,
                longest * 0.1f, p.said.size(), lines.size(), to.size());
    check(walked > 40 * 70 && away < 2600, "pasea por Megaton");
    check(p.said.size() >= 3 && p.said.size() <= 16 && std::all_of(p.said.begin(), p.said.end(), [](const SpeechLine& l) { return l.silent && l.topic == kWandererPreach; }), "y va diciendo lo suyo");
    for (const std::string& s : lines) std::printf("      \"%s\"\n", s.c_str());

    int answered = 0;
    for (const SpeechLine& l : p.said) answered += l.target != P;
    std::printf("    le contestan %zu de %d\n", p.replies.size(), answered);
    for (const SpeechLine& l : p.replies) std::printf("      %s: \"%s\"\n", l.speakerName.c_str(), l.text.c_str());
    check(!p.replies.empty() && std::all_of(p.replies.begin(), p.replies.end(), [](const SpeechLine& l) { return l.silent && l.topic == kWandererReply; }), "los vecinos le contestan");

    // La primera vez
    auto s = p.greet();
    check(has(s, "creator of this world") && has(s, "version 2.0.0") && has(s, "26 of them"), "se presenta, con la versión y las figuras");
    if (!check(p.choosing() && p.menu().title == "TrAsToRiLlo" && p.menu().buttons.size() == 7, "seis temas y adiós, ninguno del juego")) {
        for (const std::string& b : p.menu().buttons) std::printf("      <%s>\n", b.c_str());
    }
    s = p.choose("About your origami figures...");
    check(has(s, "1 of 26") && has(s, "2 more") && !kits(), "con una, faltan dos");
    const std::string clue = "Can you give me a clue?";
    {
        std::set<std::string> told, with, spots(names.begin(), names.end());
        for (int i = 0; i < wandererClues(); ++i) with.insert(wandererClueFigure(i));
        check(with == spots && size_t(wandererClues()) == names.size(), "hay una pista para cada figura");
        std::string first;
        for (size_t i = 0; i + 1 < names.size(); ++i) {
            s = p.choose(clue);
            if (!check(s.size() == 1 && p.choosing(), "una pista cada vez")) break;
            if (!i) first = s[0];
            told.insert(s[0]);
        }
        check(told.size() == names.size() - 1, "ninguna repetida, ni de la que ya está encontrada: " + std::to_string(told.size()));
        s = p.choose(clue);
        check(s.size() == 1 && s[0] == first, "y vuelta a empezar");
    }
    s = p.choose("Did you really create the world?");
    check(has(s, "2.0.0"), "la versión");
    s = p.choose("Can I buy you a coffee?");
    check(has(s, "ko-fi.com") && !p.pages && p.menu().buttons.size() == 2, "el café: primero pregunta");
    p.choose("Maybe later.");
    check(!p.pages, "que no: no abre nada");
    p.choose("Can I buy you a coffee?");
    p.choose("Sure. Open your page in the web browser.");
    check(p.pages == 1, "que sí: abre la página, una vez");
    s = p.choose("Have you made any other worlds?");
    check(has(s, "WakerQuest") && has(s, "Mareshine") && has(s, "QuestGP") && has(s, "github.com/Trastorillo") && !p.ports && p.menu().buttons.size() == 2, "los otros ports: primero pregunta");
    p.choose("I think you need to lie down.");
    check(!p.ports, "que no: no abre nada");
    p.choose("Have you made any other worlds?");
    p.choose("Show me. Open your GitHub in the web browser.");
    check(p.ports == 1 && p.pages == 1, "que sí: abre el GitHub, una vez, y no el café");
    p.bye();

    // Lo que opinan de él: a Moira, en su tienda
    {
        const std::string ask = "Who's the man who says he made the world?";
        int asked = 0, told = 0;
        for (const Record& r : esm.records()) {
            if (r.type != fourcc("ACHR")) continue;
            const uint32_t base = p.w->baseOf(r.formId);
            const bool one = base == 0x0002D3C0 || (base >= 0x00000A60 && base <= 0x00000A6F);
            if (!one || !db.topics.at(kWandererWho).infos.size()) continue;
            p.call(0x109E, r.formId);
            p.w->cellReady(true);
            for (int i = 0; i < 20; ++i) p.tick(0.1f);
            p.conversationWith = r.formId;
            const size_t from = p.said.size();
            if (p.w->talkTo(r.formId)) p.listen(from, false);
            auto offered = [&] { return p.choosing() && std::find(p.menu().buttons.begin(), p.menu().buttons.end(), ask) != p.menu().buttons.end(); };
            for (int i = 0; i < 8 && p.choosing() && !offered(); ++i) {
                const size_t now = p.said.size();
                p.w->pressButton(int(p.menu().buttons.size()) - 1), p.listen(now, false);
                if (!p.choosing() && p.w->talkTo(r.formId)) p.listen(now, false);
            }
            const std::string who = p.w->refName(r.formId);
            if (offered()) {
                ++asked;
                std::printf("    %s\n", who.c_str());
                s = p.choose(ask);
                told += s.size() == 1;
            } else {
                std::printf("    %s: no sale%s\n", who.c_str(), p.choosing() ? "" : ", no se habla");
            }
            for (int i = 0; i < 4; ++i) p.bye(), p.listen(p.said.size(), false, 40);
        }
        check(asked >= 8 && told == asked, "los vecinos opinan de él: " + std::to_string(told));
        p.conversationWith = 0;
        p.call(0x109E, 0x00055470);
        p.w->cellReady(true);
        for (int i = 0; i < 20; ++i) p.tick(0.1f);
    }

    // Los kits los da él
    for (int i = 1; i < 7; ++i) {
        p.w->foundOrigami(names[size_t(i)]);
        if (p.w->menuOpen()) p.w->pressButton(0);
    }
    check(!kits() && p.w->kitsOwed() == 2, "con 7 figuras, 2 kits esperando y ninguno dado");
    const std::vector<uint8_t> waiting = p.w->saveGame();
    s = p.greet();
    check(has(s, "found some of my figures"), "se le nota que lo sabe");
    s = p.choose("About your origami figures...");
    check(has(s, "7 of 26") && has(s, "2 Power Armor Repair Kits") && kits() == 2 && !p.w->kitsOwed(), "da los dos");
    s = p.choose("About your origami figures...");
    check(has(s, "2 more") && kits() == 2, "y no los da dos veces");
    p.bye();
    for (size_t i = 7; i < names.size(); ++i) {
        p.w->foundOrigami(names[i]);
        if (p.w->menuOpen()) p.w->pressButton(0);
    }
    p.greet();
    p.choose("About your origami figures...");
    s = p.choose("About your origami figures...");
    check(kits() == 8 && has(s, "All 26"), "las 26: 8 kits en total");
    check(p.choosing() && !std::count(p.menu().buttons.begin(), p.menu().buttons.end(), clue), "y ya no hay pistas que pedir");
    p.bye();

    // Partidas
    check(p.w->loadGame(waiting, &err) && p.w->kitsOwed() == 2 && !kits() && p.w->baseOf(kWandererRef) == kWandererBase, "se guarda, con los kits pendientes " + err);
    p.w->cellReady(true);
    for (int i = 0; i < 50; ++i) p.tick(0.1f);
    check(std::count(p.w->actorsHere().begin(), p.w->actorsHere().end(), kWandererRef) == 1, "y sigue habiendo uno");
    std::vector<SaveSection> secs;
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> old;
    unpackSave(waiting, secs);
    for (const SaveSection& x : secs)
        if (x.tag != fourcc("KITS")) old.push_back({x.tag, {x.data, x.data + x.size}});
    check(old.size() + 1 == secs.size() && p.w->loadGame(packSave(old), &err) && !p.w->kitsOwed(), "en una partida de antes, los que ya se dieron no se repiten");
    std::printf("%d fallos\n", failures);
    return failures ? 1 : 0;
}
