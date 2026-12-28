#include "world/effects.h"

#include <algorithm>
#include <cstring>

#include "world/esm_text.h"

namespace f3 {
namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
float rdf(const uint8_t* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}
struct Subs {
    std::vector<SubRecord> s;
    std::vector<uint8_t> scratch;
};
constexpr uint32_t kRecover = 0x2, kDetrimental = 0x4;
constexpr uint8_t kMedicine = 0x4;

}  // namespace

void EffectDb::readMgef(Effect& e) {
    const Record* r = esm_.byFormId(e.mgef);
    Subs m;
    if (!r || r->type != fourcc("MGEF") || !esm_.subRecords(*r, m.s, m.scratch)) return;
    for (const SubRecord& s : m.s) {
        if (s.type == fourcc("FULL")) e.name = gameTextToUtf8(s.data, s.size);
        if (s.type != fourcc("DATA") || s.size < 72) continue;
        const uint32_t flags = rd32(s.data);
        e.recover = (flags & kRecover) != 0;
        e.detrimental = (flags & kDetrimental) != 0;
        e.resist = int32_t(rd32(s.data + 16));
        e.kind = EffectKind(rd32(s.data + 64));
        if (e.av < 0) e.av = int32_t(rd32(s.data + 68));
        if (e.kind == EffectKind::Script) e.script = rd32(s.data + 8);
    }
}

const EffectSource* EffectDb::source(uint32_t form) {
    if (auto it = sources_.find(form); it != sources_.end()) return it->second.form ? &it->second : nullptr;
    EffectSource& out = sources_[form];
    const Record* r = form ? esm_.byFormId(form) : nullptr;
    Subs d;
    if (!r || (r->type != fourcc("SPEL") && r->type != fourcc("ENCH") && r->type != fourcc("ALCH")) ||
        !esm_.subRecords(*r, d.s, d.scratch))
        return nullptr;
    out.form = form;
    for (const SubRecord& s : d.s) {
        if (s.type == fourcc("FULL")) out.name = gameTextToUtf8(s.data, s.size);
        else if (s.type == fourcc("SPIT") && s.size >= 4) out.spellType = int(rd32(s.data));
        else if (s.type == fourcc("ENIT") && s.size >= 20 && r->type == fourcc("ALCH")) {
            out.medicine = (s.data[4] & kMedicine) != 0;
            out.withdrawal = rd32(s.data + 8);
            out.addiction = rdf(s.data + 12);
        } else if (s.type == fourcc("EFID") && s.size >= 4) {
            out.effects.emplace_back();
            out.effects.back().mgef = rd32(s.data);
        } else if (s.type == fourcc("EFIT") && s.size >= 20 && !out.effects.empty()) {
            Effect& e = out.effects.back();
            e.magnitude = float(rd32(s.data));
            e.duration = int(rd32(s.data + 8));
            e.target = int(rd32(s.data + 12));
            e.av = int32_t(rd32(s.data + 16));
        } else if (s.type == fourcc("CTDA") && !out.effects.empty()) {
            Condition c;
            if (readCondition(s, c)) out.effects.back().conditions.push_back(c);
        }
    }
    // Las entradas sin MGEF son los datos de la adicción: no hacen nada por sí mismas
    out.effects.erase(std::remove_if(out.effects.begin(), out.effects.end(), [](const Effect& e) { return !e.mgef; }),
                      out.effects.end());
    for (Effect& e : out.effects) readMgef(e);
    return &out;
}

const Perk* EffectDb::perk(uint32_t form) {
    if (auto it = perks_.find(form); it != perks_.end()) return it->second.form ? &it->second : nullptr;
    Perk& out = perks_[form];
    const Record* r = form ? esm_.byFormId(form) : nullptr;
    Subs d;
    if (!r || r->type != fourcc("PERK") || !esm_.subRecords(*r, d.s, d.scratch)) return nullptr;
    out.form = form;
    PerkEffect* e = nullptr;
    bool listed = false;  // EPFT 3: lo que sigue es una lista
    for (const SubRecord& s : d.s) {
        if (s.type == fourcc("PRKE") && s.size >= 2) {
            out.effects.emplace_back();
            e = &out.effects.back();
            e->kind = s.data[0];
            e->rank = s.data[1];
            e->priority = s.size >= 3 ? s.data[2] : 0;
        } else if (s.type == fourcc("PRKF")) {
            e = nullptr;
        } else if (s.type == fourcc("CTDA")) {
            Condition c;
            if (!readCondition(s, c)) continue;
            if (!e) out.conditions.push_back(c);
            else if (!e->conditions.empty()) e->conditions.back().second.push_back(c);
        } else if (e) {
            if (s.type == fourcc("DATA")) {
                if (e->kind == 2 && s.size >= 2) e->point = s.data[0], e->function = s.data[1];
                else if (s.size >= 4) {
                    e->form = rd32(s.data);
                    if (e->kind == 0 && s.size >= 5) e->stage = s.data[4];
                }
            } else if (s.type == fourcc("PRKC") && s.size >= 1) {
                e->conditions.push_back({s.data[0], {}});
            } else if (s.type == fourcc("EPFD") && s.size == 4) {
                if (e->kind == 2 && listed) e->list = rd32(s.data);
                else e->value = rdf(s.data);
            } else if (s.type == fourcc("EPFT") && s.size >= 1) {
                listed = s.data[0] == 3;
            }
        } else if (s.type == fourcc("EDID")) out.edid = zstring(s);
        else if (s.type == fourcc("FULL")) out.name = gameTextToUtf8(s.data, s.size);
        else if (s.type == fourcc("DESC")) out.text = gameTextToUtf8(s.data, s.size);
        else if (s.type == fourcc("DATA") && s.size >= 4) {
            out.trait = s.data[0] != 0;
            out.minLevel = s.data[1];
            out.ranks = std::max<int>(1, s.data[2]);
            out.playable = s.data[3] != 0;
            out.hidden = s.size >= 5 && s.data[4] != 0;
        }
    }
    if (out.name.empty()) out.name = out.edid;
    return &out;
}

void EffectDb::list() {
    if (listed_) return;
    listed_ = true;
    for (const Record& r : esm_.records()) {
        if (r.type == fourcc("PERK")) {
            const Perk* p = perk(r.formId);
            if (p && p->playable && !p->hidden && !p->trait) playable_.push_back(r.formId);
        } else if (r.type == fourcc("RADS")) {
            Subs d;
            if (esm_.subRecords(r, d.s, d.scratch))
                for (const SubRecord& s : d.s)
                    if (s.type == fourcc("DATA") && s.size >= 8) rads_.push_back({int(rd32(s.data)), rd32(s.data + 4)});
        }
    }
    std::sort(playable_.begin(), playable_.end(), [&](uint32_t a, uint32_t b) { return perks_[a].name < perks_[b].name; });
    std::sort(rads_.begin(), rads_.end());
}

const std::vector<uint32_t>& EffectDb::playablePerks() {
    list();
    return playable_;
}
const std::vector<std::pair<int, uint32_t>>& EffectDb::radiationStages() {
    list();
    return rads_;
}

uint32_t EffectDb::enchantment(uint32_t item) {
    if (auto it = ench_.find(item); it != ench_.end()) return it->second;
    uint32_t& out = ench_[item];
    const Record* r = item ? esm_.byFormId(item) : nullptr;
    Subs d;
    if (r && (r->type == fourcc("WEAP") || r->type == fourcc("ARMO")) && esm_.subRecords(*r, d.s, d.scratch))
        for (const SubRecord& s : d.s)
            if (s.type == fourcc("EITM") && s.size >= 4) out = rd32(s.data);
    return out;
}

const std::vector<uint32_t>& EffectDb::actorSpells(uint32_t base) {
    if (auto it = actorSpells_.find(base); it != actorSpells_.end()) return it->second;
    std::vector<uint32_t> out;
    uint32_t id = base;
    // Su lista y, con plantilla (ACBS: 0x8 efectos), la de la plantilla si es un personaje concreto
    for (int depth = 0; id && depth < 6; ++depth) {
        const Record* r = esm_.byFormId(id);
        Subs d;
        if (!r || (r->type != fourcc("NPC_") && r->type != fourcc("CREA")) || !esm_.subRecords(*r, d.s, d.scratch)) break;
        uint32_t tpl = 0, race = 0;
        uint16_t use = 0;
        for (const SubRecord& s : d.s) {
            if (s.type == fourcc("TPLT") && s.size >= 4) tpl = rd32(s.data);
            else if (s.type == fourcc("ACBS") && s.size >= 24) use = uint16_t(s.data[22] | (s.data[23] << 8));
            else if (s.type == fourcc("RNAM") && s.size >= 4 && r->type == fourcc("NPC_")) race = rd32(s.data);
        }
        if (tpl && (use & 0x8)) {
            id = tpl;
            continue;
        }
        auto add = [&](const std::vector<SubRecord>& subs) {
            for (const SubRecord& s : subs)
                if (s.type == fourcc("SPLO") && s.size >= 4) out.push_back(rd32(s.data));
        };
        add(d.s);
        Subs rs;
        if (const Record* rr = race ? esm_.byFormId(race) : nullptr; rr && esm_.subRecords(*rr, rs.s, rs.scratch)) add(rs.s);
        break;
    }
    return actorSpells_[base] = std::move(out);
}

}  // namespace f3
