// Ver f3jugador.h
#include "f3jugador.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>

#include "script/script_data.h"

namespace f3 {
namespace {
constexpr uint32_t kPlayer = QuestRuntime::kPlayerRef;
constexpr float kUnits = 70.0f;
std::string low(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}
}  // namespace

VrPlayer::VrPlayer(const EsmFile& esm, const QuestDb& db, GameWorld& w, const std::string& steps) : esm_(esm), db_(db), w_(w), nav_(esm) {
    std::stringstream all(steps);
    for (std::string one; std::getline(all, one, ';');) {
        std::stringstream words(one);
        std::vector<std::string> v;
        for (std::string s; words >> s;) v.push_back(s);
        if (!v.empty()) steps_.push_back(v);
    }
}

void VrPlayer::say(const std::string& s) const { std::printf("[%6.2f]   (jugador) %s\n", t_, s.c_str()); }
void VrPlayer::fail(const std::string& s) {
    ++failures_, over_ = true;
    float h[3];
    head(h);
    char at[160];
    std::snprintf(at, sizeof at, "; en (%.0f, %.0f, %.0f)%s, va a (%.0f, %.0f)", h[0], h[1], h[2], sitting_ ? " sentado" : "",
                  path_.empty() ? h[0] : path_[0][0], path_.empty() ? h[1] : path_[0][1]);
    say("FALLO: " + s + at);
    for (uint32_t a : w_.actorsInPlayerCell()) {
        float p[3];
        if (w_.enabled(a) && w_.refPos(a, p) && std::hypot(p[0] - h[0], p[1] - h[1]) < 120 && std::fabs(p[2] - h[2]) < 100)
            say("  al lado: " + w_.editorIdOf(a) + " a " + std::to_string(int(std::hypot(p[0] - h[0], p[1] - h[1]))));
    }
    if (const CollisionWorld* cw = collision(); cw && scene()) {  // qué lo frena
        float near2[2];
        int pl = -1;
        const float gap = cw->bodyGap(h[0], h[1], h[2] + 30, h[2] + 110, 80, near2, pl);
        if (pl >= 0) {
            const Placement& p = scene()->placements[size_t(pl)];
            char line[256];
            std::snprintf(line, sizeof line, "  choca con %08X %s a %.0f, por (%.0f, %.0f)", p.refId, scene()->modelKeys[size_t(p.model)].c_str(), gap, near2[0], near2[1]);
            say(line);
        }
    }
    if (const CellScene* sc = scene())
        for (const Door& d : sc->doors)
            if (std::hypot(d.pos[0] - h[0], d.pos[1] - h[1]) < 200)
                say("  puerta " + w_.editorIdOf(d.refId) + (d.open ? " abierta" : " cerrada") + " a " + std::to_string(int(std::hypot(d.pos[0] - h[0], d.pos[1] - h[1]))));
}

uint32_t VrPlayer::find(const std::string& s) const {
    if (const Record* r = esm_.byEditorId(s)) return r->formId;
    return uint32_t(std::strtoul(s.c_str(), nullptr, 16));
}

bool VrPlayer::variable(uint32_t owner, const std::string& name, uint32_t& index) const {
    uint32_t script = 0;
    if (const auto q = db_.quests.find(owner); q != db_.quests.end()) script = q->second.script;
    else if (const Record* b = esm_.byFormId(w_.baseOf(owner))) {
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        if (esm_.subRecords(*b, subs, scratch))
            for (const SubRecord& s : subs)
                if (s.type == fourcc("SCRI") && s.size >= 4) std::memcpy(&script, s.data, 4);
    }
    const Record* r = script ? esm_.byFormId(script) : nullptr;
    ScriptCode sc;
    if (!r || !loadScript(esm_, *r, sc)) return false;
    for (const ScriptVar& x : sc.vars)
        if (low(x.name) == low(name)) return index = x.index, true;
    return false;
}

void VrPlayer::moved(const float pos[3], float yaw) {
    std::memcpy(cine_, pos, sizeof(cine_));
    cineYaw_ = yaw;
    std::memcpy(player_, pos, sizeof(player_));
    float g;
    if (CollisionWorld* c = collision(); c && c->groundHeight(pos[0], pos[1], pos[2] + 64, pos[2] - 512, g)) player_[2] = g;
    else if (c) {
        // El piloto cruza paredes y puede haber guardado fuera del edificio, donde un jugador no llega
        const NavWorld::Spot n = nav_.locate({w_.refCell(kPlayer)}, pos);
        say("sin suelo en (" + std::to_string(int(pos[0])) + ", " + std::to_string(int(pos[1])) + ", " + std::to_string(int(pos[2])) + "), malla a " +
            (n ? std::to_string(int(std::hypot(n.p[0] - pos[0], n.p[1] - pos[1]))) : std::string("nada")));
        if (n) for (int k = 0; k < 3; ++k) player_[k] = n.p[k];
    }
    yaw_ = -yaw;
    velZ_ = 0;
    headToPlayer_ = placed_ = true;
    path_.clear();
}

void VrPlayer::sat(SitPhase phase) {
    sitting_ = seatPlace_ = phase != SitPhase::kNone;
    standArmed_ = false;
    standHold_ = 0;
    if (sitting_) player_[2] = cine_[2], velZ_ = 0;
}

void VrPlayer::doorSet(uint32_t ref, bool open) {
    const CellScene* sc = scene();
    if (!sc) return;
    for (const Door& d : sc->doors)
        if (d.refId == ref && d.placement >= 0) {
            const_cast<Door&>(d).open = open;
            swings_.erase(std::remove_if(swings_.begin(), swings_.end(), [&](const Swing& s) { return s.placement == d.placement; }), swings_.end());
            if (open) swings_.push_back({d.placement, t_ + 1});
            else collision()->setEnabled(d.placement, true);
        }
}

int VrPlayer::looseAt(uint32_t ref) const {
    const CellScene* sc = scene();
    for (size_t i = 0; sc && i < sc->placements.size(); ++i)
        if (sc->placements[i].refId == ref) return int(i);
    return -1;
}

// Como connectExtras (android/main.cpp)
void VrPlayer::looseScene() {
    if (looseIn_ != scene()) looseIn_ = scene(), loose_.clear();
    if (loose_.place) return;
    loose_.place = [this](uint32_t ref, const NifModel*& model, const float*& m) {
        const int i = w_.enabled(ref) ? looseAt(ref) : -1;
        if (i < 0 || scene()->placements[size_t(i)].hidden || scene()->placements[size_t(i)].actor) return false;
        model = &scene()->models[size_t(scene()->placements[size_t(i)].model)], m = scene()->placements[size_t(i)].m;
        return true;
    };
    loose_.move = [this](uint32_t ref, const float pos[3], const float rot[3]) {
        if (const int i = looseAt(ref); i >= 0) movePlacement(const_cast<Placement&>(scene()->placements[size_t(i)]), pos, rot);
    };
    loose_.unsolid = [this](uint32_t ref) {
        const int i = looseAt(ref);
        if (i < 0) return;
        collision()->setEnabled(i, false);
        char id[16];
        std::snprintf(id, sizeof id, "%08X", ref);
        say("aparta " + std::string(id) + " " + scene()->modelKeys[size_t(scene()->placements[size_t(i)].model)]);
    };
    loose_.onRest = [this](uint32_t ref, const float pos[3], const float rot[3]) {
        w_.leftAt(ref, pos, rot);
        char id[80];
        std::snprintf(id, sizeof id, "%08X se queda en (%.0f, %.0f, %.0f)", ref, pos[0], pos[1], pos[2]);
        say(id);
    };
    loose_.gather = [this](const float lo[3], const float hi[3], std::vector<CollisionTri>& out) { collision()->trianglesIn(lo, hi, out); };
    loose_.touching = [this](const float pos[3], float reach, std::vector<uint32_t>& out) {
        std::vector<int> at;
        collision()->looseNear(pos, reach, at);
        for (int i : at) out.push_back(scene()->placements[size_t(i)].refId);
    };
    loose_.pushable = [this](uint32_t ref) { return w_.pushable(ref); };
    loose_.nearby = [this] { return w_.pushCandidates(); };
    loose_.solid = [this](uint32_t ref, const float player[3], float room) {
        const int i = looseAt(ref);
        return i < 0 || collision()->settle(*scene(), i, player, room);
    };
}

void VrPlayer::objectMoved(uint32_t ref) {
    if (!scene() || !collision()) return;
    looseScene();
    if (!loose_.grabbable(ref) || loose_.moving(ref)) return;
    collision()->setEnabled(looseAt(ref), false);
    loose_.settleLater(ref);
}

bool VrPlayer::doorMoving(uint32_t ref) const {
    const CellScene* sc = scene();
    if (!sc) return false;
    for (const Door& d : sc->doors)
        if (d.refId == ref)
            return std::any_of(swings_.begin(), swings_.end(), [&](const Swing& s) { return s.placement == d.placement; });
    return false;
}

void VrPlayer::head(float o[3]) const {  // stageToWorld: adelante es -Z
    const float c = std::cos(yaw_), s = std::sin(yaw_), x = headX_, y = -headZ_;
    o[0] = player_[0] + c * x - s * y;
    o[1] = player_[1] + s * x + c * y;
    o[2] = player_[2];
}

// aimedDoor (main.cpp) y GameVr::aimedUsable, y entre los dos el más cercano
uint32_t VrPlayer::aim(int* door) const {
    *door = -1;
    const CellScene* sc = scene();
    float eye[3];
    head(eye);
    const float yaw = yaw_ + headYaw_, fx = -std::sin(yaw), fy = std::cos(yaw);
    float bestCos = std::cos(0.6f);
    for (size_t i = 0; sc && i < sc->doors.size(); ++i) {
        const Door& d = sc->doors[i];
        const float* c = d.placement >= 0 ? sc->placements[size_t(d.placement)].center : d.pos;
        const float vx = c[0] - eye[0], vy = c[1] - eye[1], vz = c[2] - eye[2], dist = std::hypot(vx, vy);
        const float radius = d.placement >= 0 ? sc->placements[size_t(d.placement)].radius : 0.0f;
        if (dist > std::max(160.0f, std::min(radius * 0.7f, 450.0f)) || vz < -100 || vz > std::max(250.0f, std::min(radius, 450.0f))) continue;
        const float k = dist < 1 ? 1.0f : (vx * fx + vy * fy) / dist;
        if (k > bestCos) bestCos = k, *door = int(i);
    }
    uint32_t best = 0;
    if (w_.activationEnabled()) {
        std::vector<uint32_t> all = w_.usables();
        for (uint32_t id : w_.actorsInPlayerCell())
            if (w_.enabled(id) && !w_.isCreature(id) && !w_.hostile(id, kPlayer) && !w_.combatHooks().isDead(id)) all.push_back(id);
        bestCos = std::cos(0.5f);
        for (uint32_t id : all) {
            float p[3];
            if (!w_.refPos(id, p)) continue;
            const float vx = p[0] - eye[0], vy = p[1] - eye[1], vz = p[2] - eye[2], dist = std::hypot(vx, vy);
            if (dist > 110 || vz < -80 || vz > 150) continue;
            const float k = dist < 1 ? 1.0f : (vx * fx + vy * fy) / dist;
            if (k > bestCos) bestCos = k, best = id;
        }
    }
    if (*door >= 0 && best) {
        const Door& d = sc->doors[size_t(*door)];
        const float* c = d.placement >= 0 ? sc->placements[size_t(d.placement)].center : d.pos;
        float u[3];
        w_.refPos(best, u);
        if (std::hypot(u[0] - eye[0], u[1] - eye[1]) < std::hypot(c[0] - eye[0], c[1] - eye[1])) *door = -1;
        else best = 0;
    }
    if (*door < 0 && !best && w_.activationEnabled()) {
        const float up[3] = {eye[0], eye[1], eye[2] + 112}, dir[3] = {fx * 0.97f, fy * 0.97f, -0.24f};
        best = w_.usableAhead(up, dir);
    }
    return best;
}

// Gira con el stick derecho, alrededor de la cabeza
void VrPlayer::turnTo(const float to[3]) {
    float h[3], after[3];
    head(h);
    const float want = std::atan2(-(to[0] - h[0]), to[1] - h[1]) - headYaw_;
    const float d = std::remainder(want - yaw_, 6.2831853f);
    yaw_ += std::clamp(d, -4 * dt_, 4 * dt_);
    head(after);
    player_[0] += h[0] - after[0], player_[1] += h[1] - after[1];
}

bool VrPlayer::walkTo(const float to[3], float stop) {
    float h[3];
    head(h);
    if (std::hypot(to[0] - h[0], to[1] - h[1]) <= stop) return true;
    const std::vector<uint32_t> cells{w_.refCell(kPlayer)};
    if (path_.empty() || t_ - pathAt_ > 2) {
        bool complete;
        path_.clear();
        pathAt_ = t_;
        const NavWorld::Spot a = nav_.locate(cells, h), b = nav_.locate(cells, to);
        if (a && b) nav_.path(a, b, path_, complete);
        if (path_.empty()) path_.push_back(b ? b.p : a.p);
    }
    while (path_.size() > 1 && std::hypot(path_[0][0] - h[0], path_[0][1] - h[1]) < 12) path_.erase(path_.begin());
    const float dx = path_[0][0] - h[0], dy = path_[0][1] - h[1], d = std::hypot(dx, dy);
    if (d < 2 && path_.size() == 1) return std::hypot(to[0] - h[0], to[1] - h[1]) <= stop + 40;
    const float ahead[3] = {path_[0][0], path_[0][1], h[2]};
    turnTo(ahead);
    if (d > 1) stick_[0] = dx / d, stick_[1] = dy / d;
    // Enganchado en una esquina: un paso a un lado, y a la siguiente al otro, como haría cualquiera
    if (std::hypot(h[0] - stuck_[0], h[1] - stuck_[1]) > 30) stuck_[0] = h[0], stuck_[1] = h[1], stuck_[2] = t_;
    if (t_ - stuck_[2] > 1) {
        const int n = int(t_ - stuck_[2]);
        const float turn = (n & 1 ? 1.2f : -1.2f) * (1 + float(n % 8) / 8), x = stick_[0], y = stick_[1];
        stick_[0] = x * std::cos(turn) - y * std::sin(turn), stick_[1] = x * std::sin(turn) + y * std::cos(turn);
    }
    // Una puerta cerrada por delante
    int door;
    aim(&door);
    if (door >= 0 && !scene()->doors[size_t(door)].open && !scene()->doors[size_t(door)].teleport && t_ - lastPress_ > 1.5f) {
        const Door& dr = scene()->doors[size_t(door)];
        const float* c = dr.placement >= 0 ? scene()->placements[size_t(dr.placement)].center : dr.pos;
        if (std::hypot(c[0] - h[0], c[1] - h[1]) < 110) a_ = true;
    }
    return false;
}

void VrPlayer::step() {
    if (done()) return;
    const std::vector<std::string>& s = steps_[at_];
    const std::string& c = s[0];
    auto arg = [&](size_t i) { return i < s.size() ? s[i] : std::string(); };
    auto num = [&](size_t i, float d) { return i < s.size() ? float(std::atof(s[i].c_str())) : d; };
    if (began_ < 0) {
        began_ = t_;
        std::string all;
        for (const std::string& x : s) all += " " + x;
        say("paso:" + all);
        path_.clear();
        got_ = 0, ignored_ = 0;
    }
    const float spent = t_ - began_;
    float to[3] = {0, 0, player_[2]};
    if (c == "andar" || c == "usar" || c == "mirar") {
        const uint32_t ref = find(arg(1));
        if (const size_t k = arg(1).find(','); k != std::string::npos) to[0] = float(std::atof(arg(1).c_str())), to[1] = float(std::atof(arg(1).c_str() + k + 1));
        else if (!w_.refPos(ref, to)) return fail("no está " + arg(1)), next();
        if (c == "mirar") {
            turnTo(to);
            if (spent > 1) next();
        } else if (c == "andar") {
            if (walkTo(to, num(2, 40))) next();
            else if (spent > 90) fail("no llega a " + arg(1)), next();
        } else {
            float h[3];
            head(h);
            if (got_ == ref) {
                if (ignored_) say(std::to_string(ignored_) + " pulsaciones sin respuesta en " + std::to_string(int(spent)) + " s");
                return next();
            }
            if (std::hypot(to[0] - h[0], to[1] - h[1]) > 85) walkTo(to, 80);
            else turnTo(to);
            int door;
            const uint32_t now = aim(&door);
            if ((now == ref || (door >= 0 && scene()->doors[size_t(door)].refId == ref)) && t_ - lastPress_ > 1.5f && !useTaken_) a_ = true;
            else if (spent > 40) fail("no puede activar " + arg(1) + "; delante tiene " + (now ? w_.editorIdOf(now) : "nada") + "; " + std::to_string(ignored_) + " pulsaciones sin respuesta"), next();
        }
    } else if (c == "pulsar") a_ = true, next();
    else if (c == "esperar") { if (spent >= num(1, 1)) next(); }
    else if (c == "etapa") {
        const Quest* q = db_.questByEdid(arg(1));
        if (!q || w_.quests().stageDone(q->formId, uint16_t(num(2, 0)))) next();
        else if (spent > num(3, 300)) fail("no llega a " + arg(1) + " " + arg(2)), next();
    } else if (c == "sentado" || c == "depie") {
        if (w_.playerSitting() != (c == "sentado") || sitting_ != (c == "sentado")) return fail(c == "sentado" ? "no está sentado" : "sigue sentado");
        say(c == "sentado" ? "sigue sentado" : "está de pie"), next();
    } else if (c == "levantar") {
        if (!sitting_ && spent > 0) next();
        else if (spent > 0.3f) pushUntil_ = t_ + 0.05f;
        if (spent > 60) fail("no se levanta"), next();
    } else if (c == "empujar") pushUntil_ = t_ + num(1, 1), next();
    else if (c == "cabeza") headX_ = num(1, 0) * kUnits, headZ_ = num(2, 0) * kUnits, headYaw_ = num(3, 0) / 57.2958f, next();
    else if (c == "pegar") { for (int i = 0; i < int(num(2, 1)); ++i) w_.actorHit(find(arg(1)), kPlayer, 0); next(); }
    else if (c == "noquear" || c == "pelear") {
        const uint32_t ref = find(arg(1));
        float h[3];
        head(h);
        w_.refPos(ref, to);
        const bool near = std::hypot(to[0] - h[0], to[1] - h[1]) < 70;
        if (!near) walkTo(to, 55);
        punch_ = near ? ref : 0;
        if (c == "pelear" && spent > num(2, 10)) punch_ = 0, next();
        else if (down && down(ref)) punch_ = 0, say(arg(1) + " cae"), next();
        else if (spent > 60) fail("no tumba a " + arg(1));
    }
    else if (c == "disparar" && (arg(1).empty() || arg(1) == "no")) defend_ = arg(1).empty(), next();
    else if (c == "disparar") {
        const uint32_t ref = find(arg(1));
        aim_ = ref, gunZ_ = num(3, 110), aimZ_ = num(4, 6);
        // Hay bidones que, al estallar, su guion se los lleva lejos en vez de quitarlos
        float now[3];
        if (w_.refPos(ref, now)) {
            if (spent <= 0) std::memcpy(aimFrom_, now, sizeof now);
            if (std::hypot(now[0] - aimFrom_[0], now[1] - aimFrom_[1]) > 800) return aim_ = 0, say(arg(1) + " se va de su sitio"), next();
        }
        if (!w_.enabled(ref) || w_.combatHooks().isDead(ref)) aim_ = 0, say(arg(1) + (w_.enabled(ref) ? " muere" : " desaparece")), next();
        else if (spent > num(2, 30)) aim_ = 0, fail("no acaba con " + arg(1)), next();
    } else if (c == "equipar") {
        if (!cs_ || !cs_->useItem(find(arg(1)))) fail("no se pone " + arg(1));
        next();
    } else if (c == "hasta") {
        const size_t dot = arg(1).find('.');
        const uint32_t owner = find(arg(1).substr(0, dot));
        uint32_t index = 0;
        const bool known = dot != std::string::npos && variable(owner, arg(1).substr(dot + 1), index);
        if (!known) fail("no hay " + arg(1)), next();
        else if (w_.quests().getRemoteVar(owner, index) >= num(2, 1)) next();
        else if (spent > num(3, 120)) fail(arg(1) + " vale " + std::to_string(int(w_.quests().getRemoteVar(owner, index)))), next();
    } else if (c == "cerca") {
        float h[3];
        head(h);
        w_.refPos(find(arg(1)), to);
        if (std::hypot(to[0] - h[0], to[1] - h[1]) < num(2, 200)) next();
        else if (spent > num(3, 120)) fail(arg(1) + " no llega"), next();
    }
    else if (c == "machacar") mashUntil_ = num(1, 0) > 0 ? t_ + num(1, 0) : -1, next();
    else if (c == "elige") {
        std::string all;
        for (size_t i = 1; i < s.size(); ++i) all += (i > 1 ? " " : "") + s[i];
        if (all.empty()) prefer_.clear();
        else prefer_.push_back(low(all));
        next();
    } else if (c == "opcion") option_ = int(num(1, -1)), next();
    else if (c == "guardar") {
        if (!w_.canSave()) { if (spent > 30) fail("no se puede guardar"), next(); return; }
        const std::vector<uint8_t> b = w_.saveGame();
        if (FILE* f = std::fopen(arg(1).c_str(), "wb")) std::fwrite(b.data(), 1, b.size(), f), std::fclose(f);
        next();
    } else if (c == "cargar") {
        std::vector<uint8_t> b;
        if (FILE* f = std::fopen(arg(1).c_str(), "rb")) {
            uint8_t buf[65536];
            while (size_t n = std::fread(buf, 1, sizeof buf, f)) b.insert(b.end(), buf, buf + n);
            std::fclose(f);
        }
        std::string why;
        if (!w_.loadGame(b, &why)) fail("no carga: " + why);
        next();
    } else if (c == "habilidades") {
        std::stringstream l(arg(1));
        want_.clear();
        for (std::string x; std::getline(l, x, ',');) std::replace(x.begin(), x.end(), '_', ' '), want_.push_back(low(x));
        next();
    } else if (c == "cuando") {
        When w;
        const size_t k = arg(1).find(':');
        w.what = arg(1).substr(0, k);
        if (k != std::string::npos) w.n = std::atoi(arg(1).c_str() + k + 1);
        for (size_t i = 2; i < s.size(); ++i) w.keys += s[i];
        whens_.push_back(w);
        next();
    } else if (c == "pipboy") say(w_.openPipBoy() ? "abre el Pip-Boy" : "el Pip-Boy no se abre"), next();
    else if (c == "capas") layers(), next();
    else if (c == "recto") {  // x,y [s]: con el stick hacia ahí, sin malla de navegación
        float h[3];
        head(h);
        if (std::sscanf(arg(1).c_str(), "%f,%f", &to[0], &to[1]) != 2) return fail("recto x,y"), next();
        const float dx = to[0] - h[0], dy = to[1] - h[1], d = std::hypot(dx, dy);
        if (d < 12 || spent > num(2, 5)) say("recto: se queda a " + std::to_string(int(d))), next();
        else turnTo(to), stick_[0] = dx / d, stick_[1] = dy / d;
    }
    else if (c == "quitar") {  // le quita la colisión, para seguir probando más allá de un estorbo
        const uint32_t ref = find(arg(1));
        int n = 0;
        for (size_t i = 0; scene() && i < scene()->placements.size(); ++i)
            if (scene()->placements[i].refId == ref) collision()->setEnabled(int(i), false), ++n;
        if (!n) fail("no está " + arg(1));
        next();
    }
    else if (c == "cazar") {  // va a por cada uno hasta que no quede ninguno en pie
        uint32_t left = 0;
        if (int(spent / 10) != int((spent - dt_) / 10))
            for (size_t i = 1; i < s.size(); ++i)
                if (const uint32_t ref = find(s[i]); ref && w_.enabled(ref) && !w_.combatHooks().isDead(ref) && w_.refPos(ref, to))
                    say("  queda " + s[i] + " en (" + std::to_string(int(to[0])) + ", " + std::to_string(int(to[1])) + ", " + std::to_string(int(to[2])) + ")");
        for (size_t i = 1; i < s.size() && !left; ++i)
            if (const uint32_t ref = find(s[i]); ref && w_.enabled(ref) && !w_.combatHooks().isDead(ref)) left = ref;
        if (!left) next();
        else if (spent > 90) fail("no acaba con " + w_.editorIdOf(left) + (w_.refPos(left, to) ? " en (" + std::to_string(int(to[0])) + ", " + std::to_string(int(to[1])) + ", " + std::to_string(int(to[2])) + ")" : "")), next();
        else if (w_.refPos(left, to)) walkTo(to, 150);
    }
    else if (c == "vigilar") {  // sin moverse, dónde está cada uno cada 5 s
        if (int(spent / 5) != int((spent - dt_) / 5))
            for (size_t i = 2; i < s.size(); ++i)
                if (const uint32_t ref = find(s[i]); ref && w_.enabled(ref) && w_.refPos(ref, to)) {
                    float h[3];
                    head(h);
                    say("  " + s[i] + (w_.combatHooks().isDead(ref) ? " muerto" : "") + " en (" + std::to_string(int(to[0])) + ", " + std::to_string(int(to[1])) + ", " + std::to_string(int(to[2])) + ") a " + std::to_string(int(std::hypot(to[0] - h[0], to[1] - h[1]))));
                }
        if (spent > num(1, 60)) next();
    }
    else if (c == "experto") {  // puntería de quien llega aquí con la partida avanzada
        if (cs_) cs_->setAV(QuestRuntime::kPlayerRef, av::SmallGuns, 100), cs_->setAV(QuestRuntime::kPlayerRef, av::Perception, 10);
        next();
    }
    else if (c == "poner") {  // x,y,z: aparece ahí
        if (std::sscanf(arg(1).c_str(), "%f,%f,%f", &to[0], &to[1], &to[2]) != 3) fail("poner x,y,z");
        w_.setPlayerPos(to, w_.playerYaw()), moved(to, w_.playerYaw()), next();
    }
    else if (c == "fin") over_ = true, next();
    else fail("paso desconocido " + c), next();
}

void VrPlayer::setCharacter(CharacterSystem* c) {
    cs_ = c;
    c->holdWorld = [this](const std::function<bool(std::function<void()>)>& open) { return w_.holdMenu(open); };
    c->saves.save = [this](const std::string&) { saveAsked_ = true; };
    c->saves.load = [this](const std::string&) { loadAsked_ = true; };
    c->saves.list = [this] {
        std::vector<std::pair<std::string, std::string>> l;
        for (size_t i = slots_.size(); i-- > 0;) l.push_back({std::to_string(i), "SAVE " + std::to_string(i)});
        return l;
    };
}

bool VrPlayer::drives() const {
    const auto k = cs_ ? cs_->menus().kind() : CharacterMenus::kNone;
    return k == CharacterMenus::kTags || k == CharacterMenus::kPause || k == CharacterMenus::kPipBoy || k == CharacterMenus::kWait;
}

void VrPlayer::checkSkills() {
    std::string all;
    size_t good = 0;
    const std::set<int> tags = cs_->player().tags();
    for (int a : tags) {
        const std::string n = cs_->statsDb().name(a);
        all += " " + n + ",";
        good += std::count(want_.begin(), want_.end(), low(n));
    }
    say("habilidades:" + all);
    if (tags.size() != 3 || good != want_.size()) fail("no son las tres habilidades elegidas");
}

std::string VrPlayer::menuId() const {
    if (!w_.menuOpen() || w_.menu().buttons.empty()) return "";
    std::string s = w_.menu().title;
    for (const std::string& b : w_.menu().buttons) s += "|" + b;
    return s;
}

void VrPlayer::watch() {
    const Quest* q = db_.questByEdid("CG03");
    auto stage = [&](int n) { return q && w_.quests().stageDone(q->formId, uint16_t(n)); };
    const std::string id = menuId();
    if (id != shown_) {
        shown_ = id;
        selected_ = 0;
        if (!id.empty()) {
            press_.select = true;
            if (w_.menu().title.rfind("G.O.A.T. Question", 0) == 0 && stage(60) && !stage(70)) ++asked_;
        }
    }
    const bool sys = cs_->menus().open();
    if (sys && cs_->menus().kind() == CharacterMenus::kPipBoy && !w_.hookMenuOpen()) {
        fail("el Pip-Boy se abre sin que el juego deje, y el mundo sigue detrás");
        cs_->closeMenu();
    }
    if (!keys_.empty() || key_) return;
    if (guard_ && !sys) {
        guard_ = false;
        if (menuId() != heldMenu_) fail("al cerrar la pausa se ha contestado la pregunta de detrás");
        else if (selected_ != heldSelected_) fail("el stick de la pausa ha movido la respuesta de detrás");
    }
    for (When& w : whens_) {
        if (w.done) continue;
        const bool asking = !id.empty() && !w_.hookMenuOpen();
        bool now = false;
        if (w.what == "pregunta") now = asking && asked_ == w.n;
        else if (w.what == "tras") now = asked_ == w.n && !asking;
        else if (w.what == "sentado") now = sitting_;
        else if (w.what == "etapa") now = stage(w.n) && !sys;
        else if (w.what == "habilidades") now = cs_->menus().kind() == CharacterMenus::kTags;
        else return w.done = true, fail("no hay momento " + w.what);
        if (!now) { w.since = -1; continue; }
        if (w.since < 0) w.since = t_;
        if (t_ - w.since < (w.what == "tras" || w.what == "etapa" ? 1 : 0.5f)) continue;
        w.done = true;
        keys_ = w.keys;
        say("en " + w.what + " " + std::to_string(w.n) + " pulsa " + w.keys);
        if (asking) guard_ = true, heldMenu_ = id, heldSelected_ = selected_;
        return;
    }
}

// Con el stick y A: primero quita las que sobran, luego pone las que faltan, y DONE
void VrPlayer::pickSkills() {
    const MenuScreen s = cs_->menus().screen();
    size_t marked = 0;
    for (const MenuLine& l : s.lines) marked += l.mark;
    int go = int(s.lines.size()) - 1;
    for (int pass = 0; pass < 2; ++pass)
        for (size_t i = 0; i + 1 < s.lines.size() && go == int(s.lines.size()) - 1; ++i) {
            const MenuLine& l = s.lines[i];
            const bool asked = std::count(want_.begin(), want_.end(), low(l.text)) != 0;
            if (pass == 0 ? l.mark && !want_.empty() && !asked : !l.mark && marked < 3 && (want_.empty() || asked)) go = int(i);
        }
    keys_ = s.selected < go ? "d" : s.selected > go ? "u" : "A";
    if (keys_ == "A") say("SKILLS: A en " + s.lines[size_t(go)].text + (s.lines[size_t(go)].mark ? " (quita)" : ""));
}

// Cada pulsación dura un fotograma y se suelta 0,2 s
void VrPlayer::buttons() {
    const bool tags = cs_->menus().kind() == CharacterMenus::kTags;
    if (tags && !cs_->menus().floats()) fail("las habilidades se abren en la muñeca, donde no se ven");
    if (key_) key_ = 0, keyAt_ = t_ + 0.2f;
    else if (t_ >= keyAt_) {
        if (keys_.empty() && tags && std::none_of(whens_.begin(), whens_.end(), [](const When& w) { return w.what == "habilidades" && !w.done; })) pickSkills();
        if (!keys_.empty()) {
            key_ = keys_[0];
            keys_.erase(0, 1);
            if (key_ == '.') key_ = 0, keyAt_ = t_ + 1;
        }
    }
    if (key_ == 'A') a_ = true;
}

void VrPlayer::saves() {
    if (loadAsked_) {
        loadAsked_ = saveAsked_ = guard_ = false;
        std::string why;
        if (slots_.empty() || !w_.loadGame(slots_.back(), &why)) return fail("no carga: " + why);
        say("partida cargada desde la pausa");
        shown_.clear();
        path_.clear();
    } else if (saveAsked_ && w_.canSave()) {
        saveAsked_ = false;
        slots_.push_back(w_.saveGame());
        say("partida guardada desde la pausa");
    }
}

// Un segundo para leer, el stick hasta la opción y A
void VrPlayer::pressMenu() {
    if (menuSince_ < 0) menuSince_ = t_;
    if (t_ - menuSince_ < 1) return;
    const MessageBox& m = w_.menu();
    int b = -1;
    for (const std::string& p : prefer_)
        for (size_t i = 0; b < 0 && i < m.buttons.size(); ++i)
            if (low(m.buttons[i]).find(p) != std::string::npos) b = int(i);
    if (b < 0 && m.kind == MessageBox::kDialogue) {
        b = int(m.buttons.size()) - 1;
        for (size_t i = 0; i < m.buttons.size(); ++i)
            if (!chosen_.count(m.title + "|" + m.buttons[i])) { b = int(i); break; }
    }
    if (b < 0) b = std::clamp(option_, 0, int(m.buttons.size()) - 1);
    chosen_.insert(m.title + "|" + m.buttons[size_t(b)]);
    say("elige \"" + m.buttons[size_t(b)] + "\"");
    w_.pressButton(b);
    useTaken_ = true;
    menuSince_ = -1;
}

// Todo lo que hay debajo (o encima) de la cabeza en vertical, con su referencia: qué sujeta al jugador
void VrPlayer::layers() const {
    const CollisionWorld* cw = collision();
    const CellScene* sc = scene();
    if (!cw || !sc) return say("sin colisión");
    float h[3], o[3], g;
    head(h);
    say("pies en (" + std::to_string(int(h[0])) + ", " + std::to_string(int(h[1])) + ", " + std::to_string(int(h[2])) + "), mandos " +
        (w_.controlsEnabled() ? "sí" : "no") + ", pelear " + (w_.fightingEnabled() ? "sí" : "no") + ", usar " + (w_.activationEnabled() ? "sí" : "no"));
    const float dir[3] = {0, 0, -1};
    for (float z = h[2] + 200; z > h[2] - 1200;) {
        o[0] = h[0], o[1] = h[1], o[2] = z;
        CollisionWorld::RayHit hit;
        if (!cw->raycast(o, dir, z - h[2] + 1200, hit)) break;
        z -= hit.t;
        char line[256];
        const Placement* p = hit.placement >= 0 ? &sc->placements[size_t(hit.placement)] : nullptr;
        std::snprintf(line, sizeof line, "   z %.0f%s %08X %s", z, hit.behind ? " (por detrás)" : "", p ? p->refId : 0, p ? sc->modelKeys[size_t(p->model)].c_str() : "?");
        say(line);
        z -= 1;
    }
    // Lo que se pinta ahí y la colisión se salta, o no
    for (size_t i = 0; i < sc->placements.size(); ++i) {
        const Placement& p = sc->placements[i];
        if (p.actor || p.model < 0) continue;
        for (const NifShape& sh : sc->models[size_t(p.model)].shapes)
            for (size_t t = 0; t + 2 < sh.indices.size(); t += 3) {
                float v[3][3];
                for (int k = 0; k < 3; ++k) {
                    const float* q = &sh.positions[size_t(sh.indices[t + size_t(k)]) * 3];
                    for (int r = 0; r < 3; ++r) v[k][r] = p.m[r] * q[0] + p.m[4 + r] * q[1] + p.m[8 + r] * q[2] + p.m[12 + r];
                }
                const float d = (v[1][1] - v[2][1]) * (v[0][0] - v[2][0]) + (v[2][0] - v[1][0]) * (v[0][1] - v[2][1]);
                if (std::fabs(d) < 1e-3f) continue;
                const float a = ((v[1][1] - v[2][1]) * (h[0] - v[2][0]) + (v[2][0] - v[1][0]) * (h[1] - v[2][1])) / d;
                const float b = ((v[2][1] - v[0][1]) * (h[0] - v[2][0]) + (v[0][0] - v[2][0]) * (h[1] - v[2][1])) / d;
                if (a < 0 || b < 0 || a + b > 1) continue;
                const float z = a * v[0][2] + b * v[1][2] + (1 - a - b) * v[2][2];
                char line[320];
                std::snprintf(line, sizeof line, "   pintado z %.0f %08X %s %s%s%s%s%s", z, p.refId, sc->modelKeys[size_t(p.model)].c_str(), sh.name.c_str(),
                              p.hidden ? " OCULTO" : "", sh.unlit ? " sinluz" : "", sh.alphaBlend ? " mezcla" : "", sh.alphaTest ? " recorte" : "");
                say(line);
            }
    }
    if (cw->supportHeight(h[0], h[1], h[2] + 28, h[2] - 1200, g)) say("   sostén a " + std::to_string(int(g)));
    if (cw->hiddenFloor(h[0], h[1], h[2] + 28, h[2] - 1200, g)) say("   suelo que no se pinta a " + std::to_string(int(g)));
}

void VrPlayer::frame(float t, float dt) {
    t_ = t, dt_ = dt;
    if (!placed_) {
        float p[3];
        w_.refPos(kPlayer, p);
        const bool was = sitting_;
        moved(p, w_.playerYaw());
        sitting_ = seatPlace_ = was || w_.playerSitting();
    }
    CollisionWorld* cw = collision();
    for (size_t i = 0; cw && i < swings_.size();)
        if (t_ >= swings_[i].at) cw->setEnabled(swings_[i].placement, false), swings_.erase(swings_.begin() + long(i));
        else ++i;
    stick_[0] = stick_[1] = 0;
    a_ = false;
    if (cs_) saves(), watch(), buttons();
    const bool sys = cs_ && cs_->menus().open(), menu = w_.menuOpen();
    if (!sys && !menu) step();
    if (t_ < pushUntil_) stick_[0] = 0.7f, stick_[1] = 0.72f;
    if (t_ < mashUntil_ && (mash_ += dt) > 0.35f) a_ = true, mash_ = 0;
    // --- lo que hace updatePlayer con los mandos
    bool use = a_;
    if (!a_) useTaken_ = false;
    else if (menu || sys) useTaken_ = true;
    else if (!useTaken_ && w_.skipDialogueLine()) useTaken_ = true, say("A pasa la frase");
    if (useTaken_) use = false;
    if (menu && !sys && keys_.empty() && !key_ && !guard_) pressMenu();
    else menuSince_ = -1;
    bool move = !(menu || sys || (!w_.controlsEnabled() && w_.inCharGen()));
    const float mag = std::hypot(stick_[0], stick_[1]);
    if (sitting_) {
        if (!move) standArmed_ = false, standHold_ = 0;
        else if (mag < 0.25f) standArmed_ = true, standHold_ = 0;
        else if (standArmed_ && mag > 0.7f) standHold_ += dt;
        else standHold_ = 0;
        if (standHold_ < 0.5f) move = false;
    }
    const float speed = 250.0f, dx = move ? stick_[0] * speed * dt : 0, dy = move ? stick_[1] * speed * dt : 0;
    if (sitting_ && (dx != 0 || dy != 0)) sitting_ = false, w_.standUp(), say("se levanta con el stick");
    float h[3];
    if (headToPlayer_) yaw_ -= headYaw_;
    head(h);
    if (headToPlayer_) {
        player_[0] -= h[0] - player_[0], player_[1] -= h[1] - player_[1];
        head(h);
        headToPlayer_ = false;
        if (sitting_) seatPlace_ = true;
    }
    if (sitting_ && seatPlace_) {
        player_[0] += cine_[0] - h[0], player_[1] += cine_[1] - h[1];
        head(h);
        seatPlace_ = false;
    }
    const float ox = h[0] - player_[0], oy = h[1] - player_[1];
    if (cw && !sitting_) {
        float body[3] = {h[0], h[1], player_[2]};
        const float was[3] = {body[0], body[1], body[2]};
        cw->move(body, dx, dy, velZ_, dt);
        looseScene();
        loose_.walk(dt, was, body, dx, dy);
        loose_.update(dt, LooseObjects::Hand(), -1e9f);
        player_[0] = body[0] - ox, player_[1] = body[1] - oy, player_[2] = body[2];
        // Caídas: desde dónde y hasta dónde
        if (velZ_ == 0) {
            if (falling_ && fellFrom_ - body[2] > 60)
                say("cae de z " + std::to_string(int(fellFrom_)) + " a z " + std::to_string(int(body[2])) + " en (" + std::to_string(int(body[0])) + ", " + std::to_string(int(body[1])) + ")");
            falling_ = false, fellFrom_ = body[2];
        } else if (falling_ = true; fellFrom_ - body[2] > 3000 && fellFrom_ > -1e8f) {
            fail("cae al vacío desde z " + std::to_string(int(fellFrom_)));
            fellFrom_ = -1e9f;
        }
    }
    int door;
    const uint32_t now = aim(&door);
    if (use && !useLatched_) {
        lastPress_ = t_;
        const uint32_t id = door >= 0 ? scene()->doors[size_t(door)].refId : now;
        const bool can = id && !menu && w_.activationEnabled();
        // Las que llevan a otra celda las cruza la vista (main.cpp): activarlas solo dice que no están cerradas
        const bool ok = can && (w_.activate(id) || (door >= 0 && scene()->doors[size_t(door)].teleport && w_.useTeleportDoor(id)));
        if (ok) got_ = id;
        else ++ignored_;
        say("A con " + (id ? w_.editorIdOf(id) + " (" + w_.useText(id) + ")" : std::string("nada delante")) + (ok ? "" : ": nada"));
    }
    useLatched_ = use;
    if (cs_) {
        // pipboyUpdate, en el mismo orden
        CharacterMenus& m = cs_->menus();
        if (key_ == 'B' && m.open()) m.input(MenuInput::Back);
        if (key_ == 'X' && m.open()) m.input(MenuInput::NextTab);
        if (key_ == 'Y') {
            if (m.open()) m.input(MenuInput::Alt);
            else if (cs_->pipBoyAvailable() && !askPipBoy(&w_)) cs_->open(GameMenu::kPipboy, 0, nullptr);
        }
        if (key_ == 'M') {
            if (m.kind() == CharacterMenus::kPause) m.input(MenuInput::Back);
            else say(cs_->openPauseMenu() ? "se abre la pausa" : "la pausa no se abre");
        }
        const float x = key_ == 'r' ? 1.0f : key_ == 'l' ? -1.0f : 0, y = key_ == 'u' ? 1.0f : key_ == 'd' ? -1.0f : 0;
        if (m.open()) {
            if (y != 0) m.input(y > 0 ? MenuInput::Up : MenuInput::Down);
            if (x != 0) m.input(x > 0 ? MenuInput::Right : MenuInput::Left);
            if (key_ == 'A' && !acceptLatched_) m.input(MenuInput::Accept);
            acceptLatched_ = key_ == 'A';
        } else acceptLatched_ = true;
        // GameVr::update: el menú del mundo
        const MenuButtons::Press p = press_.read(w_, x, y, a_);
        const int n = int(w_.menu().buttons.size());
        if (p.move && n) selected_ = (selected_ + (p.move > 0 ? 1 : n - 1)) % n;
        if (p.accept) w_.pressButton(selected_);
    }
    // GameVr::update
    head(h);
    w_.setPlayerPos(h, -yaw_);
}

}  // namespace f3
