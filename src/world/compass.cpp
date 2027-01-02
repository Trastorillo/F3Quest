#include "world/compass.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "data/bsa.h"
#include "data/charset.h"
#include "world/cell.h"
#include "world/character.h"
#include "world/combat.h"
#include "world/game_world.h"

namespace f3 {
namespace {

constexpr float kPi = 3.14159265f;
constexpr float kLook = 0.5f;     // segundos entre dos vistazos a los sitios y objetivos
constexpr size_t kMaxActors = 10; // los más cercanos. En el juego también hay un tope, de valor desconocido
constexpr uint32_t kPipBoyItem = 0x15038;

// Sitios que en el juego pone el programa, no el XML: alto de los grupos de iconos y medio ancho por donde se mueven
constexpr float kIconsY = 30, kActorsY = 10, kHalf = 137;
// La salud: el menú solo trae las piezas (plantillas de hudtemplates.xml), y el programa las coloca. La tira de la brújula
// empieza en y 65, y el triángulo del corchete en 52: las letras y las rayitas van encima de los dos. La del enemigo, como en V.A.T.S. (vats_view.cpp)
constexpr float kHpX = 24, kHpMeterX = 68, kHpY = 31, kTickH = 20;
constexpr int kHpTicks = 36, kFoeTicks = 41;
constexpr float kFoeW = 356, kFoeH = 92, kFoeMeterX = 14, kFoeMeterY = 12, kFoeBracketX = -7, kFoeBracketY = 26, kFoeNameY = 62;
constexpr int kWordsH = 64, kFont = 7;  // renglón del atlas para cada texto, y la letra de esas plantillas
constexpr float kFadeFrom = 0.8f;  // desde aquí hasta el borde derecho se apagan

}  // namespace

const CompassInfo& Compass::update(float dt, GameWorld& w, CharacterSystem* cs, CombatWorld* combat, const float eye[3],
                                   const float look[3]) {
    wait_ -= dt;
    info_.marks.resize(std::min(still_, info_.marks.size()));
    if (wait_ <= 0) {
        wait_ = kLook;
        info_.marks.clear();
        // Como el juego: con los controles quitados (DisablePlayerControls) no está
        info_.shown = w.controlsEnabled();
        if (kCompass.needPipBoy && cs) info_.shown = info_.shown && cs->playerInventory().count(kPipBoyItem) > 0;
        info_.north = w.cellNorth();
        // A qué distancia salen los sitios: el nombre y el valor son los del motor en Oblivion; el de Fallout 3 no viene
        // en el ESM y no se ha podido confirmar
        const float reach = cs ? float(cs->gameSetting("iMapMarkerVisibleDistance", 12000)) : 12000;
        if (info_.shown) {
            for (const GameWorld::MapMarker& m : w.landmarks(reach)) {
                CompassMark k;
                k.kind = m.state == 2 ? CompassMark::kKnown : CompassMark::kPlace;
                std::memcpy(k.pos, m.pos, sizeof(k.pos));
                info_.marks.push_back(k);
            }
            CompassMark k;
            k.kind = CompassMark::kMine;
            if (w.marker(false, k.pos)) info_.marks.push_back(k);
            if (w.huntMark(false, k.pos)) info_.marks.push_back(k);  // la cacería, igual
            if (cs)
                for (const MapDot& d : cs->menus().questDots(false)) {
                    k.kind = CompassMark::kQuest;
                    k.pos[0] = d.x, k.pos[1] = d.y, k.pos[2] = 0;
                    info_.marks.push_back(k);
                }
        }
        // Los que están en otro sitio: la puerta por la que se va
        if (info_.shown)
            for (const GameWorld::Friend& f : w.friends()) {
                CompassMark k;
                k.kind = CompassMark::kFriend, k.hostile = f.down;
                if (f.here && f.space != w.playerSpace(k.pos) && w.friendAt(f, false, k.pos)) info_.marks.push_back(k);
            }
        still_ = info_.marks.size();
    }
    if (info_.shown)
        for (const GameWorld::Friend& f : w.friends()) {
            float me[3];
            if (!f.here || f.space != w.playerSpace(me)) continue;
            CompassMark k;
            k.kind = CompassMark::kFriend, k.hostile = f.down;  // en rojo, el que ha caído
            std::memcpy(k.pos, f.pos, sizeof(k.pos));
            info_.marks.push_back(k);
        }
    if (info_.shown && combat) {
        std::vector<CombatWorld::Sensed> who = combat->sensed();
        if (who.size() > kMaxActors) who.resize(kMaxActors);  // vienen del más cercano al más lejano
        for (const CombatWorld::Sensed& s : who) {
            CompassMark k;
            k.kind = CompassMark::kActor;
            std::memcpy(k.pos, s.pos, sizeof(k.pos));
            k.hostile = s.hostile;
            info_.marks.push_back(k);
        }
    }
    info_.health = -1, info_.foe = false;
    if (info_.shown && combat) {
        info_.health = std::clamp(combat->playerHealth() / std::max(1.0f, combat->playerMaxHealth()), 0.0f, 1.0f);
        CombatWorld::Watched w;
        if (eye && look && combat->watchedFoe(dt, eye, look, w)) info_.foe = true, info_.foeName = w.name, info_.foeHealth = w.health, info_.foeHostile = w.hostile;
    }
    return info_;
}

void compassToHead(float m[16], const CompassStyle& s) {
    // Paralela a la pantalla: de cara al ojo, en una esquina, las líneas se verían torcidas
    const float rad = kPi / 180, d = s.distance;
    const float unit = 2 * d * std::tan(s.width / 2 * rad) / float(CompassView::kW);
    std::memset(m, 0, 16 * sizeof(float));
    m[0] = unit, m[5] = -unit, m[10] = 1, m[15] = 1;
    m[12] = d * std::tan(s.right * rad) - unit * CompassView::kW / 2;
    m[13] = d * std::tan(s.up * rad) + unit * CompassView::kH / 2;
    m[14] = -d;
}

float CompassView::bearing(const float me[3], const float at[3], float yaw) {
    return std::remainder(std::atan2(at[0] - me[0], at[1] - me[1]) - yaw, 2 * kPi) * 180 / kPi;
}

float CompassView::heading(float yaw, float north) {
    const float h = std::remainder(yaw - north, 2 * kPi) * 180 / kPi;
    return h < 0 ? h + 360 : h;
}

bool CompassView::load(std::string* error) {
    const float white[3] = {255, 255, 255};
    MenuDoc doc(data_, MenuDoc::kW, MenuDoc::kH, white, true);
    if (!doc.load("main\\hud_main_menu.xml", error)) return false;
    MenuTile* corner = doc.find("HitPoints");
    MenuTile* bracket = doc.instance("template_left_bracket", corner);
    MenuTile* strip = doc.instance("template_compass_window", corner);
    MenuTile* icons = doc.instance("template_compass_icon_group", strip);
    MenuTile* actors = doc.instance("template_compass_npc_icon_group", strip);
    if (!bracket || !strip || !icons || !actors) {
        if (error) *error = "hud_main_menu.xml no trae la brújula";
        return false;
    }
    MenuDoc::set(icons, "y", kIconsY);
    MenuDoc::set(actors, "y", kActorsY);
    MenuTile* t[CompassMark::kKinds] = {};
    t[CompassMark::kActor] = doc.instance("compass_npc_icon", actors);
    t[CompassMark::kPlace] = doc.instance("template_compass_icon_marker", icons);
    t[CompassMark::kKnown] = doc.instance("template_compass_icon_marker", icons);
    t[CompassMark::kMine] = doc.instance("template_compass_icon_player", icons);
    t[CompassMark::kQuest] = doc.instance("template_compass_icon_quest", icons);
    // Los sitios descubiertos llevan el mismo icono relleno (lo cambia el programa)
    MenuDoc::set(t[CompassMark::kKnown], "filename", std::string("Interface\\HUD\\glow_hud_compass_landmark_discovered.dds"));
    t[CompassMark::kFriend] = doc.instance("template_compass_icon_marker", icons);
    MenuDoc::set(t[CompassMark::kFriend], "filename", std::string("Interface\\Icons\\Message Icons\\glow_message_radio_tower.dds"));  // la de su baliza en el mapa
    doc.changed();

    atlas_ = Image{};
    atlas_.width = 1024;
    int px = 0, py = 0, row = 0;
    auto place = [&](MenuTile* m, Icon& o, float gx, float gy) {
        std::string file = doc.string(m, "filename");
        const size_t a = file.find_first_not_of(" \t\r\n"), b = file.find_last_not_of(" \t\r\n");
        file = a == std::string::npos ? std::string() : file.substr(a, b - a + 1);
        std::vector<uint8_t> bytes;
        Image img;
        if (!m || !data_.read("textures\\" + file, bytes) || !decodeDds(bytes.data(), bytes.size(), img, 1024) || img.width > 1024) {
            if (error) *error = "falta " + file;
            return false;
        }
        if (px + img.width > atlas_.width) px = 0, py += row, row = 0;
        row = std::max(row, img.height);
        atlas_.height = py + row;
        atlas_.rgba.resize(size_t(atlas_.width) * size_t(atlas_.height) * 4);
        for (int y = 0; y < img.height; ++y)
            std::memcpy(&atlas_.rgba[(size_t(py + y) * 1024 + size_t(px)) * 4], &img.rgba[size_t(y) * size_t(img.width) * 4], size_t(img.width) * 4);
        o.tex = {px, py, img.width, img.height};
        px += img.width + 2;  // sin rozar al de al lado, al suavizar
        o.x = gx + doc.number(m, "x"), o.y = gy + doc.number(m, "y");
        o.w = doc.number(m, "width"), o.h = doc.number(m, "height");
        o.scaled = doc.number(m, "zoom") < 0;  // &scale;: estirado al cuadro; si no, a su tamaño y recortado por él
        return true;
    };
    if (!place(doc.instance("template_meter", corner), tick_, 0, 0) ||
        !place(doc.instance("template_enemy_health_bracket", corner), foeBracket_, 0, 0)) return false;
    if (!place(strip, strip_, 0, 0) || !place(bracket, bracket_, 0, 0)) return false;
    left_ = strip_.x;
    for (int i = 0; i < CompassMark::kKinds; ++i) {
        MenuTile* group = i == CompassMark::kActor ? actors : icons;
        if (!place(t[i], icon_[i], strip_.x + doc.number(group, "x"), strip_.y + doc.number(group, "y"))) return false;
    }
    // La antena ocupa 76 puntos en medio de un dibujo de 128, y se centra donde la punta de los demás
    Icon& f = icon_[CompassMark::kFriend];
    const Icon& like = icon_[CompassMark::kPlace];
    const float k = float(f.tex.w) / 128, size = 34;
    f.tex = {f.tex.x + int(25 * k), f.tex.y + int(26 * k), int(76 * k), int(76 * k)};
    f.x = like.x + 18 - size / 2, f.w = f.h = size, f.scaled = true;
    // Debajo de los dibujos, dos renglones de letras: el nuestro, fijo, y el nombre del enemigo
    words_ = std::make_unique<MenuDoc>(data_, 1024, kWordsH, white, true);
    words_->setTransparent(true);
    const int top = atlas_.height;
    foeRow_ = top + kWordsH, foeName_.clear(), foeText_ = {};
    atlas_.height = foeRow_ + kWordsH;
    atlas_.rgba.resize(size_t(atlas_.width) * size_t(atlas_.height) * 4);
    hp_ = write("HP", top);
    return true;
}

void CompassView::add(std::vector<CompassQuad>& out, const Icon& i, float x, float alpha, bool alt) const {
    const float w = i.scaled ? i.w : std::min(i.w, float(i.tex.w)), h = i.scaled ? i.h : std::min(i.h, float(i.tex.h));
    const float tw = i.scaled ? float(i.tex.w) : w, th = i.scaled ? float(i.tex.h) : h;
    const float W = float(atlas_.width), H = float(atlas_.height);
    out.push_back({x, i.y, w, h, float(i.tex.x) / W, float(i.tex.y) / H, (float(i.tex.x) + tw) / W, (float(i.tex.y) + th) / H, alpha, alt});
}

CompassView::Piece CompassView::write(const std::string& text, int row) {
    // Transparente, pero ya blanco: al suavizar no salen bordes negros
    std::vector<uint8_t> px(size_t(1024) * kWordsH * 4, 255);
    for (size_t i = 3; i < px.size(); i += 4) px[i] = 0;
    words_->drawText(px, kFont, 4, 16, utf8ToGameText(text));
    std::memcpy(&atlas_.rgba[size_t(row) * 1024 * 4], px.data(), px.size());
    int x0 = 1024, y0 = kWordsH, x1 = 0, y1 = 0;
    for (int y = 0; y < kWordsH; ++y)
        for (int x = 0; x < 1024; ++x)
            if (px[(size_t(y) * 1024 + size_t(x)) * 4 + 3] > 8) x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x + 1), y1 = std::max(y1, y + 1);
    return x1 > x0 ? Piece{x0, row + y0, x1 - x0, y1 - y0} : Piece{};
}

bool CompassView::setFoeName(const std::string& name) {
    if (name == foeName_ || !words_) return false;
    foeName_ = name;
    foeText_ = write(name, foeRow_);
    return true;
}

void CompassView::foeBox(float out[4]) {
    const float rad = kPi / 180, unit = 2 * std::tan(kCompass.width / 2 * rad) / float(kW), k = kFoeBar.scale;
    const float x = float(kW) / 2 - std::tan(kCompass.right * rad) / unit, y = float(kH) / 2 + (std::tan(kCompass.up * rad) - std::tan(kFoeBar.up * rad)) / unit;
    out[0] = x - kFoeW * k / 2, out[1] = y - kFoeH * k / 2, out[2] = kFoeW * k, out[3] = kFoeH * k;
}

void CompassView::healthBox(float out[4]) {
    out[0] = kHpX, out[1] = kHpY, out[2] = kHpMeterX + float(kHpTicks) * 8 - kHpX, out[3] = kTickH;
}

bool HandHealth::place(const float elbow[3], const float wrist[3], const float eye[3], float dt, float out[16]) {
    float f[3], to[3], l = 0;
    for (int i = 0; i < 3; ++i) f[i] = wrist[i] - elbow[i], l += f[i] * f[i];
    l = std::sqrt(l);
    // Encima de la mano; con los dedos hacia arriba, por encima de ellos
    float at[3];
    for (int i = 0; i < 3; ++i) at[i] = wrist[i] + (l > 1e-4f ? f[i] / l * 0.08f : 0);
    at[1] += 0.075f + 0.06f * std::max(l > 1e-4f ? f[1] / l : 0.0f, 0.0f);
    const float k = on_ ? 1 - std::exp(-std::max(dt, 0.0f) * 22) : 1;
    float jump = 0;
    for (int i = 0; i < 3; ++i) jump += (at[i] - at_[i]) * (at[i] - at_[i]);
    for (int i = 0; i < 3; ++i) at_[i] += (at[i] - at_[i]) * (jump > 0.09f ? 1 : k);
    on_ = true;
    l = 0;
    for (int i = 0; i < 3; ++i) to[i] = eye[i] - at_[i], l += to[i] * to[i];
    l = std::sqrt(l);
    const float flat = std::hypot(to[0], to[2]);
    if (l < 0.14f || flat < 0.03f) return false;
    // Nunca de lado: su horizontal es la del suelo
    const float z[3] = {to[0] / l, to[1] / l, to[2] / l}, x[3] = {to[2] / flat, 0, -to[0] / flat};
    const float y[3] = {z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
    float b[4];
    CompassView::healthBox(b);
    const float s = kWide / b[2], cx = b[0] + b[2] / 2, cy = b[1] + b[3] / 2;
    for (int i = 0; i < 3; ++i) {
        out[i] = x[i] * s, out[4 + i] = -y[i] * s, out[8 + i] = z[i];
        out[12 + i] = at_[i] - x[i] * s * cx + y[i] * s * cy;
    }
    out[3] = out[7] = out[11] = 0, out[15] = 1;
    return true;
}

void CompassView::put(std::vector<CompassQuad>& out, const Piece& p, float x, float y, float w, float h) const {
    const float W = float(atlas_.width), H = float(atlas_.height);
    if (p.w > 0) out.push_back({x, y, w, h, float(p.x) / W, float(p.y) / H, float(p.x + p.w) / W, float(p.y + p.h) / H});
}

void CompassView::meter(std::vector<CompassQuad>& out, float x, float y, float k, int most, float amount) const {
    const int n = amount > 0 ? std::max(1, int(std::lround(amount * float(most)))) : 0;
    const Piece one{tick_.tex.x, tick_.tex.y, std::min(tick_.tex.w, 8), std::min(tick_.tex.h, int(kTickH))};
    for (int i = 0; i < n; ++i) put(out, one, x + float(i * 8) * k, y, 8 * k, kTickH * k);
}

void CompassView::build(const CompassInfo& c, const float me[3], float yaw, std::vector<CompassQuad>& out) const {
    out.clear();
    if (atlas_.rgba.empty()) return;
    add(out, bracket_, bracket_.x, 1, false);
    // La tira: lo que cabe en su ventana, en dos trozos si pasa por el norte
    const float full = float(strip_.tex.w), H = float(atlas_.height), h = std::min(strip_.h, float(strip_.tex.h));
    float from = (heading(yaw, c.north) / 360 - kNorthAt) * full;
    if (from < 0) from += full;
    const float v0 = float(strip_.tex.y) / H, v1 = (float(strip_.tex.y) + h) / H;
    const float a = std::min(strip_.w, full - from);
    out.push_back({strip_.x, strip_.y, a, h, from / full, v0, (from + a) / full, v1});
    if (a < strip_.w) out.push_back({strip_.x + a, strip_.y, strip_.w - a, h, 0, v0, (strip_.w - a) / full, v1});
    // Los iconos van con la misma escala que la tira; los objetivos se quedan en el borde aunque caigan fuera
    for (int kind = CompassMark::kActor; kind < CompassMark::kKinds; ++kind)
        for (const CompassMark& m : c.marks) {
            if (m.kind != kind) continue;
            float at = kHalf + bearing(me, m.pos, yaw) / kDegrees, alpha = 1;
            if (kind == CompassMark::kQuest || kind == CompassMark::kFriend) at = std::clamp(at, 0.0f, 2 * kHalf);
            else if (at <= 0 || at >= 2 * kHalf) continue;
            else if (at > kFadeFrom * 2 * kHalf) alpha = (2 * kHalf - at) / ((1 - kFadeFrom) * 2 * kHalf);
            add(out, icon_[kind], icon_[kind].x + at + (kind == CompassMark::kActor ? 2.0f : 0.0f), alpha, m.hostile);
        }
    if (c.health >= 0) {
        const size_t first = out.size();
        put(out, hp_, kHpX, kHpY + (kTickH - float(hp_.h)) / 2, float(hp_.w), float(hp_.h));
        meter(out, kHpMeterX, kHpY, 1, kHpTicks, c.health);
        for (size_t i = first; i < out.size(); ++i) out[i].hand = true;
    }
    if (c.foe) {
        const size_t firstFoe = out.size();
        float b[4];
        foeBox(b);
        const float k = kFoeBar.scale;
        const Piece& t = foeBracket_.tex;
        const Piece art{t.x, t.y, std::min(t.w, int(foeBracket_.w)), std::min(t.h, int(foeBracket_.h))};
        put(out, art, b[0] + kFoeBracketX * k, b[1] + kFoeBracketY * k, float(art.w) * k, float(art.h) * k);
        meter(out, b[0] + kFoeMeterX * k, b[1] + kFoeMeterY * k, k, kFoeTicks, c.foeHealth);
        // Un nombre muy largo se encoge hasta caber
        const float s = foeText_.w > 0 ? std::min(k, b[2] / float(foeText_.w)) : k, w = float(foeText_.w) * s;
        put(out, foeText_, b[0] + (b[2] - w) / 2, b[1] + kFoeNameY * k, w, float(foeText_.h) * s);
        for (size_t i = firstFoe; i < out.size(); ++i) out[i].alt = c.foeHostile;
    }
}

}  // namespace f3
