// CharacterMenus::pipState(): lo que enseña la página abierta del Pip-Boy, listo para pintarlo con los menús del juego.
// Aquí se junta lo que saben el personaje y el mundo; no cambia nada de la partida.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "world/cabin_radio.h"
#include "world/cell.h"
#include "world/char_menus.h"
#include "world/character.h"
#include "world/collision.h"
#include "world/esm_text.h"
#include "world/pipboy_view.h"

namespace f3 {
namespace {

constexpr uint32_t P = CharacterSystem::kPlayerRef;
constexpr float kLocalReach = 5000;  // medio lado del mapa local, en unidades (unos 70 m)

std::string num(double v, const char* f = "%.0f") {
    char b[48];
    std::snprintf(b, sizeof b, f, v);
    return b;
}
std::string pair(double a, double b) { return num(a) + "/" + num(b); }

// Añadido del port: el original no compara con lo que se lleva puesto (su ficha solo pone el número). Se usan los signos que
// el juego ya pone en STATS, y se comparan los números como se leen: si salen iguales, sin signo
const char* better(double mine, double worn) {
    const double a = std::nearbyint(mine), b = std::nearbyint(worn);
    return a > b ? " (+)" : a < b ? " (-)" : "";
}

// El DAM de la ficha, como el del original: con la explosión de lo que dispara y, en las automáticas, lo que hacen por segundo
// contando la recarga. No es lo que hace cada bala: eso lo dice weaponPower
double cardDamage(CharacterSystem& cs, uint32_t form) {
    const ItemInfo* in = cs.items().item(form);
    const WeaponStats* w = cs.weaponStats(form);
    if (!in || !w) return in ? cs.weaponPower(P, form, in->damage, false) : 0;
    StatsDb& db = cs.statsDb();
    const double cond = std::clamp(double(cs.playerInventory().condition(form)), 0.0, 1.0);
    double dmg = in->damage;
    ExplosionStats x;
    if (w->projectile.explosionId && readExplosion(cs.esm(), w->projectile.explosionId, x))
        dmg += x.damage * (w->health > 0 ? db.gmst("fDamageGunWeapCondBase", 0.66f) + db.gmst("fDamageGunWeapCondMult", 0.34f) * cond : 1.0);
    dmg = cs.weaponPower(P, form, dmg, w->melee());
    if (!w->automatic() || w->melee() || !(w->fireRate > 0)) return dmg;
    const int step = int(cond * 10);  // diez escalones; con el estado entero, sin merma
    const double wear = step > 9 ? 1.0 : double(db.gmst(("fWeaponConditionRateOfFire" + std::to_string(step + 1)).c_str(), step == 9 ? 1.0f : 0.82f + 0.02f * float(step)));
    const int clip = w->anim <= kAnimLauncher ? std::max(1, w->clipSize) : 1;
    const double rate = 1 / (1 / double(w->fireRate) + double(w->reloadTime) * w->animMult / clip);
    return dmg * w->numProjectiles * wear * w->animMult * rate * w->attackMult;
}

std::string textField(const EsmFile& esm, uint32_t form, uint32_t tag) {
    const Record* r = form ? esm.byFormId(form) : nullptr;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (r && esm.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == tag) return zstring(s);
    return {};
}

// WRLD: dibujo del mapa (ICON), las celdas de sus esquinas (MNAM) y cómo cae el mundo sobre él (mapFit). Las celdas no llegan
// al filo del dibujo: tiene un margen de 104 puntos de 1024 por cada lado, que el original descuenta en todos los mapas
constexpr float kMapMargin = 104.0f / 1024;
struct MapFrame {
    std::string texture;
    float x0 = -30 * 4096.0f, y0 = 30 * 4096.0f, x1 = 20 * 4096.0f, y1 = -20 * 4096.0f, scale = 1, offX = 0, offY = 0;
    static float inside(float t) { return kMapMargin + t * (1 - 2 * kMapMargin); }
    float u(float x) const { return inside((x * scale + offX - x0) / (x1 - x0)); }
    float v(float y) const { return inside((y * scale + offY - y0) / (y1 - y0)); }
};
MapFrame mapFrame(const EsmFile& esm, uint32_t world) {
    MapFrame f;
    const Record* r = world ? esm.byFormId(world) : nullptr;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!r || !esm.subRecords(*r, subs, scratch)) return f;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("ICON")) f.texture = zstring(s);
        else if (s.type == fourcc("MNAM") && s.size >= 16) {
            int16_t c[4];
            std::memcpy(c, s.data + 8, sizeof c);
            if (c[2] == c[0] || c[3] == c[1]) continue;
            f.x0 = c[0] * 4096.0f, f.y0 = c[1] * 4096.0f, f.x1 = c[2] * 4096.0f, f.y1 = c[3] * 4096.0f;
        }
    }
    const MapFit fit = mapFit(subs);
    f.scale = fit.scale, f.offX = fit.x, f.offY = fit.y;
    return f;
}

}  // namespace

PipState CharacterMenus::pipState() const {
    PipState o;
    if (kind_ != kPipBoy) return o;
    StatsDb& db = cs_.statsDb();
    ActorStats& p = cs_.player();
    const EsmFile& esm = cs_.esm();
    WorldServices* w = world();
    MenuScreen scr;
    std::vector<Row> rows;
    build(scr, &rows);
    const Row* row = sel_ >= 0 && size_t(sel_) < rows.size() ? &rows[size_t(sel_)] : nullptr;
    const int sub = subtab_[tab_];
    o.tab = tab_, o.sub = sub, o.selected = sel_;
    o.pointing = pointing_, o.dragged = dragged_;
    o.reading = reading_, o.scroll = reading_ ? scroll_ : 0;
    for (const MenuLine& l : scr.lines) {
        if (!l.selectable) continue;
        PipRow r;
        r.text = l.text, r.value = l.value, r.mark = l.mark, r.dim = l.dim;
        r.action = item_ != 0;
        o.rows.push_back(std::move(r));
    }
    o.level = std::to_string(p.level());
    o.hp = pair(p.get(av::Health), p.permanent(av::Health));
    o.ap = pair(p.get(av::ActionPoints), p.permanent(av::ActionPoints));
    o.xp = pair(p.base(av::XP), p.xpForLevel(p.level() + 1));

    if (tab_ == 0) {
        auto shift = [&](int a) { return p.get(a) > p.base(a) + 0.5 ? "(+)" : p.get(a) < p.base(a) - 0.5 ? "(-)" : ""; };
        if (sub == kSubStatus) {
            o.status = std::clamp(sel_, 0, 2);
            o.limb = limb_;
            const double health = p.permanent(av::Health) > 0 ? p.get(av::Health) / p.permanent(av::Health) : 0;
            o.face = health > 0.8 ? 0 : health > 0.6 ? 1 : health > 0.4 ? 2 : health > 0.2 ? 3 : 4;
            for (int i = 0; i < 6; ++i) {
                const int a = av::PerceptionCondition + i;
                o.limbs[i] = p.permanent(a) > 0 ? float(std::clamp(p.get(a) / p.permanent(a), 0.0, 1.0)) : 0.0f;
            }
            o.player = w ? w->playerTitle() : std::string();
            auto have = [&](const char* edid) {
                const uint32_t f = aid(edid);
                const Record* r = esm.byEditorId(edid);
                return r ? cs_.formName(r->formId) + " (" + std::to_string(f ? cs_.playerInventory().count(f) : 0) + ")" : std::string();
            };
            o.stimpaks = have("Stimpak"), o.radaways = have("RadAway"), o.radx = have("RadX");
            o.rads = float(p.get(av::RadiationRads));
            o.radResist = num(cs_.getAV(P, av::RadResist)) + "%";
            uint32_t sick = 0;
            for (const auto& [rads, spell] : cs_.effects().radiationStages())
                if (o.rads >= float(rads)) sick = spell;
            if (const EffectSource* s = sick ? cs_.effects().source(sick) : nullptr)
                for (const Effect& e : s->effects)
                    if (e.av >= 0 && e.magnitude != 0) o.radEffects.push_back({(e.detrimental ? "-" : "+") + num(e.magnitude), db.abbrev(e.av)});
            if (o.status == 2) {
                o.rows.clear();
                for (const auto& [name, what] : cs_.effectList()) {
                    PipRow r;
                    r.text = name, r.value = what;
                    o.rows.push_back(std::move(r));
                }
            }
        } else if (sub == kSubSpecial || sub == kSubSkills) {
            for (size_t i = 0; i < rows.size() && i < o.rows.size(); ++i) o.rows[i].extra = shift(sub == kSubSpecial ? av::Strength + rows[i].index : rows[i].index);
            if (row) {
                const int a = sub == kSubSpecial ? av::Strength + row->index : row->index;
                o.icon = db.icon(a), o.text = db.description(a);
            }
        } else if (sub == kSubPerks) {
            if (const Perk* perk = row && row->id ? cs_.effects().perk(row->id) : nullptr) {
                o.text = perk->text;
                o.icon = textField(esm, perk->form, fourcc("ICON"));
            }
        } else {
            const double k = p.get(av::Karma);
            o.karma = k <= -750 ? 0 : k <= -250 ? 1 : k < 250 ? 2 : k < 750 ? 3 : 4;
            static const char* const kNames[5] = {"Very Evil", "Evil", "Neutral", "Good", "Very Good"};
            o.karmaTitle = db.name(av::Karma) + ": " + kNames[o.karma];
            o.karmaValue = num(k);
        }
        return o;
    }

    if (tab_ == 1) {
        Inventory& inv = cs_.playerInventory();
        o.weight = pair(inv.weight(cs_.items()), cs_.getAV(P, av::CarryWeight));
        o.dr = num(cs_.getAV(P, av::DamageResist));
        o.caps = std::to_string(inv.count(CharacterSystem::kCaps));
        o.keyring = keyring_ && !item_;
        if (!item_ && row && row->kind == kRowKeyring) {
            o.icon = "Interface\\Icons\\PipboyImages\\Items\\item_keyring.dds";
            o.buttonA = "Open";
            return o;
        }
        const uint32_t form = item_ ? item_ : row ? row->id : 0;
        const ItemInfo* in = form ? cs_.items().item(form) : nullptr;
        if (!in) return o;
        const bool worn = inv.equipped(form), weapon = in->kind == ItemKind::Weapon, armor = in->kind == ItemKind::Apparel;
        const float cond = inv.condition(form);
        o.icon = in->icon;
        o.item.shown = true;
        o.item.weight = num(in->weight, in->weight == std::floor(in->weight) ? "%.0f" : "%.1f");
        o.item.value = num(cs_.itemWorth(form, cond));
        if ((weapon || armor) && in->health > 0) o.item.condition = cond;
        if (weapon) {
            const double power = cardDamage(cs_, form);
            o.item.damage = num(power);
            // Frente al arma empuñada
            if (const uint32_t held = inv.equippedWeapon(cs_.items()); held && held != form) o.item.damage += better(power, cardDamage(cs_, held));
            if (in->ammo) {
                o.item.ammo = cs_.formName(in->ammo);
                o.item.ammoCount = std::to_string(cs_.itemCount(P, in->ammo));
            }
        }
        if (armor) {
            const double lo = db.gmst("fArmorRatingBase", 0.2f), hi = db.gmst("fArmorRatingMax", 1);
            auto rating = [&](const ItemInfo& i, float c) { return i.dr * (lo + (hi - lo) * c); };
            const double dr = rating(*in, cond);
            o.item.dr = num(dr);
            // Frente a lo que se quitaría al ponérsela: todo lo puesto que ocupa alguna de sus ranuras
            double off = 0;
            bool any = false;
            if (!worn)
                for (uint32_t f : inv.equippedArmor(cs_.items()))
                    if (const ItemInfo* other = cs_.items().item(f); other && other->playable && (other->slots & in->slots))
                        off += rating(*other, inv.condition(f)), any = true;
            if (any) o.item.dr += better(dr, off);
        }
        // La línea de efectos es la que ya hace la lista de texto
        std::vector<std::string> info;
        InvEntry e;
        e.form = form, e.count = 1, e.condition = cond;
        itemInfo(*in, &e, info);
        const uint32_t from = in->kind == ItemKind::Aid ? form : weapon || armor ? cs_.effects().enchantment(form) : 0;
        if (from && info.size() > size_t(weapon || armor ? 2 : 1)) o.item.effects = info.back();
        if (item_) o.buttonA = "Select", o.buttonY = "Back";
        else {
            if (weapon || armor) o.buttonA = worn ? "Unequip" : "Equip";
            else if (in->kind == ItemKind::Aid || in->bookSkill >= 0) o.buttonA = "Use";
            o.buttonY = cs_.canRepair(form) ? "Actions" : in->quest ? "" : "Drop";
        }
        return o;
    }

    // DATA
    if (w) o.date = w->clock();
    if (cs_.query) {
        const uint32_t cell = cs_.query->playerCell();
        o.place = w ? w->placeOf(cell) : cs_.query->editorId(cell);
    }
    if (w && sub == kSubNotes)
        for (PipRow& r : o.rows) r.text = w->fillText(r.text);
    if (sub == kSubLocal || sub == kSubMap) {
        static const float kWorldZoom[3] = {0.5f, 1.0f, 2.0f}, kLocalZoom[3] = {0.7f, 1.0f, 1.8f};
        const bool big = sub == kSubMap;
        o.zoom = big ? kWorldZoom[zoom_] : kLocalZoom[zoom_];
        MapFrame frame;
        if (big) {
            frame = mapFrame(esm, w ? w->mapWorld() : 0);
            o.mapTexture = frame.texture;
        } else {
            float me[3];
            if (!cs_.query || !cs_.query->refPos(P, me)) return o;
            if (w) w->lookAround();
            if (!local_ || std::fabs(local_->x0 + local_->size / 2 - me[0]) > 1 || std::fabs(local_->y0 + local_->size / 2 - me[1]) > 1) {
                auto l = std::make_shared<PipLocal>();
                l->size = kLocalReach * 2, l->x0 = me[0] - kLocalReach, l->y0 = me[1] - kLocalReach, l->feet = me[2];
                const float lo[3] = {l->x0, l->y0, me[2] - 3000}, hi[3] = {l->x0 + l->size, l->y0 + l->size, me[2] + 1500};
                if (cs_.sceneTriangles) cs_.sceneTriangles(lo, hi, l->tris);
                // Un interior pequeño llena el mapa en vez de quedarse en una esquina
                const Record* cell = esm.byFormId(cs_.query->playerCell());
                if (cell && !esm.worldOf(*cell)) {
                    float far = 1200;
                    for (const CollisionTri& t : l->tris)
                        for (const float* v : {t.a, t.b, t.c}) far = std::max({far, std::fabs(v[0] - me[0]) + 100, std::fabs(v[1] - me[1]) + 100});
                    far = std::min(far, kLocalReach);
                    l->size = far * 2, l->x0 = me[0] - far, l->y0 = me[1] - far;
                }
                if (w) {
                    const float step = WorldServices::kFogStep;
                    const int gx = int(std::floor(l->x0 / step)), gy = int(std::floor(l->y0 / step));
                    l->fogW = int(std::ceil(l->size / step)) + 2;
                    l->fogX = float(gx) * step, l->fogY = float(gy) * step, l->fogStep = step;
                    for (int y = 0; y < l->fogW; ++y)
                        for (int x = 0; x < l->fogW; ++x) l->fog.push_back(w->seenAt(gx + x, gy + y));
                }
                local_ = l;
            }
            o.local = local_;
        }
        auto uvAt = [&](float x, float y, float& u, float& v) {
            if (big) u = frame.u(x), v = frame.v(y);
            else u = (x - local_->x0) / local_->size, v = 1 - (y - local_->y0) / local_->size;
        };
        auto uv = [&](const MapDot& d, float& u, float& v) { uvAt(d.x, d.y, u, v); };
        if (big) {
            mapLo_[0] = (std::min(frame.x0, frame.x1) - frame.offX) / frame.scale, mapHi_[0] = (std::max(frame.x0, frame.x1) - frame.offX) / frame.scale;
            mapLo_[1] = (std::min(frame.y0, frame.y1) - frame.offY) / frame.scale, mapHi_[1] = (std::max(frame.y0, frame.y1) - frame.offY) / frame.scale;
        } else {
            mapLo_[0] = local_->x0, mapHi_[0] = local_->x0 + local_->size;
            mapLo_[1] = local_->y0, mapHi_[1] = local_->y0 + local_->size;
        }
        for (const MapDot& d : scr.map) {
            PipDot q;
            uv(d, q.u, q.v);
            q.selected = d.row == sel_ && (!cursor_ || snap_);
            q.light = d.light;
            if (q.selected) {
                o.atU = std::clamp(q.u, 0.0f, 1.0f), o.atV = std::clamp(q.v, 0.0f, 1.0f);
                o.highlight = d.name;
            }
            if (d.kind == 3) {
                o.meU = q.u, o.meV = q.v, o.yaw = d.yaw;
                continue;
            }
            q.kind = d.kind == 4 ? PipDot::kQuest : d.kind == 5 ? PipDot::kDoor : d.kind == 6 ? PipDot::kMarker : d.kind == 7 ? PipDot::kFriend : d.known ? PipDot::kPlace : PipDot::kHidden;
            q.type = d.type, q.name = d.name, q.row = d.row;
            o.dots.push_back(std::move(q));
        }
        float at[3];
        const bool marked = w && w->marker(big, at);
        o.buttonY = "Zoom";
        if (cursor_) {
            // Lo que cae cerca del centro dice su nombre
            uvAt(curX_, curY_, o.atU, o.atV);
            float best = (big ? 0.012f : 0.03f) / o.zoom;
            for (const PipDot& q : o.dots)
                if (const float d = std::hypot(q.u - o.atU, q.v - o.atV); d < best) best = d, o.highlight = q.name;
            o.buttonA = snap_ ? "Travel" : marked ? "Move Here" : "Place Here";
            if (marked && !free_) o.buttonY = "Remove Marker";
        } else if (big && row && row->kind == kRowPlace) {
            if (row->index) o.buttonA = travel_ ? "Sure? Travel" : "Travel";
        } else if (big && row && row->kind == kRowFriend && cs_.saves.travelTo) {
            o.buttonA = travel_ ? "Sure? Travel" : "Travel";
            if (o.highlight.empty() && size_t(sel_) < scr.lines.size()) o.highlight = scr.lines[size_t(sel_)].text;  // en otro mapa: sin marca
        } else if (row) {
            o.buttonA = !marked ? "Place Marker" : row->kind == kRowMarker ? "Move or Remove" : "Move Marker";
        }
        return o;
    }
    if (sub == kSubQuests && row && row->kind == kRowQuest) {
        std::vector<std::string> all;
        questInfo(row->id, all);
        for (const std::string& t : all) {
            PipRow r;
            r.mark = t.compare(0, 3, "[X]") == 0;
            r.text = t.size() > 4 ? t.substr(4) : t;
            r.dim = r.mark;
            o.objectives.push_back(std::move(r));
        }
        if (goalsOf_ == row->id) o.scroll = int(goals_);
        if (!questFinished(row->id)) o.buttonA = row->id == activeQuest() ? "Active" : "Make Active Quest", o.buttonY = "Show Location";
    } else if (sub == kSubNotes && (!row || row->kind != kRowNote)) {
        if (notesActive_) o.buttonY = "Show All Notes", o.text = "None for the active quest.";
    } else if (sub == kSubNotes) {
        o.buttonY = notesActive_ ? "Show All Notes" : "Show Active Notes";
        const ItemInfo* in = cs_.items().item(row->id);
        if (in && in->noteType == 2) o.image = textField(esm, row->id, fourcc("XNAM"));
        else if (in) o.text = w ? w->fillText(in->text) : in->text;
        if (cs_.notePlayable(row->id)) o.buttonA = w && w->notePlaying() == row->id ? "Stop Audio" : "Play Audio", o.text = "Holotape";
        else if (!o.text.empty()) o.buttonA = reading_ ? "Stop Reading" : "Read";
    } else if (sub == kSubRadio && row && w) {
        const CabinRadio* r = cs_.worldRadio;
        o.tuned = w->station() != 0 || (airOn() && r->state() == CabinRadio::kOn);
        o.wave = float(waveStep_ % 10) / 10, o.waveImage = waveImage_;
        if (row->kind == kRowStation) o.buttonA = row->id == w->station() ? "Turn Off" : "Tune";
        else if (row->kind == kRowWorldRadio) o.buttonA = air_ ? "Back" : "Open";
        else if (row->kind == kRowAir && r) {
            const auto& all = r->items();
            const bool on = airOn() && size_t(row->index) < all.size() && all[size_t(row->index)].id == r->tuned().id() && r->state() != CabinRadio::kFailed;
            o.buttonA = r->countries() ? "Open" : on ? "Turn Off" : "Tune";
        }
        if (air_ && r) {
            o.buttonY = r->countries() ? "World Top" : "Countries";
            if (r->items().empty()) o.text = r->broken() ? "No internet. Trying again soon." : "Searching the world...";
        }
    }
    return o;
}

}  // namespace f3
