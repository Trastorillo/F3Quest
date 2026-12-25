#include "world/compass.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "data/bsa.h"
#include "world/cell.h"
#include "world/character.h"
#include "world/combat.h"
#include "world/game_world.h"
#include "world/menu_tiles.h"

namespace f3 {
namespace {

constexpr float kPi = 3.14159265f;
constexpr float kLook = 0.5f;     // segundos entre dos vistazos a los sitios y objetivos
constexpr size_t kMaxActors = 10; // los más cercanos. En el juego también hay un tope, de valor desconocido
constexpr uint32_t kPipBoyItem = 0x15038;

// Sitios que en el juego pone el programa, no el XML: alto de los grupos de iconos y medio ancho por donde se mueven
constexpr float kIconsY = 30, kActorsY = 10, kHalf = 137;
constexpr float kFadeFrom = 0.8f;  // desde aquí hasta el borde derecho se apagan

}  // namespace

const CompassInfo& Compass::update(float dt, GameWorld& w, CharacterSystem* cs, const CombatWorld* combat) {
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
            if (cs)
                for (const MapDot& d : cs->menus().questDots(false)) {
                    k.kind = CompassMark::kQuest;
                    k.pos[0] = d.x, k.pos[1] = d.y, k.pos[2] = 0;
                    info_.marks.push_back(k);
                }
        }
        // Él en otro sitio: la puerta por la que se va
        if (const GameWorld::Friend* f = info_.shown ? w.companion() : nullptr) {
            CompassMark k;
            k.kind = CompassMark::kFriend;
            if (f->space != w.playerSpace(k.pos) && w.friendAt(*f, false, k.pos)) info_.marks.push_back(k);
        }
        still_ = info_.marks.size();
    }
    if (const GameWorld::Friend* f = info_.shown ? w.companion() : nullptr) {
        float me[3];
        if (f->space == w.playerSpace(me)) {
            CompassMark k;
            k.kind = CompassMark::kFriend;
            std::memcpy(k.pos, f->pos, sizeof(k.pos));
            info_.marks.push_back(k);
        }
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
        px += img.width;
        o.x = gx + doc.number(m, "x"), o.y = gy + doc.number(m, "y");
        o.w = doc.number(m, "width"), o.h = doc.number(m, "height");
        o.scaled = doc.number(m, "zoom") < 0;  // &scale;: estirado al cuadro; si no, a su tamaño y recortado por él
        return true;
    };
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
    return true;
}

void CompassView::add(std::vector<CompassQuad>& out, const Icon& i, float x, float alpha, bool alt) const {
    const float w = i.scaled ? i.w : std::min(i.w, float(i.tex.w)), h = i.scaled ? i.h : std::min(i.h, float(i.tex.h));
    const float tw = i.scaled ? float(i.tex.w) : w, th = i.scaled ? float(i.tex.h) : h;
    const float W = float(atlas_.width), H = float(atlas_.height);
    out.push_back({x, i.y, w, h, float(i.tex.x) / W, float(i.tex.y) / H, (float(i.tex.x) + tw) / W, (float(i.tex.y) + th) / H, alpha, alt});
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
}

}  // namespace f3
