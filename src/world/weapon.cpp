#include "weapon.h"

#include "data/bsa.h"
#include "data/nif.h"
#include "world/cell.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <cstring>
#include <vector>

namespace f3 {
namespace {

uint32_t u32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint16_t u16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
float f32(const uint8_t* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}
std::string zstr(const SubRecord& s) {
    const char* c = reinterpret_cast<const char*>(s.data);
    return std::string(c, strnlen(c, s.size));
}
std::string fullName(const EsmFile& esm, uint32_t id) {
    const Record* r = esm.byFormId(id);
    if (!r) return {};
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (esm.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("FULL")) return zstr(s);
    return {};
}

bool readProjectile(const EsmFile& esm, uint32_t id, ProjectileStats& p) {
    const Record* r = esm.byFormId(id);
    if (!r || r->type != fourcc("PROJ")) return false;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(*r, subs, scratch)) return false;
    p.formId = id;
    p.edid = esm.editorId(*r);
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("DATA") && s.size >= 48) {
            // indicadores u16, tipo u16, gravedad, velocidad, alcance, luz, luz del fogonazo, probabilidad de
            // trazadora, proximidad y temporizador de la explosión alternativa, explosión, sonido, duración del
            // fogonazo...
            uint16_t fl = u16(s.data);
            p.hitscan = (fl & 0x1) != 0;
            p.explosion = (fl & 0x2) != 0;
            p.type = u16(s.data + 2);
            p.gravity = f32(s.data + 4);
            p.speed = f32(s.data + 8);
            p.range = f32(s.data + 12);
            p.light = u32(s.data + 16);
            p.muzzleLight = u32(s.data + 20);
            p.tracerChance = f32(s.data + 24);
            if (s.size >= 52) p.fadeTime = std::clamp(f32(s.data + 48), 0.0f, 2.0f);
            p.sound = u32(s.data + 40);
            p.muzzleFlashTime = f32(s.data + 44);
            p.altTrigger = (fl & 0x4) != 0;
            p.proximity = f32(s.data + 28);
            p.timer = f32(s.data + 32);
            p.explosionId = u32(s.data + 36);
            if (s.size >= 64) p.countdownSound = u32(s.data + 56), p.disableSound = u32(s.data + 60);
            if (!(p.speed > 1)) p.speed = 10000;
            if (!(p.range > 1)) p.range = 10000;
            if (!(p.muzzleFlashTime > 0.005f) || p.muzzleFlashTime > 1) p.muzzleFlashTime = 0.05f;
        } else if (s.type == fourcc("NAM1")) {
            p.muzzleFlashModel = zstr(s);
        } else if (s.type == fourcc("MODL")) {
            p.model = zstr(s);
        }
    }
    return true;
}

}  // namespace

float WeaponStats::shotInterval() const {
    if (melee()) return std::max(0.35f, 0.9f / std::max(0.2f, attackMult * animMult));
    if (automatic()) return 1.0f / std::clamp(fireRate > 0 ? fireRate : attackShotsPerSec, 1.0f, 30.0f);
    // Semiautomática: lo que tarde el gatillo; como mínimo el retardo del arma
    float d = std::max(semiAutoDelayMin, 0.0f);
    if (attackShotsPerSec > 0) d = std::max(d, 1.0f / std::min(attackShotsPerSec, 30.0f));
    return std::max(d, 0.12f);
}

float WeaponStats::actionCost() const {
    if (apCost > 0.5f) return apCost;
    // Sin el del arma: según cómo se coge (valores redondos, del orden de los del juego)
    switch (anim) {
        case kAnimHandToHand: return 15;
        case kAnimMelee1H: return 20;
        case kAnimMelee2H: return 25;
        case kAnimPistolBallistic: case kAnimPistolEnergy: return 17;
        case kAnimRifleAutomatic: return 25;
        case kAnimLauncher: return 40;
        default: return 22;
    }
}

bool readExplosion(const EsmFile& esm, uint32_t formId, ExplosionStats& x) {
    x = {};
    const Record* r = esm.byFormId(formId);
    if (!r || r->type != fourcc("EXPL")) return false;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(*r, subs, scratch)) return false;
    x.formId = formId;
    x.edid = esm.editorId(*r);
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("MODL")) x.model = zstr(s);
        else if (s.type == fourcc("MNAM") && s.size >= 4) x.imageEffect = u32(s.data);
        else if (s.type == fourcc("DATA") && s.size >= 36) {
            // fuerza, daño, radio, luz, sonido, indicadores, radio del efecto de imagen, impactos, sonido 2,
            // radiación (nivel, tiempo, radio)
            x.force = f32(s.data);
            x.damage = f32(s.data + 4);
            x.radius = f32(s.data + 8);
            x.light = u32(s.data + 12);
            x.sound = u32(s.data + 16);
            x.flags = u32(s.data + 20);
            x.imageRadius = f32(s.data + 24);
            x.impactData = u32(s.data + 28);
            x.sound2 = u32(s.data + 32);
            if (s.size >= 48) x.radiation = f32(s.data + 36), x.radiationTime = f32(s.data + 40), x.radiationRadius = f32(s.data + 44);
        }
    }
    return true;
}

int closeTextures(const EsmFile& esm, const GameData& data, uint32_t weapon, NifModel& model) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    const Record* r = esm.byFormId(weapon);
    if (!r || r->type != fourcc("WEAP") || !esm.subRecords(*r, subs, scratch)) return 0;
    uint32_t stat = 0;
    for (const SubRecord& s : subs)
        if (s.type == fourcc("WNAM") && s.size >= 4) stat = u32(s.data);
    r = stat ? esm.byFormId(stat) : nullptr;
    return r && r->type == fourcc("STAT") ? alternateTextures(esm, data, *r, fourcc("MODS"), model) : 0;
}

int alternateTextures(const EsmFile& esm, const GameData& data, const Record& record, uint32_t field, NifModel& model) {
    std::vector<SubRecord> subs, ts;
    std::vector<uint8_t> scratch, tscratch;
    if (!esm.subRecords(record, subs, scratch)) return 0;
    int changed = 0;
    for (const SubRecord& s : subs) {
        if (s.type != field || s.size < 4) continue;
        // Cuántas y, de cada una: largo del nombre, nombre de la forma, TXST y su número en el modelo
        size_t at = 4;
        for (uint32_t n = u32(s.data); n && at + 4 <= s.size; --n) {
            const size_t len = u32(s.data + at);
            if (len > s.size || at + 4 + len + 8 > s.size) break;
            const std::string shape(reinterpret_cast<const char*>(s.data + at + 4), len);
            const Record* tx = esm.byFormId(u32(s.data + at + 4 + len));
            at += 4 + len + 8;
            if (!tx || tx->type != fourcc("TXST") || !esm.subRecords(*tx, ts, tscratch)) continue;
            const auto swap = [&](uint32_t slot, std::string& old) {
                for (const SubRecord& t : ts) {
                    if (t.type != slot || old.empty()) continue;
                    std::string path = BsaArchive::normalize(zstr(t));
                    if (path.rfind("textures\\", 0) != 0) path = "textures\\" + path;
                    if (data.exists(path)) old = path;
                }
            };
            for (NifShape& sh : model.shapes) {
                if (sh.name != shape) continue;
                swap(fourcc("TX00"), sh.diffuse), swap(fourcc("TX01"), sh.relief);
                swap(fourcc("TX02"), sh.mirrorMask), swap(fourcc("TX03"), sh.glow);
                ++changed;
            }
        }
    }
    return changed;
}

std::vector<std::string> bipedModels(const EsmFile& esm, uint32_t weapon) {
    std::vector<std::string> out;
    std::vector<SubRecord> subs, one;
    std::vector<uint8_t> scratch, oneScratch;
    const Record* r = esm.byFormId(weapon);
    if (!r || r->type != fourcc("WEAP") || !esm.subRecords(*r, subs, scratch)) return out;
    uint32_t list = 0;
    for (const SubRecord& s : subs)
        if (s.type == fourcc("BIPL") && s.size >= 4) list = u32(s.data);
    r = list ? esm.byFormId(list) : nullptr;
    if (!r || r->type != fourcc("FLST") || !esm.subRecords(*r, subs, scratch)) return out;
    for (const SubRecord& s : subs) {
        if (s.type != fourcc("LNAM") || s.size < 4) continue;
        const Record* a = esm.byFormId(u32(s.data));
        if (!a || (a->type != fourcc("ARMA") && a->type != fourcc("ARMO")) || !esm.subRecords(*a, one, oneScratch)) continue;
        for (const SubRecord& m : one)
            if (m.type == fourcc("MODL")) { out.push_back(zstr(m)); break; }
    }
    return out;
}

bool readWeapon(const EsmFile& esm, uint32_t formId, WeaponStats& w, std::string* why) {
    w = {};
    const Record* r = esm.byFormId(formId);
    if (!r || r->type != fourcc("WEAP")) {
        if (why) *why = "no es un arma";
        return false;
    }
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(*r, subs, scratch)) {
        if (why) *why = "no se pudo leer";
        return false;
    }
    w.formId = formId;
    w.edid = esm.editorId(*r);
    bool haveData = false;
    for (const SubRecord& s : subs) {
        uint32_t t = s.type;
        if (t == fourcc("FULL")) w.name = zstr(s);
        else if (t == fourcc("MODL")) w.model = zstr(s);
        else if (t == fourcc("MOD2")) w.casing = zstr(s);
        else if (t == fourcc("MOD4")) w.worldModel = zstr(s);
        else if (t == fourcc("NAM0") && s.size >= 4) w.ammo = u32(s.data);
        else if (t == fourcc("SNAM") && s.size >= 4) w.soundShoot3D = u32(s.data);
        else if (t == fourcc("XNAM") && s.size >= 4) w.soundShoot2D = u32(s.data);
        else if (t == fourcc("NAM7") && s.size >= 4) w.soundShootLoop = u32(s.data);
        else if (t == fourcc("TNAM") && s.size >= 4) w.soundSwingOrEmpty = u32(s.data);
        else if (t == fourcc("NAM6") && s.size >= 4) w.soundBlock = u32(s.data);
        else if (t == fourcc("NAM9") && s.size >= 4) w.soundEquip = u32(s.data);
        else if (t == fourcc("NAM8") && s.size >= 4) w.soundUnequip = u32(s.data);
        else if (t == fourcc("INAM") && s.size >= 4) w.impactData = u32(s.data);
        else if (t == fourcc("DATA") && s.size >= 15) {
            // valor, salud (estado máximo), peso, daño, tamaño del cargador
            w.value = int32_t(u32(s.data));
            w.health = int32_t(u32(s.data + 4));
            w.weight = f32(s.data + 8);
            w.damage = int16_t(u16(s.data + 12));
            w.clipSize = s.data[14];
            haveData = true;
        } else if (t == fourcc("NNAM")) w.node = zstr(s);
        else if (t == fourcc("DNAM") && s.size >= 120) {
            // Las de algunos robots (EyeBot1HP, la sierra del Sr. Manitas) son de un formato anterior: 120 o 124 bytes
            const uint8_t* d = s.data;
            w.anim = u32(d);
            w.animMult = f32(d + 4);
            w.reach = f32(d + 8);
            w.flags1 = d[12];
            w.ammoUse = std::max<uint8_t>(1, d[14]);
            w.reloadAnim = d[15] <= 10 ? d[15] : 0;
            w.minSpread = f32(d + 16);
            w.spread = f32(d + 20);
            w.sightFov = f32(d + 28);
            w.projectileId = u32(d + 36);
            w.vatsChance = d[40];
            w.attackAnim = d[41];
            w.numProjectiles = std::max<int>(1, d[42]);
            w.apCost = f32(d + 68);
            w.rumble[0] = f32(d + 72);
            w.rumble[1] = f32(d + 76);
            w.rumbleTime = f32(d + 80);
            w.minRange = f32(d + 44);
            w.maxRange = f32(d + 48);
            w.flags2 = u32(d + 56);
            w.attackMult = f32(d + 60);
            w.fireRate = f32(d + 64);
            w.attackShotsPerSec = f32(d + 88);
            w.reloadTime = f32(d + 92);
            w.skill = u32(d + 104);
            w.limbDamageMult = f32(d + 116);
            if (s.size >= 136) w.semiAutoDelayMin = f32(d + 128), w.semiAutoDelayMax = f32(d + 132);
        } else if (t == fourcc("CRDT") && s.size >= 8) {
            w.critDamage = int16_t(u16(s.data));
            w.critChanceMult = f32(s.data + 4);
            if (s.size >= 16) w.critEffect = u32(s.data + 12);
        }
    }
    if (!haveData) {
        if (why) *why = w.edid + " sin DATA";
        return false;
    }
    if (!(w.animMult > 0.05f)) w.animMult = 1;
    if (!(w.attackMult > 0.05f)) w.attackMult = 1;
    if (!(w.reach > 0.05f)) w.reach = 1;
    if (!(w.reloadTime > 0.1f) || w.reloadTime > 10) w.reloadTime = 1.5f;
    if (!(w.limbDamageMult > 0)) w.limbDamageMult = 1;
    if (w.projectileId) readProjectile(esm, w.projectileId, w.projectile);
    if (w.ammo) w.ammoName = fullName(esm, w.ammo);
    return true;
}

uint32_t mineWeaponOf(const EsmFile& esm, uint32_t projectile) {
    uint32_t best = 0;  // la primera: las de después son copias para una misión
    WeaponStats w;
    for (const Record& r : esm.records())
        if (r.type == fourcc("WEAP") && (!best || r.formId < best) && readWeapon(esm, r.formId, w) && w.mine() && w.projectileId == projectile)
            best = r.formId;
    return best;
}

bool readWeapon(const EsmFile& esm, const std::string& edid, WeaponStats& out, std::string* why) {
    const Record* r = esm.byEditorId(edid);
    if (!r) {
        if (why) *why = "no está " + edid;
        return false;
    }
    return readWeapon(esm, r->formId, out, why);
}

ImpactInfo impactInfo(const EsmFile& esm, uint32_t impactData, ImpactMaterial m) {
    ImpactInfo out;
    const Record* r = esm.byFormId(impactData);
    if (!r || r->type != fourcc("IPDS")) return out;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    uint32_t ipct = 0;
    if (!esm.subRecords(*r, subs, scratch)) return out;
    for (const SubRecord& s : subs)
        if (s.type == fourcc("DATA") && s.size >= uint32_t(4 * (m + 1))) ipct = u32(s.data + 4 * m);
    const Record* c = ipct ? esm.byFormId(ipct) : nullptr;
    if (!c || c->type != fourcc("IPCT")) return out;
    if (!esm.subRecords(*c, subs, scratch)) return out;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("SNAM") && s.size >= 4 && !out.sound) out.sound = u32(s.data);
        else if (s.type == fourcc("MODL") && out.model.empty()) out.model = zstr(s);
        else if (s.type == fourcc("DODT") && s.size >= 16) {
            // ancho mínimo y máximo, alto mínimo y máximo, profundidad, brillo...
            out.decalW[0] = f32(s.data), out.decalW[1] = f32(s.data + 4);
            out.decalH[0] = f32(s.data + 8), out.decalH[1] = f32(s.data + 12);
            if (s.size >= 36) {
                out.fourTiles = !(s.data[29] & 0x08);
                for (int k = 0; k < 3; ++k) out.color[k] = float(s.data[32 + k]) / 255.0f;
            }
        } else if (s.type == fourcc("DATA") && s.size >= 24) {
            out.duration = f32(s.data);
            out.orientation = u32(s.data + 4);
            out.angle = f32(s.data + 8);
            out.spacing = f32(s.data + 12);
            out.noDecal = (u32(s.data + 20) & 1) != 0;
        } else if (s.type == fourcc("DNAM") && s.size >= 4) {
            std::vector<SubRecord> ts;
            std::vector<uint8_t> tscratch;
            const Record* tx = esm.byFormId(u32(s.data));
            if (tx && tx->type == fourcc("TXST") && esm.subRecords(*tx, ts, tscratch))
                for (const SubRecord& t : ts)
                    if (t.type == fourcc("TX00")) out.decal = zstr(t);
        }
    }
    return out;
}

uint32_t impactSound(const EsmFile& esm, uint32_t impactData, ImpactMaterial m) { return impactInfo(esm, impactData, m).sound; }

ImpactMaterial guessMaterial(const std::string& model, const std::vector<std::string>& textures) {
    // Palabras de las rutas (en minúsculas) y el material que suelen ser. Primero el modelo, luego las texturas.
    static const std::pair<const char*, ImpactMaterial> kWords[] = {
        {"glass", kMatGlass},      {"window", kMatGlass},     {"bottle", kMatGlass},    {"water", kMatWater},
        {"wood", kMatWood},        {"crate", kMatWood},       {"plank", kMatWood},      {"board", kMatWood},
        {"tree", kMatWood},        {"desk", kMatWood},        {"chair", kMatWood},      {"table", kMatWood},
        {"cloth", kMatCloth},      {"mattress", kMatCloth},   {"couch", kMatCloth},     {"rug", kMatCloth},
        {"curtain", kMatCloth},    {"pillow", kMatCloth},     {"bed", kMatCloth},       {"sofa", kMatCloth},
        {"landscape", kMatDirt},   {"dirt", kMatDirt},        {"rubble", kMatDirt},     {"sand", kMatDirt},
        {"grass", kMatGrass},      {"rock", kMatStone},       {"concrete", kMatStone},  {"brick", kMatStone},
        {"stone", kMatStone},      {"cave", kMatStone},       {"tile", kMatStone},      {"plaster", kMatStone},
        {"barrel", kMatHollowMetal}, {"locker", kMatHollowMetal}, {"cabinet", kMatHollowMetal},
        {"pipe", kMatHollowMetal}, {"duct", kMatHollowMetal}, {"car", kMatHollowMetal}, {"vault", kMatMetal},
        {"metal", kMatMetal},      {"steel", kMatMetal},      {"rust", kMatMetal},      {"iron", kMatMetal},
    };
    auto find = [&](const std::string& path, ImpactMaterial& out) {
        std::string p = path;
        for (char& ch : p) ch = char(std::tolower(uint8_t(ch)));
        // Solo el nombre y la carpeta de dentro (no "meshes\\architecture\\...", que no dice nada del material)
        size_t sl = p.rfind('\\');
        size_t from = sl == std::string::npos ? 0 : p.rfind('\\', sl - 1);
        std::string tail = p.substr(from == std::string::npos ? 0 : from);
        for (const auto& [w, m] : kWords)
            if (tail.find(w) != std::string::npos) { out = m; return true; }
        return false;
    };
    ImpactMaterial m = kMatStone;
    if (find(model, m)) return m;
    std::map<int, int> votes;
    for (const std::string& t : textures) {
        ImpactMaterial tm;
        if (find(t, tm)) ++votes[tm];
    }
    int best = 0;
    for (const auto& [k, n] : votes)
        if (n > best) best = n, m = ImpactMaterial(k);
    return m;
}

}  // namespace f3
