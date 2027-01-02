// f3info ia <Data> <mundo> <x> <y> [opciones]
// La IA de los personajes en el exterior, como en las gafas: 5x5 celdas montadas alrededor del jugador, los paquetes de la
// partida (GameWorld), los valores de los personajes (CharacterSystem) y el combate (CombatWorld). El jugador no se mueve.
//   --segundos N    cuánto se simula (60)
//   --hora H        hora del juego al empezar (10)
//   --enemigo EDID  en vez del pueblo, un enemigo de la zona (parte de su EditorID) a 1400 unidades del jugador: a qué
//                   velocidad corre y cuánto anda mientras recarga
//   --lejos N       a cuántas unidades se pone (1400)
//   --arma EDID     el enemigo lleva esa arma
//   --armas         qué arma elige cada persona de la zona, y cuál es la primera de su inventario
//   --velocidades   a cuánto corre cada persona (lo que pesa lo puesto, con el arma guardada y sacada) y cada criatura de la zona y de dónde sale: lo que avanza su animación, la escala con la
//                   que se pinta (BNAM de la criatura por XSCL de la referencia) y la que traiga su esqueleto
//   --da EDID       a los 5 s se le da esa arma (con munición) al enemigo
//   --colina        un enemigo quieto tras una colina y luego el mismo a la vista, a la misma distancia (--lejos): cuánto
//                   lo ve, cuánto daño le hace y cuánto le hace el jugador. Con --sin-terreno, como cuando no tapaba.
//   --rayos         el corte de las rectas con el terreno, contra un tanteo cada 2 unidades: rectas al azar entre personas de
//                   pie, agachadas o con los pies hundidos, también entre celdas, y lo que tarda cada una
//   --tierra        granadas lanzadas y misiles disparados al suelo desde 40 sitios: dónde explotan respecto al terreno y al
//                   cabo de cuánto. Con --sin-terreno, como cuando no chocaban con él.
//   --canon         un enemigo pegado a lo que lo separa del jugador (paredes, objetos y cuestas), disparándole: cuántas
//                   balas lo atraviesan
//   --lanzar        cuerpos sueltos (world/loose.h) tirados al terreno a toda velocidad: cuántos lo atraviesan
//   --semilla N     otro azar para el combate
//   --semillas N    (con --colina) a la vista, N veces con distinto azar: tiros y aciertos de cada una
//   --huye          el jugador se aleja del enemigo a 250 unidades/s desde que recarga por primera vez
//   --sin-terreno   el combate no sabe la altura del terreno (como estaba)
//   --pelea N       una pelea de verdad contra N de --enemigo, puestos en arco a --lejos del jugador (0: donde estén). El
//                   jugador no muere: se apunta lo que recibe. Una línea por pelea, con lo que han gastado y hecho.
//                   <mundo> puede ser una celda interior; entonces N es 0 y el jugador se pone a la vista del primero
//     --solo X:n     los enemigos solo llevan eso (se puede repetir)      --mas X:n   se añade a lo suyo
//     --aliado EDID  uno de esos va con el jugador; con --mas y --solo no se toca; --suyo X:n le quita lo que lleva y le da eso, y empieza a media salud
//     --ojos N       altura de los ojos del jugador (112; agachado, unos 60)
//     --disparos N   en vez de la pelea: lo que quita cada acierto de N disparos a 150 unidades, con el gatillo y en V.A.T.S.
//     --vida P       empiezan con ese tanto por ciento de salud           --quieto    el jugador no dispara
//     --dispara EDID con qué dispara el jugador, un tiro cada medio segundo al más cercano que vea (Weap10mmPistol)
//     --esconde T    a los T segundos el jugador se mete donde ninguno lo vea
//     --solos        no se les manda pelear: que lo vean y ataquen ellos
//     --atraviesa N  en vez de una pelea, N seguidas de --segundos, todos (los de --enemigo; "" para todos) desde su sitio contra el
//                    jugador, cada vez donde estaba otro: cuántos fotogramas pasan metidos en lo sólido, cuántas veces lo cruzan,
//                    con qué, si iban pasando a propósito (Combatant::pushOn), si se hunden en el suelo y cuántos llegan
//     --sencillo     con el ajuste Solid NPCs in Combat apagado (en cualquier orden de f3info, F3_SOLIDOS=0)
//     --corro        (con --atraviesa) cada vez en un sitio al azar de la celda, con todos en corro a --lejos
//     --bandos       (con --atraviesa) la mitad va a por el jugador y la otra, por parejas, unos contra otros
//     --alterna S    enciende y apaga ese ajuste cada S segundos, en plena pelea
//     --guarda T     a los T segundos se guarda y se carga la partida, y la pelea sigue
// Sin --enemigo dice, por anillo de celdas (0: la del jugador), cuántos personajes hay y cuántos han actuado, y lo que
// cuestan los paquetes, el combate y los efectos (partículas, girando la vista) por fotograma.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "script/opcodes.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/character.h"
#include "world/collision.h"
#include "world/destruction.h"
#include "world/door_anim.h"
#include "world/combat.h"
#include "world/exterior.h"
#include "world/fx.h"
#include "world/game_world.h"
#include "world/hooks.h"
#include "world/inventory.h"
#include "world/leveled.h"
#include "world/loose.h"
#include "world/player_stats.h"
#include "data/dds.h"
#include "preview.h"
#include "world/savegame.h"

using namespace f3;

namespace {

using Clock = std::chrono::steady_clock;
double msSince(Clock::time_point a) { return std::chrono::duration<double, std::milli>(Clock::now() - a).count(); }

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// El combate, midiendo lo que tarda dentro del paso del mundo
class TimedCombat : public CombatWorld {
public:
    using CombatWorld::CombatWorld;
    double lastMs = 0;
    float toggle = 0, since = 0;  // cada cuántos segundos cambia el ajuste, en plena pelea
    void tick(float dt) override {
        const auto a = Clock::now();
        if (toggle > 0 && (since += dt) >= toggle) since = 0, preciseMoves = !preciseMoves;
        CombatWorld::tick(dt);
        lastMs = msSince(a);
    }
};

// Las celdas del exterior como las lleva ExteriorView, sin pintar
class Zone : public GameView {
public:
    std::map<std::pair<int, int>, std::unique_ptr<ExteriorCell>> cells;
    std::map<uint32_t, std::pair<ExteriorCell*, int>> where;  // referencia -> celda y colocación
    std::map<ExteriorCell*, DoorAnimator> doors;
    bool verbose = false;
    float t = 0;

    void log(const std::string& s) override {
        if (verbose) std::printf("%7.2f %s\n", t, s.c_str());
    }
    void movePlayer(uint32_t, const std::string&, const float[3], float) override {}
    void enableRef(uint32_t ref, bool on) override {
        auto i = where.find(ref);
        if (i == where.end()) return;
        showObject(i->second.first->scene, i->second.first->collision, i->second.second, on);
    }
    void setLook(uint32_t ref, int look, float since) override {
        auto i = where.find(ref);
        if (i == where.end()) return;
        const bool done = setObjectLook(i->second.first->scene, i->second.first->collision, doors[i->second.first], i->second.second, look, since);
        std::printf("%7.2f   aspecto %d%s\n", t, look, done ? "" : ": NO LO TIENE");
    }
    void moveRef(uint32_t ref, const float pos[3], const float rot[3]) override {
        auto i = where.find(ref);
        if (i == where.end()) return;
        Placement& p = i->second.first->scene.placements[size_t(i->second.second)];
        float to[3] = {pos[0], pos[1], pos[2]}, g;
        if (p.actor && ground(pos[0], pos[1], pos[2] + 60, pos[2] - 400, g)) to[2] = g;
        movePlacement(p, to, rot);
        i->second.first->collision.setActors(i->second.first->scene);
    }
    // Las puertas que abren al andar: aquí, abiertas del todo
    void setOpenState(uint32_t ref, bool open, bool) override {
        if (auto i = where.find(ref); i != where.end())
            doors[i->second.first].setOpen(i->second.first->scene, i->second.first->collision, i->second.second, open, true);
        else early[ref] = open;
    }
    std::map<uint32_t, bool> early;  // las que empiezan abiertas se dicen antes de montar aquí las celdas
    bool terrain(float x, float y, float& h) const {
        auto it = cells.find({cellCoord(x), cellCoord(y)});
        if (it == cells.end() || !it->second->hasLand) return false;
        h = it->second->terrain.heightAt(x, y);
        return true;
    }
    bool ground(float x, float y, float top, float bottom, float& z) const {
        bool any = false;
        float best = bottom, h;
        for (const auto& [k, c] : cells)
            if (c->collision.groundHeight(x, y, top, best, h) && h >= best) best = h, any = true;
        if (terrain(x, y, h) && h <= top && h >= best) best = h, any = true;
        if (any) z = best;
        return any;
    }
};

struct Track {
    std::string edid;
    int ring = 0;
    float start[3] = {0, 0, 0}, last[3] = {0, 0, 0};
    float path = 0, away = 0;
};

double percentile(std::vector<double> v, double p) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, size_t(p * double(v.size())))];
}

}  // namespace

int iaCommand(int argc, char** argv) {
    if (argc < 6) return 2;
    std::setvbuf(stdout, nullptr, _IOFBF, 1 << 16);
    const std::string dir = argv[2];
    const int cx = std::atoi(argv[4]), cy = std::atoi(argv[5]);
    float seconds = 60, hour = 10, far = 1400;
    std::string enemy, weapon;
    bool verbose = false, noTerrain = false, runAway = false, arms = false, speeds = false, hill = false, rays = false, ground = false;
    bool barrel = false, toss = false;
    int seeds = 0;
    uint32_t seed = 0;
    std::string gift;
    int battle = -1, through = 0;
    bool ring = false;
    bool precise = CombatWorld::solidByDefault, sides = false;
    double toggle = 0;
    std::vector<std::pair<std::string, int>> only, extra, mine;
    int volley = 0;
    float eyes = 112;
    std::string ally, playerGun = "Weap10mmPistol";
    std::string wreck, photo;
    float blow = 120;
    float life = 100, hideAt = -1, saveAt = -1;
    bool still = false, alone = false;
    auto pack = [](const std::string& v) {
        const size_t c = v.find(':');
        return std::pair<std::string, int>{v.substr(0, c), c == std::string::npos ? 1 : std::atoi(v.c_str() + c + 1)};
    };
    for (int i = 6; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--segundos" && i + 1 < argc) seconds = float(std::atof(argv[++i]));
        else if (a == "--hora" && i + 1 < argc) hour = float(std::atof(argv[++i]));
        else if (a == "--enemigo" && i + 1 < argc) enemy = lower(argv[++i]);
        else if (a == "--lejos" && i + 1 < argc) far = float(std::atof(argv[++i]));
        else if (a == "--arma" && i + 1 < argc) weapon = argv[++i];
        else if (a == "--detalle") verbose = true;
        else if (a == "--armas") arms = true;
        else if (a == "--velocidades") speeds = true;
        else if (a == "--da" && i + 1 < argc) gift = argv[++i];
        else if (a == "--colina") hill = true;
        else if (a == "--canon") barrel = true;
        else if (a == "--lanzar") toss = true;
        else if (a == "--semilla" && i + 1 < argc) seed = uint32_t(std::atoi(argv[++i])) * 2654435769u;
        else if (a == "--semillas" && i + 1 < argc) seeds = std::atoi(argv[++i]);
        else if (a == "--pelea" && i + 1 < argc) battle = std::atoi(argv[++i]);
        else if (a == "--sencillo") precise = false;
        else if (a == "--bandos") sides = true;
        else if (a == "--corro") ring = true;
        else if (a == "--alterna" && i + 1 < argc) toggle = std::atof(argv[++i]);
        else if (a == "--atraviesa" && i + 1 < argc) battle = 0, through = std::atoi(argv[++i]);
        else if (a == "--solo" && i + 1 < argc) only.push_back(pack(argv[++i]));
        else if (a == "--mas" && i + 1 < argc) extra.push_back(pack(argv[++i]));
        else if (a == "--disparos" && i + 1 < argc) volley = std::atoi(argv[++i]);
        else if (a == "--ojos" && i + 1 < argc) eyes = float(std::atof(argv[++i]));
        else if (a == "--suyo" && i + 1 < argc) mine.push_back(pack(argv[++i]));
        else if (a == "--aliado" && i + 1 < argc) ally = lower(argv[++i]);
        else if (a == "--vida" && i + 1 < argc) life = float(std::atof(argv[++i]));
        else if (a == "--dispara" && i + 1 < argc) playerGun = argv[++i];
        else if (a == "--quieto") still = true;
        else if (a == "--solos") alone = true;
        else if (a == "--esconde" && i + 1 < argc) hideAt = float(std::atof(argv[++i]));
        else if (a == "--guarda" && i + 1 < argc) saveAt = float(std::atof(argv[++i]));
        else if (a == "--rayos") rays = true;
        else if (a == "--rompe" && i + 1 < argc) wreck = lower(argv[++i]);
        else if (a == "--foto" && i + 1 < argc) photo = argv[++i];
        else if (a == "--golpe" && i + 1 < argc) blow = float(std::atof(argv[++i]));
        else if (a == "--tierra") ground = true;
        else if (a == "--huye") runAway = true;
        else if (a == "--sin-terreno") noTerrain = true;
        else return 2;
    }
    std::string err;
    EsmFile esm;
    if (!loadGame(esm, dir, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    GameData gd;
    for (const std::string& pl : esm.plugins())
        for (const std::string& n : pluginArchives(pl)) {
            auto a = std::make_unique<BsaArchive>();
            if (a->open(dir + "/" + n, &err)) gd.addArchive(std::move(a));
        }
    QuestDb db;
    if (!db.load(esm, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    Worldspace ws;
    const Record* room = battle >= 0 ? esm.byEditorId(argv[3]) : nullptr;
    const bool indoors = room && room->type == fourcc("CELL");
    if (!indoors && !ws.open(esm, argv[3], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    const Worldspace::CellInfo* ci = indoors ? nullptr : ws.cell(cx, cy);
    if (!indoors && (!ci || !ci->cell)) { std::fprintf(stderr, "no hay celda %d,%d\n", cx, cy); return 1; }

    Zone view;
    view.verbose = verbose;
    CharacterSystem character(esm);
    if (!character.load(&err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    TimedCombat combat(esm, gd);
    combat.bursts().wantImages = !photo.empty();
    combat.preciseMoves = precise, combat.toggle = float(toggle);
    if (seed) combat.seed(seed);
    if (verbose) combat.log = [&](const std::string& s) { view.log(s); };
    if (!noTerrain) combat.terrain = [&](float x, float y, float& z) { return view.terrain(x, y, z); };
    GameWorld world(esm, db, view);
    character.attachQuests(&db, &world.objectivesShown(), &world.objectivesDone());
    GameHooks h;
    h.actors = &character;
    h.character = &character;
    h.combat = &combat;
    world.setHooks(h);
    // Se empieza en la celda con nombre de ese mundo más cercana al punto pedido
    std::string named = indoors ? argv[3] : "";
    for (int r = 0; r < 40 && named.empty(); ++r)
        for (int dy = -r; dy <= r && named.empty(); ++dy)
            for (int dx = -r; dx <= r && named.empty(); ++dx)
                if (std::max(std::abs(dx), std::abs(dy)) == r)
                    if (const Worldspace::CellInfo* n = ws.cell(cx + dx, cy + dy); n && n->cell) named = esm.editorId(*n->cell);
    world.cellReady(true);
    if (named.empty() || !world.newGame(named, "DialogueMegaton")) { std::fprintf(stderr, "no se puede empezar en ese mundo\n"); return 1; }
    LandTextures tex(esm, gd);
    if (indoors) {
        auto c = std::make_unique<ExteriorCell>();
        if (!buildCell(esm, gd, argv[3], c->scene, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        c->collision.build(c->scene);
        placeActorsOnGround(c->scene, c->collision);
        for (size_t i = 0; i < c->scene.placements.size(); ++i)
            if (c->scene.placements[i].refId) view.where.emplace(c->scene.placements[i].refId, std::make_pair(c.get(), int(i)));
        view.cells[{0, 0}] = std::move(c);
    }
    for (int dy = -2; dy <= 2 && !indoors; ++dy)
        for (int dx = -2; dx <= 2; ++dx) {
            auto c = std::make_unique<ExteriorCell>();
            if (!buildExteriorCell(esm, gd, ws, tex, cx + dx, cy + dy, true, *c, &err)) continue;
            c->collision.build(c->scene);
            placeActorsOnGround(c->scene, c->collision);
            if (c->terrainPlacement >= 0) c->collision.setEnabled(c->terrainPlacement, false);
            for (size_t i = 0; i < c->scene.placements.size(); ++i)
                if (c->scene.placements[i].refId) view.where.emplace(c->scene.placements[i].refId, std::make_pair(c.get(), int(i)));
            view.cells[{cx + dx, cy + dy}] = std::move(c);
        }
    for (const auto& [id, open] : std::map<uint32_t, bool>(view.early)) view.setOpenState(id, open, true);
    float feet[3] = {(cx + 0.5f) * 4096, (cy + 0.5f) * 4096, 0};
    if (indoors) {
        for (const Placement& p : view.cells.begin()->second->scene.placements)
            if (p.actor) { feet[0] = p.m[12], feet[1] = p.m[13], feet[2] = p.m[14]; break; }
    } else if (!view.ground(feet[0], feet[1], 1e6f, -1e6f, feet[2])) return 1;
    world.setPlayerPos(feet, 0);
    world.tick(0.1f);
    for (auto& [k, c] : view.cells) {
        if (indoors) { combat.setScene(&c->scene, &c->collision); continue; }
        combat.addArea(&c->scene, &c->collision);
        world.exteriorCellShown(k.first, k.second);
    }
    world.passTime(std::fmod(hour - world.hour() + 48, 24), false);

    if (verbose)
        for (const auto& [k, c] : view.cells) {
            int n = 0;
            for (const Placement& p : c->scene.placements) n += p.actor;
            std::printf("celda %d,%d: %zu colocaciones, %d personajes\n", k.first, k.second, c->scene.placements.size(), n);
        }
    if (speeds) {
        for (const Combatant& c : combat.combatants()) {
            if (!c.creature) {
                Combatant drawn = c;  // con el arma sacada, como va peleando
                drawn.weaponOut = c.hasWeapon;
                const float v = combat.runSpeed(c), d = combat.runSpeed(drawn);
                std::printf("  %-30s ropa %5.1f lb, arma %4.1f lb, escala %.2f, SpeedMult %3.0f -> %4.0f u/s = %.2f m/s; con el arma %4.0f = %.2f\n",
                            c.edid.c_str(), c.armorWeight, c.hasWeapon ? c.weapon.weight : 0.0f, c.scale, c.speedMult * 100, v, v / 70, d, d / 70);
                continue;
            }
            if (!c.anims) continue;
            const Placement& p = c.scene->placements[size_t(c.placement)];
            const int ri = c.scene->modelRig[size_t(p.model)];
            float bone = 1;  // escala de los nodos por encima de Bip01, que también estiraría el avance
            if (ri >= 0) {
                const NifModel& sk = *c.scene->rigs[size_t(ri)].skeleton;
                for (int n = sk.findNode("Bip01"); n >= 0; n = sk.nodes[size_t(n)].parent) bone *= sk.nodes[size_t(n)].local.s;
            }
            const float v = combat.runSpeed(c);
            std::printf("  %-30s animación %5.0f u/s, escala %.2f, esqueleto %.2f, SpeedMult %3.0f -> %4.0f u/s = %.1f m/s; alto %.1f m\n",
                        c.edid.c_str(), c.anims->runSpeed, c.scale, bone, c.speedMult * 100, v, v / 70, c.height / 70);
        }
        return 0;
    }
    if (!wreck.empty()) {  // rompe el objeto de esa base más cercano y mira qué pasa alrededor
        uint32_t target = 0, base = 0;
        float best = 1e30f, at[3] = {0, 0, 0};
        size_t breakable = 0, spots = 0, pieces = 0;
        for (const auto& [k, c] : view.cells)
            for (const Placement& p : c->scene.placements) {
                if (!p.looks) continue;
                ++breakable;
                const Record* r = esm.byFormId(p.baseId);
                if (!r || lower(esm.editorId(*r)).rfind(wreck, 0) != 0) continue;
                const float d = std::hypot(p.center[0] - feet[0], p.center[1] - feet[1]);
                if (d >= best) continue;
                best = d, target = p.refId, base = p.baseId;
                std::memcpy(at, p.center, sizeof(at));
                spots = c->scene.models[size_t(p.model)].stages.size();
                const size_t w = size_t((&p)[1].model);
                pieces = 0;
                if (w < c->scene.modelAnims.size() && c->scene.modelAnims[w])
                    if (const NifSequence* q = c->scene.modelAnims[w]->find(kThrowSequence)) pieces = q->anim.tracks.size();
            }
        std::printf("%zu objetos con modelo roto; el elegido %08X a %.0f, con %zu puntos de fuego o explosión y %zu piezas que saltan\n",
                    breakable, target, best, spots, pieces);
        if (!target) return 1;
        combat.log = [&](const std::string& s) { if (s.find("explosión") != std::string::npos) view.log(s), std::printf("%7.2f %s\n", view.t, s.c_str()); };
        PlayerCombatInput in;
        in.feet[0] = in.eye[0] = at[0] + 600, in.feet[1] = in.eye[1] = at[1], in.feet[2] = at[2], in.eye[2] = at[2] + 100;
        world.setPlayerPos(in.feet, 0);
        double most = 0;
        int burning = 0, stage = -1;
        for (int i = 0; i < int(seconds * 72); ++i) {
            view.t = float(i) / 72;
            if (i == 72) combat.events->objectBlast(target, base, kHookPlayerRef, blow);
            combat.playerInput(in);
            const auto t0 = std::chrono::steady_clock::now();
            world.tick(1 / 72.0f);
            for (auto& [c, d] : view.doors) d.update(c->scene, 1 / 72.0f, &c->collision);
            most = std::max(most, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            burning = std::max(burning, combat.bursts().active());
            // Fotos: antes, ardiendo, al estallar y al final (el humo y las llamas necesitan el reloj de cada fotograma)
            if (!photo.empty()) {
                static FxFrame frame;
                static double lookAt = -1;
                if (world.objectLook(target) && lookAt < 0) lookAt = view.t;
                PreviewCamera cam{};
                const float back = 520;
                cam.pos[0] = at[0] + back, cam.pos[1] = at[1] + back * 0.5f, cam.pos[2] = at[2] + 190;
                cam.heading = std::atan2(at[0] - cam.pos[0], at[1] - cam.pos[1]), cam.pitch = -0.2f, cam.fovDeg = 80;
                FxView v;
                std::memcpy(v.eye, cam.pos, sizeof(v.eye));
                const float ch = std::cos(cam.heading), sh = std::sin(cam.heading), cp = std::cos(cam.pitch), sp = std::sin(cam.pitch);
                v.fwd[0] = sh * cp, v.fwd[1] = ch * cp, v.fwd[2] = sp;
                v.time = view.t;
                v.dt = 1 / 72.0f;
                const int snap = i == 70 ? 0 : i == 72 * 3 ? 1 : lookAt >= 0 && std::fabs(view.t - lookAt - 0.55) < 0.007 ? 2 : i == int(seconds * 72) - 1 ? 3 : -1;
                CellScene all;
                std::vector<Image> im;
                if (snap >= 0) {
                    exteriorDaylight(all);
                    ExteriorCell* c = view.where[target].first;
                    const CellScene& s = c->scene;
                    all.textures = s.textures;
                    for (size_t n = 0; n < s.placements.size(); ++n) {
                        Placement p = s.placements[n];
                        if (p.hidden || p.actor) continue;
                        NifModel m = s.models[size_t(p.model)];
                        if (const auto* d = view.doors[c].shapeDeltas(int(n)))
                            for (size_t k2 = 0; k2 < m.shapes.size() && k2 < d->size(); ++k2)
                                for (size_t j = 0; j + 2 < m.shapes[k2].positions.size(); j += 3) {
                                    float q[3], *w = &m.shapes[k2].positions[j];
                                    (*d)[k2].apply(w, q), std::memcpy(w, q, 12);
                                }
                        all.shapeTexture.push_back(s.shapeTexture[size_t(p.model)]);
                        all.modelKeys.push_back(s.modelKeys[size_t(p.model)]);
                        all.modelRig.push_back(-1);
                        all.models.push_back(std::move(m));
                        p.model = int(all.models.size()) - 1, p.lightCount = 0;
                        all.placements.push_back(p);
                    }
                    im.resize(all.textures.size());
                    std::vector<uint8_t> buf;
                    for (size_t n = 0; n < im.size(); ++n) if (gd.read(all.textures[n], buf)) decodeDds(buf.data(), buf.size(), im[n], 512);
                }
                const size_t own = im.size();
                frame.begin(v);
                combat.bursts().update(v, frame, [&](int n) { return uint32_t(own + size_t(n) + 1); });
                frame.finish();
                if (snap >= 0) {
                    PreviewFx pfx;
                    pfx.frame = &frame, pfx.burst = &combat.bursts().scene, pfx.burstFx = &combat.bursts().fx(), pfx.burstImages = &combat.bursts().images;
                    setPreviewFx(&pfx);
                    renderPreview(all, im, cam, 800, 560, photo + "_" + std::to_string(snap) + ".png");
                    setPreviewFx(nullptr);
                    std::printf("%7.2f   foto %d: %d efectos, %d partículas\n", view.t, snap, combat.bursts().active(), frame.particles);
                }
            }
            if (const int s = world.destructionStage(target); s != stage) stage = s, std::printf("%7.2f   etapa %d\n", view.t, s);
        }
        size_t gone = 0;
        for (const auto& [k, c] : view.cells) for (const Placement& p : c->scene.placements) gone += p.look > 0;
        std::printf("rotos al final %zu; efectos a la vez %d; peor fotograma %.2f ms\n", gone, burning, most);
        // Guardar, montar las celdas como dice el ESM y cargar: lo roto tiene que seguir roto
        const std::vector<uint8_t> saved = world.saveGame();
        for (auto& [k, c] : view.cells)
            for (size_t i = 0; i < c->scene.placements.size(); ++i)
                if (c->scene.placements[i].look) setObjectLook(c->scene, c->collision, view.doors[c.get()], int(i), 0, 0);
        if (!world.loadGame(saved, &err)) { std::printf("MAL: no se carga (%s)\n", err.c_str()); return 1; }
        for (const auto& [k, c] : view.cells) world.exteriorCellShown(k.first, k.second);
        world.tick(1 / 72.0f);
        size_t again = 0;
        for (const auto& [k, c] : view.cells) for (const Placement& p : c->scene.placements) again += p.look > 0;
        std::printf("%s: %zu rotos tras guardar y cargar\n", again == gone ? "bien" : "MAL", again);
        return 0;
    }
    if (arms) {
        int people = 0, differ = 0, bare = 0;
        ItemDb items(esm);
        for (const Combatant& c : combat.combatants()) {
            if (c.creature) continue;
            LeveledScope scope(c.ref);
            std::string first = "(puños)";
            for (const auto& [form, n] : items.contents(c.base, currentSpawn().level))
                if (const Record* r = esm.byFormId(form); r && r->type == fourcc("WEAP")) { first = esm.editorId(*r); break; }
            const std::string now = c.hasWeapon ? c.weapon.edid : "(puños)";
            ++people;
            differ += first != now;
            bare += !c.hasWeapon && first != "(puños)";
            std::printf("  %-32s primera %-26s elige %-26s estilo %d, lleva:", c.edid.c_str(), first.c_str(), now.c_str(), c.weaponRule);
            for (const Combatant::Arm& m : c.arms) std::printf(" %s (%.1f%s)", m.w.edid.c_str(), combat.armScore(c, m), m.hasAmmo ? "" : ", sin balas");
            std::printf("\n");
        }
        std::printf("%d personas, %d con otra arma que la primera, %d a puñetazos teniendo alguna\n", people, differ, bare);
        return 0;
    }
    std::map<uint32_t, Track> tracks;
    // Los que lleva el mundo en la zona (también los que han salido de un interior y no están en las celdas montadas)
    auto sample = [&](bool first) {
        for (uint32_t id : world.actorsInPlayerCell()) {
            float p[3];
            if (!world.refEnabled(id) || !world.refPos(id, p) || combat.isDead(id)) continue;
            auto it = tracks.find(id);
            if (it == tracks.end()) {
                if (!first) continue;
                Track k;
                const Record* b = esm.byFormId(world.refBase(id));
                k.edid = b ? esm.editorId(*b) : "?";
                k.ring = std::max(std::abs(cellCoord(p[0]) - cx), std::abs(cellCoord(p[1]) - cy));
                std::memcpy(k.start, p, sizeof p);
                std::memcpy(k.last, p, sizeof p);
                tracks[id] = k;
                continue;
            }
            Track& k = it->second;
            const float d = std::hypot(p[0] - k.last[0], p[1] - k.last[1]);
            if (d < 200) k.path += d;
            std::memcpy(k.last, p, sizeof p);
            k.away = std::max(k.away, std::hypot(p[0] - k.start[0], p[1] - k.start[1]));
        }
    };
    const float dt = 1.0f / 72;
    int shakes = 0;  // veces que un golpe hace vibrar los mandos
    combat.onShake = [&](float, float) { ++shakes; };
    std::vector<double> total, fight, effects;
    std::map<const CellScene*, SceneFx> fx;
    FxFrame fxFrame;
    int mostParticles = 0;
    // Como ExteriorView::updateFx: la celda más cercana primero. La vista da una vuelta cada 20 s
    auto stepFx = [&] {
        FxView v;
        std::memcpy(v.eye, feet, sizeof feet);
        v.eye[2] += 112;
        v.fwd[0] = std::sin(view.t * 0.314f), v.fwd[1] = std::cos(view.t * 0.314f), v.fwd[2] = 0;
        v.dt = dt, v.time = view.t;
        std::vector<std::pair<int, const CellScene*>> order;
        for (const auto& [k, c] : view.cells) order.push_back({std::abs(k.first - cx) + std::abs(k.second - cy), &c->scene});
        std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        const auto a = Clock::now();
        fxFrame.begin(v);
        for (const auto& [d, s] : order)
            fx[s].update(*s, v, fxFrame, [](int t) { return uint32_t(t + 1); }, [](uint32_t, float out[3]) { out[0] = out[1] = out[2] = 1; });
        fxFrame.finish();
        effects.push_back(msSince(a));
        mostParticles = std::max(mostParticles, fxFrame.particles);
    };
    float aim[3] = {0, 1, 0};
    bool pressVats = false, armed = false;
    float trigger = 0;
    // Las gafas dicen cada fotograma cómo está cada esqueleto: de ahí sale dónde lleva el arma
    auto notePoses = [&] {
        for (const Combatant& c : combat.combatants()) {
            if (c.off || c.placement < 0) continue;
            const Placement& p = c.scene->placements[size_t(c.placement)];
            const int ri = p.model >= 0 ? c.scene->modelRig[size_t(p.model)] : -1;
            if (p.hidden || ri < 0) continue;
            std::vector<NifXform> pose;
            if (!combat.actorPose(c.scene, c.placement, pose)) rigWorld(c.scene->rigs[size_t(ri)], view.t, pose);
            combat.notePose(c.scene, c.placement, pose);
        }
    };
    auto step = [&]() {
        PlayerCombatInput in;
        std::memcpy(in.feet, feet, sizeof feet);
        std::memcpy(in.eye, feet, sizeof feet);
        in.eye[2] += eyes;
        in.vats = pressVats;
        in.weaponPose = armed;
        std::memcpy(in.grip, feet, sizeof feet);
        in.grip[2] += 100;
        std::memcpy(in.muzzle, in.grip, sizeof in.grip);
        in.trigger = trigger;
        std::memcpy(in.aim, aim, sizeof aim);
        combat.playerInput(in);
        combat.setAnimTime(view.t);
        world.setPlayerPos(feet, 0);
        const auto a = Clock::now();
        world.tick(dt);
        character.tick(dt);
        total.push_back(msSince(a));
        fight.push_back(combat.lastMs);
        if (world.menuOpen()) world.pressButton(0);
        character.closeMenu();
        view.t += dt;
        notePoses();
    };

    if (ground) {
        for (const Combatant& c : combat.combatants()) c.scene->placements[size_t(c.placement)].hidden = true;
        bool boom = false;
        float at[3] = {0, 0, 0};
        combat.log = [&](const std::string& s) {
            const size_t k = s.find(") en (");
            if (s.find("explosi") == std::string::npos || k == std::string::npos || boom) return;
            boom = std::sscanf(s.c_str() + k + 6, "%f, %f, %f", &at[0], &at[1], &at[2]) == 3;
        };
        for (const char* name : {"WeapGrenadeFrag", "WeapMissileLauncher"}) {
            const Record* gun = esm.byEditorId(name);
            WeaponStats w;
            if (!gun || !readWeapon(esm, gun->formId, w)) { std::printf("no hay %s\n", name); continue; }
            const bool thrown = std::string(name) == "WeapGrenadeFrag";
            combat.equipPlayerWeapon(gun->formId);
            armed = true;
            int n = 0, burst = 0, under = 0, soil = 0, object = 0, spent = 0, loose = 0;
            float soonest = 1e9f, latest = 0, nearest = 1e9f, deepest = 1e9f;
            for (int k = 0; k < 40; ++k) {
                feet[0] = (float(cx) + 0.1f + 0.2f * float(k % 5)) * 4096, feet[1] = (float(cy) + 0.1f + 0.25f * float(k / 5 % 4)) * 4096;
                if (!view.ground(feet[0], feet[1], 1e6f, -1e6f, feet[2])) continue;
                float land;
                if (!view.terrain(feet[0], feet[1], land) || land != feet[2]) continue;  // de pie en la tierra
                const float yaw = float(k) * 2.4f, pitch = k < 20 ? -0.35f : -0.1f;
                aim[0] = std::sin(yaw) * std::cos(pitch), aim[1] = std::cos(yaw) * std::cos(pitch), aim[2] = std::sin(pitch);
                trigger = 0;
                for (int i = 0; i < 60; ++i) step();  // que se le pase la pausa entre lanzamientos
                character.restoreAV(kHookPlayerRef, av::Health, 1e9);
                boom = false;
                const float from[3] = {feet[0], feet[1], feet[2] + 100};
                if (thrown) {
                    character.addItem(kHookPlayerRef, gun->formId, 1, true);
                    trigger = 1, step(), step(), trigger = 0;
                } else {
                    combat.playerFired(gun->formId, from, aim);
                }
                const float t0 = view.t;
                ++n;
                while (!boom && view.t < t0 + 12) step();
                if (!boom) continue;
                ++burst;
                float g = 0;
                view.terrain(at[0], at[1], g);
                const float t = view.t - t0, up = at[2] - g;
                soonest = std::min(soonest, t), latest = std::max(latest, t);
                nearest = std::min(nearest, std::hypot(at[0] - from[0], at[1] - from[1]));
                deepest = std::min(deepest, up);
                // En qué ha dado: la tierra, un objeto (alguna cara a menos de 20 unidades), nada porque se le acabó el alcance
                // (los misiles, en el borde de lo cargado), o nada sin motivo
                bool touches = false;
                for (int q = 0; q < 26 && !touches; ++q) {
                    const int i = q < 13 ? q : q + 1;
                    float d[3] = {float(i % 3 - 1), float(i / 3 % 3 - 1), float(i / 9 - 1)}, o[3];
                    const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    for (int m = 0; m < 3; ++m) d[m] /= l, o[m] = at[m] - d[m] * 10;
                    CollisionWorld::RayHit hit;
                    for (const auto& [key, c] : view.cells) touches = touches || c->collision.raycast(o, d, 30, hit);
                }
                const bool out = !thrown && t > w.projectile.range / w.projectile.speed - 0.05f;
                if (up < -5) ++under;
                else if (up < 12) ++soil;
                else if (touches) ++object;
                else if (out) ++spent;
                else ++loose;
                if (verbose) std::printf("    %2d: a los %.2f s, a %.0f, %.0f sobre la tierra\n", k, t, std::hypot(at[0] - from[0], at[1] - from[1]), up);
            }
            std::printf("  %-20s %d lanzados, %d explotan entre %.2f y %.2f s, el más cercano a %.0f: en la tierra %d, en un objeto %d, "
                        "al acabarse el alcance %d, en el aire sin motivo %d, bajo tierra %d (el más hondo %.0f)\n",
                        name, n, burst, soonest, latest, nearest, soil, object, spent, loose, under, deepest);
        }
        return 0;
    }
    if (rays) {
        unsigned seed = 1;
        auto rnd = [&] { seed = seed * 1664525u + 1013904223u; return float(seed >> 8) / 16777216.0f; };
        static const char* kinds[] = {"de pie", "agachado", "pies hundidos 15", "a ras de suelo"};
        const float ups[] = {112, 60, -15, 1};
        for (int k = 0; k < 4; ++k) {
            int n = 0, blocked = 0, falseCut = 0, missed = 0, uneven = 0, border = 0;
            double ms = 0;
            while (n < 5000) {
                float p[3] = {(float(cx) - 1 + rnd() * 3) * 4096, (float(cy) - 1 + rnd() * 3) * 4096, 0};
                const float ang = rnd() * 6.2831853f, l = 100 + rnd() * 3000;
                float q[3] = {p[0] + std::sin(ang) * l, p[1] + std::cos(ang) * l, 0}, h;
                if (!view.terrain(p[0], p[1], p[2]) || !view.terrain(q[0], q[1], q[2])) continue;
                p[2] += 95;  // los ojos de quien mira
                q[2] += ups[k];
                ++n;
                border += cellCoord(p[0]) != cellCoord(q[0]) || cellCoord(p[1]) != cellCoord(q[1]);
                const auto a = Clock::now();
                const bool cut = combat.terrainBetween(p, q);
                ms += msSince(a);
                uneven += cut != combat.terrainBetween(q, p);
                // El tanteo: al que está hundido se le mira a ras de tierra, como se le ve
                float end = std::max(q[2], q[2] - ups[k] + 4), over = -1e9f;
                for (float s = 0; s < l; s += 2)
                    if (view.terrain(p[0] + (q[0] - p[0]) * s / l, p[1] + (q[1] - p[1]) * s / l, h)) over = std::max(over, h - (p[2] + (end - p[2]) * s / l));
                blocked += cut;
                falseCut += cut && over < -0.5f;
                missed += !cut && over > 0.5f;
            }
            std::printf("  %-17s %d rectas (%d cruzan de celda), %d tapadas; cortes falsos %d, sin ver %d, distintas al revés %d; %.2f us cada una\n",
                        kinds[k], n, border, blocked, falseCut, missed, uneven, ms * 1000 / n);
        }
        return 0;
    }
    if (toss) {
        NifModel box;  // una caja de 12 x 8 x 4
        box.shapes.emplace_back();
        for (int i = 0; i < 8; ++i) for (float v : {i & 1 ? 6.0f : -6.0f, i & 2 ? 4.0f : -4.0f, i & 4 ? 2.0f : -2.0f}) box.shapes[0].positions.push_back(v);
        auto gather = [&](const float lo[3], const float hi[3], std::vector<CollisionTri>& out) {  // como ExteriorView::trianglesIn
            const float g = kLandSpacing;
            for (const auto& [key, c] : view.cells) c->collision.trianglesIn(lo, hi, out);
            for (float y = std::floor(lo[1] / g) * g; y <= hi[1]; y += g)
                for (float x = std::floor(lo[0] / g) * g; x <= hi[0]; x += g) {
                    CollisionTri a{}, b{};
                    float z[4];
                    if (!view.terrain(x + 0.01f, y + 0.01f, z[0]) || !view.terrain(x + g - 0.01f, y + 0.01f, z[1]) ||
                        !view.terrain(x + g - 0.01f, y + g - 0.01f, z[2]) || !view.terrain(x + 0.01f, y + g - 0.01f, z[3])) continue;
                    const float p[4][3] = {{x, y, z[0]}, {x + g, y, z[1]}, {x + g, y + g, z[2]}, {x, y + g, z[3]}};
                    const int k = landSplitsOther(int(std::lround(y / g)), int(std::lround(x / g))) ? 1 : 0;
                    std::memcpy(a.a, p[k], 12), std::memcpy(a.b, p[k + 1], 12), std::memcpy(a.c, p[k + 2], 12);
                    std::memcpy(b.a, p[k], 12), std::memcpy(b.b, p[k + 2], 12), std::memcpy(b.c, p[(k + 3) % 4], 12);
                    out.push_back(a), out.push_back(b);
                }
        };
        unsigned dice = 5;
        auto rnd = [&] { dice = dice * 1664525u + 1013904223u; return float(dice >> 8) / 16777216.0f; };
        int n = 0, under = 0, awake = 0;
        float deepest = 1e9f;
        while (n < 300) {
            const float x = (float(cx) - 0.9f + 2.8f * rnd()) * 4096, y = (float(cy) - 0.9f + 2.8f * rnd()) * 4096;
            float g;
            if (!view.ground(x, y, 1e6f, -1e6f, g)) continue;
            const float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, g + 100, 1}, turn = rnd() * 6.2832f, down = rnd();
            LooseBody b;
            if (!b.create(box, m)) return 1;
            LooseBody::Target t{};
            t.rot[0] = t.rot[4] = t.rot[8] = 1;
            for (int i = 0; i < 6; ++i) {  // la mano lo lleva muy deprisa y lo suelta
                const float d = float(i + 1) * 12;
                t.pos[0] = x + std::sin(turn) * d * (1 - down), t.pos[1] = y + std::cos(turn) * d * (1 - down), t.pos[2] = g + 100 - d * down;
                b.step(dt, gather, &t);
            }
            for (float s = 0; s < 16 && !b.asleep(); s += dt) b.step(dt, gather);
            ++n, awake += !b.asleep();
            float land;
            if (!view.terrain(b.center()[0], b.center()[1], land)) continue;
            deepest = std::min(deepest, b.center()[2] - land);
            under += b.center()[2] < land - 1;
        }
        std::printf("%d lanzados: %d bajo la tierra, %d sin pararse; el centro más bajo queda a %.1f de la tierra\n", n, under, awake, deepest);
        return 0;
    }
    if (barrel) {
        uint32_t who = 0;
        for (const Combatant& c : combat.combatants())
            if (!c.off && !who && !c.creature && lower(c.edid).find(enemy) != std::string::npos) who = c.ref;
        const Record* gun = esm.byEditorId(weapon.empty() ? "WeapHuntingRifle" : weapon);
        if (!who || !gun) { std::printf("no hay enemigo o arma\n"); return 1; }
        for (const Combatant& c : combat.combatants())
            if (c.ref != who) c.scene->placements[size_t(c.placement)].hidden = true;
        const float tall = combat.combatant(who)->height;
        // Por dónde pasa una recta, tanteada aparte del cálculo del combate: distancia hasta lo primero que la corta
        bool soil = false;
        auto blocked = [&](const float a[3], const float b[3]) {
            float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, h;
            const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            for (float& v : d) v /= l;
            float first = 1e9f;
            CollisionWorld::RayHit hit;
            for (const auto& [key, c] : view.cells) if (c->collision.raycast(a, d, l, hit)) first = std::min(first, hit.t);
            soil = false;
            for (float s = 0; s < std::min(l, first); s += 2)
                if (view.terrain(a[0] + d[0] * s, a[1] + d[1] * s, h) && h > a[2] + d[2] * s + 1) { first = s, soil = true; break; }
            return first;
        };
        unsigned dice = 7;
        auto rnd = [&] { dice = dice * 1664525u + 1013904223u; return float(dice >> 8) / 16777216.0f; };
        struct Kind { int places = 0, shots = 0, through = 0, around = 0; } kinds[2];
        for (int tries = 0; tries < 400000 && (kinds[0].places < 60 || kinds[1].places < 60); ++tries) {
            float e[3] = {(float(cx) - 1 + 3 * rnd()) * 4096, (float(cy) - 1 + 3 * rnd()) * 4096, 0}, p[3];
            const float turn = rnd() * 6.2832f, gap = 250 + 500 * rnd();
            p[0] = e[0] + std::sin(turn) * gap, p[1] = e[1] + std::cos(turn) * gap;
            if (!view.ground(e[0], e[1], 1e6f, -1e6f, e[2]) || !view.ground(p[0], p[1], 1e6f, -1e6f, p[2])) continue;
            const float chest[3] = {e[0], e[1], e[2] + tall * 0.72f};
            float nearest = 1e9f;
            bool all = true, land = false;
            for (float up : {8.0f, 60.0f, 124.0f}) {  // ni los pies ni la cabeza se ven
                for (float side : {-20.0f, 20.0f}) {
                    const float at[3] = {p[0] + std::cos(turn) * side, p[1] - std::sin(turn) * side, p[2] + up};
                    const float t = blocked(chest, at);
                    all = all && t < gap;
                    if (t < nearest) nearest = t, land = soil;
                }
                if (!all) break;
            }
            Kind& k = kinds[land];
            if (!all || nearest < 12 || nearest > 75 || k.places >= 60) continue;
            ++k.places;
            std::memcpy(feet, p, sizeof feet);
            const float yaw = std::atan2(p[0] - e[0], p[1] - e[1]);
            combat.setActorWeapon(who, gun->formId);
            combat.startCombat(who, kHookPlayerRef);
            for (int i = 0; i < 90; ++i) {
                combat.placeActor(who, e, yaw);
                Combatant& c = *combat.combatant(who);
                c.health = c.maxHealth = 1e6f;
                character.forceAV(who, av::Health, 1e6);
                step();
                if (i < 50 || i % 4) continue;
                character.restoreAV(kHookPlayerRef, av::Health, 1e9);
                const double hp = character.getAV(kHookPlayerRef, av::Health);
                combat.fireWeapon(who, 0, kHookPlayerRef);
                ++k.shots;
                if (character.getAV(kHookPlayerRef, av::Health) >= hp - 1e-3) continue;
                // ¿Llega el arma por un lado o por encima? Del pecho a la mano, de la mano a algún punto del cañón y de
                // ahí a algún punto del jugador, todo despejado
                const Combatant& foe = *combat.combatant(who);
                auto open = [&](const float a[3], const float b[3]) {
                    return blocked(a, b) >= std::sqrt((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]) + (b[2] - a[2]) * (b[2] - a[2]));
                };
                const float* hand = &foe.weaponM[12];
                float dir[3] = {feet[0] - hand[0], feet[1] - hand[1], feet[2] + 80 - hand[2]};
                const float dl = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
                bool clear = false;
                if (!foe.weaponShown || open(chest, hand))
                    for (float out = 0; out <= 75 && !clear; out += 15) {
                        // El cañón se mueve algo con la animación: también un poco a los lados y arriba o abajo
                        for (int q = 0; q < 81 && !clear; ++q) {
                            const float side = float(q % 9 - 4) * 0.5f * out * 0.35f, up = float(q / 9 - 4) * 0.5f * out * 0.35f;
                            const float tip[3] = {hand[0] + dir[0] / dl * out + std::cos(yaw) * side, hand[1] + dir[1] / dl * out - std::sin(yaw) * side,
                                                  hand[2] + dir[2] / dl * out + up};
                            if (out > 0 && !open(hand, tip)) continue;
                            for (int z = 0; z < 15 && !clear; ++z)
                                for (int w = -3; w <= 3 && !clear; ++w) {
                                    const float at[3] = {feet[0] + std::cos(yaw) * float(w) * 7, feet[1] - std::sin(yaw) * float(w) * 7, feet[2] + 4 + float(z) * 8.4f};
                                    clear = open(tip, at);
                                }
                        }
                    }
                ++(clear ? k.around : k.through);
            }
        }
        for (int m = 0; m < 2; ++m)
            std::printf("pegado a %-22s %d sitios, %d disparos, %d dan al jugador por un lado o por encima, %d ATRAVESANDO\n", m ? "la tierra:" : "una pared u objeto:", kinds[m].places,
                        kinds[m].shots, kinds[m].around, kinds[m].through);
        return 0;
    }
    if (hill) {
        // Cuánto sobresale (o le falta) al terreno respecto a la recta entre dos puntos, tanteado cada 16 unidades: aparte
        // del cálculo del combate, para que la prueba no se dé la razón a sí misma
        auto bulge = [&](const float a[3], const float b[3]) {
            const float l = std::hypot(b[0] - a[0], b[1] - a[1]);
            float worst = -1e9f, h;
            for (float s = 40; s < l - 40; s += 16) {
                const float k = s / l;
                if (view.terrain(a[0] + (b[0] - a[0]) * k, a[1] + (b[1] - a[1]) * k, h)) worst = std::max(worst, h - (a[2] + (b[2] - a[2]) * k));
            }
            return worst;
        };
        uint32_t who = 0;
        for (const Combatant& c : combat.combatants())
            if (!c.off && !who && !c.creature && lower(c.edid).find(enemy) != std::string::npos) who = c.ref;
        const Record* gun = esm.byEditorId(weapon.empty() ? "Weap10mmPistol" : weapon);
        if (!who || !gun) { std::printf("no hay enemigo o arma\n"); return 1; }
        combat.setActorWeapon(who, gun->formId);
        const float tall = combat.combatant(who)->height;
        // Dónde ponerlos: una rejilla sobre las 3x3 celdas centrales para el jugador y 32 direcciones para el enemigo
        float spot[2][2][3];  // [tapado o a la vista][jugador, enemigo]
        float best[2] = {40, 40}, highest = -1e9f;
        for (int gy = -16; gy < 32; ++gy)
            for (int gx = -16; gx < 32; ++gx)
                for (int k = 0; k < 32; ++k) {
                    float p[3] = {(float(cx) + float(gx) / 16) * 4096, (float(cy) + float(gy) / 16) * 4096, 0};
                    float e[3] = {p[0] + std::sin(float(k) * 0.19635f) * far, p[1] + std::cos(float(k) * 0.19635f) * far, 0};
                    float hp, he;
                    if (!view.terrain(p[0], p[1], hp) || !view.terrain(e[0], e[1], he)) continue;
                    if (!view.ground(p[0], p[1], 1e6f, -1e6f, p[2]) || !view.ground(e[0], e[1], 1e6f, -1e6f, e[2])) continue;
                    if (p[2] != hp || e[2] != he) continue;  // en tierra, no encima de algo
                    const float a[3] = {p[0], p[1], p[2] + 112}, b[3] = {e[0], e[1], e[2] + tall};
                    const float a1[3] = {p[0], p[1], p[2] + 10}, b1[3] = {e[0], e[1], e[2] + 10};
                    // Tapado: ni la cabeza asoma. A la vista: del ojo del jugador se ven hasta los pies
                    const float score[2] = {bulge(a, b), std::min(200.0f, -bulge(a, b1) * 8)};
                    highest = std::max(highest, score[0]);
                    if (score[0] <= best[0] && score[1] <= best[1]) continue;
                    bool objects = false;
                    for (const auto& [key, c] : view.cells)
                        if (!c->collision.lineOfSight(a, b) || !c->collision.lineOfSight(a1, b) || !c->collision.lineOfSight(a, b1)) objects = true;
                    if (objects) continue;
                    for (int m = 0; m < 2; ++m)
                        if (score[m] > best[m]) best[m] = score[m], std::memcpy(spot[m][0], p, sizeof p), std::memcpy(spot[m][1], e, sizeof e);
                }
        for (const Combatant& c : combat.combatants())
            if (c.ref != who) c.scene->placements[size_t(c.placement)].hidden = true;

        if (seeds > 0 && best[1] > 40) {
            std::vector<double> all[3];
            std::memcpy(feet, spot[1][0], sizeof feet);
            step();
            for (int n = 0; n < seeds; ++n) {
                combat.seed(uint32_t(n + 1) * 2654435769u);
                combat.startCombat(who, kHookPlayerRef);
                double hurt = 0;
                int hits = 0, shots = 0;
                for (float until = view.t + seconds; view.t < until;) {
                    combat.placeActor(who, spot[1][1], std::atan2(feet[0] - spot[1][1][0], feet[1] - spot[1][1][1]));
                    character.forceAV(who, av::Health, 1e6);
                    Combatant& e = *combat.combatant(who);
                    e.health = e.maxHealth = 1e6f;
                    character.restoreAV(kHookPlayerRef, av::Health, 1e9);
                    const double hp = character.getAV(kHookPlayerRef, av::Health);
                    const int rounds = e.rounds;
                    step();
                    if (const int now = combat.combatant(who)->rounds; now < rounds) shots += rounds - now;
                    if (const double now = character.getAV(kHookPlayerRef, av::Health); now < hp - 1e-3) hurt += hp - now, ++hits;
                }
                std::printf("  semilla %2d: %3d tiros, %3d aciertos, %4.0f de daño\n", n + 1, shots, hits, hurt);
                all[0].push_back(shots), all[1].push_back(hits), all[2].push_back(hurt);
                combat.stopCombat(who);
                for (int k = 0; k < 30; ++k) step();
            }
            static const char* what[] = {"tiros", "aciertos", "daño"};
            for (int k = 0; k < 3; ++k) {
                double mean = 0, var = 0;
                for (double x : all[k]) mean += x / seeds;
                for (double x : all[k]) var += (x - mean) * (x - mean) / std::max(1, seeds - 1);
                std::printf("%s a %.0f, %d semillas de %.0f s: %-8s media %.2f, desviación %.2f, error de la media %.2f\n", gun ? esm.editorId(*gun).c_str() : "", far,
                            seeds, seconds, what[k], mean, std::sqrt(var), std::sqrt(var / seeds));
            }
            return 0;
        }
        for (int m = 0; m < 2; ++m) {
            if (best[m] <= 40) { std::printf("%s: no hay sitio así (lo que más sobresale: %.0f)\n", m ? "a la vista" : "tras la colina", highest); continue; }
            std::memcpy(feet, spot[m][0], sizeof feet);
            step();
            combat.startCombat(who, kHookPlayerRef);
            double seen = 0, frames = 0, hurt = 0, dealt = 0, wasHp = character.getAV(kHookPlayerRef, av::Health);
            int hits = 0, shots = 0, fired = 0, landed = 0, tinted = 0;
            shakes = 0;
            float cool = 0;
            for (float until = view.t + seconds; view.t < until;) {
                Combatant& e = *combat.combatant(who);
                combat.placeActor(who, spot[m][1], std::atan2(feet[0] - spot[m][1][0], feet[1] - spot[m][1][1]));
                character.forceAV(who, av::Health, 1e6);  // que no se muera a media prueba
                e.health = e.maxHealth = 1e6f;
                const int rounds = e.rounds;
                step();
                const Combatant& n = *combat.combatant(who);
                if (n.rounds < rounds) shots += rounds - n.rounds;
                const double hp = character.getAV(kHookPlayerRef, av::Health);
                if (hp < wasHp - 1e-3) hurt += wasHp - hp, ++hits, tinted += combat.damageFlash() > 0.9f;
                character.restoreAV(kHookPlayerRef, av::Health, 1e9);
                wasHp = character.getAV(kHookPlayerRef, av::Health);
                seen += combat.detectionLevel(who, kHookPlayerRef) == CombatWorld::kSeen;
                ++frames;
                // El jugador le tira al pecho cada medio segundo
                if ((cool -= dt) > 0) continue;
                cool = 0.5f;
                const float from[3] = {feet[0], feet[1], feet[2] + 100};
                float d[3] = {n.pos[0] - from[0], n.pos[1] - from[1], n.pos[2] + tall * 0.6f - from[2]};
                const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                for (int k = 0; k < 3; ++k) aim[k] = d[k] / l;
                const float before = n.health;
                combat.playerFired(gun->formId, from, aim);
                ++fired;
                const float after = combat.combatant(who)->health;
                if (after < before) ++landed, dealt += before - after;
            }
            pressVats = true;
            step();
            pressVats = false;
            float chance = 0;
            bool listed = false;
            for (const CombatWorld::VatsTarget& v : combat.vatsTargets())
                if (v.ref == who) {
                    listed = true;
                    for (const auto& p : v.parts) chance = std::max(chance, p.chance);
                }
            std::printf("%-14s a %.0f (la tierra %s %.0f): lo ve el %3.0f %% del tiempo; dispara %d, acierta %d (%.0f de daño, %d vibraciones, %d con el borde teñido); "
                        "el jugador acierta %d de %d (%.0f); V.A.T.S.: %s, mejor parte %.0f %%\n",
                        m ? "a la vista" : "tras la colina", far, m ? "queda por debajo" : "sobresale", m ? best[m] / 8 : best[m],
                        100 * seen / std::max(1.0, frames), shots, hits, hurt, shakes, tinted, landed, fired, dealt, listed ? "sale" : "no sale", chance * 100);
            for (int k = 0; k < 3; ++k) step();
            combat.stopCombat(who);
        }

        return 0;
    }

    if (through > 0) {
        for (int i = 0; i < 72; ++i) step();
        struct One {
            uint32_t ref = 0;
            float pos[3], yaw = 0;
            bool inside = false, known = false, pushed = false, arrived = false;
            float last[3], still = 0, chase = 0;
            float mark[2] = {0, 0}, markAt = 0, went[2] = {0, 0}, lastYaw = 0, spin = 0;  // dónde estaba hace un segundo, y cuánto ha girado desde entonces
            uint32_t rival = kHookPlayerRef;
            int group = -1;
        };
        std::vector<One> who;
        for (const Combatant& c : combat.combatants()) {
            if (c.off || c.immobile || c.state == Combatant::kDead || lower(c.edid).find(enemy) == std::string::npos) continue;
            One o;
            o.ref = c.ref, o.yaw = c.yaw;
            std::memcpy(o.pos, c.pos, sizeof o.pos);
            who.push_back(o);
        }
        if (who.size() < 2) { std::printf("faltan personajes: %zu\n", who.size()); return 1; }
        struct Sum { int frames = 0, in = 0, inPush = 0, enter = 0, enterPush = 0, cross = 0, crossPush = 0, sunk = 0, sunkIn = 0, air = 0, drop = 0; } sum;
        struct Side { int frames = 0, in = 0, cross = 0, jumps = 0, turned = 0; } side[2];  // van a por el jugador, y los demás
        std::map<std::string, std::array<int, 2>> what;
        std::map<std::string, int> whoIn;
        const auto nameOf = [&](const ExteriorCell& c, int placement) {
            const Placement& p = c.scene.placements[size_t(placement)];
            const Record* r = p.baseId ? esm.byFormId(p.baseId) : nullptr;
            return r ? std::string(reinterpret_cast<const char*>(&r->type), 4) + " " + esm.editorId(*r) : std::string("terreno");
        };
        int runs = 0, arrived = 0, tries = 0;
        double when = 0, stuck = 0, chasing = 0, caught = 0, turns = 0;
        int trembles = 0;  // fotogramas en que deshace el paso anterior
        combat.log = [&](const std::string& s) { if (verbose) std::printf("> %6.2f %s\n", view.t, s.c_str()); };
        fight.clear();
        for (int k = 0; k < through; ++k) {
            const One& spot = who[size_t(k) * who.size() / size_t(through)];
            std::memcpy(feet, spot.pos, sizeof feet);
            for (One& o : who) combat.stopCombat(o.ref);
            if (ring) {
                std::mt19937 rnd(unsigned(k) * 7919 + 5);
                std::uniform_real_distribution<float> u(0.1f, 0.9f);
                feet[0] = (cx + u(rnd)) * 4096, feet[1] = (cy + u(rnd)) * 4096;
                const auto low = [&](float* p) {  // a ras de tierra, no en los tejados
                    float h;
                    if (!view.terrain(p[0], p[1], h)) h = 1e6f;
                    view.ground(p[0], p[1], h + 60, -1e6f, p[2]);
                };
                const auto roomy = [&](const float* p) {  // sin nada pegado: nadie empieza dentro de una pared
                    for (const auto& [key, cell] : view.cells) {
                        int pl = -1;
                        float q[2];
                        cell->collision.bodyGap(p[0], p[1], p[2] + 30, p[2] + 110, 30, q, pl);
                        if (pl >= 0) return false;
                    }
                    return true;
                };
                low(feet);
                for (int n = 0; n < 50 && !roomy(feet); ++n) feet[0] = (cx + u(rnd)) * 4096, feet[1] = (cy + u(rnd)) * 4096, low(feet);
                for (size_t n = 0; n < who.size(); ++n) {
                    float* p = who[n].pos;
                    for (int m = 0; m < 50; ++m) {
                        const float a = u(rnd) * 7.853981f;
                        p[0] = feet[0] + std::sin(a) * far, p[1] = feet[1] + std::cos(a) * far, who[n].yaw = a + 3.14159265f;
                        low(p);
                        if (roomy(p) && std::fabs(p[2] - feet[2]) < 300) break;
                    }
                }
            }
            for (int i = 0; i < 4; ++i) step();
            if (sides)
                for (size_t n = 0; n < who.size(); ++n) who[n].rival = n % 4 < 2 ? kHookPlayerRef : who[n % 4 == 2 && n + 1 < who.size() ? n + 1 : n - 1].ref;
            for (One& o : who) {
                combat.placeActor(o.ref, o.pos, o.yaw);
                o.inside = o.known = o.pushed = o.arrived = false, o.still = o.chase = o.markAt = o.spin = 0;
                o.mark[0] = o.pos[0], o.mark[1] = o.pos[1], o.lastYaw = o.yaw;
            }
            ++runs;
            for (int i = 0; i < int(seconds * 72); ++i) {
                character.restoreAV(kHookPlayerRef, av::Health, 1e9);
                // El jugador no se esconde: si lo pierden, se les vuelve a mandar
                if (i % 36 == 0)
                    for (const One& o : who)
                        if ((ring || o.ref != spot.ref) && !combat.isInCombat(o.ref) && !combat.isDead(o.ref)) combat.startCombat(o.ref, combat.isDead(o.rival) || (!ring && o.rival == spot.ref) ? kHookPlayerRef : o.rival);
                step();
                for (One& o : who) {
                    const Combatant* c = combat.combatant(o.ref);
                    if ((!ring && o.ref == spot.ref) || !c || c->off || c->ragdoll || c->state == Combatant::kDead || c->state == Combatant::kDown || !combat.isInCombat(o.ref)) { o.known = false; continue; }
                    if (o.chase == 0) ++tries;
                    o.chase += dt;
                    if (!o.arrived && (c->state == Combatant::kMelee || c->state == Combatant::kShoot)) o.arrived = true, ++arrived, when += o.chase;
                    if (!o.arrived) chasing += dt;
                    const float moved = o.known ? std::hypot(c->pos[0] - o.last[0], c->pos[1] - o.last[1]) : 0;
                    if (o.known) {
                        const float v[2] = {c->pos[0] - o.last[0], c->pos[1] - o.last[1]}, w = std::hypot(o.went[0], o.went[1]);
                        const int had = trembles;
                        trembles += moved > 1 && w > 1 && v[0] * o.went[0] + v[1] * o.went[1] < -0.85f * moved * w;
                        if (verbose && trembles > had)
                            std::printf("  TIEMBLA %6.2f %s %08X estado %d en %.0f %.0f %.0f, paso %.1f, rodeo %.1f empuja %.1f\n", view.t, c->edid.c_str(), o.ref, int(c->state), c->pos[0], c->pos[1], c->pos[2], moved, c->detourTime, c->pushOn);
                        o.went[0] = v[0], o.went[1] = v[1];
                    }
                    if (!o.arrived && o.known && moved < 0.2f && c->state == Combatant::kChase && c->weaponOut == (c->hasWeapon && !c->weapon.embedded())) stuck += dt;
                    // Enganchado: persiguiendo un segundo entero sin salir del sitio, aunque mueva las piernas. Y las vueltas que da
                    o.spin += std::fabs(std::remainder(c->yaw - o.lastYaw, 6.2831853f)), o.lastYaw = c->yaw;
                    if (c->state != Combatant::kChase) o.markAt = o.chase, o.spin = 0, o.mark[0] = c->pos[0], o.mark[1] = c->pos[1];
                    else if (o.chase - o.markAt >= 1) {
                        if (std::hypot(c->pos[0] - o.mark[0], c->pos[1] - o.mark[1]) < 60) {
                            caught += o.chase - o.markAt, turns += o.spin / 6.2831853f;
                            if (verbose) {
                                std::string by;
                                float nearest = 45;
                                for (const auto& [key, cell] : view.cells) {
                                    int pl = -1;
                                    float q[2];
                                    if (const float g = cell->collision.bodyGap(c->pos[0], c->pos[1], c->pos[2] + 30, c->pos[2] + 100, nearest, q, pl); pl >= 0 && g < nearest) nearest = g, by = nameOf(*cell, pl);
                                }
                                int beside = 0;
                                for (const Combatant& x : combat.combatants()) beside += &x != c && !x.off && x.state != Combatant::kDead && std::hypot(x.pos[0] - c->pos[0], x.pos[1] - c->pos[1]) < c->radius + x.radius + 12;
                                std::printf("  ENGANCHADO %6.2f %s %08X en %.0f %.0f %.0f, gira %.1f, a %.0f de %s, al lado %d, blanco a %.0f y %.0f más alto%s\n", view.t, c->edid.c_str(), o.ref, c->pos[0], c->pos[1], c->pos[2], o.spin,
                                            nearest, by.c_str(), beside, std::hypot(feet[0] - c->pos[0], feet[1] - c->pos[1]), feet[2] - c->pos[2], c->swimming ? " nada" : "");
                            }
                        }
                        o.markAt = o.chase, o.spin = 0, o.mark[0] = c->pos[0], o.mark[1] = c->pos[1];
                    }
                    // El centro del cuerpo: medio radio, por encima de lo que se sube de un paso y sin contar la cabeza
                    const float core = std::min(c->radius * 0.5f, 20.0f), lo = std::min(CollisionWorld::kStepHeight + 4, c->height * 0.5f);
                    const float hi = std::max(lo + 4, c->height * 0.85f);
                    float gap = core, at[2];
                    std::string with;
                    for (const auto& [key, cell] : view.cells) {
                        int pl = -1;
                        float q[2];
                        if (const float g = cell->collision.bodyGap(c->pos[0], c->pos[1], c->pos[2] + lo, c->pos[2] + hi, core, q, pl); pl >= 0 && g < gap)
                            gap = g, std::memcpy(at, q, sizeof q), with = nameOf(*cell, pl);
                    }
                    const bool in = !with.empty();
                    const int gr = combat.combatTarget(o.ref) != kHookPlayerRef;
                    Side& sd = side[gr];
                    ++sd.frames, sd.in += in, sd.jumps += moved > 30;
                    if (o.known && o.group >= 0 && gr != o.group) ++sd.turned;
                    o.group = gr;
                    ++sum.frames, sum.in += in;
                    if (in && verbose) ++whoIn[std::to_string(k) + " " + c->edid + " en " + with + (o.known ? "" : " DESDE EL PRINCIPIO")];
                    if (in && !o.inside && o.known) {
                        o.pushed = c->pushOn > 0;
                        ++(o.pushed ? sum.enterPush : sum.enter);
                        ++what[with][o.pushed];
                        if (verbose) std::printf("  %6.2f %s %08X se mete en %s%s, en %.0f %.0f %.0f\n", view.t, c->edid.c_str(), o.ref, with.c_str(), o.pushed ? " a propósito" : "", c->pos[0], c->pos[1], c->pos[2]);
                    }
                    if (in && o.pushed) ++sum.inPush;
                    if (!in) o.pushed = false;
                    // ¿Ha pasado su eje al otro lado de algo?
                    if (o.known && moved > 0.01f) {
                        const float d[3] = {(c->pos[0] - o.last[0]) / moved, (c->pos[1] - o.last[1]) / moved, 0};
                        bool cross = false;
                        for (float h : {lo, (lo + hi) / 2, hi}) {
                            const float from[3] = {o.last[0], o.last[1], c->pos[2] + h};
                            CollisionWorld::RayHit hit;
                            for (const auto& [key, cell] : view.cells) 
                                if (!cross && cell->collision.raycast(from, d, moved, hit)) {
                                    cross = true;
                                    if (verbose) std::printf("  CRUZA %s (alto %.0f) %s%s%s\n", c->edid.c_str(), c->height, nameOf(*cell, hit.placement).c_str(), hit.behind ? " por detrás" : "", c->pushOn > 0 ? " a propósito" : "");
                                }
                        }
                        side[combat.combatTarget(o.ref) != kHookPlayerRef].cross += cross;
                        if (cross) ++(c->pushOn > 0 ? sum.crossPush : sum.cross);
                    }
                    // El suelo: hundido en el terreno o en una pieza, sin nada debajo, o cayendo de golpe
                    float land = 0, g = 0;
                    if (!indoors && view.terrain(c->pos[0], c->pos[1], land) && land > c->pos[2] + 8 && !c->held) ++sum.sunk;
                    if (view.ground(c->pos[0], c->pos[1], c->pos[2] + hi, c->pos[2] + lo, g)) ++sum.sunkIn;
                    bool stands = c->held || view.ground(c->pos[0], c->pos[1], c->pos[2] + 6, c->pos[2] - 6, g);
                    for (int m = 0; m < 8 && !stands; ++m)  // sobre una rendija lo sostiene lo que hay al lado
                        stands = view.ground(c->pos[0] + std::sin(float(m) * 0.7854f) * 18, c->pos[1] + std::cos(float(m) * 0.7854f) * 18, c->pos[2] + 16, c->pos[2] - 16, g);
                    if (!stands) {
                        if (++sum.air % 200 == 1 && verbose) std::printf("  %6.2f %s %08X sin suelo en %.0f %.0f %.0f\n", view.t, c->edid.c_str(), o.ref, c->pos[0], c->pos[1], c->pos[2]);
                    }
                    if (o.known && o.last[2] - c->pos[2] > 40) {
                        ++sum.drop;
                        if (verbose) std::printf("  %6.2f %s %08X cae %.0f de golpe en %.0f %.0f %.0f\n", view.t, c->edid.c_str(), o.ref, o.last[2] - c->pos[2], c->pos[0], c->pos[1], c->pos[2]);
                    }
                    if (verbose && i == int(seconds * 72) - 1 && !o.arrived)  // qué tiene pegado el que no ha llegado
                        for (const auto& [key, cell] : view.cells) {
                            int pl = -1;
                            float q[2];
                            if (const float g = cell->collision.bodyGap(c->pos[0], c->pos[1], c->pos[2] + lo, c->pos[2] + hi, 45, q, pl); pl >= 0)
                                std::printf("  FRENA %08X a %.0f: %s\n", o.ref, g, nameOf(*cell, pl).c_str());
                        }
                    if (verbose && i == int(seconds * 72) - 1)
                        std::printf("  FIN %d %08X %s %s a %.0f, en %.0f %.0f %.0f, estado %d, radio %.0f alto %.0f, clip %d\n", k, o.ref, c->edid.c_str(), o.arrived ? "llegó" : "NO", std::hypot(c->pos[0] - feet[0], c->pos[1] - feet[1]),
                                    c->pos[0], c->pos[1], c->pos[2], int(c->state), c->radius, c->height, c->anim.clip);
                    o.inside = in, o.known = true;
                    std::memcpy(o.last, c->pos, sizeof o.last);
                }
            }
        }
        const double n = std::max(1, sum.frames);
        double cost = 0;
        for (double x : fight) cost += x;
        std::printf("%s %d,%d: %zu personajes, %d peleas de %.0f s, %d fotogramas\n", argv[3], cx, cy, who.size(), runs, seconds, sum.frames);
        std::printf("  metidos en algo %.2f%% (%d; a propósito %d); entran %d veces y %d a propósito; el eje cruza algo %d veces y %d a propósito\n",
                    100 * sum.in / n, sum.in, sum.inPush, sum.enter, sum.enterPush, sum.cross, sum.crossPush);
        std::printf("  suelo: bajo el terreno %d, atravesados por una superficie %d, sin suelo a los pies %d, caídas de golpe %d\n", sum.sunk, sum.sunkIn, sum.air, sum.drop);
        std::printf("  llegan %d de %d, a los %.1f s de media; parados sin llegar %.1f s de %.1f; combate %.3f ms de media, %.3f p95, %.3f p99.9, %.3f el peor\n", arrived, tries,
                    when / std::max(1, arrived), stuck, chasing, cost / double(std::max<size_t>(1, fight.size())), percentile(fight, 0.95), percentile(fight, 0.999), percentile(fight, 1));
        std::printf("  enganchados %.0f s, con %.0f vueltas; %d fotogramas temblando\n", caught, turns, trembles);
        for (int g = 0; g < 2; ++g)
            if (const Side& s = side[g]; s.frames)
                std::printf("  %s: %.0f %% de los fotogramas; metidos %.2f %% (%d), cruces %d, saltos %d; pasan a este grupo %d veces\n", g ? "a por otro    " : "a por el jugador",
                            100 * s.frames / n, 100.0 * s.in / s.frames, s.in, s.cross, s.jumps, s.turned);
        for (const auto& [name, v] : whoIn) if (v > 72) std::printf("  DENTRO %5d fotogramas: pelea %s\n", v, name.c_str());
        std::vector<std::pair<int, std::string>> top;
        for (const auto& [name, v] : what) top.push_back({v[0] + v[1], name});
        std::sort(top.rbegin(), top.rend());
        for (size_t i = 0; i < top.size() && i < 8; ++i) std::printf("    %-44s %3d y %3d a propósito\n", top[i].second.c_str(), what[top[i].second][0], what[top[i].second][1]);
        return 0;
    }

    if (battle >= 0) {
        std::vector<uint32_t> foes;
        uint32_t mate = 0;
        std::vector<std::pair<float, uint32_t>> near;
        for (const Combatant& c : combat.combatants()) {
            if (c.off || c.state == Combatant::kDead) continue;
            if (!ally.empty() && !mate && lower(c.edid).find(ally) != std::string::npos) { mate = c.ref; continue; }
            if (lower(c.edid).find(enemy) != std::string::npos) near.push_back({std::hypot(c.pos[0] - feet[0], c.pos[1] - feet[1]), c.ref});
        }
        std::sort(near.begin(), near.end());
        for (const auto& [d, ref] : near)
            if (!battle || int(foes.size()) < battle) foes.push_back(ref);
        if (foes.empty() || (!ally.empty() && !mate)) { std::printf("faltan personajes: %zu enemigos\n", foes.size()); return 1; }
        for (const Combatant& c : combat.combatants())
            if (c.ref != mate && std::find(foes.begin(), foes.end(), c.ref) == foes.end()) c.scene->placements[size_t(c.placement)].hidden = true;
        auto sees = [&](const float a[3], const float b[3]) {
            for (const auto& [key, c] : view.cells) if (!c->collision.lineOfSight(a, b)) return false;
            return indoors || !combat.terrainBetween(a, b);
        };
        std::map<uint32_t, std::pair<std::array<float, 3>, float>> spots;
        if (battle) {
            // El arco con más sitios a la vista del jugador
            int best = -1;
            for (int k = 0; k < 32; ++k) {
                std::map<uint32_t, std::pair<std::array<float, 3>, float>> now;
                int good = 0;
                for (size_t i = 0; i < foes.size(); ++i) {
                    const float ang = float(k) * 0.19635f + (float(i) - float(foes.size() - 1) / 2) * 160 / far;
                    std::array<float, 3> p{feet[0] + std::sin(ang) * far, feet[1] + std::cos(ang) * far, 0};
                    if (!view.ground(p[0], p[1], feet[2] + 600, feet[2] - 600, p[2])) continue;
                    const float a[3] = {feet[0], feet[1], feet[2] + 100}, b[3] = {p[0], p[1], p[2] + 90};
                    good += sees(a, b);
                    now[foes[i]] = {p, ang + 3.14159f};
                }
                if (good > best) best = good, spots = now;
            }
        } else {
            // A la vista del primero, a --lejos o lo más que se pueda
            const Combatant& c = *combat.combatant(foes[0]);
            float best = 0, put[3] = {c.pos[0], c.pos[1], c.pos[2]};
            for (int k = 0; k < 64; ++k)
                for (float d = 150; d <= far; d += 50) {
                    float p[3] = {c.pos[0] + std::sin(float(k) * 0.0982f) * d, c.pos[1] + std::cos(float(k) * 0.0982f) * d, 0};
                    if (d <= best || !view.ground(p[0], p[1], c.pos[2] + 60, c.pos[2] - 60, p[2])) continue;
                    const float a[3] = {p[0], p[1], p[2] + 100}, b[3] = {c.pos[0], c.pos[1], c.pos[2] + 90};
                    if (sees(a, b)) best = d, std::memcpy(put, p, sizeof p);
                }
            std::memcpy(feet, put, sizeof put);
        }
        const auto stock = [&](uint32_t ref, const std::vector<std::pair<std::string, int>>& what) {
            for (const auto& [id, n] : what) {
                const Record* r = esm.byEditorId(id);
                if (!r) { std::printf("no hay %s\n", id.c_str()); continue; }
                character.addItem(ref, r->formId, n, true);
            }
        };
        step();
        for (uint32_t ref : foes) {
            if (!only.empty())
                for (uint32_t it : character.itemsOf(ref))
                    if (const Record* r = esm.byFormId(it); r && r->type != fourcc("ARMO")) character.removeItem(ref, it, character.itemCount(ref, it), true);
            stock(ref, only), stock(ref, extra);
            if (life < 100) character.damageAV(ref, av::Health, character.getAV(ref, av::Health) * (1 - life / 100));
        }
        if (mate && !mine.empty()) {
            for (uint32_t it : character.itemsOf(mate))
                if (const Record* r = esm.byFormId(it); r && r->type != fourcc("ARMO")) character.removeItem(mate, it, character.itemCount(mate, it), true);
            stock(mate, mine);
            character.damageAV(mate, av::Health, character.getAV(mate, av::Health) * 0.5f);
        }
        if (mate) {
            ScriptCall k;
            for (uint32_t op = 0; op < 0x1400 && !k.op; ++op)
                if (const char* n = opcodeName(uint16_t(op)); n && std::string(n) == "SetPlayerTeammate") k.op = uint16_t(op);
            ScriptArg on;
            on.num = 1;
            k.target = mate, k.explicitTarget = true, k.args = {on};
            world.call(k);
        }
        if (const Record* g = esm.byEditorId(playerGun)) combat.equipPlayerWeapon(g->formId);
        std::map<std::string, int> count;
        static const std::pair<const char*, const char*> kSigns[] = {
            {" lanza ", "granadas"}, {" se toma ", "curas"}, {" huye", "huidas"}, {"se pone a cubierto", "coberturas"}, {" recarga", "recargas"},
            {"cambia de arma", "cambios de arma"}, {"deja de buscar", "se rinden"}, {"explosión", "explosiones"}, {"vuelve a la pelea", "vuelven"}};
        combat.log = [&](const std::string& s) {
            for (const auto& [sign, name] : kSigns) count[name] += s.find(sign) != std::string::npos;
            if (verbose) std::printf("> %6.2f %s\n", view.t, s.c_str());
        };
        if (!alone) for (uint32_t ref : foes) combat.startCombat(ref, kHookPlayerRef);
        if (mate) { float p[3] = {feet[0] + 80, feet[1] - 60, feet[2]}; view.ground(p[0], p[1], feet[2] + 100, feet[2] - 200, p[2]); combat.placeActor(mate, p, 0); std::memcpy(combat.combatant(mate)->pos, p, sizeof p); }
        step();
        for (const auto& [ref, s] : spots) combat.placeActor(ref, s.first.data(), s.second);
        double hurt = 0, first100 = -1, moved = 0, active = 0;
        int hits = 0, shots = 0, fired = 0;
        float cool = 1;
        unsigned dice = seed | 1;
        auto roll = [&] { dice = dice * 1664525u + 1013904223u; return float(dice >> 8) / 16777216.0f; };
        if (volley > 0) {
            // Lo que quita cada disparo que acierta: con el gatillo y en V.A.T.S.
            const uint32_t ref = foes[0];
            const Record* g = esm.byEditorId(playerGun);
            if (WeaponStats ws; g && readWeapon(esm, g->formId, ws) && ws.ammo) character.addItem(kHookPlayerRef, ws.ammo, 1000, true);
            for (int mode = 0; g && mode < 2; ++mode) {
                double sum = 0;
                int landed = 0;
                for (int n = 0; n < volley; ++n) {
                    Combatant& e = *combat.combatant(ref);
                    character.forceAV(ref, av::Health, 1e6);
                    e.health = e.maxHealth = 1e6f;
                    character.restoreAV(kHookPlayerRef, av::Health, 1e9), character.restoreAV(kHookPlayerRef, av::ActionPoints, 1e9);
                    float p[3] = {feet[0] + std::sin(spots[ref].second + 3.14159f) * 150, feet[1] + std::cos(spots[ref].second + 3.14159f) * 150, feet[2]};
                    view.ground(p[0], p[1], feet[2] + 100, feet[2] - 200, p[2]);
                    combat.placeActor(ref, p, spots[ref].second);
                    const float from[3] = {feet[0], feet[1], feet[2] + 100};
                    float d[3] = {p[0] - from[0], p[1] - from[1], p[2] + 70 - from[2]};
                    const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    for (int k = 0; k < 3; ++k) aim[k] = d[k] / l;
                    step();
                    character.forceAV(ref, av::Health, 1e6);
                    combat.combatant(ref)->health = 1e6f;
                    if (!mode) combat.playerFired(g->formId, from, aim);
                    else if (combat.vatsEnter() && combat.vatsAddShot()) combat.vatsExecute();
                    for (int k = 0; k < (mode ? 200 : 1) && (!k || combat.vatsMode()); ++k) step();
                    if (const float lost = 1e6f - combat.combatant(ref)->health; lost > 0.5f) sum += lost, ++landed;
                }
                std::printf("%s con %s: aciertan %d de %d, %.1f de daño cada uno\n", mode ? "V.A.T.S." : "gatillo", playerGun.c_str(), landed, volley, sum / std::max(1, landed));
            }
            return 0;
        }
        total.clear(), fight.clear();
        const float t0 = view.t;
        float over = -1;
        while (view.t < t0 + seconds) {
            const float now = view.t - t0;
            character.restoreAV(kHookPlayerRef, av::Health, 1e9);
            const double hp = character.getAV(kHookPlayerRef, av::Health);
            std::map<uint32_t, std::pair<int, std::array<float, 2>>> was;
            for (uint32_t ref : foes) if (const Combatant* c = combat.combatant(ref)) was[ref] = {c->rounds, {c->pos[0], c->pos[1]}};
            step();
            if (const double left = character.getAV(kHookPlayerRef, av::Health); left < hp - 1e-3) {
                hurt += hp - left, ++hits;
                if (first100 < 0 && hurt >= 100) first100 = now;
            }
            if (verbose && std::fmod(now, 3.0f) < dt)
                for (uint32_t ref : foes)
                    if (const Combatant* c = combat.combatant(ref); c && c->state != Combatant::kDead)
                        std::printf("> %6.2f   %s %08X a %.0f (%.0f de alto), estado %d, clip %d, detección %d, %s\n", now, c->edid.c_str(), ref, std::hypot(c->pos[0] - feet[0], c->pos[1] - feet[1]),
                                    c->pos[2] - feet[2], int(c->state), c->anim.clip, combat.detectionLevel(ref, kHookPlayerRef), c->hasWeapon ? c->weapon.edid.c_str() : "puños");
            int alive = 0;
            const Combatant* mark = nullptr;
            float close = 1e9f;
            for (uint32_t ref : foes) {
                const Combatant* c = combat.combatant(ref);
                if (!c || c->state == Combatant::kDead) continue;
                ++alive, active += dt;
                if (c->rounds < was[ref].first) shots += was[ref].first - c->rounds;
                moved += std::hypot(c->pos[0] - was[ref].second[0], c->pos[1] - was[ref].second[1]);
                const float a[3] = {feet[0], feet[1], feet[2] + 100}, b[3] = {c->pos[0], c->pos[1], c->pos[2] + c->height * 0.6f};
                const float d = std::hypot(c->pos[0] - feet[0], c->pos[1] - feet[1]);
                if (!still && d < close && cool <= dt && sees(a, b)) close = d, mark = c;
            }
            if (!alive) { over = now; break; }
            if ((cool -= dt) <= 0) {
                cool = 0.5f;
                const Record* g = esm.byEditorId(playerGun);
                if (mark && g) {
                    const float from[3] = {feet[0], feet[1], feet[2] + 100};
                    float d[3] = {mark->pos[0] - from[0], mark->pos[1] - from[1], mark->pos[2] + mark->height * 0.6f - from[2]};
                    const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    for (int k = 0; k < 3; ++k) aim[k] = d[k] / l + (roll() - 0.5f) * 0.06f;
                    combat.playerFired(g->formId, from, aim), ++fired;
                }
            }
            if (hideAt >= 0 && now >= hideAt) {
                hideAt = -1;
                for (int k = 0; k < 4000; ++k) {
                    const float ang = roll() * 6.2832f, r = 150 + roll() * 700;
                    float p[3] = {feet[0] + std::sin(ang) * r, feet[1] + std::cos(ang) * r, 0};
                    if (!view.ground(p[0], p[1], feet[2] + 100, feet[2] - 100, p[2])) continue;
                    const float eye[3] = {p[0], p[1], p[2] + 112};
                    bool seen = false;
                    for (uint32_t ref : foes) if (const Combatant* c = combat.combatant(ref); c && c->state != Combatant::kDead) seen = seen || combat.canSee(*c, eye);
                    if (seen) continue;
                    std::memcpy(feet, p, sizeof p);
                    view.log("  el jugador se esconde");
                    break;
                }
            }
            if (saveAt >= 0 && now >= saveAt) {
                saveAt = -1;
                auto what = [&] {
                    std::string s;
                    for (uint32_t ref : foes) {
                        s += " " + std::to_string(int(character.getAV(ref, av::Health))) + "/";
                        for (uint32_t it : character.itemsOf(ref)) s += std::to_string(character.itemCount(ref, it)) + ",";
                    }
                    return s;
                };
                const std::string before = what();
                SaveWriter w;
                character.save(w), combat.save(w);
                SaveReader rd(w.out.data(), w.out.size());
                const bool ok = character.load(rd) && combat.load(rd);
                step();
                std::printf("guardar y cargar: %s, salud e inventario %s\n", ok ? "bien" : "MAL", what() == before ? "iguales" : "DISTINTOS");
                int again = 0;
                for (uint32_t ref : foes) again += combat.isInCombat(ref);
                std::printf("  siguen peleando %d de %zu\n", again, foes.size());
            }
        }
        double sum = 0;
        for (double x : fight) sum += x;
        std::printf("daño %.0f en %d golpes, 100 a los %.1f s, tiros %d, el jugador %d, acaba %.1f, se mueven %.0f u/s, coste %.3f/%.3f ms;", hurt, hits, first100, shots, fired,
                    over, active > 0 ? moved / active : 0, sum / double(std::max<size_t>(1, fight.size())), percentile(fight, 0.95));
        int dead = 0;
        for (uint32_t ref : foes) dead += combat.isDead(ref);
        std::printf(" muertos %d", dead);
        for (const auto& [name, n] : count) if (n) std::printf(", %s %d", name.c_str(), n);
        std::printf("\n");
        if (mate) foes.push_back(mate);
        if (verbose)
            for (uint32_t ref : foes) {
                std::printf("  %s %s:", combat.combatant(ref) ? combat.combatant(ref)->edid.c_str() : "?", combat.isDead(ref) ? "(muerto)" : "");
                for (uint32_t it : character.itemsOf(ref)) if (const Record* r = esm.byFormId(it)) std::printf(" %s x%d", esm.editorId(*r).c_str(), character.itemCount(ref, it));
                std::printf("\n");
            }
        return 0;
    }

    if (!enemy.empty()) {
        uint32_t who = 0;
        for (const Combatant& c : combat.combatants())
            if (!c.off && !who && lower(c.edid).find(enemy) != std::string::npos) who = c.ref;
        if (!who) { std::printf("no hay ningún %s\n", enemy.c_str()); return 1; }
        if (!weapon.empty())
            if (const Record* r = esm.byEditorId(weapon)) combat.setActorWeapon(who, r->formId);
        // En el terreno abierto con más línea recta despejada desde el jugador
        float best = -1, at[3] = {0, 0, 0};
        for (int k = 0; k < 16; ++k) {
            const float a = float(k) * 0.3927f, d[3] = {std::sin(a), std::cos(a), 0};
            float p[3] = {feet[0] + d[0] * far, feet[1] + d[1] * far, 0}, clear = 1e9f;
            if (!view.ground(p[0], p[1], 1e6f, -1e6f, p[2])) continue;
            for (const auto& [key, c] : view.cells) {
                const float o[3] = {feet[0], feet[1], feet[2] + 60};
                CollisionWorld::RayHit hit;
                if (c->collision.raycast(o, d, far, hit)) clear = std::min(clear, hit.t);
            }
            const float score = clear - std::fabs(p[2] - feet[2]) * 4;
            if (score > best) best = score, std::memcpy(at, p, sizeof p);
        }
        for (const Combatant& c : combat.combatants())  // solo ese
            if (c.ref != who) c.scene->placements[size_t(c.placement)].hidden = true;
        step();
        combat.startCombat(who, kHookPlayerRef);
        step();
        Combatant& e = *combat.combatant(who);
        std::memcpy(e.pos, at, sizeof at);
        std::printf("%s, arma %s, velocidad base %.2f, a %.0f del jugador\n", e.edid.c_str(),
                    e.hasWeapon ? e.weapon.edid.c_str() : "(ninguna)", e.speedMult, far);
        float run = 0, runTime = 0, reloadPath = 0, reloadTime = 0, stateTime[2] = {0, 0};
        int reloads = 0;
        bool was = false;
        for (float until = view.t + seconds; view.t < until;) {
            character.restoreAV(kHookPlayerRef, 16, 1e9);
            if (!gift.empty() && view.t > 5) {
                if (const Record* r = esm.byEditorId(gift)) {
                    WeaponStats ws;
                    readWeapon(esm, r->formId, ws);
                    character.addItem(who, r->formId, 1, true);
                    if (ws.ammo) character.addItem(who, ws.ammo, 50, true);
                    std::printf("%7.2f se le da %s\n", view.t, gift.c_str());
                }
                gift.clear();
            }
            const Combatant* c = combat.combatant(who);
            if (!c || c->state == Combatant::kDead) break;
            const float x = c->pos[0], y = c->pos[1];
            // --huye: el jugador se aleja despacio, para que tenga que seguirlo también con el cargador vacío
            if (runAway && reloads) {
                const float l = std::max(1.0f, std::hypot(feet[0] - x, feet[1] - y));
                feet[0] += (feet[0] - x) / l * 250 * dt, feet[1] += (feet[1] - y) / l * 250 * dt;
                view.ground(feet[0], feet[1], feet[2] + 100, feet[2] - 400, feet[2]);
            }
            const bool loading = c->anim.clip == kClipReload && !c->anim.finished();
            step();
            c = combat.combatant(who);
            const float d = std::hypot(c->pos[0] - x, c->pos[1] - y), dist = std::hypot(c->pos[0] - feet[0], c->pos[1] - feet[1]);
            if (loading) reloadPath += d, reloadTime += dt;
            reloads += loading && !was;
            was = loading;
            if (d > 0.01f && !loading && c->state == Combatant::kChase) run += d, runTime += dt;
            stateTime[d > 0.01f] += dt;
            if (verbose && std::fmod(view.t, 1.0f) < dt)
                std::printf("%7.2f   a %.0f, estado %d, %.0f u/s, clip %d, cargador %d\n", view.t, dist, int(c->state), d / dt, c->anim.clip, c->rounds);
        }
        std::printf("corriendo hacia el jugador: %.0f u/s (%.1f m/s) durante %.1f s\n", runTime > 0 ? run / runTime : 0,
                    runTime > 0 ? run / runTime / 70 : 0, runTime);
        std::printf("recargas: %d, %.1f s; se ha movido %.0f unidades mientras recargaba\n", reloads, reloadTime, reloadPath);
        std::printf("quieto %.1f s, moviéndose %.1f s\n", stateTime[0], stateTime[1]);
        return 0;
    }

    for (float until = 2; view.t < until;) step();  // que el pueblo se ponga en su sitio
    total.clear(), fight.clear();
    sample(true);
    for (float until = view.t + seconds; view.t < until;) step(), stepFx(), sample(false);
    struct Ring { int n = 0, acted = 0; float path = 0; } rings[4];
    for (const auto& [ref, k] : tracks) {
        Ring& r = rings[std::min(k.ring, 3)];
        ++r.n;
        r.acted += k.path > 30;
        r.path += k.path;
        if (verbose) std::printf("  anillo %d %-34s anda %6.0f, se aleja %5.0f\n", k.ring, k.edid.c_str(), k.path, k.away);
    }
    std::printf("%s %d,%d a las %.0f: %zu personajes activos, %.0f s\n", argv[3], cx, cy, hour, tracks.size(), seconds);
    for (int r = 0; r < 4; ++r)
        if (rings[r].n)
            std::printf("  anillo %d: %3d personajes, %3d se han movido, %.0f unidades de media\n", r, rings[r].n, rings[r].acted,
                        rings[r].path / float(rings[r].n));
    auto line = [](const char* what, const std::vector<double>& v) {
        double sum = 0;
        for (double x : v) sum += x;
        std::printf("  %-22s media %.3f ms, p95 %.3f ms, peor %.3f ms\n", what, sum / double(std::max<size_t>(1, v.size())),
                    percentile(v, 0.95), percentile(v, 1));
    };
    std::vector<double> rest(total.size());
    for (size_t i = 0; i < total.size(); ++i) rest[i] = total[i] - fight[i];
    line("mundo sin combate", rest);
    line("combate y detección", fight);
    line("total", total);
    line("efectos", effects);
    std::printf("  hasta %d partículas a la vez\n", mostParticles);
    return 0;
}
