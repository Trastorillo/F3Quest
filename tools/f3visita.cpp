// Viajar a la partida de un amigo (world/friend_visit), sin gafas:
//   red visita prueba <Data>            partidas de verdad en este PC, sin avisar a la red: viajar desde el mapa, verse, ir detrás
//                                       del amigo, volver desde la pausa, y todo lo que puede ir mal
//   red visita radio <Data>            Galaxy News Radio, dos horas cada uno: jugando solo, con la tanda de canciones cortada y de visita pone
//                                       canciones entre las noticias; con Fallout - Sound.bsa, además, que todas se abren y suenan
//   red visita objetos <Data> [viajero] coger, dejar y repartirse objetos en la partida del amigo, y volver con lo que se lleve encima;
//                                       viajero: con el personaje del online, que es quien se lo queda
//   red visita comercio <Data>          el invitado compra y vende a los comerciantes, con cortes y los dos a por lo mismo
//   red visita puertas <Data>           el invitado abre puertas, fuerza cerraduras y usa ordenadores: torretas y puertas del anfitrión
//   red visita enemigos <Data> <celda> [mala|buena] [registro]  (mala: con una red que pierde y tarda) dos mundos en red: posición, salud, muerte y vuelta a la partida propia
//   red visita personaje <Data>        el personaje del online, cómo se ven los dos y el escenario del anfitrión
//   red visita voces <Data> [mala]      el invitado oye lo que le dicen al anfitrión, donde se lo dicen, y solo mira
//   red visita quietos <Data> <celda>   con el combate de verdad: de visita nadie anda, pelea ni le hace daño al jugador
#include <random>
#include <set>

#include "audio/decode.h"
#include "audio/mixer.h"
#include "audio/soundscape.h"
#include "coop_friends.h"
#include "data/bsa.h"
#include "script/opcodes.h"
#include "world/collision.h"
#include "world/combat.h"
#include "world/facegen.h"

namespace {

// Que las canciones no solo se elijan: se sacan del BSA, se decodifican enteras y suenan
void songsPlay(const EsmFile& esm, const std::string& dir, const std::set<uint32_t>& songs) {
    f3::audio::SoundFiles files;
    auto bsa = std::make_unique<BsaArchive>();
    if (!bsa->open(dir + "/Fallout - Sound.bsa")) { std::puts("     (sin Fallout - Sound.bsa: no se prueba el sonido)"); return; }
    files.addArchive(std::move(bsa));
    size_t good = 0;
    for (uint32_t id : songs) {
        f3::audio::SoundDef d;
        std::vector<uint8_t> bytes;
        auto pcm = std::make_shared<f3::audio::Pcm>();
        std::string err = "no está";
        if (!f3::audio::readSoundDef(esm, id, d) || !files.readArchived(d.file, bytes) ||
            !f3::audio::decode(bytes.data(), bytes.size(), *pcm, &err)) {
            std::printf("     %08X %s: %s\n", id, d.file.c_str(), err.c_str());
            continue;
        }
        f3::audio::Mixer mixer(48000);
        const int voice = mixer.play(pcm, {});
        std::vector<float> out(4800 * 2);
        for (int i = 0; i < 100; ++i) mixer.render(out.data(), 4800);  // 10 s
        const bool ok = voice && mixer.playing(voice) && mixer.takePeak() > 0.01f && pcm->seconds() > 30;
        good += ok;
        if (!ok) std::printf("     %s: %.0f s, no suena\n", d.file.c_str(), pcm->seconds());
    }
    CHECK(good == songs.size(), std::to_string(good) + " de " + std::to_string(songs.size()) + " canciones se abren y suenan");
}

// Las canciones las elige la emisora con guiones que cuentan las que lleva: de visita también tienen que correr
int radio(const std::string& dir) {
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, dir, &err) || !db.load(esm, &err)) { std::printf("%s\n", err.c_str()); return 1; }
    Table t(esm, db);
    Friend &a = t.a, &b = t.b, &c = t.c;
    if (!t.start()) return 1;
    a.go(t.form("MegatonWorld")), c.go(t.form("MegatonWorld"));
    t.run(0.5);
    struct Heard { int songs = 0, talk = 0, longest = 0; std::set<uint32_t> which; };
    auto listen = [&](Friend& p) {
        Heard h;
        p.as([&] {
            uint32_t gnr = 0;
            for (const auto& s : p.w->stations())
                if (s.name == "Galaxy News Radio") gnr = s.ref;
            p.w->tune(0), p.w->tune(gnr);
            p.lines.clear();
            const int marker = p.w->quests().getStage(t.form("MS18"));
            // En la prueba cada frase o canción dura 1 s: 2 horas son miles de trozos
            for (int i = 0; i < 7200 * 5; ++i) p.w->tick(0.2f);
            CHECK(gnr && p.w->quests().getStage(t.form("MS18")) == marker, "llega Galaxy News Radio, y oírla no mueve misiones");
        });
        int row = 0;
        for (const SpeechLine& l : p.lines) {
            const auto it = db.infos.find(l.info);
            const bool song = it != db.infos.end() && size_t(l.response) < it->second.responses.size() && it->second.responses[size_t(l.response)].sound;
            if (song) ++h.songs, h.which.insert(it->second.responses[size_t(l.response)].sound), row = 0;
            else ++h.talk, h.longest = std::max(h.longest, ++row);
        }
        std::printf("     %d canciones (%zu distintas) y %d frases; lo más que habla seguido, %d\n", h.songs, h.which.size(), h.talk, h.longest);
        return h;
    };
    std::puts("Jugando solo");
    const Heard alone = listen(c);
    CHECK(alone.songs > 100 && alone.which.size() >= 15 && alone.longest < 60, "pone música");
    songsPlay(esm, dir, alone.which);

    // Con dos canciones puestas de la tanda de tres, que la emisión empiece otra vez
    const uint32_t gnrQuest = t.form("RadioGalaxyNewsQuest");
    constexpr uint32_t kSongsPlayed = 9;
    auto call = [&](const char* fn, uint32_t target) {
        ScriptCall k;
        k.op = opcodeByName(fn), k.target = target, k.explicitTarget = target != 0;
        c.as([&] { c.w->quests().call(k); });
    };
    auto twoSongs = [&] {
        for (int i = 0; i < 20000 && c.w->quests().getRemoteVar(gnrQuest, kSongsPlayed) != 2; ++i) c.as([&] { c.w->tick(0.2f); });
        return c.w->quests().getRemoteVar(gnrQuest, kSongsPlayed) == 2;
    };
    std::puts("Jugando solo, y un DLC hace mirar las emisoras a mitad de la tanda");
    CHECK(twoSongs(), "van dos canciones");
    call("ForceRadioStationUpdate", 0);
    const Heard updated = listen(c);
    CHECK(updated.songs > 100 && updated.which.size() >= 15 && updated.longest < 60, "sigue poniendo música");
    std::puts("Jugando solo, y la antena de Three Dog empieza la emisión de nuevo a mitad de la tanda");
    CHECK(twoSongs(), "van dos canciones");
    call("StartRadioConversation", c.w->station());
    const Heard again = listen(c);
    CHECK(again.songs > 100 && again.which.size() >= 15 && again.longest < 60, "sigue poniendo música");
    CHECK(t.offer() && t.travel() && t.until(10, [&] { return t.away(); }), "Bob viaja a la partida de Alice: " + b.last());
    std::puts("El anfitrión, con visita");
    const Heard host = listen(a);
    CHECK(host.songs > 100 && host.which.size() >= 15 && host.longest < 60, "pone música");
    std::puts("El invitado");
    const Heard guest = listen(b);
    CHECK(guest.songs > 100 && guest.which.size() >= 15 && guest.longest < 60, "pone música");
    return failures ? 1 : 0;
}

int test(const std::string& dir) {
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, dir, &err) || !db.load(esm, &err)) { std::printf("%s\n", err.c_str()); return 1; }
    Table t(esm, db);
    Friend &a = t.a, &b = t.b, &c = t.c;
    double& now = t.now;
    auto F = [&](const char* edid) { return t.form(edid); };
    auto run = [&](double time) { t.run(time); };
    auto until = [&](double time, const std::function<bool()>& f) { return t.until(time, f); };
    auto away = [&] { return t.away(); };
    auto offer = [&] { return t.offer(); };
    auto travel = [&] { return t.travel(); };
    if (!t.start()) return 1;
    const uint32_t megaton = F("MegatonWorld"), wasteland = F("Wasteland"), supply = F("MegatonCratersideSupply"), lookout = F("DLC4Pointlookout");
    const uint32_t caps = F("Caps001"), quest = F("MS11");
    // Que se note de quién es cada mundo y cada personaje
    a.go(megaton);
    a.w->setQuestStage(quest, 10);
    a.cs.addItem(P, caps, 55, true), b.cs.addItem(P, caps, 777, true);
    run(0.5);
    uint32_t dead = 0;
    for (uint32_t id : a.w->actorsInPlayerCell())
        if (!dead && a.w->enabled(id) && !a.w->isEssential(id)) dead = id;
    a.w->combatHooks().kill(dead, P);
    run(0.5);
    const int bobCaps = b.cs.itemCount(P, caps), aliceCaps = a.cs.itemCount(P, caps), stageB = b.w->quests().getStage(quest);
    CHECK(dead && bobCaps != aliceCaps && a.w->quests().getStage(quest) != stageB, "dos partidas distintas: chapas, una misión y un muerto");

    std::puts("Viajar desde el mapa");
    CHECK(offer(), "Alice pide ayuda y Bob la encuentra");
    CharacterMenus& m = b.cs.menus();
    CHECK(b.map(help_text::mark("Alice")) && m.pipState().buttonA == "Travel", "en el mapa, sobre su baliza, el botón es Travel");
    m.input(MenuInput::Accept);
    CHECK(m.open() && m.pipState().buttonA == "Sure? Travel" && !b.help.visit().calling(), "pide confirmarlo, como el viaje rápido");
    m.input(MenuInput::Back);
    CHECK(m.open() && m.pipState().buttonA == "Travel", "B: no");
    m.input(MenuInput::Accept);
    const std::vector<uint8_t> before = b.save();
    b.told.clear(), a.told.clear();
    b.fullLoads = 0;
    m.input(MenuInput::Accept);
    CHECK(!m.open() && until(1, [&] { return b.said(help_text::traveling("Alice")); }) && b.asked == 1, "la segunda vez se va: " + b.last());
    const double t0 = now;
    CHECK(until(10, away), "llega");
    std::printf("     en %.2f s; su mundo ocupa %zu bytes\n", now - t0, a.save().size());
    CHECK(b.fullLoads == 1 && !b.home.empty(), "con una sola carga, y su partida guardada antes");
    CHECK(b.space() == megaton && b.said(help_text::arrived("Alice")), b.last());
    CHECK(until(3, [&] { return b.sees(a) && a.sees(b); }), "se ven el uno al otro, en su sitio");
    CHECK(a.said(help_text::here("Bob")) && b.besides == 1, "Alice se entera: " + a.last() + " Y Bob se pone a su lado");
    CHECK(b.w->quests().getStage(quest) == a.w->quests().getStage(quest) && b.w->isDead(dead), "el mundo es el de Alice: su misión y su muerto");
    CHECK(b.cs.itemCount(P, caps) == bobCaps && b.w->playerName() == "Bob", "y el personaje es el de Bob: sus chapas y su nombre");

    std::puts("De visita");
    CHECK(!b.w->canSave() && !b.w->fightingEnabled() && !b.w->activationEnabled(), "ni guarda, ni pelea, ni activa nada");
    CHECK(b.line(help_text::kBack) && !b.line("SAVE GAME") && !b.line(help_text::kSend) && !b.line(help_text::kDetect), "en la pausa, BACK TO MY OWN BUSINESS, y nada de guardar ni de balizas");
    CHECK(a.line(help_text::kBack) && a.line("SAVE GAME") && !a.line(help_text::kRemove), "Alice también la tiene, y sigue pudiendo guardar");
    {
        std::vector<uint32_t> stuck;
        std::vector<std::array<float, 3>> at;
        for (uint32_t id : b.w->actorsInPlayerCell())
            if (std::array<float, 3> p; b.w->refPos(id, p.data())) stuck.push_back(id), at.push_back(p);
        const int stage = b.w->quests().getStage(quest);
        b.w->setQuestStage(quest, 100), b.w->combatHooks().startCombat(stuck.empty() ? 0 : stuck[0], P);
        run(5);
        float moved = 0;
        for (size_t i = 0; i < stuck.size(); ++i) {
            float p[3];
            b.w->refPos(stuck[i], p);
            moved = std::max(moved, std::hypot(p[0] - at[i][0], p[1] - at[i][1]));
        }
        CHECK(!stuck.empty() && moved < 1 && b.w->quests().getStage(quest) == stage && !b.w->combatHooks().isInCombat(stuck[0]),
              "el mundo se queda como estaba al llegar (" + std::to_string(stuck.size()) + " personajes quietos)");
    }
    CHECK(!contains(a.save(), "Bob"), "en la partida de Alice no queda nada de Bob");
    a.go(supply);
    CHECK(until(3, [&] { return b.space() == supply && b.sees(a); }) && b.movedTo == supply && b.fullLoads == 1, "Alice entra en una tienda y Bob va detrás");
    {
        const uint32_t door = F("MS01RedJailCellDoorREF");
        auto state = [&](Friend& p) {
            ScriptCall get;
            get.op = 0x109D, get.target = door, get.explicitTarget = true;
            return p.w->call(get);
        };
        auto change = [&](bool open) {
            ScriptCall set;
            set.op = 0x10DD, set.target = door, set.explicitTarget = true;
            ScriptArg arg;
            arg.kind = ScriptArg::kNumber, arg.num = open;
            set.args.push_back(arg);
            a.w->call(set);
        };
        const bool was = state(a) == 1;
        a.w->visitDoorState(door, !was);
        CHECK(door && !a.w->isLoadDoor(door) && state(a) == (was ? 1 : 3), "un aviso remoto no cambia la puerta del anfitrión");
        change(!was);
        CHECK(until(2, [&] { return state(b) == (was ? 3 : 1); }), "Bob recibe el cambio de la puerta de la cárcel");
        change(was);
        CHECK(until(2, [&] { return state(b) == (was ? 1 : 3); }), "Bob recibe también el cambio inverso");
    }
    a.go(lookout);
    CHECK(until(3, [&] { return b.space() == lookout && b.sees(a); }), "se va a Point Lookout, y Bob con ella");
    a.go(wasteland);
    CHECK(until(3, [&] { return b.space() == wasteland && b.sees(a); }), "y al Yermo");
    {
        float at[3];
        a.w->playerSpace(at);
        at[0] += 30000;
        a.w->setPlayerPos(at, 0);
        CHECK(until(4, [&] { return b.sees(a) && std::hypot(a.pose.eye[0] - b.pose.eye[0], a.pose.eye[1] - b.pose.eye[1]) < 200; }), "un viaje rápido de Alice en el mismo mundo: Bob, con ella");
    }
    c.pause(help_text::kDetect);
    run(2);
    c.told.clear();
    if (!c.all().empty()) c.help.travelTo(c.all()[0].id);
    CHECK(c.said(help_text::closed("Alice")) && !c.help.visit().busy(), "a Carol, mientras, no la deja: " + c.last());

    std::puts("Volver");
    b.told.clear(), a.told.clear();
    b.fullLoads = 0;
    CHECK(b.pause(help_text::kBack), "BACK TO MY OWN BUSINESS");
    CHECK(until(2, [&] { return !away(); }) && b.said(help_text::kHome) && b.fullLoads == 1 && b.space() == supply, b.last());
    {
        Friend d(esm, db, "Dan");
        d.as([&] { return d.w->loadGame(b.home, &err); });
        const std::vector<uint8_t> clean = d.save();
        // Bob ha seguido 1 fotograma: se compara recién cargada
        b.as([&] { return b.w->loadGame(b.home, &err); });
        CHECK(!body(b.home).empty() && body(b.save()) == body(clean) && body(clean) == body(b.home) && body(before).size() == body(b.home).size(), "su partida es la misma, byte a byte");
        d.as([&] { return d.w->loadGame(b.kept, &err); });
        CHECK(b.kept != b.home && b.hero.empty() && body(d.save()) == body(clean), "y con lo que llevaba puesto encima, que es lo mismo, también");
    }
    CHECK(b.cs.itemCount(P, caps) == bobCaps && b.w->quests().getStage(quest) == stageB && !b.w->isDead(dead) && b.w->canSave() && b.w->fightingEnabled(), "con lo suyo, y todo otra vez en marcha");
    run(1);
    CHECK(a.said(help_text::left("Bob")) && !a.help.net().raised() && !a.help.visit().busy(), "Alice se entera, y su baliza se quita: " + a.last());

    std::puts("Entrar cuando Alice está ocupada");
    a.go(supply);
    run(1.2);
    CHECK(offer(), "Alice vuelve a pedir ayuda");
    a.w->openPipBoy();
    b.told.clear();
    b.home.clear();
    CHECK(offer() && travel(), "Bob viaja con el Pip-Boy de Alice abierto");
    run(3);
    CHECK(!away() && b.said(help_text::waiting("Alice")) && b.home.empty() && b.w->canSave(), "espera en su partida: " + b.last());
    a.cs.closeMenu();
    CHECK(until(3, away) && b.space() == supply, "lo cierra y entra, directo al interior");
    run(1);
    b.told.clear();
    CHECK(a.pause(help_text::kBack) && !a.help.net().raised() && !a.help.visit().busy(), "Alice elige BACK TO MY OWN BUSINESS: fin de la baliza");
    CHECK(until(2, [&] { return !away(); }) && b.said(help_text::ended("Alice")) && b.cs.itemCount(P, caps) == bobCaps && !b.w->visiting(), "y Bob vuelve a su partida: " + b.told.front());

    std::puts("Cortes");
    run(1);
    CHECK(offer() && travel() && until(5, away), "otra vez dentro");
    run(1);
    b.told.clear();
    a.on = false;
    run(8);
    CHECK(away(), "8 s sin wifi no lo echan");
    a.on = true;
    run(2);
    const bool again = b.sees(a);
    a.on = false;
    CHECK(again && until(12, [&] { return !away(); }) && b.said(help_text::cut("Alice")), "a los 10 s, sí: " + b.last());
    a.on = true;
    a.told.clear();
    run(2);
    CHECK(!a.help.visit().together() && a.help.net().raised(), "Alice sigue sola, con su baliza");
    CHECK(offer() && travel() && until(5, away), "y se puede volver a entrar");
    run(1);
    a.told.clear();
    b.on = false;
    CHECK(until(12, [&] { return !a.help.visit().together(); }) && a.said(help_text::dropped("Bob")), "si es Bob el que se pierde: " + a.last());
    b.on = true;
    CHECK(until(12, [&] { return !away(); }) && !b.w->visiting(), "y a la vuelta está en su partida");
    run(1);
    CHECK(offer() && travel() && until(5, away), "dentro otra vez");
    run(1);
    b.told.clear();
    {
        const std::vector<uint8_t> save = a.save();
        a.as([&] { return a.w->loadGame(save, &err); });
        CHECK(until(3, [&] { return !away(); }) && b.said(help_text::ended("Alice")), "Alice carga otra partida: Bob vuelve a la suya");
    }

    std::puts("Lo que no se puede");
    run(1);
    CHECK(offer(), "Alice pide ayuda otra vez");
    uint32_t foe = 0;
    for (uint32_t id : b.w->actorsInPlayerCell())
        if (!foe && b.w->enabled(id)) foe = id;
    b.w->combatHooks().startCombat(foe, P);
    b.told.clear();
    b.map(help_text::mark("Alice"));
    b.cs.takeNotices();
    m.input(MenuInput::Accept);
    for (const std::string& s : b.cs.takeNotices()) b.told.push_back(s);
    CHECK(foe && m.pipState().buttonA == "Travel" && b.last().find("enemies") != std::string::npos, "con enemigos cerca: " + b.last());
    b.cs.closeMenu();
    b.w->combatHooks().stopCombat(foe);
    a.go(lookout);
    run(1.5);
    CHECK(b.all().size() == 1 && !b.all()[0].onMap, "Alice, en Point Lookout: no sale en el mapa de Bob");
    CHECK(b.map(help_text::elsewhere("Alice")) && m.pipState().highlight == help_text::elsewhere("Alice") && m.pipState().buttonA == "Travel", "pero sí en la lista: " + m.pipState().highlight);
    m.input(MenuInput::Accept), m.input(MenuInput::Accept);
    CHECK(until(5, away) && b.space() == lookout, "y se viaja igual");
    b.pause(help_text::kBack);
    until(2, [&] { return !away(); });
    run(1);
    b.told.clear();
    CHECK(offer() && travel() && until(1, [&] { return b.help.visit().calling(); }), "la última: Alice cierra el juego mientras Bob llama");
    a.on = false;
    CHECK(until(15, [&] { return !b.help.visit().calling(); }) && !away() && b.said(help_text::noAnswer("Alice")) && b.w->canSave(), "y se queda en su partida: " + b.last());
    {
        // Un mundo estropeado o de otros datos: se queda en su partida
        const std::vector<uint8_t> own = b.save();
        std::vector<uint8_t> theirs = a.save(), bad = theirs;
        bad[bad.size() / 2] ^= 0x40;
        const bool no = b.as([&] { return b.w->visitGame(own, b.w->onlineGame(), bad, &err); });
        std::vector<uint8_t> cut(theirs.begin(), theirs.begin() + long(theirs.size() / 2));
        const bool no2 = b.as([&] { return b.w->visitGame(own, b.w->onlineGame(), cut, &err); });
        CHECK(!no && !no2 && !b.w->visiting() && body(b.save()) == body(own), "un mundo que llega mal no toca nada: " + err);
    }
    for (Friend* p : {&a, &b, &c}) p->help.close();
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}

// Comprar y vender de visita, con Moira en su tienda: cada uno con sus chapas, y ni se pierde ni se duplica nada
int trading(const std::string& dir) {
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, dir, &err) || !db.load(esm, &err)) { std::printf("%s\n", err.c_str()); return 1; }
    Table t(esm, db);
    Friend &a = t.a, &b = t.b;
    if (!t.start()) return 1;
    const uint32_t supply = t.form("MegatonCratersideSupply"), caps = t.form("Caps001"), stim = t.form("Stimpak"), pistol = t.form("Weap10mmPistol"), cola = t.form("NukaCola");
    auto has = [&](Friend& p, uint32_t form, uint32_t who = P) { return p.cs.itemCount(who, form); };
    auto row = [&](const std::string& start) {
        CharacterMenus& m = b.cs.menus();
        for (int i = 0; i < 90; ++i) m.input(MenuInput::Up);
        for (int i = 0; i < 90; ++i) {
            const MenuScreen s = m.screen();
            // Entero, o seguido de la cantidad: "Nuka-Cola" no es "Nuka-Cola Truck"
            const std::string text = s.selected >= 0 ? s.lines[size_t(s.selected)].text : "";
            if (text == start || text.rfind(start + " (", 0) == 0) return true;
            m.input(MenuInput::Down);
        }
        return false;
    };
    auto name = [&](uint32_t form) { return a.cs.formName(form); };
    b.cs.addItem(P, caps, 1000, true), b.cs.addItem(P, pistol, 1, true), b.cs.setItemCondition(P, pistol, 0.5f), b.cs.equipItem(P, pistol, false, true);
    a.go(supply), b.go(supply);
    t.run(0.5);
    a.w->passTime(std::fmod(12 - a.w->hour() + 48, 24), false);
    t.run(1);
    uint32_t moira = 0;
    int shops = 0, people = 0;
    for (uint32_t id : a.w->actorsInPlayerCell()) {
        const bool s = a.w->sells(id);
        std::printf("     %08X %s%s\n", id, a.w->refName(id).c_str(), s ? ": comercia" : "");
        ++people, shops += s;
        if (s) moira = id;
    }
    if (!check(moira != 0 && shops < people, "en la tienda comercia quien debe")) return 1;
    CHECK(t.offer() && t.travel() && t.until(5, [&] { return t.away(); }), "Bob llega a la partida de Alice");
    t.run(1);
    const uint32_t box = a.w->merchantStock(moira);
    CharacterMenus& m = b.cs.menus();
    auto shown = [&] { return m.kind() == CharacterMenus::kBarter; };
    auto all = [&](uint32_t form) { return has(a, form) + has(b, form) + has(a, form, moira) + (box != moira ? has(a, form, box) : 0); };
    auto same = [&] { return b.cs.itemsOf(box) == a.cs.itemsOf(box) && b.cs.merchantCaps(moira) == a.cs.merchantCaps(moira); };
    a.cs.addItem(box, stim, 3, true), a.cs.addItem(box, cola, 1, true), a.cs.addItem(box, caps, 200, true);

    std::puts("Abrir");
    const auto near = b.w->visitUsables();
    CHECK(std::count(near.begin(), near.end(), moira) && b.w->useText(moira).rfind("Trade with", 0) == 0, "al mirarla: " + b.w->useText(moira));
    b.w->activate(moira);
    CHECK(t.until(1, shown) && same(), "Bob abre la tienda y ve lo que vende ahora (" + std::to_string(a.cs.itemsOf(box).size()) + " cosas, " + std::to_string(a.cs.merchantCaps(moira)) + " chapas)");
    CHECK(!a.w->conversationWith() && !a.w->menuOpen(), "a Alice no se le abre nada");

    // Uno: si hay más de cinco, el menú pregunta cuántos
    auto one = [&] {
        m.input(MenuInput::Accept);
        if (m.screen().lines.back().text != "How many?") return;
        for (int i = 0; i < 8; ++i) m.input(MenuInput::PrevTab);
        m.input(MenuInput::Right), m.input(MenuInput::Accept);
    };

    // Quitar del trato lo que no se ha podido cerrar: está en el otro lado, con un +
    auto undo = [&](uint32_t form, MenuInput way) {
        m.input(way);
        while (row("+ " + name(form))) m.input(MenuInput::Accept);
        m.input(way);
    };

    std::puts("Comprar");
    const int stims = all(stim), money = all(caps), colas = all(cola);
    {
        const int cost = b.cs.price(stim, 1, true), his = has(b, stim), purse = has(b, caps), there = has(a, stim, box);
        CHECK(row(name(stim)), "elige " + name(stim));
        one();
        t.run(0.5);
        CHECK(has(b, stim) == his && has(a, stim, box) == there, "elegido, pero el trato no está cerrado");
        m.input(MenuInput::Alt);
        CHECK(has(b, stim) == his && has(b, caps) == purse, "hasta que contesta Alice no cambia nada");
        CHECK(t.until(1, [&] { return has(b, stim) == his + 1; }) && has(b, caps) == purse - cost && has(a, stim, box) == there - 1, "lo tiene, por " + std::to_string(cost) + " chapas");
        CHECK(t.until(1, same) && all(caps) == money && all(stim) == stims, "ella las cobra, y la lista queda igual en las dos gafas");
    }
    {
        const int left = has(b, caps), cost = b.cs.price(stim, 1, true), his = has(b, stim);
        b.cs.removeItem(P, caps, left - cost, true);
        const int total = all(caps);
        row(name(stim));
        one(), m.input(MenuInput::Alt), m.input(MenuInput::Alt);
        t.run(1);
        CHECK(has(b, stim) == his + 1 && !has(b, caps) && all(caps) == total && all(stim) == stims, "con chapas para uno, dos toques seguidos compran uno");
        b.told.clear(), b.cs.takeNotices();
        row(name(stim)), one(), m.input(MenuInput::Alt);
        const auto n = b.cs.takeNotices();
        t.run(0.5);
        CHECK(!n.empty() && has(b, stim) == his + 1, "sin chapas, no: " + (n.empty() ? "" : n[0]));
        undo(stim, MenuInput::Right);
        b.cs.addItem(P, caps, 500, true);
    }
    {
        const int n = has(a, cola, box), his = has(b, cola), purse = has(b, caps);
        CHECK(row(name(cola)), "elige " + name(cola));
        one();
        a.cs.transfer(box, cola, -1, true, true);
        m.input(MenuInput::Alt);
        t.run(1);
        CHECK(n && has(b, cola) == his && has(b, caps) == purse && all(cola) == colas && same(), "si Alice se lo lleva a la vez, Bob no paga");
    }

    std::puts("Vender");
    {
        const int pay = b.cs.price(pistol, 0.5f, false), purse = has(b, caps), total = all(caps), guns = all(pistol), hers = a.cs.merchantCaps(moira);
        m.input(MenuInput::Right);
        CHECK(row(name(pistol)), "elige " + name(pistol));
        one(), m.input(MenuInput::Alt), m.input(MenuInput::Alt);
        CHECK(t.until(1, [&] { return !has(b, pistol); }) && has(b, caps) == purse + pay && !b.cs.isEquipped(P, pistol), "la vende una vez, por " + std::to_string(pay) + " chapas, y ya no la lleva en la mano");
        t.run(0.5);
        CHECK(all(caps) == total && all(pistol) == guns && a.cs.merchantCaps(moira) == hers - pay && same(), "y la tiene ella");
    }
    {
        b.cs.addItem(P, pistol, 1, true);
        const int inBox = has(a, caps, box), on = box != moira ? has(a, caps, moira) : 0;
        a.cs.removeItem(box, caps, inBox, true);
        if (on) a.cs.removeItem(moira, caps, on, true);
        t.run(0.1);
        const int purse = has(b, caps);
        b.told.clear();
        if (row(name(pistol))) one(), m.input(MenuInput::Alt);  // la lista de Bob aún puede no saberlo
        t.run(1);
        CHECK(has(b, pistol) == 1 && has(b, caps) == purse, "si no le quedan chapas, no compra");
        a.cs.addItem(box, caps, inBox + on, true);
        t.run(0.5);
        undo(pistol, MenuInput::Left);
    }

    std::puts("Un trato con las dos cosas");
    {
        // Ni Bob tiene chapas ni Moira para la pistola entera: se cierra por la diferencia
        a.cs.addItem(box, stim, 9, true);
        b.cs.removeItem(P, caps, has(b, caps), true);
        b.cs.setItemCondition(P, pistol, 1);
        t.run(0.5);
        // Lo puesto a mano en la caja de Alice no avisa a Bob: que vuelva a abrir la tienda
        b.cs.closeMenu();
        t.run(0.3);
        b.w->activate(moira);
        CHECK(t.until(1, shown) && same(), "abre otra vez y ve lo que hay ahora");
        m.input(MenuInput::Right);
        const int total = all(caps), stims2 = all(stim), his = has(b, stim), hers = a.cs.merchantCaps(moira);
        CHECK(row(name(pistol)), "vende " + name(pistol)); m.input(MenuInput::Accept), m.input(MenuInput::Left);
        CHECK(row(name(stim)), "y compra " + name(stim)); m.input(MenuInput::Accept);
        if (m.screen().lines.back().text == "How many?") {
            for (int i = 0; i < 8; ++i) m.input(MenuInput::PrevTab);
            m.input(MenuInput::Right), m.input(MenuInput::Right), m.input(MenuInput::Accept);
        } else m.input(MenuInput::Accept);
        const int back = -b.cs.dealTotal(moira, {{stim, 2}}, {{pistol, 1}});
        std::printf("     %s\n", m.screen().status.c_str());
        m.input(MenuInput::Alt);
        CHECK(t.until(1, [&] { return has(b, stim) == his + 2; }) && !has(b, pistol) && has(b, caps) == back && a.cs.merchantCaps(moira) == hers - back, "se cierra de una vez, y a Bob le dan " + std::to_string(back));
        t.run(0.5);
        CHECK(all(caps) == total && all(stim) == stims2 && same(), "y las cuentas cuadran");
        b.cs.addItem(P, caps, 500, true);
    }

    std::puts("Cortes");
    b.cs.closeMenu();
    t.run(0.3);
    b.w->activate(moira);
    CHECK(t.until(1, shown), "abre otra vez");
    for (int round = 0; round < 2; ++round) {
        const int total = all(caps), each = all(stim);
        row(name(stim));
        one(), m.input(MenuInput::Alt);
        if (round) t.run(0.05);
        a.on = false;                       // las gafas de Alice se apagan un momento
        t.run(3);
        a.on = true;
        t.run(2);
        CHECK(all(caps) == total && all(stim) == each && same(), "tras un corte corto, las cuentas cuadran");
    }
    {
        const int before = has(b, caps), n = has(b, stim), total = all(caps), each = all(stim);
        row(name(stim));
        one(), m.input(MenuInput::Alt);
        a.on = false;
        t.until(15, [&] { return !t.away(); });
        a.on = true;
        t.run(12);
        std::printf("     Bob: %d -> %d chapas, %d -> %d; en total %d -> %d y %d -> %d\n", before, has(b, caps), n, has(b, stim), total, all(caps), each, all(stim));
        CHECK(!t.away() && has(b, caps) == before && has(b, stim) == n && has(a, stim, box) + has(a, stim) + n == each, "si se corta para siempre, el trato no se hace");
    }
    return failures ? 1 : 0;
}

// Puertas, cerraduras y ordenadores de visita, en el Museo de Historia: su ordenador manda en las torretas y en las puertas del archivo
int doorsAndTerminals(const std::string& dir) {
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, dir, &err) || !db.load(esm, &err)) { std::printf("%s\n", err.c_str()); return 1; }
    Table t(esm, db);
    Friend &a = t.a, &b = t.b;
    if (!t.start()) return 1;
    constexpr uint32_t kTerm = 0xBAE99;
    const uint32_t museum = t.form("MuseumAmerican03"), racer = t.form("RedRacer03"), left = t.form("doorMoAHArchivesLeft"), right = t.form("doorMoAHArchivesRight");
    const uint32_t cage = t.form("redRacerStefansCageDoor"), cageKey = 0xC71E2;
    auto is = [](Friend& p, uint32_t ref, const char* what) { return p.w->refText(ref).find(std::string(" ") + what + " 1") != std::string::npos; };
    auto both = [&](uint32_t ref, const char* what, bool on) { return is(a, ref, what) == on && is(b, ref, what) == on; };
    auto lock = [&](uint32_t ref, bool on) {
        ScriptCall c;
        c.op = on ? 0x1072 : 0x1073, c.target = ref, c.explicitTarget = true;
        a.w->call(c);
    };
    CharacterMenus& m = b.cs.menus();
    auto pressed = [&](const std::string& start) {
        t.run(0.2);  // la pantalla de antes ya ha llegado
        const auto& all = b.w->menu().buttons;
        for (size_t i = 0; i < all.size(); ++i)
            if (all[i].rfind(start, 0) == 0) return b.as([&] { b.w->pressButton(int(i)); }), true;
        return false;
    };
    auto screen = [&] { return b.w->menuOpen() && b.w->menu().kind == MessageBox::kTerminal; };
    auto offers = [&](const std::string& start) {
        const auto& all = b.w->menu().buttons;
        return screen() && std::any_of(all.begin(), all.end(), [&](const std::string& x) { return x.rfind(start, 0) == 0; });
    };
    auto go = [&](uint32_t space) { return a.go(space) && t.until(6, [&] { return b.space() == space; }) && (b.w->cellReady(true), t.run(1), true); };
    // Con el stick, buscando el punto bueno
    auto pick = [&] {
        for (int i = 0; i < 50 && m.kind() == CharacterMenus::kLockpick && b.cs.menus().open(); ++i) m.input(MenuInput::Left);
        for (int i = 0; i < 50 && b.cs.menus().open(); ++i) m.input(MenuInput::Accept), m.input(MenuInput::Right);
        return !b.cs.menus().open();
    };
    std::vector<uint32_t> plain, away;  // las que se abren sin más, y las que llevan a otro sitio
    for (const Record* r : esm.cellChildren(*esm.byFormId(museum))) {
        const Record* base = r->type == fourcc("REFR") ? esm.byFormId(a.w->baseOf(r->formId)) : nullptr;
        if (!base || base->type != fourcc("DOOR") || !a.w->enabled(r->formId) || a.w->lockLevel(r->formId)) continue;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        esm.subRecords(*r, subs, scratch);
        const bool leads = std::any_of(subs.begin(), subs.end(), [](const SubRecord& x) { return x.type == fourcc("XTEL"); });
        if (leads) away.push_back(r->formId);
        else if (!a.w->hasActivate(r->formId)) plain.push_back(r->formId);
    }
    uint32_t turret = 0;
    {
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        esm.subRecords(*esm.byFormId(kTerm), subs, scratch);
        for (const SubRecord& x : subs) if (x.type == fourcc("XLKR") && x.size >= 4) std::memcpy(&turret, x.data, 4);
    }
    a.go(museum), b.go(museum);
    t.run(0.5);
    CHECK(!plain.empty() && !away.empty() && turret, "el sitio: " + std::to_string(plain.size()) + " puertas, " + std::to_string(away.size()) + " salidas y la torreta " + std::to_string(turret));
    CHECK(t.offer() && t.travel() && t.until(5, [&] { return t.away(); }), "Bob llega a la partida de Alice");
    t.run(1);
    if (failures) return 1;

    std::puts("Puertas");
    const uint32_t door = plain[0];
    b.w->activate(door);
    CHECK(is(b, door, "open"), "al abrirla Bob, en sus gafas se abre al momento");
    CHECK(t.until(1, [&] { return is(a, door, "open"); }), "y en la partida de Alice, también");
    b.w->activate(door);
    CHECK(t.until(1, [&] { return both(door, "open", false); }), "y la cierra");
    a.w->activate(door);
    CHECK(t.until(1, [&] { return both(door, "open", true); }), "la abre Alice");
    b.w->activate(door);
    CHECK(t.until(1, [&] { return both(door, "open", false); }), "y la cierra Bob");
    a.cs.openPauseMenu();
    b.w->activate(door);
    CHECK(t.until(1, [&] { return both(door, "open", true); }), "aunque Alice esté en un menú");
    a.cs.closeMenu();

    std::puts("Cerraduras");
    CHECK(both(left, "locked", true) && b.w->useText(left).find("[Locked") != std::string::npos, "la del archivo, con llave: " + b.w->useText(left));
    b.cs.takeNotices();
    b.w->activate(left);
    t.run(0.5);
    CHECK(!b.w->menuOpen() && !a.w->menuOpen() && both(left, "locked", true) && !is(b, left, "open"), "sin ganzúas no se abre, ni a Alice le sale nada");
    b.cs.addItem(P, CharacterSystem::kLockpick, 30, true), b.cs.setAV(P, av::Lockpick, 100);
    const double xp = t.xp(b), hers = t.xp(a);
    b.w->activate(left);
    CHECK(t.until(1, [&] { return b.w->menuOpen() && m.kind() == CharacterMenus::kLockpick; }) && !a.w->menuOpen(), "con ganzúas, a forzarla él");
    CHECK(pick() && t.until(1, [&] { return both(left, "locked", false); }), "la abre, y queda abierta en las dos partidas");
    CHECK(t.xp(b) > xp && t.xp(a) == hers, "la experiencia, para quien la ha forzado");
    b.w->activate(left);
    CHECK(t.until(1, [&] { return both(left, "open", true); }), "y ya se abre");
    lock(door, true);
    CHECK(t.until(1, [&] { return both(door, "locked", true); }), "si un guion cierra una, Bob lo ve");
    lock(door, false);
    CHECK(t.until(1, [&] { return both(door, "locked", false); }), "y si la abre");
    const uint32_t out = away[0];
    CHECK(!b.w->visitLock(out), "una salida abierta: hay que esperar a que pase Alice");
    lock(out, true);
    CHECK(t.until(1, [&] { return b.w->lockLevel(out) > 0; }) && b.w->visitLock(out) && t.until(1, [&] { return m.kind() == CharacterMenus::kLockpick && b.w->menuOpen(); }), "cerrada, la puede forzar");
    CHECK(pick() && t.until(1, [&] { return !a.w->lockLevel(out) && !b.w->lockLevel(out); }) && b.space() == museum, "y Alice ya puede pasar");

    std::puts("El ordenador");
    const auto near = b.w->visitUsables();
    CHECK(std::count(near.begin(), near.end(), kTerm), "se le ofrece: " + b.w->useText(kTerm));
    b.cs.setAV(P, av::Science, 0), b.cs.takeNotices();
    b.w->activate(kTerm);
    t.run(0.5);
    CHECK(!b.w->menuOpen() && !a.w->menuOpen() && a.w->terminalOf(kTerm) == 50, "sin saber de Ciencia, no");
    b.cs.setAV(P, av::Science, 100);
    b.w->activate(kTerm);
    CHECK(t.until(1, [&] { return b.w->menuOpen() && m.kind() == CharacterMenus::kHack; }), "sabiendo, a piratearlo");
    b.w->terminalDone(kTerm, true), b.cs.closeMenu();
    CHECK(t.until(1, screen) && a.w->terminalOf(kTerm) < 0 && !a.w->menuOpen(), "pirateado: le sale la pantalla a él, y a Alice no");
    std::string all;
    for (const std::string& x : b.w->menu().buttons) all += " <" + x + ">";
    std::printf("     %s:%s\n", b.w->menu().title.c_str(), all.c_str());
    const bool on = !a.w->isUnconscious(turret);
    for (int turn = 0; turn < 2; ++turn) {
        const bool now = !a.w->isUnconscious(turret);
        CHECK(pressed(now ? "Deactivate Turret" : "Activate Turret") && screen(), now ? "apagar la torreta" : "encender la torreta");
        CHECK(t.until(1, [&] { return a.w->isUnconscious(turret) == now; }) && t.until(1, [&] { return offers(now ? "Activate Turret" : "Deactivate Turret"); }), "hecho en la partida de Alice, y el menú cambia: " + b.w->menu().text);
    }
    CHECK(on == !a.w->isUnconscious(turret), "como estaba");
    if (offers("Secure Archives")) pressed("Secure Archives"), t.until(1, [&] { return offers("Open Archive"); });
    CHECK(t.until(1, [&] { return both(left, "locked", true) && both(left, "open", false); }), "cierra las puertas del archivo");
    CHECK(pressed("Open Archive") && t.until(1, [&] { return both(left, "open", true) && both(right, "open", true) && both(left, "locked", false) && both(right, "locked", false); }), "y las abre, en las dos partidas");
    t.run(0.3);
    const uint32_t top = b.w->menu().id;
    a.w->activate(kTerm);
    CHECK(a.w->menuOpen() && a.w->menu().id == top, "Alice usa el mismo a la vez");
    const bool was = a.w->isUnconscious(turret);
    b.told.clear();
    CHECK(pressed(was ? "Activate Turret" : "Deactivate Turret"), "Bob manda algo mientras");
    t.run(0.5);
    CHECK(a.w->isUnconscious(turret) == was && screen() && b.w->menu().id == top && a.w->menu().id == top, "su mundo está parado: tiene que esperar, y a ninguno se le cierra");
    a.w->pressButton(int(a.w->menu().buttons.size()) - 1);
    t.run(0.2);
    CHECK(pressed(was ? "Activate Turret" : "Deactivate Turret") && t.until(1, [&] { return a.w->isUnconscious(turret) != was; }), "cuando sale, sí");
    t.run(0.5);
    CHECK(pressed("Exit") && !b.w->menuOpen(), "Exit la apaga");

    std::puts("Lo que no");
    a.help.visit().items().askFirst(true);
    b.told.clear(), a.told.clear();
    b.w->activate(kTerm);
    t.run(0.5);
    CHECK(!screen() && a.said(help_text::wants("Bob")), "un desconocido sin permiso no usa ordenadores: " + a.last());
    lock(right, true), t.run(0.3);
    b.w->activate(right), t.run(0.5);
    CHECK(!b.w->menuOpen() && both(right, "locked", true), "ni abre cerraduras");
    b.w->activate(door);
    CHECK(t.until(1, [&] { return is(a, door, "open") == is(b, door, "open"); }), "las puertas sin llave, sí");
    a.help.visit().items().askFirst(false);
    b.w->activate(kTerm);
    CHECK(t.until(1, screen), "con permiso, otra vez");
    a.on = false;
    const bool off = a.w->isUnconscious(turret);
    pressed(off ? "Activate Turret" : "Deactivate Turret");
    CHECK(t.until(7, [&] { return !b.w->menuOpen(); }) && t.away(), "si Alice deja de contestar, la pantalla se apaga");
    a.on = true;
    t.run(3);
    CHECK(t.away() && a.w->isUnconscious(turret) != off && !b.w->menuOpen(), "la orden llega después, una vez, y no se le abre sola");
    b.w->activate(kTerm);
    CHECK(t.until(1, screen), "la vuelve a abrir");

    std::puts("Llaves");
    CHECK(go(racer) && !b.w->menuOpen(), "Alice se va: la pantalla de Bob se apaga, y va detrás");
    CHECK(both(cage, "locked", true), "una jaula con llave");
    a.cs.addItem(P, cageKey, 1, true);
    b.w->activate(cage);
    CHECK(t.until(1, [&] { return both(cage, "locked", false) && both(cage, "open", true); }), "con la que tiene Alice, Bob la abre");
    lock(cage, true), t.run(0.3);
    a.cs.removeItem(P, cageKey, 1, true), b.cs.addItem(P, cageKey, 1, true);
    b.w->activate(cage);
    CHECK(t.until(1, [&] { return both(cage, "locked", false); }), "y con la suya");

    std::puts("Con guion");
    {
        constexpr uint32_t kElsewhere = 0x25F70, kGame = 0x9595D, kScripted = 0x172E8;  // una que se abre desde otro sitio, y el juego de un ordenador
        CHECK(go(t.form("NtlGuardDepot01")), "a otro sitio");
        const auto last = [&](Friend& p) { return p.w->menu().title + p.w->menu().text; };
        const std::string hers = last(a);
        b.shownText.clear(), a.shownText.clear();
        b.w->activate(kElsewhere);
        t.run(0.5);
        CHECK(both(kElsewhere, "open", false) && !b.shownText.empty() && a.shownText.empty() && !a.w->menuOpen() && last(a) == hers, "una que se abre desde otro sitio se lo dice a Bob: " + b.shownText);
        for (int i = 0; i < 5 && b.w->menuOpen(); ++i) b.w->pressButton(0);
        CHECK(go(t.form("Tenpenny01")), "a la torre Tenpenny");
        const bool was = both(kScripted, "open", true);
        b.w->activate(kScripted);
        CHECK(t.until(2, [&] { return both(kScripted, "open", !was); }), "una con guion que la abre, en las dos partidas");
        CHECK(go(t.form("HubrisComics01")), "y a otro");
        b.w->activate(kGame);
        CHECK(t.until(1, screen) && !a.w->menuOpen(), "un ordenador con guion y submenús: " + b.w->menu().title);
        const uint32_t root = b.w->menu().id;
        int deep = 0, pages = 0, steps = 0;
        std::vector<uint32_t> path;
        std::set<std::pair<uint32_t, std::string>> tried;
        for (; steps < 200 && screen(); ++steps) {
            const MessageBox now = b.w->menu();
            const bool page = now.buttons.size() == 1 && now.buttons[0] == "Back";
            std::string to;
            for (const std::string& x : now.buttons) if (to.empty() && x != "Exit" && x != "Back" && tried.insert({now.id, x}).second) to = x;
            if (page) ++pages, to = "Back";
            if (to.empty()) to = offers("Back") ? "Back" : "Exit";
            pressed(to);
            t.run(0.25);
            if (screen() && b.w->menu().id != now.id && !page && to != "Back") ++deep;
        }
        CHECK(!b.w->menuOpen() && !a.w->menuOpen() && deep > 3 && steps < 200, "Bob lo recorre entero: " + std::to_string(steps) + " pasos, " + std::to_string(deep) + " submenús o páginas, " + std::to_string(pages) + " páginas; desde " + std::to_string(root));
    }

    std::puts("La vuelta");
    b.pause(help_text::kBack);
    CHECK(t.until(3, [&] { return !t.away(); }) && !b.w->visiting() && !b.w->menuOpen(), "Bob vuelve");
    CHECK(is(b, left, "locked") && b.w->terminalOf(kTerm) == 50 && !is(a, left, "locked") && a.w->terminalOf(kTerm) < 0, "en su partida todo sigue cerrado, y en la de Alice, abierto");

    std::puts("Recados");
    {
        f3net::Use u, back;
        u.what = f3net::Use::What::kScreen, u.ref = kTerm, u.form = top, u.view = f3net::Use::View::kResult, u.from = top, u.line = 2, u.deeper = true, u.options = {0, 2, 7};
        const auto good = f3net::packUse(u);
        CHECK(f3net::unpackUse(good, back) && back.options == u.options && back.deeper && back.line == 2 && back.from == top, "va y vuelve");
        bool cut = false;
        for (size_t i = 0; i < good.size(); ++i) cut = cut || f3net::unpackUse({good.begin(), good.begin() + long(i)}, back);
        f3net::Deal d;
        f3net::SceneNews n;
        CHECK(!cut && !f3net::unpackDeal(good, d) && !f3net::unpackScene(good, n), "cortado no vale, y una versión de antes lo tira");
    }
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}

int items(const std::string& dir, bool traveler) {
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, dir, &err) || !db.load(esm, &err)) { std::printf("%s\n", err.c_str()); return 1; }
    Table t(esm, db);
    Friend &a = t.a, &b = t.b;
    if (!t.start()) return 1;
    const uint32_t supply = t.form("MegatonCratersideSupply"), caps = t.form("Caps001"), stim = t.form("Stimpak"), pistol = t.form("Weap10mmPistol"),
                   cola = t.form("NukaCola"), quest = t.form("MS11");
    uint32_t key = 0;
    for (const Record& r : esm.records())
        if (!key && r.type == fourcc("KEYM")) key = r.formId;
    auto has = [&](Friend& p, uint32_t form, uint32_t who = P) { return p.cs.itemCount(who, form); };
    auto karma = [&](Friend& p) { return p.cs.getAV(P, av::Karma); };
    auto lies = [&](Friend& p, uint32_t ref) { uint32_t f; int n; float c; return p.w->lying(ref, f, n, c); };
    auto on = [&](Friend& p, uint32_t form) {  // cuántos hay de eso por el suelo
        int all = 0;
        for (uint32_t id : p.w->visitUsables()) { uint32_t f; int n; float c; if (p.w->lying(id, f, n, c) && f == form) all += n; }
        return all;
    };
    auto row = [&](Friend& p, const std::string& start) {  // elegir una línea del contenedor abierto
        CharacterMenus& m = p.cs.menus();
        for (int i = 0; i < 60; ++i) m.input(MenuInput::Up);
        for (int i = 0; i < 60; ++i) {
            const MenuScreen s = m.screen();
            if (s.selected >= 0 && s.lines[size_t(s.selected)].text.rfind(start, 0) == 0) return true;
            m.input(MenuInput::Down);
        }
        return false;
    };
    auto name = [&](uint32_t form) { return a.cs.formName(form); };

    a.cs.addItem(P, caps, 55, true), b.cs.addItem(P, caps, 700, true), b.cs.addItem(P, stim, 5, true);
    b.cs.addItem(P, pistol, 1, true), b.cs.setItemCondition(P, pistol, 0.31f), b.cs.equipItem(P, pistol, false, true);
    b.w->setQuestStage(quest, 10);
    const int stage = b.w->quests().getStage(quest);
    a.go(supply), b.go(supply);
    t.run(0.5);
    if (b.traveler = traveler; traveler) b.hero = b.as([&] { return b.w->onlineGame(); });  // uno igual que el suyo
    CHECK(t.offer() && t.travel() && t.until(5, [&] { return t.away(); }), "Bob llega a la partida de Alice");
    CHECK(has(b, caps) == a.cs.itemCount(P, caps) + 645 && has(b, stim) >= 5 && b.cs.isEquipped(P, pistol), "con lo que llevaba encima, y su pistola en la mano");
    t.run(1);

    std::puts("Coger cosas del suelo");
    std::vector<uint32_t> loose, boxes;
    for (uint32_t id : b.w->visitUsables()) {
        if (b.w->mayLend(id)) loose.push_back(id);
        else if (b.w->lendKind(id) == GameWorld::Lend::kBox && !b.w->boxLocked(id) && !b.w->isActor(id)) boxes.push_back(id);
    }
    std::printf("     en la tienda: %zu objetos y %zu contenedores\n", loose.size(), boxes.size());
    if (!check(loose.size() > 6 && !boxes.empty(), "hay de todo")) return 1;
    {
        const uint32_t ref = loose[0], form = b.w->refBase(ref);
        const int hers = has(a, form), his = has(b, form);
        const double k = karma(b);
        b.cs.takeNotices();
        const bool did = b.w->activate(ref);
        CHECK(did && has(b, form) == his, "Bob coge " + name(form) + ": lo pide, y aún no lo tiene");
        CHECK(t.until(1, [&] { return has(b, form) > his; }) && !lies(a, ref) && !lies(b, ref) && has(a, form) == hers, "lo tiene, y ha desaparecido para los dos");
        const auto said = b.cs.takeNotices();
        CHECK(!said.empty() && said[0].find("added") != std::string::npos, said.empty() ? "sin aviso" : said[0]);
        CHECK(!b.cs.crimeOwnerOf(ref) || karma(b) < k, "era de la tienda: robar quita karma (" + std::to_string(int(karma(b) - k)) + ")");
        Friend d(esm, db, "Dan");
        const auto save = a.save();
        d.as([&] { return d.w->loadGame(save, &err); });
        CHECK(!lies(d, ref) && lies(d, loose[1]), "tampoco está en la partida que guarde Alice");
    }
    {
        const uint32_t ref = loose[1], form = b.w->refBase(ref);
        const int hers = has(a, form), his = has(b, form);
        b.w->activate(ref), a.w->activate(ref);  // los dos a la vez
        t.run(1);
        CHECK(has(a, form) > hers && has(b, form) == his && !lies(b, ref), "los dos quieren el mismo: solo lo tiene Alice");
        a.w->activate(loose[2]);
        CHECK(t.until(1, [&] { return !lies(b, loose[2]); }), "lo que coge Alice desaparece para Bob");
    }
    {
        a.w->dropItem(key, 1, 1);
        CHECK(t.until(1, [&] { return on(b, key) == 1; }), "lo que suelta Alice le aparece a Bob: " + name(key));
        uint32_t ref = 0;
        for (uint32_t id : b.w->visitUsables())
            if (b.w->refBase(id) == key) ref = id;
        b.told.clear();
        b.w->activate(ref);
        t.run(0.5);
        CHECK(!has(b, key) && lies(a, ref) && b.said(help_text::kStays), "pero una llave no se la lleva: " + b.last());
    }

    std::puts("Contenedores");
    const uint32_t box = boxes[0];
    CharacterMenus& m = b.cs.menus();
    a.cs.addItem(box, stim, 3, true), a.cs.addItem(box, cola, 2, true), a.cs.addItem(box, key, 1, true);
    b.w->activate(box);
    CHECK(t.until(1, [&] { return m.container() == box; }) && b.cs.itemsOf(box) == a.cs.itemsOf(box) && has(b, cola, box) == has(a, cola, box), "Bob lo abre y ve lo que hay ahora (" + std::to_string(a.cs.itemsOf(box).size()) + " cosas)");
    {
        const int n = has(b, cola), there = has(a, cola, box);
        CHECK(row(b, name(cola)), "elige " + name(cola));
        m.input(MenuInput::Accept), m.input(MenuInput::Accept);  // dos veces seguidas
        CHECK(t.until(1, [&] { return has(b, cola) == n + there; }) && !has(a, cola, box) && !has(b, cola, box), "y se lo lleva, una sola vez");
        a.cs.transfer(box, stim, -1, true);
        CHECK(t.until(1, [&] { return !has(b, stim, box); }) && m.container() == box, "Alice saca algo: a Bob se le quita de la lista, con el menú abierto");
        const int mine = has(b, caps);
        m.input(MenuInput::Right);
        CHECK(row(b, name(caps)), "en YOUR ITEMS, sus chapas");
        m.input(MenuInput::Accept), m.input(MenuInput::Accept);  // y cuántas: todas
        CHECK(!has(b, caps) && t.until(1, [&] { return has(a, caps, box) >= mine; }), "las deja, y Alice las encuentra dentro");
        a.cs.transfer(box, caps, 100, true);
        t.run(0.3);
        const int all = has(b, caps) + has(a, caps, box);
        m.input(MenuInput::Left);
        b.told.clear();
        CHECK(row(b, "TAKE ALL") || row(b, "STEAL ALL"), "todo de una vez");
        m.input(MenuInput::Accept);
        t.run(1);
        CHECK(all >= mine - 100 && has(b, caps) == all && a.cs.itemsOf(box) == std::vector<uint32_t>{key} && b.said(help_text::kStays) && std::count(b.told.begin(), b.told.end(), std::string(help_text::kStays)) == 1, "se lo lleva todo menos la llave: " + b.last());
        b.cs.closeMenu();
        t.run(0.2);
    }
    {
        uint32_t dead = 0;
        for (uint32_t id : a.w->actorsInPlayerCell())
            if (!dead && a.w->enabled(id) && !a.w->isEssential(id) && !a.w->sells(id)) dead = id;
        if (dead) {
            a.cs.addItem(dead, stim, 2, true);
            CHECK(b.w->lendKind(dead) != GameWorld::Lend::kBox, "a alguien vivo no se le registra");
            const int n = has(b, stim);
            a.w->combatHooks().kill(dead, P), b.w->combatHooks().kill(dead, P);
            b.w->activate(dead);
            t.until(1, [&] { return m.container() == dead; });
            const bool found = row(b, name(stim));
            m.input(MenuInput::Accept);
            CHECK(found && t.until(1, [&] { return has(b, stim) == n + 2; }) && !has(a, stim, dead), "a un muerto, sí");
            b.cs.closeMenu();
        }
        ScriptCall lock;
        lock.op = 0x1072, lock.target = box, lock.explicitTarget = true;
        ScriptArg level;
        level.kind = ScriptArg::kNumber, level.num = 50;
        lock.args.push_back(level);
        a.w->call(lock);
        b.told.clear();
        b.w->activate(box);
        t.run(0.5);
        CHECK(a.w->boxLocked(box) && !m.container() && b.said("Locked"), "si está cerrado con llave, no se abre: " + b.last());
    }

    std::puts("Soltar y gastar");
    {
        const int n = has(b, stim), life = has(a, pistol), lying = on(a, pistol);
        CHECK(b.cs.useItem(stim) && has(b, stim) == n - 1, "un estimulante gastado en la visita");
        b.cs.dropItem(pistol, 1);
        CHECK(!has(b, pistol) && t.until(1, [&] { return on(a, pistol) == lying + 1 && on(b, pistol) == lying + 1; }), "Bob suelta su pistola: la ven los dos");
        uint32_t ref = 0;
        for (uint32_t id : a.w->visitUsables())
            if (a.w->refBase(id) == pistol && id >= 0xFF000000) ref = id;
        a.w->activate(ref);
        t.run(0.5);
        CHECK(has(a, pistol) == life + 1 && on(b, pistol) == lying && std::fabs(a.cs.itemCondition(P, pistol) - 0.31f) < (life ? 1 : 0.01f), "y Alice la coge, tan gastada como estaba (" + std::to_string(life) + " -> " + std::to_string(has(a, pistol)) + ", " + std::to_string(a.cs.itemCondition(P, pistol)) + ")");
        b.told.clear();
        b.cs.addItem(P, key, 1, true);
        CHECK(!b.cs.dropItem(key, 1) && has(b, key) == 1 && b.said(help_text::kNotHere), "su llave no la puede dejar: " + b.last());
        b.cs.removeItem(P, key, 1, true);
    }

    std::puts("Volver");
    t.run(3);
    const std::vector<uint32_t> bag = b.cs.itemsOf(P);
    auto same = [&](Friend& p) {
        for (uint32_t f : bag)
            if (has(p, f) != has(b, f) || p.cs.isEquipped(P, f) != b.cs.isEquipped(P, f)) return false;
        return p.cs.itemsOf(P) == bag;
    };
    {
        Friend d(esm, db, "Dan");
        // Lo que lleva el personaje guardado: el del online, en una partida cualquiera; el suyo, en la suya
        auto wear = [&] { return d.as([&] { return traveler ? d.w->visitGame(b.home, b.hero, a.save(), &err) : d.w->loadGame(b.kept, &err); }); };
        CHECK(wear() && same(d) && (traveler || (!d.w->visiting() && d.w->quests().getStage(quest) == stage)), "si se cierra la app en plena visita, ya está guardado lo que lleva encima");
        std::vector<int> counts;
        for (uint32_t f : bag) counts.push_back(has(b, f));
        const double k = karma(b);
        b.pause(help_text::kBack);
        CHECK(t.until(3, [&] { return !t.away(); }), "BACK TO MY OWN BUSINESS");
        if (!traveler) {
            bool ok = b.cs.itemsOf(P) == bag;
            for (size_t i = 0; i < bag.size() && ok; ++i) ok = has(b, bag[i]) == counts[i];
            CHECK(ok && karma(b) == k && b.w->quests().getStage(quest) == stage && lies(b, loose[0]), "con todo lo que llevaba, y su tienda como estaba");
            CHECK(wear() && same(d) && b.hero.empty(), "y ya guardado");
            // Lo demás de su partida, igual
            std::vector<SaveSection> was, is;
            d.as([&] { return d.w->loadGame(b.home, &err); });
            const auto s1 = d.save();
            d.as([&] { return d.w->loadGame(b.kept, &err); });
            const auto s2 = d.save();
            bool rest = unpackSave(s1, was) && unpackSave(s2, is) && was.size() == is.size();
            for (size_t i = 0; rest && i < was.size(); ++i)
                if (const std::string tag = fourccStr(was[i].tag); tag != "HEAD" && tag != "CHAR") rest = was[i].size == is[i].size && !std::memcmp(was[i].data, is[i].data, was[i].size);
            CHECK(rest, "y lo que no es el personaje, byte a byte");
        }
        if (traveler) {
        CHECK(wear() && d.cs.itemsOf(P) == bag && karma(d) == k, "el personaje del online se queda con todo lo que ha ganado");
        d.as([&] { return d.w->loadGame(b.home, &err); });
        CHECK(d.cs.itemsOf(P) != bag && d.cs.itemsOf(P) == b.cs.itemsOf(P) && karma(d) == karma(b) && b.w->quests().getStage(quest) == stage && lies(b, loose[0]), "y el de su partida sigue con lo que tenía al irse");
        const auto clean = d.save();
        b.as([&] { return b.w->loadGame(b.kept, &err); });
        CHECK(b.kept == b.home && body(b.save()) == body(clean), "byte a byte");
        }
    }

    std::puts("Cortes");
    t.run(1.5);
    auto kept = [&](uint32_t form) {  // cuántos lleva el personaje guardado
        if (!traveler) return has(b, form);
        Friend d(esm, db, "Dan");
        return d.as([&] { return d.w->visitGame(b.home.empty() ? b.kept : b.home, b.hero, a.save(), &err); }) ? has(d, form) : -1;
    };
    auto visit = [&] { return (a.help.net().raised() || t.until(20, [&] { return b.all().empty() && !b.help.net().scanning(); })) && t.offer() && t.travel() && t.until(5, [&] { return t.away(); }) && (t.run(1), true); };
    CHECK(visit(), "otra visita");
    {
        const uint32_t ref = loose[3], form = b.w->refBase(ref);
        const int his = has(b, form);
        b.w->activate(ref);
        for (int i = 0; i < 2; ++i) b.step(t.now += 0.05, 0.05f), nap(2);  // lo pide, y se le va la wifi
        b.on = false;
        CHECK(t.until(1, [&] { return !lies(a, ref); }), "Alice se lo da, pero Bob ya no está");
        CHECK(t.until(14, [&] { return !a.help.visit().together(); }) && t.until(1, [&] { return lies(a, ref); }), "y cuando se le da por perdido, vuelve a su sitio");
        b.on = true;
        CHECK(t.until(12, [&] { return !t.away(); }) && has(b, form) == his, "Bob vuelve a su partida sin ello");
    }
    t.run(1);
    CHECK(visit(), "y otra");
    {
        const int n = has(b, caps);
        a.on = false;
        b.cs.dropItem(caps, 40);
        CHECK(has(b, caps) == n - 40, "Bob suelta 40 chapas y Alice no lo oye");
        CHECK(t.until(14, [&] { return !t.away(); }) && kept(caps) == n, "al volver, su personaje las tiene otra vez");
        a.on = true;
        t.run(2);
        CHECK(!on(a, caps), "y en la de Alice no están");
    }
    CHECK(visit(), "la última");
    {
        const uint32_t ref = loose[4], form = b.w->refBase(ref);
        const int his = has(b, form);
        b.w->activate(ref);
        t.until(1, [&] { return has(b, form) > his; });
        const int now = has(b, form);
        a.pause(help_text::kBack);
        CHECK(now > his && t.until(3, [&] { return !t.away(); }) && kept(form) == now && has(b, form) == (traveler ? his : now) && !lies(a, ref), "la termina Alice: Bob se lleva lo cogido (" + name(form) + ", " + std::to_string(his) + " -> " + std::to_string(now) + " -> " + std::to_string(has(b, form)) + ")");
    }

    std::puts("Que nada se pierda ni se duplique");
    t.run(1.5);
    CHECK(visit(), "otra vez dentro: " + b.last() + " / " + a.last());
    {
        const uint32_t chest = boxes.size() > 1 ? boxes[1] : box;
        std::mt19937 rng(7);
        auto pick = [&](size_t n) { return size_t(rng() % n); };
        const std::vector<uint32_t> what{caps, stim, cola};
        a.cs.addItem(chest, caps, 300, true), a.cs.addItem(chest, stim, 20, true), a.cs.addItem(P, cola, 10, true);
        t.run(0.3);
        auto total = [&](uint32_t f) { return has(a, f) + has(a, f, chest) + on(a, f) + has(b, f); };
        std::vector<int> before;
        for (uint32_t f : what) before.push_back(total(f));
        int moved = 0;
        for (int i = 0; i < 400; ++i) {
            Friend& p = rng() % 2 ? a : b;
            const uint32_t f = what[pick(what.size())];
            const int n = 1 + int(rng() % 5), had = has(b, f);
            if (&p == &b && rng() % 8 == 0) b.w->activate(chest);
            switch (rng() % 4) {
                case 0: p.cs.transfer(chest, f, n, true); break;
                case 1: p.cs.transfer(chest, f, n, false); break;
                case 2: p.cs.dropItem(f, n); break;
                case 3:
                    for (uint32_t id : p.w->visitUsables())
                        if (p.w->refBase(id) == f) { p.w->activate(id); break; }
            }
            if (i % 60 == 30) a.on = false;
            if (i % 60 == 45) a.on = true;
            t.run(rng() % 3 ? 0.05 : 0.2);
            if (b.cs.menus().container() && rng() % 3 == 0) b.cs.closeMenu();
            moved += had != has(b, f);
        }
        a.on = true;
        b.cs.closeMenu();
        t.run(3);
        bool ok = t.away();
        for (size_t i = 0; i < what.size(); ++i) ok = ok && total(what[i]) == before[i];
        CHECK(ok && moved > 60, "400 cosas al azar entre los dos, con cortes: salen las cuentas (" + std::to_string(moved) + " cambios en lo de Bob)");
        ok = b.cs.itemsOf(chest).size() == a.cs.itemsOf(chest).size() && on(a, caps) == on(b, caps) && on(a, stim) == on(b, stim) && on(a, cola) == on(b, cola);
        CHECK(ok, "y los dos ven lo mismo en el suelo");
    }
    for (Friend* p : {&a, &b, &t.c}) p->help.close();
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}

// Dos simulaciones y dos escenas independientes, unidas por la visita normal sobre UDP local.
// bad: por una red que pierde el 10 %, repite alguno y tarda hasta 80 ms en cada sentido
// El personaje del online: se hace al llegar por primera vez, va ganando de partida en partida, y el de cada uno en su casa ni se
// entera. Y cómo ve cada uno al otro, y el escenario del anfitrión
int hero(const std::string& dir) {
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, dir, &err) || !db.load(esm, &err)) { std::printf("%s\n", err.c_str()); return 1; }
    Table t(esm, db);
    Friend &a = t.a, &b = t.b;
    b.traveler = true;
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (!t.start()) return 1;
    const uint32_t caps = t.form("Caps001"), suit = t.form("VaultSuit101"), pistol = t.form("Weap10mmPistol"), rifle = t.form("WeapHuntingRifle"), stim = t.form("Stimpak"),
                   ammo = t.form("Ammo10mm"), leather = t.form("ArmorLeather"), supply = t.form("MegatonCratersideSupply"), megaton = t.form("MegatonWorld"), quest = t.form("MS11");
    auto has = [&](Friend& p, uint32_t form) { return p.cs.itemCount(P, form); };
    auto look = [&](Friend& p) { return p.help.friendLook(); };
    auto wears = [&](Friend& p, uint32_t armor) {  // lo que p ve que lleva puesto el otro
        const f3net::Look* l = look(p);
        return l && std::find(l->outfit.begin(), l->outfit.end(), armor) != l->outfit.end();
    };
    a.cs.addItem(P, leather, 1, true), a.cs.equipItem(P, leather, false, true);
    b.cs.addItem(P, caps, 777, true), b.cs.addItem(P, rifle, 1, true), b.cs.equipItem(P, rifle, false, true);
    b.cs.stats(P).setLevel(8);
    b.w->setQuestStage(quest, 10);
    a.go(supply), b.go(supply);
    t.run(0.5);
    for (int i = 0; i < 6 && b.cs.menus().open(); ++i) b.cs.closeMenu();
    const int level = b.cs.level(P);
    int bobCaps = has(b, caps);
    const auto before = b.save();
    CHECK(level > 3 && bobCaps >= 777, "Bob, en su partida: nivel " + std::to_string(level) + " y " + std::to_string(bobCaps) + " chapas");

    std::puts("Con quién");
    b.picks = false;
    auto ask = [&] { return t.until(5, [&] { return b.w->menuOpen() && !b.w->hookMenuOpen() && b.w->menu().id == GameWorld::kAsk; }); };
    CHECK(t.offer() && t.travel() && ask() && !b.help.visit().calling(), "al elegir la baliza se pregunta con quién se va");
    {
        const auto& box = b.w->menu();
        CHECK(box.buttons == (std::vector<std::string>{"Bob, level " + std::to_string(level), "New traveler", "Cancel"}) && box.text.find("Alice's game") != std::string::npos, box.buttons.empty() ? "" : box.buttons[0] + " / " + box.buttons[1] + " / " + box.buttons[2]);
        b.w->pressButton(2);
        t.run(2);
        CHECK(!t.away() && !b.help.visit().calling() && !b.w->menuOpen() && b.w->canSave() && !b.all().empty(), "con Cancel no va a ningún sitio, y la baliza sigue ahí");
        CHECK(t.travel() && ask(), "se vuelve a elegir");
        a.pause(help_text::kRemove);
        t.run(2);
        b.told.clear();
        b.w->pressButton(1);
        t.run(1);
        CHECK(!t.away() && !b.told.empty() && !b.help.visit().calling(), "si Alice la quita mientras se elige, se dice: " + b.last());
        t.until(20, [&] { return b.all().empty() && !b.help.net().scanning(); });
    }
    b.picks = true;

    std::puts("La primera vez");
    b.name = "Lone";  // lo que va a escribir
    CHECK(t.offer() && t.travel() && t.until(5, [&] { return t.away(); }), "Bob viaja sin tener personaje del online");
    CHECK(b.w->makingHero() && b.hero.empty(), "y al llegar se lo hace");
    int faces = 0;
    CharacterMenus& m = b.cs.menus();
    auto choose = [&] {  // los menús del juego, con los botones
        for (int turn = 0; turn < 400 && b.w->makingHero(); ++turn) {
            b.w->cellReady(true);  // la vista ya lo ha montado
            t.run(0.05);
            if (!m.open()) {
                if (b.w->menuOpen()) ++faces, b.w->pressButton(0);  // aquí no hay editor de cara: sale un cartel
                continue;
            }
            m.input(MenuInput::Right), m.input(MenuInput::Accept);  // reparte lo que quede, o elige; en la última línea, acepta
            if (m.open()) m.input(MenuInput::Down);
        }
        return !b.w->makingHero();
    };
    CHECK(choose() && faces == 1, "nombre, cara, S.P.E.C.I.A.L. y habilidades");
    int sum = 0;
    for (int i = 0; i < 7; ++i) sum += int(b.cs.getBaseAV(P, av::Strength + i));
    CHECK(sum == 40 && b.cs.player().tags().size() == 3, "40 puntos repartidos y 3 habilidades");
    t.run(1);
    CHECK(b.w->playerName() == "Lone" && b.cs.level(P) == 1 && Table::xp(b) == 0, "Lone, de nivel 1");
    CHECK(has(b, caps) == 0 && has(b, rifle) == 0 && has(b, suit) == 1 && b.cs.isEquipped(P, suit) && b.cs.isEquipped(P, pistol) && has(b, ammo) == 48 && has(b, stim) == 5, "con el mono, la pistola, balas y estimulantes, y nada de lo de Bob");
    const double full = b.cs.getAV(P, av::Health);
    CHECK(full > 100 && GameWorld::onlineName(b.hero) == "Lone", "sano (" + std::to_string(int(full)) + ") y guardado en cuanto está hecho: " + std::to_string(b.hero.size()) + " bytes");
    CHECK(a.help.visit().friendName() == "Lone" && b.help.visit().friendName() == "Alice", "Alice ya lo llama así");

    std::puts("Cómo se ven");
    if (!check(t.until(2, [&] { return look(a) && look(b); }), "cada uno sabe cómo es el otro")) return 1;
    CHECK(wears(a, suit) && !wears(a, leather) && look(a)->weapon == pistol && look(a)->name == "Lone", "Alice lo ve con su mono y su pistola");
    CHECK(wears(b, leather) && !wears(b, suit) && look(b)->name == "Alice", "y él a ella con su armadura de cuero");
    CHECK(look(a)->hasFace && look(b)->hasFace && look(a)->race, "con su cara");
    {
        const uint32_t n = a.help.lookNumber();
        b.cs.addItem(P, leather, 1, true), b.cs.equipItem(P, leather, false, true);
        CHECK(t.until(2, [&] { return a.help.lookNumber() != n; }) && wears(a, leather) && !wears(a, suit), "se cambia de ropa y Alice lo ve");
        const uint32_t same = a.help.lookNumber();
        t.run(3);
        CHECK(a.help.lookNumber() == same, "y mientras no cambia nada, no se manda nada");
        const f3net::Look one = *look(a);
        const auto bytes = f3net::packLook(one);
        f3net::Look back;
        bool cut = false;
        for (size_t i = 0; i < bytes.size(); ++i) cut = cut || f3net::unpackLook({bytes.begin(), bytes.begin() + long(i)}, back);
        CHECK(bytes.size() <= f3net::kPiece && f3net::unpackLook(bytes, back) && back.face == one.face && back.outfit == one.outfit && !cut, "cabe en un recado (" + std::to_string(bytes.size()) + " bytes), y cortado no vale");
    }

    std::puts("El escenario");
    {
        const uint32_t gate = t.form("MegatonGateHouseREF");
        auto call = [&](const char* fn, uint32_t ref, std::vector<ScriptArg> args) {
            ScriptCall c;
            c.op = uint16_t(std::strtoul(fn, nullptr, 16)), c.target = ref, c.explicitTarget = true, c.args = std::move(args);
            return a.w->call(c);
        };
        auto num = [](double v) { ScriptArg x; x.kind = ScriptArg::kNumber, x.num = v; return x; };
        auto form = [](uint32_t f) { ScriptArg x; x.kind = ScriptArg::kForm, x.form = f; return x; };
        auto text = [](const char* s) { ScriptArg x; x.kind = ScriptArg::kString, x.str = s; return x; };
        // Alice va delante de la caseta, y él detrás
        ScriptCall to;
        to.op = 0x109E, to.target = P, to.explicitTarget = true, to.args.push_back(form(gate));
        a.w->call(to), a.w->cellReady(true);
        CHECK(gate && t.until(4, [&] { return b.space() == a.space() && b.sees(a); }), "los dos, delante de la entrada de Megatón");
        b.w->cellReady(true);
        t.run(0.5);
        b.played.clear(), b.plays = 0;
        call("1013", gate, {num(4)});  // PlayGroup Forward
        CHECK(t.until(1, [&] { return b.played.count(gate) != 0; }) && b.played[gate] == a.played[gate], "la entrada se abre también para él (grupo " + std::to_string(b.played[gate]) + ")");
        t.run(1);
        b.plays = 0;
        for (int i = 0; i < 20; ++i) call("1013", gate, {num(4)}), t.run(0.05);
        CHECK(b.plays <= 3, "un guion que lo repite en cada fotograma no lo reinicia (" + std::to_string(b.plays) + ")");
        b.shown.clear();
        call("1022", gate, {});
        CHECK(t.until(1, [&] { return b.shown.count(gate) && !b.shown[gate]; }), "lo que un guion quita, desaparece");
        call("1021", gate, {});
        CHECK(t.until(1, [&] { return b.shown[gate]; }), "y lo que pone, aparece");
        float from[3];
        a.w->refPos(gate, from);
        call("1007", gate, {text("z"), num(from[2] + 100)});
        CHECK(t.until(1, [&] { float p[3]; return b.w->refPos(gate, p) && std::fabs(p[2] - from[2] - 100) < 1; }) && b.put.count(gate), "lo que mueve, se mueve");
        const uint32_t horn = [&] { for (const Record& r : esm.records()) if (r.type == fourcc("SOUN")) return r.formId; return 0u; }();
        call("10B2", gate, {form(horn)});
        CHECK(t.until(1, [&] { return std::find(b.sounds.begin(), b.sounds.end(), horn) != b.sounds.end(); }), "y lo que suena, suena");
        // Lo que ha puesto un guion después de llegar él
        uint32_t stat = 0;
        for (const Record& r : esm.records()) if (r.type == fourcc("STAT") && !stat) stat = r.formId;
        const uint32_t fresh = uint32_t(call("1025", gate, {form(stat), num(1)}));
        CHECK(fresh && t.until(1, [&] { return b.w->refBase(fresh) == stat; }), "y lo que aparece de la nada, también");
        const auto good = f3net::packScene({f3net::SceneNews::What::kAnim, gate, 4, 0, {}, {}});
        f3net::SceneNews n;
        bool cut = false;
        for (size_t i = 0; i < good.size(); ++i) cut = cut || f3net::unpackScene({good.begin(), good.begin() + long(i)}, n);
        CHECK(f3net::unpackScene(good, n) && !cut, "un aviso cortado no vale");
        const auto own = a.save();
        a.w->visitScene({f3net::SceneNews::What::kShow, gate, 0, 0, {}, {}});
        CHECK(a.w->enabled(gate) && body(a.save()) == body(own), "y nadie de visita le cambia el escenario al anfitrión");
    }

    // La baliza de antes tiene que haberse apagado para los dos
    auto visit = [&] { return (a.help.net().raised() || t.until(20, [&] { return b.all().empty() && !b.help.net().scanning(); })) && t.offer() && t.travel() && t.until(5, [&] { return t.away(); }); };
    std::puts("De partida en partida");
    b.cs.addItem(P, caps, 33, true), b.cs.rewardXP(150);
    t.run(3);
    const double xp = Table::xp(b);
    CHECK(b.pause(help_text::kBack) && t.until(3, [&] { return !t.away(); }), "vuelve a la suya");
    CHECK(b.w->playerName() == "Bob" && b.cs.level(P) == level && has(b, caps) == bobCaps && has(b, rifle) == 1 && b.cs.isEquipped(P, rifle) && !has(b, leather), "donde sigue siendo Bob, con lo suyo");
    {
        Friend d(esm, db, "Dan");
        d.as([&] { return d.w->loadGame(before, &err); });
        const auto clean = d.save();
        b.as([&] { return b.w->loadGame(b.home, &err); });
        std::vector<SaveSection> x, y;
        const auto s2 = b.save();
        bool ok = unpackSave(clean, x) && unpackSave(s2, y);
        for (const SaveSection& s : x)
            for (const SaveSection& o : y)
                if (s.tag == o.tag && (fourccStr(s.tag) == "CHAR" || fourccStr(s.tag) == "FACE" || fourccStr(s.tag) == "NAME")) ok = ok && s.size == o.size && !std::memcmp(s.data, o.data, s.size);
        CHECK(ok, "su personaje, su cara y su nombre, byte a byte");
    }
    a.go(supply);
    t.run(1.5);
    CHECK(visit(), "otra visita");
    t.run(0.3);
    CHECK(!b.w->makingHero() && b.w->playerName() == "Lone" && has(b, caps) == 33 && Table::xp(b) == xp && b.cs.isEquipped(P, leather) && b.cs.player().tags().size() == 3, "con el mismo personaje, sus chapas, su experiencia y su armadura");
    CHECK(t.until(2, [&] { return look(a) && wears(a, leather); }) && a.help.visit().friendName() == "Lone", "y Alice lo ve así desde que llega");
    CHECK(!contains(a.save(), "Lone"), "en la partida de Alice no queda nada de él");

    {
        const auto was = b.hero;
        b.cs.setAV(P, av::Repair, 61);
        CHECK(t.until(12, [&] { return b.hero != was; }), "lo que aprende también se guarda en plena visita");
        const auto now = b.hero;
        t.run(12);
        CHECK(b.hero == now, "y sin cambios no se vuelve a escribir");
    }
    std::puts("Con el de su partida");
    b.pause(help_text::kBack);
    t.until(3, [&] { return !t.away(); });
    t.run(1.5);
    {
        const auto lone = b.hero;
        const std::string row = help_text::traveler(GameWorld::onlineName(lone), GameWorld::onlineLevel(lone));
        CHECK(GameWorld::onlineLevel(lone) == 1 && row == "Lone, level 1 (traveler)", row);
        if (const auto near = b.w->actorsInPlayerCell(); !near.empty()) b.cs.commitCrime(CharacterSystem::Crime::Steal, near[0], 0, 1, near[0]);
        const int crimes = b.cs.minorCrimes();
        b.go(t.form("Vault101a"));  // lejos de los que se han enfadado
        t.run(1);
        const double xpBob = Table::xp(b);
        b.traveler = false;
        CHECK(visit() && !b.w->makingHero() && b.w->playerName() == "Bob" && b.cs.level(P) == level && has(b, caps) == bobCaps && b.cs.isEquipped(P, rifle), "Bob va tal como es, sin hacer ninguna ficha");
        CHECK(t.until(3, [&] { return look(a) && look(a)->name == "Bob" && look(a)->weapon == rifle; }) && a.help.visit().friendName() == "Bob", "y así lo ve Alice");
        b.cs.addItem(P, caps, 11, true), b.cs.rewardXP(20);
        t.run(1);
        CHECK(b.pause(help_text::kBack) && t.until(3, [&] { return !t.away(); }) && has(b, caps) == bobCaps + 11 && Table::xp(b) == xpBob + 20 && b.cs.level(P) == level, "vuelve a su partida con lo que ha ganado");
        CHECK(crimes > 0 && b.cs.minorCrimes() == crimes && b.w->quests().getStage(quest) == 10, "con sus delitos y sus misiones");
        CHECK(b.hero == lone, "y el del online ni se entera");
        bobCaps = has(b, caps);
        b.traveler = true;
        t.run(1.5);
        CHECK(visit() && b.w->playerName() == "Lone" && has(b, caps) == 33, "y a la siguiente, otra vez con el del online");
    }
    std::puts("Cortes");
    b.cs.addItem(P, caps, 7, true);
    a.on = false;
    CHECK(t.until(14, [&] { return !t.away(); }) && b.w->playerName() == "Bob" && has(b, caps) == bobCaps, "si se corta, vuelve a ser Bob");
    a.on = true;
    t.run(2);
    CHECK(visit() && has(b, caps) == 40, "y el personaje del online conserva lo último que tenía");
    b.pause(help_text::kBack);
    t.until(3, [&] { return !t.away(); });
    b.hero.clear();
    t.run(1.5);
    CHECK(visit() && b.said(help_text::kMakeHero), "otra vez sin personaje: " + b.last());
    b.w->cellReady(true);
    t.run(1);
    b.pause(help_text::kBack);
    if (t.away()) a.pause(help_text::kBack);
    CHECK(t.until(5, [&] { return !t.away(); }) && b.hero.empty() && b.w->playerName() == "Bob" && !b.w->menuOpen() && !b.w->hookMenuOpen(), "si se corta a medio hacer, no se guarda, y no queda ningún menú abierto");
    b.hero = {1, 2, 3};
    CHECK(GameWorld::onlineName(b.hero).empty(), "y un fichero estropeado es como no tenerlo");
    for (Friend* p : {&a, &b, &t.c}) p->help.close();
    (void)megaton;
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}

int enemies(const std::string& dir, const std::string& cell, bool bad, bool chat) {
    EsmFile esm;
    GameData gd;
    QuestDb db;
    std::string err;
    CellScene home, copy;
    if (!loadGame(esm, dir, &err) || !db.load(esm, &err) || !openGameData(esm, dir, gd, &err) ||
        !buildCell(esm, gd, cell, home, &err) || !buildCell(esm, gd, cell, copy, &err)) {
        std::puts(err.c_str());
        return 1;
    }
    CollisionWorld ca, cb;
    ca.build(home), cb.build(copy);
    placeActorsOnGround(home, ca), placeActorsOnGround(copy, cb);
    CombatWorld host(esm, gd), guest(esm, gd);
    Table t(esm, db);
    auto attach = [](Friend& p, CombatWorld& combat) {
        GameHooks h;
        h.actors = &p.cs, h.character = &p.cs, h.combat = &combat;
        p.w->setHooks(h);
    };
    attach(t.a, host), attach(t.b, guest);
    if (!t.start() || !t.a.go(t.form(cell.c_str()))) return 1;
    t.run(0.5);
    if (chat) {
        host.log = [&](const std::string& m) { std::printf("  A %.2f %s\n", t.now, m.c_str()); };
        guest.log = [&](const std::string& m) { std::printf("  B %.2f %s\n", t.now, m.c_str()); };
    }
    Bridge bridge;
    t.before = [&](double now) { bridge.step(now); };
    auto travel = [&] {
        if (!t.offer()) return false;
        if (!bad) return t.travel();
        if (!bridge.open(t.b.help.net().found()[0].beacon.door)) return false;
        t.b.help.visit().travel("Alice", bridge.at(), "Bob");
        return true;
    };
    CHECK(travel() && t.until(20, [&] { return t.away() && t.a.sees(t.b); }), "dos jugadores en la misma celda");
    if (!t.away()) return 1;
    host.setScene(&home, &ca), guest.setScene(&copy, &cb);
    t.run(0.5);
    float eye[3];
    t.a.w->playerSpace(eye);
    f3net::Actors frame;
    frame.place = t.a.space();
    host.collectActors(0, eye, frame);
    uint32_t id = 0;
    for (const auto& a : frame.all)
        if (a.health > 1 && guest.combatant(a.ref) && !host.combatant(a.ref)->essential) { id = a.ref; break; }
    CHECK(id != 0, "una referencia viva en ambos mundos");
    if (!id) return 1;
    auto bytes = f3net::packActors(123, 1, frame);
    CHECK(!bytes.empty() && bytes.size() <= f3net::kMaxPacket &&
        f3net::unpack(bytes.data(), bytes.size()).actors.all.size() == frame.all.size(), "paquete completo dentro del límite");
    bytes.pop_back();
    CHECK(f3net::unpack(bytes.data(), bytes.size()).kind == f3net::Kind::kBad, "se descarta un paquete truncado");
    const auto* x = host.combatant(id);
    const auto* y = guest.combatant(id);
    float dest[3] = {x->pos[0]+90, x->pos[1], x->pos[2]};
    host.placeActor(id, dest, 1.2f);
    host.setHealth(id, x->health * 0.5f);
    CHECK(t.until(3, [&] { return std::abs(y->pos[0]-dest[0]) < 0.5f && std::abs(y->yaw-1.2f) < 0.001f &&
        y->health == x->health && y->health > 0 && y->health < y->maxHealth; }), "posición, giro y herida llegan al invitado");
    std::printf("  %08X: X %.1f / %.1f, giro %.2f / %.2f, salud %.1f / %.1f\n", id, x->pos[0], y->pos[0], x->yaw, y->yaw, x->health, y->health);
    // La IA queda inmóvil en esta prueba de puntería hasta ordenar el contraataque.
    const uint32_t gun = t.form("Weap10mmPistol");
    WeaponStats pistol;
    if (!readWeapon(esm, gun, pistol)) return 1;
    t.b.cs.addItem(P, gun, 1, true);
    t.b.cs.addItem(P, pistol.ammo, 30, true);
    CHECK(guest.equipPlayerWeapon(gun) && t.b.w->fightingEnabled(), "el visitante puede usar el arma que lleva");
    auto* enemy = host.combatant(id);
    enemy->grudges.insert(P);
    enemy->restrained = true;
    host.steadyShots = true;
    PlayerCombatInput bob;
    std::memcpy(bob.feet, x->pos, sizeof(bob.feet));
    bob.feet[1] -= 115;
    std::memcpy(bob.eye, bob.feet, sizeof(bob.eye));
    bob.eye[2] += 120;
    std::memcpy(bob.muzzle, bob.eye, sizeof(bob.eye));
    bob.muzzle[1] += 45;
    bob.muzzle[2] = x->pos[2] + x->height * 0.6f;
    std::memcpy(bob.grip, bob.muzzle, sizeof(bob.grip));
    bob.weaponPose = true;
    t.b.w->setPlayerPos(bob.feet, 0);
    guest.playerInput(bob);
    t.run(0.45);
    f3net::Fight testShot, decoded;
    testShot.place = frame.place, testShot.weapon = gun;
    CHECK(!f3net::unpackFight(f3net::packFight(testShot), decoded), "se rechaza un disparo sin dirección");
    testShot.dir[1] = 1;
    auto truncated = f3net::packFight(testShot);
    truncated.pop_back();
    CHECK(!f3net::unpackFight(truncated, decoded), "se rechaza un disparo truncado");
    const int ammo = t.b.cs.itemCount(P, pistol.ammo);
    const float before = x->health;
    bob.trigger = 1;
    guest.playerInput(bob);
    t.run(0.1);
    bob.trigger = 0;
    guest.playerInput(bob);
    CHECK(t.until(2, [&] { return x->health < before && y->health == x->health; }), "el disparo del visitante hiere al enemigo en las dos escenas");
    CHECK(t.b.cs.itemCount(P, pistol.ammo) == ammo - 1, "solo se gasta una bala del visitante");
    std::printf("  enemigo %.1f -> %.1f, munición %d -> %d, visitante %.1f\n", before, x->health, ammo, t.b.cs.itemCount(P, pistol.ammo), guest.playerHealth());
    PlayerCombatInput alice = bob;
    alice.feet[1] += 255;
    alice.eye[1] += 255;
    host.playerInput(alice);
    CHECK(host.preferVisitor(*x), "el enemigo puede elegir al visitante cercano");
    const auto hpBefore = guest.playerHealth(), hostBefore = host.playerHealth();
    host.fireWeapon(id, gun, CombatWorld::kVisitor);
    CHECK(t.until(1, [&] { return guest.playerHealth() < hpBefore; }) && host.playerHealth() == hostBefore, "el visitante recibe el disparo que le corresponde");
    const auto wounded = guest.playerHealth();
    host.fireWeapon(id, gun, P);
    CHECK(t.until(1, [&] { return host.playerHealth() < hostBefore; }) && guest.playerHealth() == wounded, "el anfitrión sigue recibiendo sus propios impactos");
    std::printf("  salud anfitrión %.1f -> %.1f, visitante %.1f -> %.1f\n", hostBefore, host.playerHealth(), hpBefore, guest.playerHealth());
    host.setHealth(id, enemy->maxHealth);
    enemy->restrained = false;
    enemy->confidence = 4;
    host.setActorWeapon(id, gun);
    enemy->rounds = 12;
    enemy->attackCd = 0;
    const auto hpAI = guest.playerHealth();
    CHECK(t.until(8, [&] { return guest.playerHealth() < hpAI; }), "la IA decide y ataca al visitante sin ordenar el disparo");
    enemy->restrained = true;
    t.run(0.35);
    // Con un menú delante no se le toca, pero lo que ve se sigue moviendo; y con el del anfitrión, el invitado no dispara
    t.b.cs.openPauseMenu();
    CHECK(t.until(2, [&] { return !host.targetOf(CombatWorld::kVisitor).valid; }), "con un menú delante, los enemigos lo dejan");
    float hpNow = guest.playerHealth();
    host.fireWeapon(id, gun, CombatWorld::kVisitor);
    float aside[3] = {dest[0] - 40, dest[1], dest[2]};
    host.placeActor(id, aside, 1.2f);
    CHECK(t.until(2, [&] { return std::abs(y->pos[0] - aside[0]) < 0.5f; }) && guest.playerHealth() == hpNow, "no le hacen daño, y la pelea sigue a la vista");
    t.b.cs.closeMenu();
    CHECK(t.until(2, [&] { return host.targetOf(CombatWorld::kVisitor).valid && guest.visitorArmed(); }), "al cerrarlo, vuelve a la pelea");
    t.a.cs.openPauseMenu();
    CHECK(t.until(2, [&] { return !guest.visitorArmed(); }), "con el mundo del anfitrión parado, no gasta balas");
    t.a.cs.closeMenu();
    CHECK(t.until(2, [&] { return guest.visitorArmed(); }), "y luego sí");

    auto item = [&](const char* edid, int n) {
        const uint32_t f = t.form(edid);
        t.b.cs.addItem(P, f, n, true);
        guest.equipPlayerWeapon(f);
        return f;
    };
    auto settle = [&](float north) {  // el enemigo, entero y quieto a esa distancia del invitado, que mira hacia él
        const float at[3] = {bob.feet[0], bob.feet[1] + north, dest[2]};
        t.until(12, [&] { return enemy->state != Combatant::kDown; });  // que se levante
        host.setHealth(id, enemy->maxHealth);
        host.placeActor(id, at, 3.14f);
        enemy->restrained = true;
        t.until(3, [&] { return std::abs(y->pos[1] - at[1]) < 0.5f && y->health == x->health; });
        t.run(0.3);
    };
    auto press = [&](double time) {
        bob.trigger = 1, guest.playerInput(bob), t.run(time);
        bob.trigger = 0, guest.playerInput(bob);
    };
    auto hurt = [&](double time) { return t.until(time, [&] { return x->health < x->maxHealth && y->health == x->health; }); };
    t.b.cs.setAV(P, 16, 2000), t.b.cs.restoreAV(P, 16, 1e6);
    t.a.cs.setAV(P, 16, 2000), t.a.cs.restoreAV(P, 16, 1e6);
    alice.feet[0] += 3000, alice.eye[0] += 3000;  // que no estorbe
    host.playerInput(alice);

    t.a.cs.setAV(id, 16, 900), t.a.cs.restoreAV(id, 16, 1e6);  // que aguante lo que viene

    // Golpes
    item("WeapBaseballBat", 1);
    settle(100);
    auto swing = [&] {
        for (int k = 0; k <= 8; ++k) {
            bob.trigger = 1;
            for (int c = 0; c < 3; ++c) bob.grip[c] = bob.eye[c], bob.tip[c] = bob.eye[c];
            bob.grip[1] += 40, bob.tip[1] += 100;
            bob.grip[2] = bob.tip[2] = x->pos[2] + x->height * 0.6f;
            bob.tip[0] += -80 + 20.0f * float(k);
            guest.playerInput(bob);
            t.run(0.05);
        }
        bob.trigger = 0, guest.playerInput(bob);
    };
    swing();
    CHECK(hurt(2), "un golpe del visitante le duele al enemigo");
    std::printf("  con el bate: %.1f de %.1f\n", x->health, x->maxHealth);

    // Granada: vuela en los dos sitios, y el daño es del anfitrión
    const uint32_t frag = item("WeapGrenadeFrag", 1);
    settle(330);
    std::memcpy(bob.grip, bob.eye, sizeof(bob.grip)), std::memcpy(bob.tip, bob.eye, sizeof(bob.tip));
    bob.aim[0] = 0, bob.aim[1] = 0.45f, bob.aim[2] = 0;
    guest.playerInput(bob);
    t.run(0.7);
    const int blasts = host.explosions();
    press(0.2);
    CHECK(t.until(8, [&] { return host.explosions() > blasts; }) && hurt(2) && !t.b.cs.itemCount(P, frag), "su granada estalla allí, y gasta la suya");
    std::printf("  con la granada: %.1f de %.1f; anfitrión %.1f\n", x->health, x->maxHealth, host.playerHealth());

    // Mina: salta con el enemigo, y se ve en los dos
    item("WeapMineFrag", 1);
    settle(600);
    bob.aim[1] = 1;
    const int laid = host.explosions();
    press(0.15);
    auto live = [](const CombatWorld& w) { return std::count_if(w.mines().begin(), w.mines().end(), [](const CombatWorld::Mine& m) { return !m.scene && !m.off; }); };
    CHECK(t.until(2, [&] { return live(host) == 1 && live(guest) == 1; }), "su mina queda puesta en los dos sitios");
    t.run(3);
    CHECK(host.explosions() == laid, "y no salta con ninguno de los dos");
    const float on[3] = {bob.feet[0], bob.feet[1] + 60, dest[2]};
    host.placeActor(id, on, 3.14f);
    CHECK(t.until(5, [&] { return host.explosions() > laid; }) && hurt(2) && t.until(2, [&] { return !live(guest); }), "salta con el enemigo, y desaparece en los dos");

    // Misil
    WeaponStats missile;
    readWeapon(esm, t.form("WeapMissileLauncher"), missile);
    t.b.cs.addItem(P, missile.ammo, 5, true);
    item("WeapMissileLauncher", 1);
    settle(420);
    bob.muzzle[2] = bob.grip[2] = bob.tip[2] = x->pos[2] + x->height * 0.6f;
    guest.playerInput(bob);
    t.run(3.5);  // que cargue
    const int fired = host.explosions();
    press(0.1);
    CHECK(t.until(5, [&] { return host.explosions() > fired; }) && hurt(2), "su misil también");
    std::printf("  con el misil: %.1f de %.1f\n", x->health, x->maxHealth);

    // A quien no es enemigo no se le toca, ni entre los dos
    guest.equipPlayerWeapon(gun);
    settle(115);
    const auto grudges = enemy->grudges;
    const double temper = t.a.cs.getAV(id, 0);
    const float radius = std::exchange(enemy->aggroRadius, 0.0f);  // con radio de agresión, tan cerca ataca: sería enemigo
    t.a.cs.setAV(id, 0, 0), enemy->grudges.clear();
    host.stopCombat(id);
    const float calm = x->health;
    t.run(0.7);
    press(0.1);
    t.run(1);
    CHECK(x->health == calm, "a quien no es enemigo no le hace nada");
    enemy->grudges = grudges, enemy->aggroRadius = radius, t.a.cs.setAV(id, 0, temper);
    f3net::Fight far;
    far.type = f3net::Fight::Shot, far.place = frame.place, far.weapon = gun, far.amount = 40, far.dir[1] = 1;
    for (int c = 0; c < 3; ++c) far.from[c] = x->pos[c];
    far.from[1] -= 900, far.from[2] += x->height * 0.6f;
    f3net::Pose at = t.b.pose;
    std::vector<f3net::Fight> forged(20, far);
    host.visitFight(0, &at, false, false, forged);
    CHECK(x->health == calm, "un disparo desde donde no está no vale");
    const uint32_t boom = missile.projectile.explosionId;
    hpNow = guest.playerHealth();
    host.explode(boom, bob.feet, P);
    t.run(1);
    CHECK(guest.playerHealth() == hpNow, "lo que explota del anfitrión no le hace daño al visitante");
    host.explode(boom, bob.feet, 0);
    CHECK(t.until(2, [&] { return guest.playerHealth() < hpNow; }), "lo de los demás, sí");

    // Uno que aparece allí cuando ya están los dos, y que luego se va
    CellScene more;
    CollisionWorld cm;
    RefPlace born;
    born.ref = 0xFF000ABC, born.base = enemy->base;
    std::memcpy(born.pos, dest, sizeof(born.pos));
    addPlaced(esm, gd, {born}, more);
    cm.build(more);
    CHECK(!t.b.w->enabled(born.ref), "uno que no existía");
    host.addArea(&more, &cm);
    CHECK(t.until(4, [&] { return t.b.w->enabled(born.ref); }), "aparece también para el visitante");
    for (Placement& p : more.placements) if (p.refId == born.ref) p.hidden = true;
    CellScene seen;
    CollisionWorld cs2;
    addPlaced(esm, gd, {born}, seen);
    cs2.build(seen);
    guest.addArea(&seen, &cs2);  // la vista ya lo ha montado
    CHECK(t.until(4, [&] { return !t.b.w->enabled(born.ref); }), "y se va cuando se va");
    host.removeArea(&more), guest.removeArea(&seen);
    x = enemy = host.combatant(id), y = guest.combatant(id);
    settle(115);
    guest.playerInput(bob);
    t.run(0.5);
    const double xpA = t.xp(t.a), xpB = t.xp(t.b);
    const float hp = guest.playerHealth();
    host.setHealth(id, 1);
    enemy->restrained = true;
    bob.trigger = 1;
    guest.playerInput(bob);
    t.run(0.1);
    bob.trigger = 0;
    guest.playerInput(bob);
    CHECK(t.until(2, [&] { return host.isDead(id); }), "el visitante puede abatir al enemigo en el mundo del anfitrión");
    CHECK(t.until(3, [&] { return guest.isDead(id) && y->state == Combatant::kDead && y->health == 0; }), "el enemigo muere también en la copia");
    CHECK(t.until(2, [&] { return t.xp(t.b) > xpB; }) && t.xp(t.a) - xpA == t.xp(t.b) - xpB, "y la experiencia es para los dos");
    std::printf("  experiencia: +%.0f y +%.0f\n", t.xp(t.a) - xpA, t.xp(t.b) - xpB);
    t.run(1);
    CHECK(!guest.isInCombat(id) && guest.playerHealth() == hp, "sin segunda IA ni daño local al visitante");
    guest.applyActors(frame);
    CHECK(guest.isDead(id) && !y->health, "una postura vieja no revive al muerto");
    CHECK(t.b.pause(help_text::kBack) && t.until(4, [&] { return !t.away(); }) && !guest.isDead(id), "la muerte no pasa a la partida del invitado");
    CHECK(t.b.cs.itemCount(P, pistol.ammo) == ammo - 3, "las balas gastadas no reaparecen al volver");

    // Otro viaje, y esta vez lo tumban: vuelve vivo a su partida, y la baliza sigue
    CHECK(t.until(5, [&] { return !t.a.help.net().raised(); }), "la baliza de Alice se quita al acabar la visita");
    t.run(5);
    t.b.cs.restoreAV(P, 16, 1e6);
    t.b.cs.damageAV(P, 16, 30);
    const double left = t.b.cs.getAV(P, 16);
    CHECK(travel() && t.until(20, [&] { return t.away() && t.a.sees(t.b) && guest.visitorArmed(); }), "viaja otra vez");
    t.b.cs.addItem(P, gun, 1, true);
    const int guns = t.b.cs.itemCount(P, gun);
    t.b.cs.damageAV(P, 16, t.b.cs.getAV(P, 16) - 1);
    host.fireWeapon(id, gun, CombatWorld::kVisitor);  // aunque esté muerto, el arma dispara
    host.explode(boom, t.b.pose.eye, 0);
    CHECK(t.until(3, [&] { return guest.visitorFell() || !t.away(); }) && t.b.cs.getAV(P, 16) > 0, "un golpe mortal lo tumba, pero no lo mata");
    CHECK(t.until(6, [&] { return !t.away() && !t.b.help.visit().busy(); }) && t.b.last() == help_text::kFell, "se vuelve a su partida: " + t.b.last());
    // En esta celda, en su partida, también le disparan
    CHECK(t.b.cs.getAV(P, 16) <= left && t.b.cs.getAV(P, 16) > left - 40 && !guest.playerDead() && t.b.cs.itemCount(P, gun) == guns, "vivo, con la salud que tenía y con lo que llevaba");
    std::printf("  salud %.1f (tenía %.1f), armas %d (tenía %d)\n", t.b.cs.getAV(P, 16), left, t.b.cs.itemCount(P, gun), guns);
    CHECK(t.until(3, [&] { return t.a.last() == help_text::fell("Bob"); }) && t.a.help.net().raised(), "Alice lo sabe, y su baliza sigue: " + t.a.last());
    CHECK(travel() && t.until(20, [&] { return t.away() && t.a.sees(t.b) && guest.visitorArmed(); }), "y puede volver a ayudar");
    return failures ? 1 : 0;
}

int still(const std::string& dir, const std::string& cell) {
    EsmFile esm;
    GameData gd;
    std::string err;
    CellScene sc;
    if (!loadGame(esm, dir, &err) || !openGameData(esm, dir, gd, &err) || !buildCell(esm, gd, cell, sc, &err)) { std::printf("%s\n", err.c_str()); return 1; }
    CollisionWorld cw;
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    CharacterSystem cs(esm);
    cs.load(&err);
    auto fight = [&](bool frozen) {
        CombatWorld w(esm, gd);
        w.attach(nullptr, nullptr, &cs);
        cs.restoreAV(P, 16, 1e6);
        int dead = 0;
        w.onPlayerDeath = [&] { ++dead; };
        w.setFrozen(frozen);
        if (const Record* pf = esm.byEditorId("PlayerFaction")) w.addToFaction(P, pf->formId, 0);
        w.setScene(&sc, &cw);
        PlayerCombatInput in;
        for (const Combatant& x : w.combatants())
            if (!x.off) { std::memcpy(in.feet, x.pos, sizeof in.feet); in.feet[0] += 100; break; }
        std::memcpy(in.eye, in.feet, sizeof in.eye);
        in.eye[2] += 120;
        std::vector<std::array<float, 3>> at;
        for (const Combatant& x : w.combatants()) at.push_back({x.pos[0], x.pos[1], x.pos[2]});
        int moved = 0, fighting = 0;
        for (int i = 0; i < 72 * 10; ++i) {
            w.playerInput(in), w.tick(1 / 72.0f);
            int n = 0;
            for (const Combatant& x : w.combatants()) n += w.isInCombat(x.ref);
            fighting = std::max(fighting, n);
        }
        w.damagePlayer(5000, 0, 0);
        w.tick(1 / 72.0f);
        size_t i = 0;
        for (const Combatant& x : w.combatants()) moved += std::hypot(x.pos[0] - at[i][0], x.pos[1] - at[i][1]) > 1, ++i;
        std::printf("  %s: %zu personajes, %d se han movido, %d pelean; el jugador%s\n", frozen ? "de visita" : "en la suya", at.size(), moved, fighting, dead ? ", muerto" : " sigue vivo");
        return std::array<int, 3>{moved, fighting, dead};
    };
    const auto live = fight(false), frozen = fight(true);
    CHECK(live[1] > 0 && live[2] > 0, "en la partida propia pelean y se muere");
    CHECK(!frozen[0] && !frozen[1] && !frozen[2], "de visita, no");
    // Un muerto de la partida del amigo, tendido donde cayó
    CombatWorld mine(esm, gd), visit(esm, gd);
    mine.attach(nullptr, nullptr, &cs), visit.attach(nullptr, nullptr, &cs);
    mine.setScene(&sc, &cw);
    uint32_t ref = 0;
    for (const Combatant& x : mine.combatants())
        if (!ref && !x.off && !x.creature) ref = x.ref;
    mine.kill(ref, P);
    for (int i = 0; i < 72 * 12; ++i) mine.tick(1 / 72.0f);
    SaveWriter out;
    mine.save(out);
    mine.setScene(nullptr, nullptr);
    SaveReader in(out.out.data(), out.out.size());
    const bool ok = visit.load(in);
    visit.setFrozen(true);
    visit.setScene(&sc, &cw);
    for (int i = 0; i < 72; ++i) visit.tick(1 / 72.0f);
    float was[3] = {0, 0, 0}, is[3] = {0, 0, 0};
    if (const Combatant* y = visit.combatant(ref); y && y->ragdoll) y->ragdoll->rootPos(is);
    CombatWorld again(esm, gd);  // la misma, cargada sin estar de visita
    again.attach(nullptr, nullptr, &cs);
    SaveReader in2(out.out.data(), out.out.size());
    again.load(in2), again.setScene(&sc, &cw);
    for (int i = 0; i < 72; ++i) again.tick(1 / 72.0f);
    if (const Combatant* z = again.combatant(ref); z && z->ragdoll) z->ragdoll->rootPos(was);
    CHECK(ok && visit.isDead(ref) && is[2] != 0 && std::hypot(is[0] - was[0], is[1] - was[1], is[2] - was[2]) < 0.5f, "y un muerto está tendido donde cayó");
    return failures ? 1 : 0;
}

// Lo que dicen los personajes del anfitrión
int voices(const std::string& dir, bool bad) {
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, dir, &err) || !db.load(esm, &err)) { std::printf("%s\n", err.c_str()); return 1; }
    Table t(esm, db);
    Friend &a = t.a, &b = t.b;
    if (!t.start() || !a.go(t.form("MegatonCratersideSupply"))) return 1;
    t.run(1);
    Bridge bridge;
    t.before = [&](double now) { bridge.step(now); };
    auto travel = [&] {
        if (!t.offer()) return false;
        if (!bad) return t.travel();
        if (!bridge.open(b.help.net().found()[0].beacon.door)) return false;
        b.help.visit().travel("Alice", bridge.at(), "Bob");
        return true;
    };
    CHECK(travel() && t.until(20, [&] { return t.away() && a.sees(b); }), "Alice y Bob, en la tienda de Moira");
    if (!t.away()) return 1;
    b.w->cellReady(true);
    uint32_t moira = 0;
    for (uint32_t id : a.w->actorsInPlayerCell())
        if (esm.editorId(*esm.byFormId(a.w->refBase(id))) == "MoiraBrown") moira = id;
    if (!check(moira != 0, "está Moira")) return 1;
    // Las que le han dicho a Alice desde aquí, y las que ha oído Bob
    size_t fromA = 0, fromB = 0;
    auto mark = [&] { fromA = a.spoken.size(), fromB = b.spoken.size(), b.hushed.clear(); };
    auto same = [&] {
        if (a.spoken.size() - fromA != b.spoken.size() - fromB) return false;
        for (size_t i = 0; i < a.spoken.size() - fromA; ++i) {
            const SpeechLine &x = a.spoken[fromA + i], &y = b.spoken[fromB + i];
            if (x.speaker != y.speaker || x.info != y.info || x.response != y.response || x.text != y.text || x.speakerName != y.speakerName ||
                x.voiceFolder != y.voiceFolder || x.baseVoiceFolder != y.baseVoiceFolder || x.voiceSuffix != y.voiceSuffix || x.conversation != y.conversation || x.silent != y.silent ||
                std::memcmp(x.pos, y.pos, sizeof(x.pos))) return false;
        }
        return true;
    };
    auto choosing = [&] { return a.w->menuOpen() && a.w->menu().kind == MessageBox::kDialogue; };
    mark();
    bool talks = false;
    CHECK(t.until(20, [&] { return talks = talks || a.w->talkTo(moira); }), "Alice le habla");
    CHECK(t.until(90, choosing), "hasta que le toca contestar");
    t.run(1);
    CHECK(a.spoken.size() > fromA && same(), "Bob oye lo mismo: " + std::to_string(b.spoken.size() - fromB) + " frases, con su voz, su sitio, su subtítulo y quién las dice");
    for (size_t i = fromB; i < b.spoken.size(); ++i) std::printf("      %s: \"%s\"  %s ...%s\n", b.spoken[i].speakerName.c_str(), b.spoken[i].text.c_str(), b.spoken[i].voiceFolder.c_str(), b.spoken[i].voiceSuffix.c_str());
    CHECK(b.spoken.size() > fromB && b.spoken.back().speaker == moira && b.spoken.back().conversation && !b.spoken.back().voiceFolder.empty(), "es Moira, en una conversación");
    CHECK(!b.w->menuOpen() && !b.w->conversationWith(), "y a él no le sale ningún menú");
    if (choosing()) {
        mark();
        a.w->pressButton(0);
        t.until(60, choosing), t.run(1);
        CHECK(a.spoken.size() > fromA && same(), "también lo que ella contesta");
    }
    // Pasar una frase con A
    for (int i = 0; i < 4 && choosing(); ++i) {
        mark();
        a.w->pressButton(0);
        t.run(0.5);
        if (a.spoken.size() > fromA) break;
    }
    if (check(a.spoken.size() > fromA && b.spoken.size() > fromB, "otra respuesta")) {
        const std::string was = b.spoken.back().voiceSuffix;
        CHECK(a.w->skipDialogueLine() && t.until(2, [&] { return std::find(b.hushed.begin(), b.hushed.end(), was) != b.hushed.end(); }), "Alice la pasa con A, y para Bob también se calla");
        t.until(60, choosing), t.run(1);
        CHECK(same(), "y siguen a la par");
    }
    // Lejos: suena (el volumen es cosa de la distancia), sin subtítulo
    auto say = [&] {
        const SpeechLine l = a.spoken.back();
        f3net::SceneNews n;
        n.what = f3net::SceneNews::What::kSay, n.ref = l.speaker, n.value = l.info, n.place = b.space(), n.listener = P, n.talk = true;
        std::memcpy(n.pos, l.pos, sizeof(n.pos));
        return n;
    };
    {
        f3net::SceneNews n = say(), back;
        n.voice = esm.byFormId(a.w->refBase(moira)) ? 7 : 0;
        const auto bytes = f3net::packScene(n);
        bool cut = false;
        for (size_t i = 0; i < bytes.size(); ++i) cut = cut || f3net::unpackScene({bytes.begin(), bytes.begin() + long(i)}, back);
        CHECK(!cut && f3net::unpackScene(bytes, back) && back.voice == n.voice && back.listener == P && back.talk, "el recado va y vuelve, y cortado no vale");
        mark();
        n.voice = 0, n.pos[0] += 2 * GameWorld::kVoiceReach;
        b.w->visitScene(n);
        CHECK(b.spoken.size() == fromB + 1 && b.spoken.back().text.empty(), "lo que se dice muy lejos no saca subtítulo");
        n = say(), n.line = 200, b.w->visitScene(n);
        n = say(), n.value = P, b.w->visitScene(n);
        n = say(), n.place = P, b.w->visitScene(n);
        CHECK(b.spoken.size() == fromB + 1, "una frase que no existe, o de otro sitio, no suena");
        mark();
        a.w->visitScene(say());
        CHECK(a.spoken.size() == fromA, "y nadie de visita hace hablar a los del anfitrión");
    }
    // Sin wifi 6 s mientras Alice sigue con otras respuestas
    if (choosing()) {
        mark();
        b.on = false;
        for (double end = t.now + 6; t.now < end;) {
            if (choosing()) a.w->pressButton(0);
            else a.w->skipDialogueLine();
            t.run(0.5);
        }
        b.on = true;
        CHECK(t.until(3, [&] { return b.spoken.size() > fromB && b.spoken.back().info == a.spoken.back().info; }) && b.hushed.size() + 1 >= b.spoken.size() - fromB,
              "tras un corte se pone al día (" + std::to_string(b.spoken.size() - fromB) + " frases) y solo le queda sonando la última");
        t.until(60, choosing), t.run(1);
    }
    // Varias juntas, tras un corte: cada uno dice una cada vez
    b.w->visitScene(say()), b.w->visitScene(say());
    CHECK(b.hushed.size() >= 1, "si llegan varias juntas, no se pisan");
    b.hushed.clear();
    b.w->visitScene(say());
    b.hushed.clear();
    b.pause(help_text::kBack);
    CHECK(t.until(5, [&] { return !t.away(); }) && !b.hushed.empty(), "al volver a su partida se callan");
    t.run(1);
    mark();
    for (int i = 0; i < 4 && choosing(); ++i) {
        a.w->pressButton(0);
        t.run(1);
        if (a.spoken.size() > fromA) break;
    }
    CHECK(a.spoken.size() > fromA, "Alice sigue hablando sola");
    for (size_t i = fromB; i < b.spoken.size(); ++i)
        if (b.spoken[i].info == a.spoken.back().info) CHECK(false, "y Bob ya no lo oye");
    for (Friend* p : {&a, &b, &t.c}) p->help.close();
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}

}  // namespace

int visitaCommand(int argc, char** argv) {
    const std::string mode = argc > 3 ? argv[3] : "";
    if (mode == "prueba" && argc > 4) return test(argv[4]);
    if (mode == "radio" && argc > 4) return radio(argv[4]);
    if (mode == "comercio" && argc > 4) return trading(argv[4]);
    if (mode == "puertas" && argc > 4) return doorsAndTerminals(argv[4]);
    if (mode == "objetos" && argc > 4) return items(argv[4], argc > 5 && !std::strcmp(argv[5], "viajero"));
    if (mode == "personaje" && argc > 4) return hero(argv[4]);
    if (mode == "voces" && argc > 4) return voices(argv[4], argc > 5 && !std::strcmp(argv[5], "mala"));
    if (mode == "enemigos" && argc > 5) return enemies(argv[4], argv[5], argc > 6 && !std::strcmp(argv[6], "mala"), argc > 7);
    if (mode == "quietos" && argc > 5) return still(argv[4], argv[5]);
    return 2;
}
