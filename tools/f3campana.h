// La campaña entre todos (world/campaign.h), con cuatro: cada uno con un personaje de la partida de Alice, que sube de nivel y se
// guarda allí, y todos avanzan la historia. La incluye f3tres.cpp
namespace {

int campaign(const std::string& dir) {
    Room r;
    if (!r.open(dir, true)) return 1;
    bool open[4] = {};
    double due = 0;
    size_t heard = 0;
    for (int i = 0; i < 4; ++i) r.p(i).help.microphone = [&open, i](bool want) { return (open[i] = want) ? HelpSignal::Mic::kOn : HelpSignal::Mic::kOff; };
    r.p(0).help.hearMic = [&due, k = 0.0](int16_t* o, size_t n, int& rate) mutable {
        rate = 16000;
        size_t j = 0;
        for (; j < n && due >= 1; ++j, --due) k += 400 * 6.2831853 / 16000, o[j] = int16_t(9000 * std::sin(k) * (0.6 + 0.4 * std::sin(k / 90)));
        return j;
    };
    if (!r.start()) return 1;
    Table& t = *r.t;
    std::vector<int16_t> pcm(800);
    t.before = [&](double now) {
        r.rooms.now = r.net.now = now;
        due = std::min(due + 800, 4000.0);
        r.p(1).help.friendVoice(0)->pull(pcm.data(), 800);
        double sum = 0;
        for (int16_t x : pcm) sum += double(x) * x;
        heard += std::sqrt(sum / 800) > 300;
    };
    Friend &a = t.a, &b = t.b, &c = t.c, &d = *t.d;
    const uint32_t cola = t.form("NukaCola"), shop = t.form("MegatonCratersideSupply");
    for (int i = 0; i < 4; ++i) r.p(i).help.remember((std::filesystem::temp_directory_path() / ("f3quest_campana_" + std::to_string(i) + ".txt")).string());
    const auto has = [&](Friend& q, uint32_t f) { return q.cs.itemCount(P, f); };
    const auto made = [&](Friend& q) {  // los menús de hacer el personaje
        CharacterMenus& m = q.cs.menus();
        for (int turn = 0; turn < 400 && q.w->makingHero(); ++turn) {
            q.w->cellReady(true);
            t.run(0.05);
            if (!m.open()) {
                if (q.w->menuOpen()) q.w->pressButton(0);
                continue;
            }
            m.input(MenuInput::Right), m.input(MenuInput::Accept);
            if (m.open()) m.input(MenuInput::Down);
        }
        return !q.w->makingHero();
    };
    const auto enter = [&](Friend& q, int pick, bool list = false) {  // con el código, o desde la lista
        q.pick = pick, q.heroes.clear();
        if (!list) {
            q.help.joinCode(a.help.relay().code());
            const bool in = t.until(40, [&] { return q.help.visit().away() || (q.asked && !q.heroes.empty() && !q.help.visit().busy()); }) && q.help.visit().away();
            q.w->cellReady(true);
            return in;
        }
        q.pause(help_text::kPublicList);
        t.until(8, [&] { return q.help.publicList().state() != f3net::PublicList::State::kLooking; });
        CharacterMenus& m = q.cs.menus();
        for (int i = 0; i < 40; ++i) {
            const MenuScreen s = m.screen();
            if (s.selected >= 0 && s.lines[size_t(s.selected)].text == "Alice") {
                m.input(MenuInput::Accept);
                const bool in = t.until(25, [&] { return q.help.visit().away(); });
                q.w->cellReady(true);
                return in;
            }
            m.input(MenuInput::Down);
        }
        return q.cs.closeMenu(), false;
    };
    const auto names = [](const Friend& q) { std::string s; for (const std::string& h : q.heroes) s += (s.empty() ? "" : " / ") + h; return s; };
    const auto member = [&](const std::string& who) -> const Campaign::Member* {
        for (const Campaign::Member& m : a.w->campaign.all) if (m.name == who) return &m;
        return nullptr;
    };
    const auto level = [&](const std::string& who) { const auto* m = member(who); return m ? m->level : 0; };

    for (int i = 0; i < 4; ++i) r.p(i).go(i ? t.form("Vault101a") : shop);
    t.run(0.5);

    std::puts("Entrar");
    a.campaign = true;
    CHECK(r.raise(3) && a.help.campaign() && a.w->together && a.w->campaign.id, "Alice abre su campaña para cuatro: " + a.last());
    CHECK(!a.help.relay().code().empty() && value(a, help_text::kRemove) == a.help.relay().code() && r.listed(b).empty(), "va con código, " + value(a, help_text::kRemove) + ", y no sale en la lista pública");
    b.name = "Butch", c.name = "Amata", d.name = "Dogmeat";
    CHECK(enter(b, 0) && names(b) == "New character / Cancel", "Bob entra, y aún no hay personajes: " + names(b));
    CHECK(t.until(4, [&] { return b.w->makingHero() && open[0] && open[1]; }) && a.said(help_text::kVoiceParty) && b.said(help_text::kVoiceParty), "el chat de voz se enciende solo, y lo dice");
    heard = 0, t.run(1);
    CHECK(b.w->makingHero() && heard > 10, "y Bob oye a Alice mientras hace su ficha: " + std::to_string(heard));
    CHECK(b.w->makingHero() && a.w->campaign.all.empty() && made(b), "se hace uno");
    CHECK(t.until(8, [&] { return level("Butch") == 1; }), "Butch ya está en la partida de Alice");
    CHECK(enter(c, 0) && names(c) == "New character / Cancel" && made(c), "Carol no puede coger el de Bob, que está puesto: " + names(c));
    CHECK(t.until(8, [&] { return level("Amata") == 1; }), "y se hace el suyo");

    std::puts("Subir de nivel allí");
    b.cs.rewardXP(1500), b.cs.addItem(P, cola, 7, true);
    const int up = b.cs.level(P);
    CHECK(up > 2 && t.until(6, [&] { return level("Butch") == up; }), "Butch sube al " + std::to_string(up) + ", y queda guardado: " + std::to_string(level("Butch")));
    a.cs.saves.toggleFriend(0), a.told.push_back("");
    b.cs.addItem(P, cola, 2, true);
    b.pause(help_text::kBack);
    CHECK(t.until(8, [&] { return !b.help.visit().away(); }) && body(b.save()) == body(b.home), "Bob vuelve, y su partida está como la dejó");
    CHECK(a.help.net().raised() && a.w->together && c.help.visit().away(), "la campaña sigue abierta, con Carol dentro");
    t.run(3);
    CHECK(r.listed(d).empty() && !r.listed(b).empty() && b.help.publicList().all()[0].campaign, "Bob es amigo de Alice, y la ve en su lista; Dave, no");
    CHECK(!enter(d, 2) && names(d) == help_text::own("Butch", up) + " / New character / Cancel" && !d.help.visit().busy(), "Dave entra con el código, y ve el que está libre; si no elige, no va: " + names(d));
    t.run(3);
    CHECK(enter(b, 0, true) && names(b) == help_text::own("Butch", up) + " / New character / Cancel", "Bob vuelve, y ve el suyo: " + names(b));
    CHECK(!b.w->makingHero() && b.w->playerName() == "Butch" && b.cs.level(P) == up && has(b, cola) >= 9, "con su nivel y sus cosas, también lo de última hora: " + std::to_string(has(b, cola)));

    std::puts("Un corte");
    c.cs.rewardXP(600);
    const int hers = c.cs.level(P);
    t.run(4);
    a.w->autosaveSoon();
    c.on = false;
    CHECK(t.until(16, [&] { return a.said(help_text::dropped("Amata")); }) && level("Amata") == hers, "a Carol se le corta: Alice conserva su personaje, de nivel " + std::to_string(hers));
    c.on = true;
    CHECK(t.until(16, [&] { return !c.help.visit().away(); }), "Carol vuelve a su partida: " + c.last());
    t.run(4);
    CHECK(enter(c, 0) && c.w->playerName() == "Amata" && c.cs.level(P) == hers, "y al volver sigue donde estaba: " + names(c) + ". " + c.last() + " / " + a.last());
    CHECK(enter(d, 0) && made(d) && t.until(8, [&] { return a.w->campaign.all.size() == 3; }), "entra también Dave");
    t.run(2);
    r.shift(b, 100, 0), r.shift(c, 0, 100), r.shift(d, -100, 0), t.run(1.5);
    const auto all = [&](const std::function<bool(Friend&)>& f) { for (Friend* q : t.all()) if (!f(*q)) return false; return true; };
    const auto guests = [&](const std::function<bool(Friend&)>& f) { return f(b) && f(c) && f(d); };

    std::puts("Amigos en la brújula, y levantar al que cae");
    {
        struct Fall : CombatHooks {
            bool down = false;
            bool visitorFell() const override { return down; }
            void visitorUp() override { down = false; }
        } fall[4];
        for (int i = 0; i < 4; ++i) {
            GameHooks h;
            h.actors = &r.p(i).cs, h.character = &r.p(i).cs, h.combat = &fall[i];
            r.p(i).w->setHooks(h);
        }
        const auto marks = [&](Friend& q, bool down) {
            Compass comp;
            int n = 0;
            for (const CompassMark& m : comp.update(0.1f, *q.w, &q.cs, nullptr).marks) n += m.kind == CompassMark::kFriend && (!down || m.hostile);
            return n;
        };
        for (Friend* q : t.all()) CHECK(marks(*q, false) == 3 && marks(*q, true) == 0, q->name + " ve a los otros tres en la brújula: " + std::to_string(marks(*q, false)));
        const auto chest = [](const Friend& q, float* at) { at[0] = q.pose.eye[0], at[1] = q.pose.eye[1], at[2] = q.pose.feetZ + 80; };
        const double whole = b.cs.getPermanentAV(P, 16);
        const auto drop = [&](int i) {
            Friend& q = r.p(i);
            for (Friend* x : t.all()) x->told.clear();
            q.cs.damageAV(P, 16, q.cs.getAV(P, 16) - 1), fall[i].down = true;
        };
        float at[3], from[3], now[3];
        // Lo levanta el anfitrión
        chest(b, at);
        CHECK(!a.help.raise(at, 28), "a quien está en pie no se le gasta un estimulante");
        drop(1);
        CHECK(t.until(2, [&] { return guests([&](Friend& q) { return &q == &b ? q.said(help_text::kDowned) : q.said(help_text::friendDown("Butch")); }) && a.said(help_text::friendDown("Butch")); }), "cae Bob, y lo saben todos: " + a.last());
        CHECK(marks(a, true) == 1 && marks(c, true) == 1 && marks(d, true) == 1 && marks(a, false) == 3, "sale en rojo en la brújula de los tres");
        b.w->playerSpace(from);
        t.run(9);
        CHECK(fall[1].down && b.help.visit().fallen(), "a los 9 segundos sigue esperando ayuda");
        at[0] += 60;
        CHECK(!a.help.raise(at, 28), "lejos de él no vale");
        chest(b, at);
        CHECK(!b.help.raise(at, 28) && a.help.raise(at, 28), "Alice se lo clava");
        CHECK(t.until(2, [&] { return !fall[1].down && b.said(help_text::kRaised); }) && b.cs.getAV(P, 16) >= whole / 2 - 1, "en pie, con media salud: " + std::to_string(int(b.cs.getAV(P, 16))) + " de " + std::to_string(int(whole)));
        b.w->playerSpace(now);
        CHECK(std::hypot(now[0] - from[0], now[1] - from[1]) < 1, "donde estaba");
        CHECK(t.until(2, [&] { return a.said(help_text::friendUp("Butch")) && c.said(help_text::friendUp("Butch")) && d.said(help_text::friendUp("Butch")) && marks(d, true) == 0; }), "y lo saben todos");
        // Un invitado a otro: los seis casos, que cada uno cuenta a los demás a su manera
        for (int i = 1; i < 4; ++i)
            for (int j = 1; j < 4; ++j) {
                if (i == j) continue;
                drop(i);
                const int other = i == 1 ? (j == 2 ? 3 : 2) : i == 2 ? (j == 1 ? 3 : 1) : (j == 1 ? 2 : 1);
                const bool knows = t.until(2, [&] { chest(r.p(i), at); return r.p(j).help.raise(at, 28); });
                CHECK(knows && t.until(2, [&] { return !fall[i].down && r.p(i).said(help_text::kRaised); }) && !fall[j].down && !fall[other].down, r.p(j).name + " levanta a " + r.p(i).name);
                t.run(0.5);
            }
        // Nadie va: al rato, al lado del anfitrión
        drop(3);
        t.run(18);
        CHECK(fall[3].down, "sin ayuda, a los 18 segundos sigue en el suelo");
        CHECK(t.until(4, [&] { return !fall[3].down; }) && !d.said(help_text::kRaised), "y a los 20 se levanta solo");
        // Dos a la vez, y uno se va
        drop(1), fall[2].down = true;
        CHECK(t.until(2, [&] { return marks(a, true) == 2 && marks(d, true) == 2; }), "caen dos a la vez");
        chest(c, at);
        CHECK(!b.help.raise(at, 28), "un caído no levanta a otro");
        CHECK(d.help.raise(at, 28) && t.until(2, [&] { return !fall[2].down; }) && fall[1].down, "se levanta al que es");
        CHECK(t.until(22, [&] { return !fall[1].down; }), "y el otro, a su tiempo");
        for (int i = 0; i < 4; ++i) {
            GameHooks h;
            h.actors = &r.p(i).cs, h.character = &r.p(i).cs;
            r.p(i).w->setHooks(h);
        }
        t.run(3);
        r.shift(b, 100, 0), r.shift(c, 0, 100), r.shift(d, -100, 0), t.run(1.5);
    }

    std::puts("La historia, entre todos");
    for (Friend* q : t.all()) q->picks = false;
    uint32_t moira = 0;
    for (uint32_t id : a.w->actorsInPlayerCell()) if (a.w->refName(id).find("Moira") != std::string::npos) moira = id;
    CHECK(moira && b.w->visitUsable(moira) && b.w->useText(moira).compare(0, 7, "Talk to") == 0, "Bob puede hablar con Moira: " + b.w->useText(moira));
    b.w->activate(moira);
    CHECK(t.until(60, [&] { return all([](Friend& q) { return q.w->menuOpen(); }); }), "le habla, y lo que se le puede contestar les sale a los cuatro: " + std::to_string(a.w->menu().buttons.size()) + " respuestas");
    CHECK(guests([&](Friend& q) { return q.w->menu().buttons == a.w->menu().buttons && q.w->menu().title == a.w->menu().title; }), "lo mismo: " + a.w->menu().title);
    const std::vector<std::string> first = a.w->menu().buttons;
    c.w->pressButton(0);
    CHECK(t.until(3, [&] { return !a.w->menuOpen() && !b.w->menuOpen() && !d.w->menuOpen(); }), "contesta Carol, y a los demás se les quita: " + first[0]);
    CHECK(t.until(60, [&] { return all([](Friend& q) { return q.w->menuOpen(); }); }), "Moira sigue, y vuelven a poder contestar");
    std::string bye;
    for (int i = 0; i < 12 && a.w->conversationWith(); ++i) {  // la última respuesta, hasta que se acabe
        if (a.w->menuOpen()) bye = a.w->menu().buttons.back(), (i & 1 ? a : d).w->pressButton(int(a.w->menu().buttons.size()) - 1);
        t.run(1), t.until(25, [&] { return !a.w->conversationWith() || all([](Friend& q) { return q.w->menuOpen(); }); });
    }
    CHECK(t.until(30, [&] { return all([](Friend& q) { return !q.w->menuOpen(); }) && !a.w->conversationWith(); }), "se despiden, y se acaba para todos: " + bye);
    if (const Quest* q = a.w->quests().db().questByEdid("MS03")) {
        const uint32_t id = q->formId;
        const uint16_t stage = q->stages.empty() ? uint16_t(0) : uint16_t(q->stages.front().index);
        t.run(1);
        a.as([&] { a.w->quests().setStage(id, stage); });
        CHECK(t.until(2, [&] { return guests([&](Friend& g) { return g.w->quests().running(id) && g.w->quests().getStage(id) == a.w->quests().getStage(id); }); }), "una misión que avanza, avanza para todos: " + q->edid + " " + std::to_string(stage));
        CHECK(t.until(2, [&] { return guests([&](Friend& g) { return g.w->objectivesShown() == a.w->objectivesShown() && g.w->objectivesDone() == a.w->objectivesDone(); }); }), "con sus objetivos");
    }
    {
        const double b0 = Table::xp(b), d0 = Table::xp(d);
        for (const auto& [op, n] : {std::pair<const char*, double>{"RewardXP", 40}}) {
            ScriptCall k;
            k.op = opcodeByName(op), k.target = P, k.explicitTarget = true;
            ScriptArg x;
            x.kind = ScriptArg::kNumber, x.num = n, k.args.push_back(x);
            a.w->call(k);
        }
        CHECK(t.until(2, [&] { return Table::xp(b) >= b0 + 40 && Table::xp(d) >= d0 + 40; }), "la experiencia de una misión, también");
    }

    std::puts("Una puerta a otro sitio");
    uint32_t door = 0;
    for (const Record* x : t.esm.cellChildren(*t.esm.byFormId(shop)))
        if (x->type == fourcc("REFR") && a.w->isPassage(x->formId)) door = x->formId;
    CHECK(door && d.w->partyDoor(door) && t.until(3, [&] { return a.w->menuOpen(); }), "Dave quiere salir, y se le pregunta a Alice: " + a.w->menu().text);
    a.w->pressButton(1);
    CHECK(t.until(3, [&] { return d.w && d.shownText == help_text::kDoorNo; }) && a.space() == shop, "dice que no");
    t.run(4);
    d.w->partyDoor(door), t.until(3, [&] { return a.w->menuOpen(); });
    a.w->pressButton(0), a.w->cellReady(true), t.run(0.5);
    const uint32_t out = a.space();
    for (int i = 0; i < 40 && !all([&](Friend& q) { return q.space() == out; }); ++i) t.run(0.25), b.w->cellReady(true), c.w->cellReady(true), d.w->cellReady(true);
    CHECK(out && out != shop && all([&](Friend& q) { return q.space() == out; }), "dice que sí, y cruzan los cuatro");

    std::puts("Alice carga otra partida");
    t.run(4);
    const std::vector<uint8_t> save = a.save();
    b.cs.rewardXP(4000);
    CHECK(t.until(6, [&] { return level("Butch") > up; }), "después de guardar, Butch sube al " + std::to_string(level("Butch")));
    std::string err;
    for (Friend* q : t.all()) q->told.clear();
    a.as([&] { a.w->loadGame(save, &err); }), a.w->cellReady(true);
    CHECK(level("Butch") == up && a.w->campaign.all.size() == 3, "en esa partida es del " + std::to_string(level("Butch")) + " " + err);
    CHECK(t.until(15, [&] { b.w->cellReady(true), c.w->cellReady(true), d.w->cellReady(true); return guests([](Friend& q) { return q.said(help_text::kAgain) && q.help.visit().away() && q.w->together; }); }), "nadie se queda fuera: " + b.last());
    t.run(2);
    CHECK(b.w->playerName() == "Butch" && b.cs.level(P) == up && c.w->playerName() == "Amata" && d.w->playerName() == "Dogmeat", "y cada uno, como estaba en ella");

    std::puts("Acabar y otro día");
    a.pause(help_text::kBack);
    CHECK(t.until(10, [&] { return guests([](Friend& q) { return !q.help.visit().away(); }); }) && !a.help.campaign() && !a.w->together, "Alice la cierra: todos a casa");
    CHECK(body(b.save()) == body(b.home) && b.w->playerName() == "Bob", "la partida de Bob, intacta");
    const Campaign kept = readCampaign(a.save());
    CHECK(kept.all.size() == 3 && kept.id == a.w->campaign.id, "los tres personajes van con la partida de Alice");
    for (Friend* q : t.all()) q->picks = true;
    t.run(12), a.campaign = false;
    a.go(shop), b.traveler = false;
    CHECK(r.raise(1) && enter(b, 0, true) && b.heroes.empty() && b.w->playerName() == "Bob" && !b.w->together && b.w->campaign.all.empty(), "y una visita normal sigue siendo como siempre, con el suyo");
    b.pause(help_text::kBack), t.run(12);

    std::puts("En el suelo, y se pierde al anfitrión");
    {
        struct Fall : CombatHooks {
            bool down = false;
            bool visitorFell() const override { return down; }
            void visitorUp() override { down = false; }
        } fall;
        a.campaign = true;
        CHECK(r.raise(1) && enter(b, 0) && b.w->playerName() == "Butch", "Bob entra otra vez en la campaña: " + b.last());
        GameHooks h;
        h.actors = &b.cs, h.character = &b.cs, h.combat = &fall;
        b.w->setHooks(h);
        fall.down = true, t.run(2);
        CHECK(b.help.visit().fallen() && a.help.friendDown(0), "cae");
        a.on = false;
        CHECK(t.until(16, [&] { return !b.help.visit().busy(); }) && b.w->playerName() == "Bob" && b.last() == help_text::cut("Alice"), "no se queda esperando: vuelve a su partida: " + b.last());
        a.on = true;
        h.combat = nullptr, b.w->setHooks(h);
    }
    for (int i = 0; i < 4; ++i) r.p(i).help.close(), std::filesystem::remove(std::filesystem::temp_directory_path() / ("f3quest_campana_" + std::to_string(i) + ".txt"));
    return 0;
}

// Alice abre su campaña en esa celda y Bob entra con un personaje nuevo
bool joined(Room& r, const char* cell) {
    Table& t = *r.t;
    Friend &a = t.a, &b = t.b;
    a.w->alwaysPersuade = true, a.campaign = true;
    a.go(t.form(cell)), b.go(t.form("Vault101a")), t.run(0.5);
    a.picks = b.picks = false;
    CHECK(r.raise(1), "Alice abre su campaña");
    b.name = "Butch";
    b.help.joinCode(a.help.relay().code());
    t.until(40, [&] { if (b.w->menuOpen() && b.w->menu().text.compare(0, 24, help_text::whichHero(""), 0, 24) == 0) b.w->pressButton(0); return b.help.visit().away(); });
    CharacterMenus& m = b.cs.menus();
    for (int i = 0; i < 400 && b.w->makingHero(); ++i) {
        b.w->cellReady(true), t.run(0.05);
        if (m.open()) { m.input(MenuInput::Right), m.input(MenuInput::Accept); if (m.open()) m.input(MenuInput::Down); }
        else if (b.w->menuOpen()) b.w->pressButton(0);
    }
    b.w->cellReady(true), t.run(0.5);
    return b.w->together && !b.w->makingHero();
}

// Tranquility Lane (MQ04) entre dos: lo que hace el invitado en los encargos de Betty. red tres betty <Data>
int betty(const std::string& dir) {
    Room r;
    if (!r.open(dir) || !r.start()) return 1;
    Table& t = *r.t;
    Friend &a = t.a, &b = t.b;
    const auto form = [&](const char* e) { return t.form(e); };
    const uint32_t mq = form("MQ04"), janet = form("JanetRockwellRef"), roger = form("RogerRockwellRef");
    const auto stage = [&] { return a.w->quests().getStage(mq); };
    const auto move = [&](const char* to) { a.call(0x109E, form(to)), a.w->cellReady(true); };
    const auto follow = [&] { return t.until(20, [&] { b.w->cellReady(true); return b.space() == a.space(); }); };
    CHECK(joined(r, "MegatonCratersideSupply"), "y entra Bob");
    for (const char* cell : {"MQ04StartBench", "JanetRockwellRef", "MQ04RockwellDeskRef", "MarthaSimpsonRef", "MabelHendersonRef", "TimmyNeusbaumRef", "OldLadyDithersRef", "MQ04FailsafeTerminalRef"}) {
        move(cell);
        CHECK(follow(), std::string("Bob va detrás: ") + cell);
        t.run(1);
        const Record* x = t.esm.byFormId(a.w->refCell(form(cell)));
        for (const Record* c : x ? t.esm.cellChildren(*x) : std::vector<const Record*>{}) {
            const Record* base = t.esm.byFormId(a.w->baseOf(c->formId));
            const bool mine = a.w->hasActivate(c->formId);
            if (base && (mine || b.w->visitUsable(c->formId))) std::printf("     %06X %s %s  anfitrión %d  invitado %d %s\n", c->formId, fourccStr(base->type).c_str(), t.esm.editorId(*base).c_str(), mine, b.w->visitUsable(c->formId), b.w->useText(c->formId).c_str());
        }
    }
    a.w->quests().setStage(mq, 15), t.run(1), a.w->quests().setStage(mq, 25), t.run(1);
    move("RogerRockwellRef"), follow(), t.run(1);
    CHECK(b.w->visitUsable(janet), "Bob puede hablar con Janet");
    b.w->activate(janet);
    CHECK(t.until(30, [&] { return b.w->menuOpen(); }), "le habla");
    int say = -1;
    for (size_t i = 0; i < b.w->menu().buttons.size(); ++i) if (b.w->menu().buttons[i].find("kissing") != std::string::npos) say = int(i);
    CHECK(say >= 0, "y puede decirle lo de Roger");
    if (say >= 0) b.w->pressButton(say);
    for (int i = 0; i < 200 && stage() < 30; ++i) { t.run(1); if (b.w->menuOpen()) b.w->pressButton(int(b.w->menu().buttons.size()) - 1); }
    CHECK(stage() == 30, "se separan: etapa " + std::to_string(stage()) + (a.w->conversationWith() ? ", sigue la charla" : ""));
    (void)roger;
    const auto take = [&](uint32_t id, const char* item, const char* at) {
        move(at), follow(), t.run(1);
        while (a.w->menuOpen()) a.w->pressButton(0), t.run(0.2);
        b.w->activate(id), t.run(2);
        CHECK(a.cs.itemCount(P, form(item)) == 1 && b.cs.itemCount(P, form(item)) == 0, std::string("lo que pide la misión se lo queda Alice, que es a quien miran los guiones: ") + item + ", Alice " + std::to_string(a.cs.itemCount(P, form(item))) + ", Bob " + std::to_string(b.cs.itemCount(P, form(item))) + " " + b.shownText);
    };
    take(0x9CCBA, "MQ04Undies", "MQ04MarthaStartMark");
    take(0x65986, "MQ04Brochure", "MQ04TimmyStartMark");
    take(0x9CCB9, "MQ04RollingPin", "MQ04JanetStartMark");
    for (int i = 0; i < 3; ++i) r.p(i).help.close();
    return 0;
}

// Lo mismo con el combate de verdad (hacen falta los BSA): los golpes de Bob cuentan, y el horno mata a Mabel. red tres betty <Data> pelea
int bettyFight(const std::string& dir) {
    for (const bool oven : {false, true}) {
        const char* cell = oven ? "TLHendersonHouse" : "TLNeusbaumHouse";
        Room r;
        GameData gd;
        std::string err;
        if (!r.open(dir) || !openGameData(r.esm, dir, gd, &err)) return 1;
        CellScene scene[2];
        CollisionWorld col[2];
        CombatWorld host(r.esm, gd), bobs(r.esm, gd);
        CombatWorld* w[2] = {&host, &bobs};
        for (int i = 0; i < 2; ++i) {
            if (!buildCell(r.esm, gd, cell, scene[i], &err)) return std::puts(err.c_str()), 1;
            col[i].build(scene[i]), placeActorsOnGround(scene[i], col[i]);
            GameHooks h;
            h.actors = &r.p(i).cs, h.character = &r.p(i).cs, h.combat = w[i];
            r.p(i).w->setHooks(h);
        }
        if (!r.start()) return 1;
        Table& t = *r.t;
        Friend &a = t.a, &b = t.b;
        const uint32_t mq = t.form("MQ04");
        const auto stage = [&] { return a.w->quests().getStage(mq); };
        const auto var = [&](uint32_t i) { return int(a.w->quests().getRemoteVar(mq, i)); };
        const auto send = [&](const char* who, const char* to) {
            ScriptCall c;
            c.op = 0x109E, c.target = t.form(who), c.explicitTarget = true;
            ScriptArg x;
            x.kind = ScriptArg::kForm, x.form = t.form(to), c.args.push_back(x);
            a.w->call(c);
        };
        if (oven) {
            a.picks = false, a.go(t.form(cell)), a.w->cellReady(true), t.run(0.5);
            host.setScene(&scene[0], &col[0]), t.run(0.5);
            for (int s : {15, 25, 30, 35}) a.w->quests().setStage(mq, s), t.run(0.3);
            // Aquí no hay vista que mueva la escena: al combate se le lleva donde anda, como hace ExteriorView::moveRef
            const auto follow = [&] {
                const uint32_t mabel = t.form("MabelHendersonRef");
                const auto at = a.put.find(mabel);
                const auto* x = host.combatant(mabel);
                if (at != a.put.end() && x && !host.isDead(mabel)) host.placeActor(mabel, at->second.data(), x->yaw);
            };
            send("MabelHendersonRef", "MQ04MabelStartMark"), t.run(1);
            a.w->quests().setRemoteVar(t.form("MQ04MabelOvenRef"), 1, 2);
            CHECK(t.until(200, [&] { if (a.w->menuOpen()) a.w->pressButton(0); follow(); return stage() >= 40; }), "Mabel va al horno, explota y la mata: etapa " + std::to_string(stage()) + ", Task3Complete " + std::to_string(var(15)) + ", muerta " + std::to_string(a.w->isDead(t.form("MabelHendersonRef"))));
            for (int i = 0; i < 3; ++i) r.p(i).help.close();
            continue;
        }
        CHECK(joined(r, cell), "Bob está en la campaña de Alice, en casa de Timmy");
        for (int i = 0; i < 2; ++i) w[i]->setScene(&scene[i], &col[i]);
        send("GeorgeNeusbaumRef", "MQ04GeorgeStartMark"), send("PatNeusbaumRef", "MQ04PatStartMark"), send("TimmyNeusbaumRef", "MQ04TimmyStartMark");
        a.w->quests().setStage(mq, 15), t.run(1);
        const uint32_t gun = t.form("Weap10mmPistol"), timmy = t.form("TimmyNeusbaumRef");
        WeaponStats pistol;
        if (!readWeapon(r.esm, gun, pistol)) return 1;
        b.cs.addItem(P, gun, 1, true), b.cs.addItem(P, pistol.ammo, 200, true);
        CHECK(bobs.equipPlayerWeapon(gun), "con una pistola");
        host.steadyShots = true;
        const auto shoot = [&](uint32_t id) {  // pegado a él, y apuntándole
            const auto* x = host.combatant(id);
            if (!x) return;
            PlayerCombatInput in;
            std::memcpy(in.feet, x->pos, sizeof in.feet);
            in.feet[1] -= 80;
            std::memcpy(in.eye, in.feet, sizeof in.eye), in.eye[2] += 120;
            std::memcpy(in.muzzle, in.eye, sizeof in.eye);
            in.muzzle[1] += 30, in.muzzle[2] = x->pos[2] + x->height * 0.6f;
            std::memcpy(in.grip, in.muzzle, sizeof in.grip);
            in.weaponPose = true;
            b.w->setPlayerPos(in.feet, 0);
            bobs.playerInput(in), t.run(0.5);
            in.trigger = 1, bobs.playerInput(in), t.run(0.1);
            in.trigger = 0, bobs.playerInput(in), t.run(0.5);
        };
        int shots = 0;
        for (; shots < 20 && stage() < 20; ++shots) shoot(timmy);
        CHECK(stage() == 20 && var(10) == 3 && !host.isDead(timmy), "Bob le pega a Timmy hasta que llora: etapa " + std::to_string(stage()) + ", tras " + std::to_string(shots) + " tiros");
        a.w->quests().setStage(mq, 50), t.run(0.5);
        for (const char* who : {"GeorgeNeusbaumRef", "PatNeusbaumRef"}) {
            const int was = var(16);
            for (shots = 0; shots < 40 && !host.isDead(t.form(who)); ++shots) shoot(t.form(who));
            t.run(0.5);
            CHECK(host.isDead(t.form(who)) && var(16) == was + 1, std::string("y como Slasher, cuenta: ") + who + ", " + std::to_string(var(16)) + " de 8, tras " + std::to_string(shots) + " tiros");
        }
        CHECK(a.w->guestTarget(t.form("MabelHendersonRef")) && !a.w->guestTarget(t.form("BettyRef")) && !a.w->guestTarget(t.form("LucasSimmsRef")) && !b.w->guestTarget(timmy), "solo los vecinos: ni Betty, ni nadie de fuera");
        for (int i = 0; i < 3; ++i) r.p(i).help.close();
    }
    return 0;
}

// Partida nueva saltándose el Refugio (skip_vault.cpp), y una campaña abierta antes de hacer el personaje
int outside(const std::string& dir) {
    Room r;
    if (!r.open(dir, true) || !r.start()) return 1;
    Table& t = *r.t;
    Friend &a = t.a, &b = t.b, &c = t.c;
    const auto stage = [&](const char* q) { const Quest* x = a.w->questDb().questByEdid(q); return x ? a.w->quests().getStage(x->formId) : -1; };
    const auto running = [&](const char* q) { const Quest* x = a.w->questDb().questByEdid(q); return x && a.w->quests().running(x->formId); };
    for (Friend* q : t.all()) q->picks = false;
    b.go(t.form("Vault101a")), c.go(t.form("Vault101a"));

    std::puts("Fuera del Refugio");
    a.told.clear();
    CHECK(a.as([&] { return a.w->newGameOutside(); }), "empieza");
    a.w->cellReady(true), t.run(0.2);
    float at[3];
    CHECK(a.space() == t.form("Wasteland") && a.w->playerSpace(at), "a la puerta, en el Yermo: " + std::to_string(int(at[0])) + ", " + std::to_string(int(at[1])));
    const std::string story = a.w->menu().text;
    CHECK(a.w->menuOpen() && a.w->menu().buttons.size() == 2 && story.find("James") != std::string::npos && story.find("who are you?") != std::string::npos, "sale el resumen, de " + std::to_string(story.size()) + " letras");
    CHECK(stage("CG00") == 100 && stage("CG01") == 100 && stage("CG02") == 100 && stage("CG03") == 100 && stage("CG04") == 200 && stage("MQ01") == 10, "las misiones, como al salir jugándolo");
    CHECK(!running("CG00") && !running("CG01") && !running("CG02") && !running("CG03") && !running("CG04") && running("MQ01") && running("MS16"), "las del Refugio acabadas, y las de fuera en marcha");
    CHECK(!a.w->inCharGen() && !a.w->playerToddler() && !a.w->canSave(), "adulto, y sin guardar hasta que esté hecho");
    CHECK(a.cs.isEquipped(P, t.form("VaultSuit101")) && a.cs.isEquipped(P, t.form("PipBoy")) && a.cs.itemCount(P, t.form("Weap10mmPistol")) == 1 && a.cs.itemCount(P, t.form("Ammo10mm")) == 36 && a.cs.itemCount(P, t.form("Lockpick")) == 10, "con su mono, el Pip-Boy, la pistola y las horquillas");

    std::puts("Con amigos");
    a.name = "Lucy";
    a.w->pressButton(1);
    CHECK(a.w->menu().text == help_text::kHowMany, "Invite friends first pregunta para cuántos");
    a.w->pressButton(2);
    CHECK(t.until(10, [&] { return a.w->menuOpen() && !a.help.relay().code().empty() && a.w->menu().text == help_text::campaignCode(a.help.relay().code()); }), "sale el código, y se queda hasta que lo lee: " + a.help.relay().code());
    a.w->pressButton(0);
    CHECK(t.until(3, [&] { return a.w->makingHero(); }) && a.w->skipping(), "Alice empieza su ficha");
    b.name = "Butch", c.name = "Amata";
    b.help.joinCode(a.help.relay().code()), c.help.joinCode(a.help.relay().code());
    for (Friend* q : {&b, &c}) {
        CHECK(t.until(30, [&] { return q->w->menuOpen() && q->w->menu().text.compare(0, 24, help_text::whichHero(""), 0, 24) == 0; }), q->name + " elige personaje, con Alice aún en su ficha: " + q->last());
        if (q->w->menuOpen()) q->w->pressButton(0);
    }
    CHECK(t.until(10, [&] { return b.w->makingHero() && c.w->makingHero() && a.help.voiceOn() && b.help.voiceOn() && c.help.voiceOn(); }), "los tres a la vez, con la voz puesta");
    CHECK(b.space() == a.space() && c.space() == a.space(), "y en el mismo sitio");
    const auto make = [&](Friend& q) {
        CharacterMenus& m = q.cs.menus();
        for (int turn = 0; turn < 400 && (q.w->makingHero() || q.w->skipping()); ++turn) {
            q.w->cellReady(true), t.run(0.05);
            if (!m.open()) {
                if (q.w->menuOpen()) q.w->pressButton(0);
                continue;
            }
            m.input(MenuInput::Right), m.input(MenuInput::Accept);
            if (m.open()) m.input(MenuInput::Down);
        }
        return !q.w->makingHero() && !q.w->skipping();
    };
    CHECK(make(b) && !a.help.friendLook(1) && a.w->makingHero(), "Bob acaba el primero");
    CHECK(make(a) && a.w->playerName() == "Lucy" && a.cs.player().tags().size() == 3, "luego Alice: " + a.w->playerName());
    CHECK(t.until(6, [&] { return a.help.friendLook(0) && a.help.friendLook(0)->name == "Butch" && b.help.friendLook(0) && b.help.friendLook(0)->name == "Lucy"; }), "y ya se ven");
    CHECK(c.w->makingHero() && !a.help.friendLook(1), "Carol, que sigue con la suya, aún no sale");
    CHECK(make(c) && t.until(6, [&] { return a.help.friendLook(1) && a.help.friendLook(1)->name == "Amata"; }), "y sale al acabar");
    CHECK(t.until(8, [&] { return a.w->campaign.all.size() == 2; }) && !running("CG00"), "los dos quedan en la partida de Alice");
    CHECK(t.until(4, [&] { return a.cs.menus().open(); }), "a Alice le toca elegir lo del nivel 2, como al salir jugándolo");
    for (int i = 0; i < 200 && !a.w->canSave(); ++i) {
        CharacterMenus& m = a.cs.menus();
        if (m.open()) m.input(MenuInput::Right), m.input(MenuInput::Accept);
        if (m.open()) m.input(MenuInput::Down);
        t.run(0.05);
    }
    CHECK(a.w->canSave() && a.cs.level(P) == 2, "y ya se puede guardar");
    const auto save = a.save();
    std::string err;
    CHECK(a.as([&] { return a.w->loadGame(save, &err); }) && a.w->playerName() == "Lucy" && !a.w->skipping() && stage("MQ01") == 10, "y al cargarla sigue igual " + err);
    for (int i = 0; i < 4; ++i) r.p(i).help.close();
    return 0;
}

}  // namespace
