#include "actor.h"
#include "weapon.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <functional>
#include <utility>

#include "data/bsa.h"
#include "data/nif_fx.h"
#include "world/face_anim.h"
#include "world/cell.h"
#include "world/inventory.h"
#include "world/leveled.h"
#include "world/relief.h"

namespace f3 {
namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
float rdf(const uint8_t* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}
std::string zstr(const SubRecord& s) {
    return std::string(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
}
std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}

// Ranuras del cuerpo (BMDT)
constexpr uint32_t kSlotHead = 0x1, kSlotHair = 0x2, kSlotUpper = 0x4, kSlotLeftHand = 0x8, kSlotRightHand = 0x10;
constexpr uint32_t kSlotHat = 0x400, kSlotMask = 0x4000;

// Plantilla (ACBS, bytes 22-23)
constexpr uint16_t kTplTraits = 0x1, kTplModel = 0x40, kTplInventory = 0x100;

constexpr int kSkinShader = 14;  // BSShaderPPLightingProperty: piel

const char* kIdleAnim = "meshes\\characters\\_male\\locomotion\\mtidle.kf";

}  // namespace

bool initiallyEnabled(const EsmFile& esm, const Record& ref) {
    const Record* r = &ref;
    bool invert = false;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (int depth = 0; depth < 16 && r; ++depth) {
        bool enabled = (r->flags & 0x800) == 0;
        if (!enabled) return invert;
        uint32_t parent = 0;
        bool opposite = false;
        if (esm.subRecords(*r, subs, scratch))
            for (const SubRecord& s : subs)
                if (s.type == fourcc("XESP") && s.size >= 5) {
                    parent = rd32(s.data);
                    opposite = (s.data[4] & 1) != 0;
                }
        if (!parent) return !invert;
        // Activada si el padre lo está (o al revés, con la opción "opposite")
        if (opposite) invert = !invert;
        r = esm.byFormId(parent);
    }
    return !invert;
}

bool placedDead(const EsmFile& esm, const Record& ref) {
    if (ref.type != fourcc("ACHR") && ref.type != fourcc("ACRE")) return false;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    uint32_t base = 0;
    if (!esm.subRecords(ref, subs, scratch)) return false;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("XRGD") && s.size >= 28) return true;
        if (s.type == fourcc("NAME") && s.size >= 4) base = rd32(s.data);
    }
    LeveledScope scope(ref.formId);
    for (int depth = 0; depth < 8 && base; ++depth) {
        const Record* b = esm.byFormId(base);
        if (!b || !esm.subRecords(*b, subs, scratch)) return false;
        uint16_t use = 0;
        uint32_t tpl = 0;
        int health = -1;
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("ACBS") && s.size >= 24) use = rd16(s.data + 22);
            else if (s.type == fourcc("TPLT") && s.size >= 4) tpl = rd32(s.data);
            else if (s.type == fourcc("DATA") && b->type == fourcc("CREA") && s.size >= 6) health = rd16(s.data + 4);
            else if (s.type == fourcc("DATA") && b->type == fourcc("NPC_") && s.size >= 4) health = int(rd32(s.data));
        }
        if (!tpl || !(use & 0x2)) return health == 0;
        base = pickLeveled(esm, tpl, b->type);
    }
    return false;
}

void rigWorld(const ActorRig& rig, float t, std::vector<NifXform>& world) {
    std::map<std::string, KfKey> pose;
    if (rig.anim && rig.anim->duration > 0) {
        float d = rig.anim->duration;
        t = std::fmod(t, d);
        if (t < 0) t += d;
        rig.anim->sample(t, pose);
    }
    PoseFix fix = rig.fix;
    poseSkeleton(*rig.skeleton, pose, world, &fix);
}

void skinPalette(const NifSkin& skin, const std::vector<NifXform>& world, std::vector<NifXform>& out) {
    out.resize(skin.bones.size());
    for (size_t b = 0; b < skin.bones.size(); ++b) {
        int n = b < skin.node.size() ? skin.node[b] : -1;
        out[b] = (n >= 0 && size_t(n) < world.size()) ? world[size_t(n)] * skin.boneSkin[b] : NifXform();
    }
}

uint32_t ActorBuilder::firstOfLeveled(uint32_t id, uint32_t wantType, int depth) {
    return pickLeveled(esm_, id, wantType, depth);
}

bool ActorBuilder::resolveNpc(const Record& npc, NpcInfo& info, int depth) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (depth > 6 || !esm_.subRecords(npc, subs, scratch)) return false;
    uint16_t tpl = 0;
    uint32_t tplId = 0;
    uint32_t flags = 0;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("ACBS") && s.size >= 24) {
            flags = rd32(s.data);
            tpl = rd16(s.data + 22);
        } else if (s.type == fourcc("TPLT") && s.size >= 4) {
            tplId = rd32(s.data);
        }
    }
    NpcInfo base;
    bool hasBase = false;
    if (tplId && tpl) {
        uint32_t t = firstOfLeveled(tplId, fourcc("NPC_"), 0);
        if (const Record* tr = t ? esm_.byFormId(t) : nullptr) hasBase = resolveNpc(*tr, base, depth + 1);
    }
    bool useTraits = hasBase && (tpl & kTplTraits);
    bool useInv = hasBase && (tpl & kTplInventory);
    bool useModel = hasBase && (tpl & kTplModel);
    info.female = useTraits ? base.female : (flags & 1) != 0;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("RNAM") && s.size >= 4 && !useTraits) info.race = rd32(s.data);
        else if (s.type == fourcc("HNAM") && s.size >= 4 && !useTraits) info.hair = rd32(s.data);
        else if (s.type == fourcc("ENAM") && s.size >= 4 && !useTraits) info.eyes = rd32(s.data);
        else if (s.type == fourcc("PNAM") && s.size >= 4 && !useTraits) info.headParts.push_back(rd32(s.data));
        else if (s.type == fourcc("HCLR") && s.size >= 3 && !useTraits) {
            info.hasHairColor = true;
            for (int k = 0; k < 3; ++k) info.hairColor[k] = s.data[k] / 255.0f;
        } else if (s.type == fourcc("CNTO") && s.size >= 8 && !useInv) {
            info.items.push_back(rd32(s.data));
        } else if (s.type == fourcc("MODL") && !useModel) {
            info.skeleton = zstr(s);
        }
    }
    if (useTraits) {
        info.race = base.race;
        info.hair = base.hair;
        info.eyes = base.eyes;
        info.headParts = base.headParts;
        info.hasHairColor = base.hasHairColor;
        std::memcpy(info.hairColor, base.hairColor, sizeof(info.hairColor));
    }
    if (useInv) info.items = base.items;
    if (useModel) info.skeleton = base.skeleton;
    return info.race != 0;
}

// Boca, dientes, lengua y ojos cuelgan del hueso de la cabeza, con los ejes de ese hueso. Su raíz trae el giro que
// los pone así, menos en la boca, los dientes y la lengua de las niñas (*HumanChildFemale), que vienen sin él y salían
// giradas 90°: se les pone el mismo.
void alignHeadPart(NifModel& m) {
    if (m.nodes.empty()) return;
    const NifXform old = m.nodes[0].local;
    if (old.r[0] < 0.99f || old.r[4] < 0.99f || old.r[8] < 0.99f) return;  // ya trae giro
    NifXform turn;
    const float r[9] = {0, 0, 1, 0, 1, 0, -1, 0, 0};
    std::memcpy(turn.r, r, sizeof(r));
    for (NifNode& n : m.nodes) n.world = turn * n.world;
    m.nodes[0].local = turn * old;
    for (NifShape& sh : m.shapes) {
        if (sh.skinned) continue;
        if (sh.parentNode < 0) sh.local = turn * sh.local;
        for (size_t i = 0; i + 2 < sh.positions.size(); i += 3) turn.apply(&sh.positions[i], &sh.positions[i]);
        for (size_t i = 0; i + 2 < sh.normals.size(); i += 3) turn.applyDir(&sh.normals[i], &sh.normals[i]);
        turnTangents(turn, sh.tangents, sh.tangents);
    }
}

// Los cuerpos y articulaciones de un esqueleto, para la caída con física (nullptr si no trae)
static std::shared_ptr<const NifRagdoll> readRagdoll(const GameData& data, const std::string& path, const NifModel& skel) {
    std::vector<uint8_t> bytes;
    std::string key = BsaArchive::normalize(path);
    if (key.rfind("meshes\\", 0) != 0) key = "meshes\\" + key;
    auto r = std::make_shared<NifRagdoll>();
    if (!data.read(key, bytes) || !loadNifRagdoll(bytes.data(), bytes.size(), skel, *r)) return nullptr;
    return r;
}

bool ActorBuilder::loadModel(const std::string& path, NifModel& out) {
    std::vector<uint8_t> bytes;
    std::string key = BsaArchive::normalize(path);
    if (key.rfind("meshes\\", 0) != 0) key = "meshes\\" + key;
    return data_.read(key, bytes) && loadNif(bytes.data(), bytes.size(), out, nullptr);
}

const ActorBuilder::Skeleton* ActorBuilder::skeleton(const std::string& path, const std::vector<std::string>& idleAnims) {
    std::string key = lower(path);
    for (const std::string& a : idleAnims) key += "|" + lower(a);
    auto it = skeletons_.find(key);
    if (it != skeletons_.end()) return it->second.get();
    auto& slot = skeletons_[key];
    auto skel = std::make_shared<NifModel>();
    if (!loadModel(path, *skel) || skel->nodes.empty()) return nullptr;
    skel->ragdoll = readRagdoll(data_, path, *skel);
    auto anim = std::make_shared<KfAnim>();
    bool haveAnim = false;
    std::vector<uint8_t> bytes;
    for (const std::string& a : idleAnims) {
        std::string ak = BsaArchive::normalize(a);
        if (ak.rfind("meshes\\", 0) != 0) ak = "meshes\\" + ak;
        if (data_.read(ak, bytes) && loadKf(bytes.data(), bytes.size(), *anim, nullptr) && anim->duration > 0) {
            haveAnim = true;
            break;
        }
        *anim = {};
    }
    if (!haveAnim) anim.reset();
    auto sk = std::make_unique<Skeleton>();
    std::map<std::string, KfKey> pose;
    if (anim) anim->sample(0, pose);
    std::vector<NifXform> world;
    poseSkeleton(*skel, pose, world, &sk->rig.fix);
    for (size_t i = 0; i < skel->nodes.size(); ++i) {
        std::string n = lower(skel->nodes[i].name);
        sk->frame0[n] = world[i];
        sk->index.emplace(n, int(i));
    }
    sk->rig.skeleton = skel;
    sk->rig.anim = anim;
    slot = std::move(sk);
    return slot.get();
}

// Ruta de un .egt de la raza ("Characters\\_Male\\UpperBodyHumanMale.egt") como clave de GameData
static std::string egtKey(const std::string& egt) {
    std::string k = BsaArchive::normalize(egt);
    if (k.rfind("meshes\\", 0) != 0) k = "meshes\\" + k;
    return k;
}

bool ActorBuilder::build(const Record& npc, NifModel& out, std::string& key, float& scale, ActorRig& rig, std::string* why,
                         const std::vector<uint32_t>* extraItems, const ActorLook* look, bool headOnly) {
    out = {};
    scale = 1;
    faceSource_.clear();
    NpcInfo info;
    if (!resolveNpc(npc, info, 0)) { if (why) *why = "sin raza"; return false; }
    // Lo mismo que lleva en la partida (el reparto de las listas de objetos sale igual)
    if (LeveledScope::current()) {
        info.items.clear();
        ItemDb items(esm_);
        for (const auto& [form, n] : items.contents(npc.formId, currentSpawn().level)) info.items.push_back(form);
    }
    // Cara: la del ESM (con su plantilla), o la que manda (editor de cara, FaceState: jugador, MatchRace...)
    {
        ActorLook esmLook, l;
        bool hasEsm = readNpcLook(esm_, npc, esmLook);
        bool over = false;
        if (look) { l = *look; over = true; }
        else if (FaceState::get().lookFor(esm_, npc.formId, l)) over = true;
        if (over) {
            info.race = l.race;
            info.female = l.female;
            if (l.hair) info.hair = l.hair;
            if (l.eyes) info.eyes = l.eyes;
            info.headParts = l.headParts;
            info.hasHairColor = l.hasHairColor;
            std::memcpy(info.hairColor, l.hairColor, sizeof(info.hairColor));
            info.faceChanged = !hasEsm || !esmLook.hasFace || std::memcmp(l.face.ts, esmLook.face.ts, sizeof(l.face.ts)) != 0;
            info.raceChanged = !hasEsm || l.race != esmLook.race;
        } else if (hasEsm) l = esmLook;
        // El color de cara del NPC_ (FGTS) va sobre el de su raza: el juego suma los dos (medido contra sus facemods y bodymods).
        // Sin esto, el cuerpo, las manos y las caras sin facemod de los negros salían blancos
        if (l.hasFace) addRaceTone(esm_, l);
        info.hasFace = l.hasFace;
        info.face = l.face;
        if (!info.hasFace) {
            // Sin FaceGen propio: la cara media de la raza
            RaceInfo ri;
            if (readRace(esm_, info.race, ri) && ri.hasFace[info.female ? 1 : 0]) {
                info.face = ri.face[info.female ? 1 : 0];
                info.hasFace = true;
            }
            info.faceChanged = true;
        }
    }
    // Un muerto al que le han quitado ropa. A los niños no: no se les puede matar
    if (std::vector<uint32_t> left; LeveledScope::current() && wornBy(LeveledScope::current(), left)) {
        RaceInfo ri;
        if (readRace(esm_, info.race, ri) && !ri.child) info.items = left;
    }
    if (onlyExtraItems) info.items.clear();
    if (extraItems) info.items.insert(info.items.begin(), extraItems->begin(), extraItems->end());
    // Muchos NPC_ con plantilla traen "marker_creature.nif" en vez del esqueleto y no la heredan (Stockholm, los clientes
    // de Moriarty, los caballeros de la Ciudadela): sin huesos no se veía su cuerpo ni su arma. Las personas solo tienen uno.
    if (lower(info.skeleton).find("skeleton") == std::string::npos) info.skeleton = "characters\\_male\\skeleton.nif";
    const Record* race = esm_.byFormId(info.race);
    if (!race || race->type != fourcc("RACE")) { if (why) *why = "raza desconocida"; return false; }

    // Raza: cabeza (NAM0) y cuerpo (NAM1), cada uno con su parte de hombre (MNAM) y de mujer (FNAM).
    // Cada pieza empieza con INDX y lleva MODL y/o ICON (textura).
    struct Part { std::string model, texture; };
    std::map<int, Part> head, body;
    {
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        esm_.subRecords(*race, subs, scratch);
        int section = -1;  // 0 cabeza, 1 cuerpo
        bool sexOk = false;
        int index = -1;
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("NAM0")) { section = 0; index = -1; }
            else if (s.type == fourcc("NAM1")) { section = 1; index = -1; }
            else if (s.type == fourcc("MNAM")) { sexOk = !info.female; index = -1; }
            else if (s.type == fourcc("FNAM")) { sexOk = info.female; index = -1; }
            else if (s.type == fourcc("INDX") && s.size >= 4) index = int(rd32(s.data));
            else if (s.type == fourcc("DATA") && s.size >= 28 && section < 0)
                scale = rdf(s.data + (info.female ? 20 : 16));  // altura de hombre (16) o de mujer (20)
            else if ((s.type == fourcc("MODL") || s.type == fourcc("ICON")) && section >= 0 && sexOk && index >= 0) {
                Part& p = (section == 0 ? head : body)[index];
                (s.type == fourcc("MODL") ? p.model : p.texture) = zstr(s);
            }
        }
    }
    if (!(scale > 0.3f && scale < 3.0f)) scale = 1;

    // Ropa: lo primero de cada ranura en el inventario
    uint32_t taken = 0;
    struct WornPart { std::string model; uint32_t slots, id, overrides; };
    std::vector<WornPart> armor;
    for (uint32_t item : info.items) {
        uint32_t id = firstOfLeveled(item, fourcc("ARMO"), 0);
        const Record* a = id ? esm_.byFormId(id) : nullptr;
        if (!a) continue;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        if (!esm_.subRecords(*a, subs, scratch)) continue;
        uint32_t slots = 0;
        std::string male, female;
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("BMDT") && s.size >= 4) slots = rd32(s.data);
            else if (s.type == fourcc("MODL")) male = zstr(s);
            else if (s.type == fourcc("MOD3")) female = zstr(s);
        }
        std::string m = info.female && !female.empty() ? female : male;
        if (!slots || (slots & taken) || m.empty()) continue;
        if (headOnly && !(slots & (kSlotHead | kSlotHair | kSlotHat | kSlotMask | 0x800 | 0x200))) continue;
        taken |= slots;
        armor.push_back({m, slots, id, info.female && !female.empty() ? fourcc("MO3S") : fourcc("MODS")});
    }
    slots_ = taken;

    // Textura de los ojos (EYES)
    std::string eyeTex;
    if (const Record* e = info.eyes ? esm_.byFormId(info.eyes) : nullptr) {
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        if (esm_.subRecords(*e, subs, scratch))
            for (const SubRecord& s : subs)
                if (s.type == fourcc("ICON")) eyeTex = zstr(s);
    }

    // Piezas: (modelo, textura que sustituye a la del NIF, tinte de pelo, dónde cuelgan sus partes rígidas).
    // Las partes rígidas vienen en el espacio de un hueso: el pelo y los sombreros en el de la malla de la cabeza
    // (ejes del cuerpo, origen a la altura de la cabeza), los ojos en el del hueso de la cabeza y el Pip-Boy en el
    // del antebrazo izquierdo.
    enum Attach { kRoot, kHeadBone, kHeadSkin, kForearm };
    constexpr uint32_t kHeadSlots = kSlotHead | kSlotHair | kSlotHat | kSlotMask | 0x800 | 0x200;
    constexpr uint32_t kSlotPipBoy = 0x40;
    // shape: solo esa forma del modelo (el pelo trae "NoHat" y "Hat"); egmModel: de dónde sale su .egm, si no es
    // del propio modelo
    struct Piece {
        std::string model, texture;
        bool hair;
        Attach attach;
        std::string shape, egmModel;
        uint32_t armorId = 0, overrides = 0;
        Piece(std::string m, std::string t, bool h, Attach a, std::string s = {}, std::string e = {})
            : model(std::move(m)), texture(std::move(t)), hair(h), attach(a), shape(std::move(s)), egmModel(std::move(e)) {}
    };
    std::vector<Piece> pieces;
    for (const auto& [m, slots, id, field] : armor) {
        pieces.push_back({m, "", false, (slots & kSlotPipBoy) ? kForearm : (slots & kHeadSlots) ? kHeadSkin : kRoot});
        pieces.back().armorId = id;
        pieces.back().overrides = field;
    }
    // La piel de cada uno, con su tono: cuerpo, manos y cabeza. La lleva también la que enseña la ropa, que trae sus propias formas de
    // piel dentro del NIF (los brazos y el escote de Three Dog) con la textura de una persona blanca. Se hace solo si hace falta
    enum Skin { kBody, kLeft, kRight, kFace, kSkins };
    std::function<std::string(Skin)> makeSkin;
    std::string madeSkin[kSkins];
    bool triedSkin[kSkins] = {};
    auto skinOf = [&](Skin s) -> const std::string& {
        if (!triedSkin[s]) triedSkin[s] = true, madeSkin[s] = makeSkin(s);
        return madeSkin[s];
    };
    {
        // Piel del cuerpo y de las manos con el mismo tono que la cara: su .egt (el del torso va en el INDX 3 del
        // cuerpo de la raza; los de las manos se llaman igual cambiando "upperbody[human]" por "lefthand" /
        // "righthand") con las coordenadas de textura de la cara, horneado como la cara
        std::string bodyEgt = lower(body[3].model), suffix;
        if (size_t q = bodyEgt.find("upperbody"); q != std::string::npos) {
            suffix = bodyEgt.substr(q + 9);
            if (suffix.rfind("human", 0) == 0) suffix = suffix.substr(5);
        }
        for (int h = 1; h <= 2 && closeHands; ++h) {
            std::string& t = body[h].texture;
            const size_t dot = t.rfind('.');
            if (dot == std::string::npos) continue;
            const std::string near = t.substr(0, dot) + "_1st" + t.substr(dot);
            if (data_.exists(lower(near).rfind("textures\\", 0) == 0 ? near : "textures\\" + near)) t = near;
        }
        auto skin = [&](const std::string& tex, const std::string& egt) {
            if (!faceGen_ || !info.hasFace || tex.empty() || egt.empty() || !data_.exists(egtKey(egt))) return tex;
            std::string baked = bakeFaceTexture(data_, tex, egt, info.face, 0, info.race, info.female, closeHands ? 1024 : bakedSkinSize);
            return baked.empty() ? tex : baked;
        };
        std::string dir = bodyEgt.substr(0, bodyEgt.find_last_of('\\') + 1);
        auto handEgt = [&](const char* side) { return suffix.empty() ? std::string() : dir + side + suffix; };
        const std::string egts[3] = {bodyEgt, handEgt("lefthand"), handEgt("righthand")};
        makeSkin = [this, &info, &npc, &head, &body, skin, egts](Skin s) {
            if (s != kFace) return skin(body[s].texture, egts[s]);
            // La cara: la de la raza con el mapa de detalle de FaceGen, horneada
            const std::string& tex = head[0].texture;
            if (!faceGen_ || !info.hasFace || tex.empty()) return tex;
            std::string baked = bakeFaceTexture(data_, tex, head[0].model, info.face, info.faceChanged ? 0 : npc.formId, info.race, info.female, bakedSkinSize,
                                                &faceSource_, !info.raceChanged);
            return baked.empty() ? tex : baked;
        };
        const uint32_t slots[3] = {kSlotUpper, kSlotLeftHand, kSlotRightHand};
        for (int b = 0; b < 3 && !headOnly; ++b)
            if (!(taken & slots[b]) && !body[b].model.empty()) pieces.push_back({body[b].model, skinOf(Skin(b)), false, kRoot});
    }
    // Solo la ranura de la cabeza la sustituye. La de máscara no: la llevan todas las gafas (Jonas) y los cascos con la
    // cara al aire (guardias del Refugio), y quitarla los dejaba sin cara; los cascos cerrados traen las dos.
    if (!(taken & kSlotHead) && !head[0].model.empty()) {
        pieces.push_back({head[0].model, skinOf(kFace), false, kHeadSkin});
        // Boca, dientes de abajo y de arriba y lengua: van en el espacio del hueso de la cabeza, como los ojos
        for (int e : {2, 3, 4, 5})
            if (!head[e].model.empty()) pieces.push_back({head[e].model, head[e].texture, false, kHeadBone});
        for (int e : {6, 7})  // ojos
            if (!head[e].model.empty()) pieces.push_back({head[e].model, eyeTex, false, kHeadBone});
        // Partes extra del NPC (HDPT): cejas, barba, bigote. Se tiñen como el pelo.
        for (uint32_t hp : info.headParts) {
            const Record* h = esm_.byFormId(hp);
            if (!h || h->type != fourcc("HDPT")) continue;
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            if (esm_.subRecords(*h, subs, scratch))
                for (const SubRecord& s : subs)
                    if (s.type == fourcc("MODL")) { pieces.push_back({zstr(s), "", true, kHeadSkin}); break; }
        }
    }
    // Pelo, como en el original: lo que ocupa la cabeza lo quita entero. Con sombrero se ve la forma "Hat", la recortada que
    // queda por dentro, aunque el sombrero ocupe también la ranura del pelo. Sin sombrero, o si ese pelo no tiene "Hat",
    // la "NoHat", salvo que la ranura del pelo esté ocupada. Nunca las dos.
    if (!(taken & kSlotHead) && info.hair) {
        if (const Record* h = esm_.byFormId(info.hair)) {
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            if (esm_.subRecords(*h, subs, scratch))
                for (const SubRecord& s : subs)
                    if (s.type == fourcc("MODL")) {
                        std::string m = zstr(s);
                        bool hat = false;
                        if (NifModel hm; (taken & kSlotHat) && loadModel(m, hm))
                            for (const NifShape& sh : hm.shapes) hat = hat || lower(sh.name) == "hat";
                        if (!hat && (taken & kSlotHair)) break;
                        pieces.push_back({m, "", true, kHeadSkin, hat ? "hat" : "nohat", hairEgmModel(m, hat)});
                        break;
                    }
        }
    }
    if (pieces.empty()) { if (why) *why = "sin piezas"; return false; }

    const Skeleton* sk = skeleton(info.skeleton, {kIdleAnim});
    if (!sk) { if (why) *why = "sin esqueleto " + info.skeleton; return false; }
    rig = sk->rig;
    const auto* bones = &sk->frame0;
    auto nodeOf = [&](const std::string& bone) {
        auto it = sk->index.find(lower(bone));
        return it == sk->index.end() ? 0 : it->second;  // como el juego: hueso que falta -> raíz del esqueleto
    };

    auto faceRig = std::make_shared<FaceRig>();
    NifXform headBone, forearm;
    if (auto hb = bones->find("bip01 head"); hb != bones->end()) headBone = hb->second;
    if (auto fb = bones->find("bip01 l forearm"); fb != bones->end()) forearm = fb->second;
    // Espacio de la malla de la cabeza -> actor: hueso de la cabeza posado · (malla -> hueso) de la piel de la cabeza
    NifXform headSkin = headBone;
    NifXform headBoneInv = headBone.inverse();
    {
        NifModel hm;
        std::string hp = head[0].model.empty() ? std::string() : head[0].model;
        if (!hp.empty() && loadModel(hp, hm))
            for (const NifShape& sh : hm.shapes) {
                if (!sh.skinned) continue;
                for (size_t b = 0; b < sh.skin.bones.size(); ++b)
                    if (lower(sh.skin.bones[b]) == "bip01 head") headSkin = headBone * sh.skin.boneSkin[b];
                break;
            }
    }

    key = lower(info.skeleton);
    if (headOnly) key += "|cabeza";
    for (const auto& part : armor) key += "|armor" + std::to_string(part.id) + ":" + std::to_string(part.overrides);
    for (const Piece& p : pieces) key += "|" + lower(p.model) + "#" + lower(p.texture) + (p.shape.empty() ? "" : "@" + p.shape);
    if (faceGen_ && info.hasFace) {
        // Cada cara es distinta: la geometría entra en la clave
        uint64_t h = 1469598103934665603ull;
        auto mix = [&](const void* d, size_t n) {
            const uint8_t* b = static_cast<const uint8_t*>(d);
            for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
        };
        mix(info.face.gs, sizeof(info.face.gs));
        mix(info.face.ga, sizeof(info.face.ga));
        char buf[32];
        std::snprintf(buf, sizeof(buf), "|fg%016llx", static_cast<unsigned long long>(h));
        key += buf;
    }
    if (info.hasHairColor) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "|hc%.2f,%.2f,%.2f", info.hairColor[0], info.hairColor[1], info.hairColor[2]);
        key += buf;
    }

    for (const Piece& p : pieces) {
        NifModel m;
        if (!loadModel(p.model, m)) continue;
        if (p.armorId)
            if (const Record* armorRecord = esm_.byFormId(p.armorId))
                alternateTextures(esm_, data_, *armorRecord, p.overrides, m);
        if (p.attach == kHeadBone) alignHeadPart(m);
        if (!p.shape.empty()) {
            // Una sola forma (si el modelo la trae; si no, todas)
            bool has = false;
            for (const NifShape& sh : m.shapes) has = has || lower(sh.name) == p.shape;
            if (has)
                m.shapes.erase(std::remove_if(m.shapes.begin(), m.shapes.end(),
                                              [&](const NifShape& sh) { return lower(sh.name) != p.shape; }),
                               m.shapes.end());
        }
        const bool facePiece = p.attach != kRoot && p.attach != kForearm;
        // FaceGen: las piezas de la cabeza con su .egm (cabeza, ojos, boca, pelo, barba, sombreros) se deforman
        // antes de posar
        std::shared_ptr<const Egm> egm;
        if (faceGen_ && info.hasFace && facePiece) {
            egm = FaceGenLibrary::get().egm(data_, p.egmModel.empty() ? p.model : p.egmModel);
            if (egm) applyFaceGeometry(*egm, info.face, m);
        }
        // Gestos (.tri): deltas por forma, en el espacio de lo que se sube a la GPU (datos de la forma si tiene piel;
        // si es rígida, el del modelo, como hace applyFaceGeometry)
        std::vector<FaceShapeRig> pieceRigs(m.shapes.size());
        if (facePiece)
            for (size_t si = 0; si < m.shapes.size(); ++si) {
                const NifShape& sh = m.shapes[si];
                uint32_t nv = uint32_t((sh.skinned ? sh.rawPositions : sh.positions).size() / 3);
                FaceShapeRig& r = pieceRigs[si];
                if (!faceMorphsFor(data_, p.model, nv, egm.get(), info.hasFace ? &info.face : nullptr, r)) continue;
                if (!sh.skinned) {
                    NifXform x = sh.local;
                    if (sh.parentNode >= 0 && size_t(sh.parentNode) < m.nodes.size())
                        x = m.nodes[size_t(sh.parentNode)].world * sh.local;
                    for (int k = 0; k < kFaceMorphs; ++k)
                        for (size_t i = 0; i + 2 < r.d[k].size(); i += 3) {
                            float o[3];
                            x.applyDir(&r.d[k][i], o);
                            for (int a = 0; a < 3; ++a) r.d[k][i + size_t(a)] = o[a] * x.s;
                        }
                }
            }
        poseSkinnedShapes(m, [](const void* ctx, const std::string& bone, NifXform& w) {
            const auto& b = *static_cast<const std::map<std::string, NifXform>*>(ctx);
            auto it = b.find(lower(bone));
            if (it == b.end()) return false;
            w = it->second;
            return true;
        }, bones);
        for (size_t si = 0; si < m.shapes.size(); ++si) {
            NifShape& sh = m.shapes[si];
            // Tapas de desmembramiento: solo se ven al cortar un miembro
            if (lower(sh.diffuse).find("\\gore\\") != std::string::npos) continue;
            std::string t = p.texture;
            if (t.empty() && !p.hair && sh.shaderType == kSkinShader) {  // piel que enseña la ropa
                const std::string was = lower(sh.diffuse), part = lower(sh.name);
                const Skin s = was.find("head") != std::string::npos   ? kFace
                               : was.find("hand") == std::string::npos ? kBody
                               : part.find("right") != std::string::npos ? kRight
                                                                         : kLeft;
                t = skinOf(s);
                if (!t.empty()) key += "|piel" + std::to_string(out.shapes.size()) + "#" + lower(t);
            }
            // El cuerpo de la raza trae su ropa interior como una forma más, con su textura: esa no es piel
            const bool underwear = lower(sh.diffuse).find("\\underwear\\") != std::string::npos;
            if (!t.empty() && !underwear) {
                if (lower(t).rfind("textures\\", 0) != 0) t = "textures\\" + t;
                sh.diffuse = t;
                if (const size_t n = sh.relief.rfind("_n.dds"); closeHands && n != std::string::npos && sh.relief.find("\\hand") != std::string::npos)
                    if (const std::string near = sh.relief.substr(0, n) + "_1st_n.dds"; data_.exists(near)) sh.relief = near;
            }
            sh.hair = p.hair && sh.alphaBlend && !sh.unlit;
            if (sh.hair) sh.gloss = 0;  // el alfa del relieve de los pelos no es su brillo
            if (p.hair && info.hasHairColor) {
                size_t nv = sh.positions.size() / 3;
                sh.colors.assign(nv * 4, 255);
                for (size_t v = 0; v < nv; ++v)
                    for (int k = 0; k < 3; ++k) sh.colors[v * 4 + k] = uint8_t(info.hairColor[k] * 255.0f + 0.5f);
            }
            // Parte rígida: cuelga de su hueso. Se convierte en una piel de un solo hueso para animarla igual.
            if (!sh.skinned) {
                const char* bone = p.attach == kForearm ? "bip01 l forearm" : p.attach == kRoot ? "" : "bip01 head";
                NifXform toBone;  // espacio de la pieza -> espacio del hueso
                if (p.attach == kHeadSkin) toBone = headBoneInv * headSkin;
                size_t nv = sh.positions.size() / 3;
                sh.rawPositions = sh.positions;
                sh.rawNormals = sh.normals;
                sh.skin = {};
                sh.skin.bones.push_back(bone);
                sh.skin.boneSkin.push_back(toBone);
                sh.skin.vBone.assign(nv * 4, 0);
                sh.skin.vWeight.assign(nv * 4, 0.0f);
                for (size_t v = 0; v < nv; ++v) sh.skin.vWeight[v * 4] = 1.0f;
                sh.skinned = true;
                NifXform x = (p.attach == kRoot ? NifXform() : bones->count(bone) ? bones->at(bone) : NifXform()) * toBone;
                if (p.attach == kRoot) x = NifXform();
                for (size_t v = 0; v < nv; ++v) x.apply(&sh.positions[v * 3], &sh.positions[v * 3]);
                if (sh.normals.size() == nv * 3)
                    for (size_t v = 0; v < nv; ++v) x.applyDir(&sh.normals[v * 3], &sh.normals[v * 3]);
                sh.rawTangents = sh.tangents;
                turnTangents(x, sh.rawTangents, sh.tangents);
            }
            sh.skin.node.clear();
            for (const std::string& b : sh.skin.bones) sh.skin.node.push_back(b.empty() ? -1 : nodeOf(b));
            if (!pieceRigs[si].empty()) {
                FaceShapeRig r = std::move(pieceRigs[si]);
                r.shape = int(out.shapes.size());
                r.base = sh.rawPositions;
                faceRig->shapes.push_back(std::move(r));
            }
            out.shapes.push_back(std::move(sh));
        }
    }
    if (out.shapes.empty()) { if (why) *why = "piezas sin geometría"; return false; }
    if (!faceRig->shapes.empty()) FaceRigs::get().put(key, faceRig);
    return true;
}

// Lista de nombres separados por ceros (NIFZ, KFFZ)
static std::vector<std::string> zlist(const SubRecord& s) {
    std::vector<std::string> out;
    const char* p = reinterpret_cast<const char*>(s.data);
    size_t i = 0;
    while (i < s.size) {
        size_t n = strnlen(p + i, s.size - i);
        if (n) out.emplace_back(p + i, n);
        i += n + 1;
    }
    return out;
}

bool ActorBuilder::resolveCreature(const Record& crea, CreatureInfo& info, int depth) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (depth > 6 || !esm_.subRecords(crea, subs, scratch)) return false;
    bool anchored = false;
    uint16_t tpl = 0;
    uint32_t tplId = 0;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("ACBS") && s.size >= 24) {
            tpl = rd16(s.data + 22);
            anchored = (rd32(s.data) & 0x800000) != 0;
        } else if (s.type == fourcc("TPLT") && s.size >= 4) tplId = rd32(s.data);
    }
    info.anchored = anchored;
    // Plantilla con "usar modelo y animación": el cuerpo sale de otra criatura (o de una lista de criaturas)
    if (tplId && (tpl & kTplModel)) {
        uint32_t t = firstOfLeveled(tplId, fourcc("CREA"), 0);
        if (const Record* tr = t ? esm_.byFormId(t) : nullptr)
            if (resolveCreature(*tr, info, depth + 1)) {
                if (!(tpl & 0x80)) info.anchored = anchored;
                for (const SubRecord& s : subs)
                    if (s.type == fourcc("BNAM") && s.size >= 4 && !(tpl & kTplTraits)) info.scale = rdf(s.data);
                return true;
            }
    }
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("MODL")) info.skeleton = zstr(s);
        else if (s.type == fourcc("NIFZ")) info.parts = zlist(s);
        else if (s.type == fourcc("KFFZ")) info.anims = zlist(s);
        else if (s.type == fourcc("BNAM") && s.size >= 4) info.scale = rdf(s.data);
    }
    return !info.skeleton.empty() && !info.parts.empty();
}

// Piezas de una criatura entera que el juego no enseña
static bool neverSeen(const NifShape& sh) {
    // Tapas de desmembramiento: solo salen al cortar un miembro. Casi todas llevan una textura de gore, pero no siempre: los
    // Gutsy y los centinelas de la nieve las traen sin textura (parches blancos) y los robocerebros, con la suya. Lo que manda
    // es el miembro de sus particiones: 1xx cierra el que se corta y 2xx, el torso
    if (lower(sh.diffuse).find("\\gore\\") != std::string::npos) return true;
    size_t caps = 0;
    for (uint16_t p : sh.skin.parts) caps += p >= 100 && p < 300;
    if (caps && (caps == sh.skin.parts.size() || sh.diffuse.empty())) return true;
    // Marcas sin sombreador ni textura: solo dicen dónde se engancha algo (DomeRoot, VisorRoot, FXMarkerLeft...)
    return sh.diffuse.empty() && sh.shaderFlags < 0 && !sh.unlit;
}

bool ActorBuilder::buildCreature(const Record& crea, NifModel& out, std::string& key, float& scale, ActorRig& rig,
                                 std::string* why) {
    out = {};
    scale = 1;
    CreatureInfo info;
    if (!resolveCreature(crea, info, 0)) { if (why) *why = "sin esqueleto o sin piezas"; return false; }
    if (info.scale > 0.05f && info.scale < 20.0f) scale = info.scale;

    // Todo cuelga de la carpeta del esqueleto
    std::string dir = info.skeleton;
    for (char& c : dir) if (c == '/') c = '\\';
    size_t slash = dir.find_last_of('\\');
    dir = slash == std::string::npos ? std::string() : dir.substr(0, slash + 1);

    // Reposo: mtidle.kf de la carpeta (o de locomotion\), y si no hay, la primera especial con "idle" en el nombre
    std::vector<std::string> idles = {dir + "mtidle.kf", dir + "locomotion\\mtidle.kf"};
    for (const std::string& a : info.anims)
        if (lower(a).find("idle") != std::string::npos) {
            idles.push_back(dir + a);
            idles.push_back(dir + "idleanims\\" + a);
        }
    // Y si tampoco, cualquier .kf de la carpeta (o sus subcarpetas) con "idle" en el nombre; las de "mt" primero
    {
        std::vector<std::string> found = data_.list("meshes\\" + dir, ".kf"), mt, other;
        for (const std::string& f : found) {
            std::string name = f.substr(f.find_last_of('\\') + 1);
            if (name.find("idle") == std::string::npos) continue;
            (name.rfind("mt", 0) == 0 ? mt : other).push_back(f);
        }
        idles.insert(idles.end(), mt.begin(), mt.end());
        idles.insert(idles.end(), other.begin(), other.end());
    }
    const Skeleton* sk = skeleton(info.skeleton, idles);
    if (!sk) { if (why) *why = "sin esqueleto " + info.skeleton; return false; }
    rig = sk->rig;
    const auto* bones = &sk->frame0;

    rig.anchored = info.anchored;
    rig.creature = true;
    key = "crea|" + lower(info.skeleton);
    for (const std::string& p : info.parts) key += "|" + lower(p);

    auto fx = std::make_shared<NifFx>();
    for (const std::string& part : info.parts) {
        NifModel m;
        if (!loadModel(dir + part, m)) continue;
        std::vector<int> shapeAt(m.shapes.size(), -1);  // dónde acaba cada forma de la pieza en out
        const size_t firstShape = out.shapes.size();
        poseSkinnedShapes(m, [](const void* ctx, const std::string& bone, NifXform& w) {
            const auto& b = *static_cast<const std::map<std::string, NifXform>*>(ctx);
            auto it = b.find(lower(bone));
            if (it == b.end()) return false;
            w = it->second;
            return true;
        }, bones);
        // Primer nodo de su fichero, subiendo desde n, que sea un hueso del esqueleto. toBone: espacio del fichero de la
        // pieza -> espacio del hueso
        auto carrier = [&](int n, NifXform& toBone) {
            for (; n >= 0 && size_t(n) < m.nodes.size(); n = m.nodes[size_t(n)].parent) {
                std::string nm = lower(m.nodes[size_t(n)].name);
                // Antes, el que diga su dato "Prn": el cerebro de los protectrones, que si no se queda en el suelo. Manda sobre
                // su nombre: el esqueleto de los perros también tiene un EyesBlue y un EyesOneBlue, y los ojos de Albóndiga,
                // colgados de ahí, flotaban junto al cuello
                if (const std::string prn = lower(m.nodes[size_t(n)].prn); prn != nm && bones->count(prn)) {
                    // El juego cuelga el nodo entero del hueso, con su giro propio. Sin él, los propulsores echaban la llama
                    // de lado; también lo traen los ojos de los perros y la peluca de Button Gwinnett
                    const int up = m.nodes[size_t(n)].parent;
                    toBone = up >= 0 ? m.nodes[size_t(up)].world.inverse() : NifXform();
                    return prn;
                }
                if (bones->count(nm)) {
                    toBone = m.nodes[size_t(n)].world.inverse();
                    return nm;
                }
            }
            return std::string();
        };
        for (size_t si = 0; si < m.shapes.size(); ++si) {
            NifShape& sh = m.shapes[si];
            if (neverSeen(sh)) continue;
            if (!sh.skinned) {
                // Pieza rígida (frecuente en robots): sigue a su hueso. Se convierte en una piel de un solo hueso, como las
                // de los personajes.
                NifXform toBone;
                const std::string bone = carrier(sh.parentNode, toBone);
                size_t nv = sh.positions.size() / 3;
                sh.rawPositions = sh.positions;
                sh.rawNormals = sh.normals;
                sh.skin = {};
                sh.skin.bones.push_back(bone);
                sh.skin.boneSkin.push_back(toBone);
                sh.skin.vBone.assign(nv * 4, 0);
                sh.skin.vWeight.assign(nv * 4, 0.0f);
                for (size_t v = 0; v < nv; ++v) sh.skin.vWeight[v * 4] = 1.0f;
                sh.skinned = true;
                sh.rawTangents = sh.tangents;
                if (!bone.empty()) {
                    NifXform x = bones->at(bone) * toBone;
                    for (size_t v = 0; v < nv; ++v) x.apply(&sh.rawPositions[v * 3], &sh.positions[v * 3]);
                    if (sh.normals.size() == nv * 3)
                        for (size_t v = 0; v < nv; ++v) x.applyDir(&sh.rawNormals[v * 3], &sh.normals[v * 3]);
                    turnTangents(x, sh.rawTangents, sh.tangents);
                }
            }
            sh.skin.node.clear();
            for (const std::string& b : sh.skin.bones) {
                auto it = b.empty() ? sk->index.end() : sk->index.find(lower(b));
                sh.skin.node.push_back(b.empty() ? -1 : it == sk->index.end() ? 0 : it->second);
            }
            shapeAt[si] = int(out.shapes.size());
            out.shapes.push_back(std::move(sh));
        }
        // Lo que se mueve solo en la pieza
        std::vector<uint8_t> bytes;
        std::string file = BsaArchive::normalize(dir + part);
        if (file.rfind("meshes\\", 0) != 0) file = "meshes\\" + file;
        NifFx partFx;
        int base = -1;
        if (data_.read(file, bytes) && loadNifFx(bytes.data(), bytes.size(), m, partFx)) {
            std::vector<FxBone> boneOf(m.nodes.size());
            for (size_t n = 0; n < m.nodes.size(); ++n) {
                const std::string bone = carrier(int(n), boneOf[n].toBone);
                if (auto it = sk->index.find(bone); !bone.empty() && it != sk->index.end()) boneOf[n].bone = it->second;
            }
            base = addCreatureFx(out, *fx, m, std::move(partFx), boneOf, shapeAt);
        }
        for (size_t i = firstShape; i < out.shapes.size(); ++i)
            out.shapes[i].parentNode = base >= 0 && out.shapes[i].parentNode >= 0 ? base + out.shapes[i].parentNode : -1;
    }
    if (out.shapes.empty()) { if (why) *why = "piezas sin geometría"; return false; }
    if (!fx->empty()) out.fx = std::move(fx);
    return true;
}

// Apunta en la escena las texturas de un modelo; devuelve la de cada forma
static std::vector<int> addTextures(CellScene& scene, const NifModel& m) {
    std::vector<int> st;
    for (const NifShape& sh : m.shapes) {
        addMapTextures(scene.textures, sh);
        if (sh.diffuse.empty()) { st.push_back(-1); continue; }
        std::string tk = BsaArchive::normalize(sh.diffuse);
        if (tk.rfind("textures\\", 0) != 0) tk = "textures\\" + tk;
        auto ti = std::find(scene.textures.begin(), scene.textures.end(), tk);
        st.push_back(int(ti - scene.textures.begin()));
        if (ti == scene.textures.end()) scene.textures.push_back(tk);
    }
    return st;
}

bool buildClothed(const EsmFile& esm, const GameData& data, uint32_t ref, uint32_t base, const std::vector<std::string>& have, ActorModel& out) {
    const Record* npc = esm.byFormId(base);
    if (!npc || npc->type != fourcc("NPC_")) return false;
    LeveledScope scope(ref);
    float height = 1;
    if (!ActorBuilder(esm, data).build(*npc, out.model, out.key, height, out.rig)) return false;
    CellScene needs;
    needs.textures = have;
    addTextures(needs, out.model);
    std::vector<uint8_t> buf;
    for (size_t i = have.size(); i < needs.textures.size(); ++i)
        if (data.read(needs.textures[i], buf)) decodeSceneTexture(needs.textures[i], buf, out.images[needs.textures[i]], 1024);
    return true;
}

int addActorModel(CellScene& scene, ActorModel& a) {
    scene.shapeTexture.push_back(addTextures(scene, a.model));
    scene.models.push_back(std::move(a.model));
    scene.modelKeys.push_back(a.key);
    scene.modelRig.push_back(a.rig.anim ? int(scene.rigs.size()) : -1);
    if (a.rig.anim) scene.rigs.push_back(a.rig);
    return int(scene.models.size()) - 1;
}

std::vector<int> refreshActors(const EsmFile& esm, const GameData& data, CellScene& scene,
                               const std::vector<uint32_t>& bases, size_t* firstNewTexture) {
    std::vector<int> out;
    if (firstNewTexture) *firstNewTexture = scene.textures.size();
    ActorBuilder ab(esm, data);
    std::map<uint32_t, int> built;  // base -> modelo nuevo (o la referencia, si sale de una lista por nivel)
    for (Placement& p : scene.placements) {
        if (!p.actor || std::find(bases.begin(), bases.end(), p.baseId) == bases.end()) continue;
        LeveledScope scope(p.refId);
        const uint32_t who = usesLeveledTemplate(esm, p.baseId) ? p.refId : p.baseId;
        auto it = built.find(who);
        if (it == built.end()) {
            const Record* npc = esm.byFormId(p.baseId);
            if (!npc || npc->type != fourcc("NPC_")) continue;
            ActorModel a;
            float height = 1;
            if (!ab.build(*npc, a.model, a.key, height, a.rig)) continue;
            const int mi = addActorModel(scene, a);
            it = built.emplace(who, mi).first;
            out.push_back(mi);
        }
        p.model = it->second;
    }
    return out;
}

}  // namespace f3
