#include "world/vats_view.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "world/actor.h"

namespace f3 {
namespace {

// Rótulos del programa: van en el ejecutable, no en los datos
std::string labelOf(const std::string& n) {
    if (n == "sVatsSelect") return "Select";
    if (n == "sAccept") return "Accept";
    if (n == "sReturn") return "Return";
    if (n == "sVatsBodyPart") return "Body Part";
    if (n == "sVatsTarget") return "Target";
    return {};
}

void put(MenuTile* t, const char* trait, float v) { MenuDoc::set(t, trait, v); }
void put(MenuTile* t, const char* trait, const std::string& v) { MenuDoc::set(t, trait, v); }

constexpr float kPerPixel = VatsView::kSpan / VatsView::kW;
constexpr float kMaxDepth = 0.3f;  // una criatura larga vista de frente se aplasta hasta aquí

}  // namespace

bool VatsModel::build(const CombatWorld& w, const CombatWorld::VatsTarget& t, const float eye[3]) {
    verts.clear(), indices.clear(), parts.clear();
    depth = 0;
    CombatWorld::VatsBody body;
    if (!w.vatsBody(t.ref, body)) return false;
    const NifModel& skel = *body.rig->skeleton;
    const NifModel& model = *body.model;
    // A qué parte pertenece cada hueso: la del primero, subiendo, que sea el de una parte
    std::vector<float> limbOf(skel.nodes.size(), float(kLimbTorso));
    if (body.parts)
        for (size_t i = 0; i < skel.nodes.size(); ++i) {
            bool found = false;
            for (int a = int(i); a >= 0 && !found; a = skel.nodes[size_t(a)].parent)
                for (const BodyPartDef& bp : body.parts->parts)
                    if (bp.limb != kLimbWeapon && bp.limb != kLimbBrain && bp.node == skel.nodes[size_t(a)].name) {
                        limbOf[i] = float(bp.limb), found = true;
                        break;
                    }
        }
    // La vista del jugador: derecha, arriba y hacia él. Muy de arriba o de abajo no se inclina más de 35 grados
    float back[3] = {eye[0] - body.center[0], eye[1] - body.center[1], eye[2] - body.center[2]};
    const float flat = std::max(1.0f, std::hypot(back[0], back[1]));
    back[2] = std::clamp(back[2], -0.7f * flat, 0.7f * flat);
    const float bl = std::sqrt(flat * flat + back[2] * back[2]);
    for (float& v : back) v /= bl;
    const float rl = std::max(1e-3f, std::hypot(back[0], back[1]));
    const float right[3] = {-back[1] / rl, back[0] / rl, 0};
    const float up[3] = {back[1] * right[2] - back[2] * right[1], back[2] * right[0] - back[0] * right[2],
                         back[0] * right[1] - back[1] * right[0]};
    const float* m = body.place;
    auto turn = [&](const float d[3], float o[3]) {
        o[0] = d[0] * right[0] + d[1] * right[1] + d[2] * right[2];
        o[1] = d[0] * up[0] + d[1] * up[1] + d[2] * up[2];
        o[2] = d[0] * back[0] + d[1] * back[1] + d[2] * back[2];
    };
    auto view = [&](const float p[3], float o[3]) {
        float d[3];
        for (int r = 0; r < 3; ++r) d[r] = m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r] - body.center[r];
        turn(d, o);
    };
    auto viewDir = [&](const float n[3], float o[3]) {
        float d[3];
        for (int r = 0; r < 3; ++r) d[r] = m[r] * n[0] + m[4 + r] * n[1] + m[8 + r] * n[2];
        turn(d, o);
    };
    std::vector<NifXform> pal;
    for (const NifShape& sh : model.shapes) {
        // Lo que brilla o se transparenta no es cuerpo
        if (sh.positions.empty() || sh.indices.empty() || sh.startsHidden || sh.unlit || (sh.alphaBlend && !sh.alphaTest)) continue;
        const uint32_t first = uint32_t(verts.size());
        const size_t nv = sh.positions.size() / 3;
        const bool skinned = sh.skinned && sh.rawPositions.size() == sh.positions.size() && sh.skin.vBone.size() == nv * 4 &&
                             sh.skin.vWeight.size() == nv * 4;
        const std::vector<float>& pos = skinned ? sh.rawPositions : sh.positions;
        const std::vector<float>& nor = skinned ? sh.rawNormals : sh.normals;
        const bool normals = nor.size() == pos.size();
        if (skinned) skinPalette(sh.skin, body.world, pal);
        float rigid = float(kLimbTorso);
        if (!skinned && sh.parentNode >= 0 && size_t(sh.parentNode) < model.nodes.size())
            if (const int n = skel.findNode(model.nodes[size_t(sh.parentNode)].name); n >= 0) rigid = limbOf[size_t(n)];
        for (size_t v = 0; v < nv; ++v) {
            float p[3] = {0, 0, 0}, n[3] = {0, 0, 0}, q[3];
            VatsVertex o;
            o.limb = rigid;
            if (skinned) {
                float top = 0;
                for (size_t k = 0; k < 4; ++k) {
                    const float g = sh.skin.vWeight[v * 4 + k];
                    const size_t b = sh.skin.vBone[v * 4 + k];
                    if (g <= 0 || b >= pal.size()) continue;
                    pal[b].apply(&pos[v * 3], q);
                    for (int c = 0; c < 3; ++c) p[c] += g * q[c];
                    if (normals) {
                        pal[b].applyDir(&nor[v * 3], q);
                        for (int c = 0; c < 3; ++c) n[c] += g * q[c];
                    }
                    const int node = b < sh.skin.node.size() ? sh.skin.node[b] : -1;
                    if (g > top && node >= 0 && size_t(node) < limbOf.size()) top = g, o.limb = limbOf[size_t(node)];
                }
            } else {
                std::memcpy(p, &pos[v * 3], sizeof p);
                if (normals) std::memcpy(n, &nor[v * 3], sizeof n);
            }
            view(p, o.p);
            viewDir(n, o.n);
            const float l = std::sqrt(o.n[0] * o.n[0] + o.n[1] * o.n[1] + o.n[2] * o.n[2]);
            if (l > 1e-6f) for (float& c : o.n) c /= l;
            else o.n[0] = o.n[1] = 0, o.n[2] = 1;
            verts.push_back(o);
        }
        for (uint16_t i : sh.indices) indices.push_back(first + i);
    }
    if (indices.empty()) return false;
    // Al hueco del lienzo. Solo cuentan los vértices que se usan: un miembro cortado se queda en un punto
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (uint32_t i : indices)
        for (int c = 0; c < 3; ++c) lo[c] = std::min(lo[c], verts[i].p[c]), hi[c] = std::max(hi[c], verts[i].p[c]);
    const float scale = std::min(VatsView::kMeshW / std::max(1.0f, hi[0] - lo[0]), VatsView::kMeshH / std::max(1.0f, hi[1] - lo[1]));
    const float cx = (lo[0] + hi[0]) / 2, cy = (lo[1] + hi[1]) / 2;
    float zs = scale * kPerPixel;
    zs = std::min(zs, kMaxDepth / std::max(1.0f, hi[2] - lo[2]));
    depth = (hi[2] - lo[2]) * zs;
    auto px = [&](float x) { return VatsView::kMeshX + (x - cx) * scale; };
    auto py = [&](float y) { return VatsView::kMeshY - (y - cy) * scale; };
    for (VatsVertex& v : verts) {
        v.p[0] = (px(v.p[0]) - VatsView::kW / 2) * kPerPixel;
        v.p[1] = (VatsView::kH / 2 - py(v.p[1])) * kPerPixel;
        v.p[2] = (v.p[2] - hi[2]) * zs;
    }
    for (const CombatWorld::VatsPart& p : t.parts) {
        const float d[3] = {p.pos[0] - body.center[0], p.pos[1] - body.center[1], p.pos[2] - body.center[2]};
        float o[3];
        turn(d, o);
        parts.push_back(px(o[0])), parts.push_back(py(o[1]));
    }
    return true;
}

void vatsPlace(const float head[3], float yaw, float metres, float size, float out[16]) {
    const float s = std::sin(yaw), c = std::cos(yaw), k = 70 * metres;
    const float right[3] = {c, s, 0}, fwd[3] = {-s, c, 0};
    for (int i = 0; i < 3; ++i) {
        out[i] = right[i] * k * size;
        out[4 + i] = i == 2 ? k * size : 0;
        out[8 + i] = -fwd[i] * k;
        out[12 + i] = head[i] + fwd[i] * k - (i == 2 ? 0.05f * k : 0);  // un poco por debajo de los ojos
        out[i * 4 + 3] = 0;
    }
    out[15] = 1;
}

float vatsSide(const std::function<float(const float from[3], const float dir[3], float maxDist)>& ray, const float head[3],
               float yaw, float metres, float size) {
    const float half = VatsView::kSpan / 2 * size, reach = 70 * metres * 1.25f;
    float best = 0, most = -1;
    for (float side : {1.0f, 0.5f, 0.0f, -0.5f, -1.0f, -2.0f, 2.0f}) {
        const float turn = -side * VatsView::kSide * 3.14159265f / 180, s = std::sin(yaw + turn), c = std::cos(yaw + turn);
        float free = 1;
        for (int i = 0; i < 9; ++i) {
            const float x = float(i % 3 - 1) * half, y = float(i / 3 - 1) * half - 0.05f, l = std::sqrt(1 + x * x + y * y);
            const float dir[3] = {(-s + c * x) / l, (c + s * x) / l, y / l};
            if (const float t = ray(head, dir, reach * l); t >= 0) free = std::min(free, t / (reach * l));
        }
        if (free > most + 0.05f) most = free, best = turn;
        if (free > 0.6f) break;
    }
    return best;
}

float vatsLight(const float n[3], bool selected, float pulse) {
    const float face = std::fabs(n[2]), rim = (1 - face) * (1 - face);
    const float light = 0.09f + 0.22f * std::max(0.0f, n[1] * 0.5f + 0.5f) * face + 0.5f * rim;
    return selected ? light + 0.25f + 0.3f * pulse : light;
}

std::vector<float> vatsVeil(float depth) {
    // Más al fondo hace falta más grande para tapar lo mismo. El borde se apaga
    const float far = depth + 0.01f, half = VatsView::kSpan / 2 * (1 + far), at[4] = {-half, -half * 0.8f, half * 0.8f, half};
    std::vector<float> out;
    auto put4 = [&](int x, int y) {
        const bool edge = x == 0 || x == 3 || y == 0 || y == 3;
        out.insert(out.end(), {at[x], at[y], -far, edge ? 0.0f : 0.6f});
    };
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 3; ++x) {
            if ((x == 0) == (y == 0) && (x == 2) == (y == 2) && x != 1) {  // esquinas en esta diagonal
                put4(x, y), put4(x + 1, y), put4(x + 1, y + 1), put4(x, y), put4(x + 1, y + 1), put4(x, y + 1);
            } else {
                put4(x, y), put4(x + 1, y), put4(x, y + 1), put4(x + 1, y), put4(x + 1, y + 1), put4(x, y + 1);
            }
        }
    return out;
}

VatsScreen VatsScreen::of(const CombatWorld& w, const VatsModel& m) {
    VatsScreen s;
    const auto& ts = w.vatsTargets();
    if (size_t(w.vatsTargetIndex()) >= ts.size()) return s;
    const CombatWorld::VatsTarget& t = ts[size_t(w.vatsTargetIndex())];
    s.target = t.name;
    const Combatant* c = w.combatant(t.ref);
    if (c) s.health = std::clamp(c->health / std::max(1.0f, c->maxHealth), 0.0f, 1.0f);
    for (size_t i = 0; i < t.parts.size(); ++i) {
        Part p;
        p.name = t.parts[i].name, p.chance = t.parts[i].chance;
        if (c) p.condition = std::clamp(c->limb[std::clamp(bodyPartOfLimb(t.parts[i].limb), 0, int(kPartCount) - 1)] / 100, 0.0f, 1.0f);
        if (i * 2 + 1 < m.parts.size()) p.x = m.parts[i * 2], p.y = m.parts[i * 2 + 1];
        s.parts.push_back(std::move(p));
    }
    s.selected = w.vatsPartIndex();
    for (const CombatWorld::VatsShot& q : w.vatsShots())
        for (const CombatWorld::VatsTarget& o : ts)
            if (o.ref == q.ref)
                for (const CombatWorld::VatsPart& p : o.parts)
                    if (p.limb == q.limb) {
                        s.queue.push_back(p.name + "  " + std::to_string(int(std::lround(q.chance * 100))) + "%");
                        break;
                    }
    s.points = std::floor(w.actionPoints()), s.left = std::floor(w.vatsPointsLeft()), s.most = std::max(1.0f, w.maxActionPoints());
    s.canAdd = w.vatsCanAdd();
    return s;
}

bool VatsScreen::operator==(const VatsScreen& o) const {
    if (target != o.target || health != o.health || selected != o.selected || queue != o.queue || points != o.points ||
        left != o.left || most != o.most || canAdd != o.canAdd || parts.size() != o.parts.size())
        return false;
    for (size_t i = 0; i < parts.size(); ++i) {
        const Part &a = parts[i], &b = o.parts[i];
        if (a.name != b.name || a.x != b.x || a.y != b.y || a.chance != b.chance || a.condition != b.condition) return false;
    }
    return true;
}

VatsView::VatsView(const GameData& data) : doc_(data, kW, kH, GameOptions::color(0), true) {
    doc_.label = labelOf;
    doc_.setTransparent(true);
}

bool VatsView::load(std::string* error) {
    if (!doc_.load("vats_menu.xml", error)) return false;
    menu_ = doc_.find("GlowBranch"), ap_ = doc_.find("ActionPoints"), enemy_ = doc_.find("EnemyHealth");
    if (!menu_ || !ap_ || !enemy_) {
        if (error) *error = "vats_menu.xml no trae lo de siempre";
        return false;
    }
    // Donde en el original los pone el programa: los puntos de acción abajo a la derecha y el enemigo abajo
    put(ap_, "locus", 1), put(ap_, "x", float(kW) - 416), put(ap_, "y", float(kH) - 157);
    put(enemy_, "x", 40), put(enemy_, "y", float(kH) - 120);
    return true;
}

void VatsView::render(const VatsScreen& s, const float rgb[3], std::vector<uint8_t>& out) {
    out.assign(size_t(kW) * kH * 4, 0);
    if (!menu_) return;
    doc_.setColor(rgb);
    // --- Una etiqueta por parte, sobre ella; si se pisan, se apartan
    doc_.removeKids(menu_, "limb_percent");
    std::vector<VatsScreen::Part> at = s.parts;
    for (int turn = 0; turn < 60; ++turn)
        for (size_t a = 0; a < at.size(); ++a)
            for (size_t b = a + 1; b < at.size(); ++b) {
                const float dx = at[b].x - at[a].x, dy = at[b].y - at[a].y, ox = 132 - std::fabs(dx), oy = 88 - std::fabs(dy);
                if (ox <= 0 || oy <= 0) continue;
                // Por donde menos hay que moverlas
                if (ox < oy) at[a].x -= (dx < 0 ? -ox : ox) / 4, at[b].x += (dx < 0 ? -ox : ox) / 4;
                else at[a].y -= (dy < 0 ? -oy : oy) / 4, at[b].y += (dy < 0 ? -oy : oy) / 4;
            }
    float mid = 0;
    for (const auto& p : at) mid += p.x / float(at.size());
    char buf[64];
    for (size_t i = 0; i < at.size(); ++i) {
        MenuTile* t = doc_.instance("body_part_percent", menu_);
        if (!t) break;
        const bool sel = int(i) == s.selected;
        put(t, "x", std::clamp(at[i].x, 70.0f, float(kW) - 70)), put(t, "y", std::clamp(at[i].y, 60.0f, float(kH) - 190));
        // Las de los lados se abren hacia fuera; las de en medio, cabeza arriba y tronco abajo
        const float off = at[i].x - mid;
        put(t, "justify", std::string(off > 55 ? "&right;" : off < -55 ? "&left;" : i == 0 || at[i].y < kMeshY - 120 ? "&up;" : "&down;"));
        put(t, "alpha", sel ? 255.0f : 120.0f);
        std::snprintf(buf, sizeof buf, "%d%%", int(std::lround(at[i].chance * 100)));
        put(t, "string", std::string(buf));
        put(t, "_meterpercent", at[i].condition);
        put(t, "_limbname", utf8ToGameText(at[i].name));
        put(t, "_limbnamevisible", sel ? 1.0f : 0.0f);
        put(t, "depth", sel ? 20.0f : 0.0f);
    }
    // --- Botones: los que ahora no hacen nada, apagados
    put(doc_.find("Select_button"), "target", s.canAdd ? 1.0f : 0.0f);
    put(doc_.find("accept_button"), "target", s.queue.empty() ? 0.0f : 1.0f);
    // --- Cola: las seis últimas; la próxima en salir, arriba
    MenuTile* list = doc_.find("queued_actions");
    const float line = doc_.lineHeight(7) + 6;
    if (list) {
        doc_.removeKids(list, "queued_action_list_container");
        put(list, "_number_of_visible_items", 6), put(list, "height", line * 6 + 20), put(list, "width", 360);
        put(list, "x", float(kW) - 400);
        const size_t from = s.queue.size() > 6 ? s.queue.size() - 6 : 0;
        const float top = line * float(6 - (s.queue.size() - from));
        for (size_t i = from; i < s.queue.size(); ++i) {
            MenuTile* t = doc_.instance("queued_action", list);
            if (!t) break;
            put(t, "height", line), put(t, "y", top + float(i - from) * line - 14), put(t, "x", 0);
            put(t, "string", utf8ToGameText(s.queue[i]));
            put(t, "listindex", float(i - from));
            if (MenuTile* text = t->find("ListItemText")) put(text, "x", 335);
        }
    }
    put(doc_.find("separator"), "visible", s.queue.empty() ? 0.0f : 1.0f);
    // --- Puntos de acción: rayitas del visor; las que gasta la cola, apagadas
    for (const char* n : {"right_bracket", "meter", "justify_right_text"}) doc_.removeKids(ap_, n);
    if (MenuTile* b = doc_.instance("template_right_bracket", ap_)) put(b, "x", 20), put(b, "y", 0);
    const float ticks = 38;
    auto bar = [&](MenuTile* in, float x, float y, float n, float alpha) {
        if (n < 1) return;
        if (MenuTile* t = doc_.instance("template_meter", in))
            put(t, "x", x), put(t, "y", y), put(t, "width", std::round(n) * 8), put(t, "alpha", alpha);
    };
    auto words = [&](MenuTile* in, const char* templ, float x, float y, const std::string& text) {
        if (MenuTile* t = doc_.instance(templ, in)) put(t, "x", x), put(t, "y", y), put(t, "string", utf8ToGameText(text)), put(t, "visible", 1), put(t, "alpha", 255);
    };
    const float all = std::round(ticks * std::clamp(s.points / s.most, 0.0f, 1.0f)), free = std::round(ticks * std::clamp(s.left / s.most, 0.0f, 1.0f));
    bar(ap_, 60, 22, free, 255);
    bar(ap_, 60 + free * 8, 22, all - free, 90);
    std::snprintf(buf, sizeof buf, "AP %d/%d", int(s.left), int(s.most));
    words(ap_, "template_justify_right_text", 366, 84, buf);
    // --- El enemigo: nombre y salud
    for (const char* n : {"enemy_health_bracket", "meter", "justify_center_text"}) doc_.removeKids(enemy_, n);
    if (MenuTile* b = doc_.instance("template_enemy_health_bracket", enemy_)) put(b, "x", -7), put(b, "y", 26);
    bar(enemy_, 14, 12, std::max(s.health > 0 ? 1.0f : 0.0f, std::round(41 * s.health)), 255);
    words(enemy_, "template_justify_center_text", 178, 62, s.target);
    doc_.draw(out);
}

}  // namespace f3
