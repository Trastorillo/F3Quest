#include "player_body.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>

#include "data/bsa.h"
#include "world/actor.h"
#include "world/cell.h"

namespace f3 {
namespace {

constexpr uint32_t kPlayerNpc = 0x00000007;

// ---------------------------------------------------------------- vectores y matrices 3×3 (en filas)
struct V3 {
    float x, y, z;
};
V3 v3(const float* p) { return {p[0], p[1], p[2]}; }
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float len(V3 a) { return std::sqrt(dot(a, a)); }
V3 norm(V3 a) {
    float l = len(a);
    return l > 1e-6f ? a * (1.0f / l) : V3{0, 0, 1};
}

void mul(const float* a, const float* b, float* o) {  // o = a·b
    float t[9];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) t[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j];
    std::memcpy(o, t, sizeof(t));
}
void transpose(const float* a, float* o) {
    float t[9];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) t[i * 3 + j] = a[j * 3 + i];
    std::memcpy(o, t, sizeof(t));
}
V3 apply(const float* r, V3 v) {
    return {r[0] * v.x + r[1] * v.y + r[2] * v.z, r[3] * v.x + r[4] * v.y + r[5] * v.z, r[6] * v.x + r[7] * v.y + r[8] * v.z};
}
// Matriz con las columnas a, b, c
void columns(V3 a, V3 b, V3 c, float* o) {
    const float t[9] = {a.x, b.x, c.x, a.y, b.y, c.y, a.z, b.z, c.z};
    std::memcpy(o, t, sizeof(t));
}
// Giro mínimo que lleva la dirección a a la b (Rodrigues)
void fromTo(V3 a, V3 b, float* o) {
    a = norm(a);
    b = norm(b);
    V3 k = cross(a, b);
    float s = len(k), c = dot(a, b);
    if (s < 1e-6f) {
        if (c > 0) {
            const float id[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
            std::memcpy(o, id, sizeof(id));
            return;
        }
        // Media vuelta alrededor de cualquier eje perpendicular
        k = std::fabs(a.x) < 0.9f ? cross(a, V3{1, 0, 0}) : cross(a, V3{0, 1, 0});
        s = 0;
        c = -1;
        k = norm(k);
    } else {
        k = k * (1.0f / s);
    }
    float v = 1 - c;
    const float t[9] = {c + k.x * k.x * v,       k.x * k.y * v - k.z * s, k.x * k.z * v + k.y * s,
                        k.y * k.x * v + k.z * s, c + k.y * k.y * v,       k.y * k.z * v - k.x * s,
                        k.z * k.x * v - k.y * s, k.z * k.y * v + k.x * s, c + k.z * k.z * v};
    std::memcpy(o, t, sizeof(t));
}

// Giro de un ángulo alrededor de un eje (normalizado)
void rotAxis(V3 k, float ang, float* o) {
    k = norm(k);
    float c = std::cos(ang), s = std::sin(ang), v = 1 - c;
    const float t[9] = {c + k.x * k.x * v,       k.x * k.y * v - k.z * s, k.x * k.z * v + k.y * s,
                        k.y * k.x * v + k.z * s, c + k.y * k.y * v,       k.y * k.z * v - k.x * s,
                        k.z * k.x * v - k.y * s, k.z * k.y * v + k.x * s, c + k.z * k.z * v};
    std::memcpy(o, t, sizeof(t));
}

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}

// Recoloca los descendientes de un nodo cambiado con sus transformaciones locales (los nodos van después que su padre)
void propagate(const NifModel& skel, const std::vector<NifXform>& local, std::vector<NifXform>& w, int changed) {
    std::vector<uint8_t> dirty(w.size(), 0);
    dirty[size_t(changed)] = 1;
    for (size_t i = size_t(changed) + 1; i < w.size(); ++i) {
        int p = skel.nodes[i].parent;
        if (p >= 0 && dirty[size_t(p)]) {
            w[i] = w[size_t(p)] * local[i];
            dirty[i] = 1;
        }
    }
}

// Pone la rotación de un nodo (mundo) sin mover su origen
void setRot(NifXform& x, const float* r) { std::memcpy(x.r, r, sizeof(x.r)); }

}  // namespace

bool buildPlayerBody(const EsmFile& esm, const GameData& data, PlayerBody& out, std::string* why) {
    std::vector<uint32_t> extra;
    if (const Record* suit = esm.byEditorId("VaultSuit101"); suit && suit->type == fourcc("ARMO")) extra.push_back(suit->formId);
    return buildPlayerBody(esm, data, out, extra, why);
}

bool buildPlayerBody(const EsmFile& esm, const GameData& data, PlayerBody& out, const std::vector<uint32_t>& outfit,
                     std::string* why, bool onlyOutfit) {
    out = {};
    const Record* npc = esm.byFormId(kPlayerNpc);
    if (!npc || npc->type != fourcc("NPC_")) { if (why) *why = "no está el NPC_ Player"; return false; }
    std::vector<uint32_t> extra = outfit;
    ActorBuilder builder(esm, data);
    builder.onlyExtraItems = onlyOutfit;
    std::string key;
    if (!builder.build(*npc, out.model, key, out.scale, out.rig, why, &extra)) return false;
    if (!out.rig.skeleton) { if (why) *why = "sin esqueleto"; return false; }
    const NifModel& skel = *out.rig.skeleton;

    // Texturas
    for (const NifShape& sh : out.model.shapes) {
        if (sh.diffuse.empty()) { out.shapeTexture.push_back(-1); continue; }
        std::string tk = BsaArchive::normalize(sh.diffuse);
        if (tk.rfind("textures\\", 0) != 0) tk = "textures\\" + tk;
        auto it = std::find(out.textures.begin(), out.textures.end(), tk);
        out.shapeTexture.push_back(int(it - out.textures.begin()));
        if (it == out.textures.end()) out.textures.push_back(tk);
    }

    // Huesos
    out.head = skel.findNode("Bip01 Head");
    const char* sideName[2] = {"L", "R"};
    int finger[2], index[2], pinky[2];
    for (int h = 0; h < 2; ++h) {
        std::string b = std::string("Bip01 ") + sideName[h] + " ";
        out.upper[h] = skel.findNode(b + "UpperArm");
        out.fore[h] = skel.findNode(b + "Forearm");
        out.hand[h] = skel.findNode(b + "Hand");
        finger[h] = skel.findNode(b + "Finger2");  // dedo corazón: la dirección de la mano
        if (finger[h] < 0) finger[h] = skel.findNode(b + "Finger1");
        index[h] = skel.findNode(b + "Finger1");
        pinky[h] = skel.findNode(b + "Finger4");
        for (int seg = 0; seg < 3; ++seg)
            out.thumbs[h][seg] = skel.findNode(b + "Thumb1" + (seg ? std::to_string(seg) : std::string()));
        for (int f = 0; f < 4; ++f)
            for (int seg = 0; seg < 3; ++seg)
                out.fingers[h][f][seg] = skel.findNode(b + "Finger" + std::to_string(f + 1) + (seg ? std::to_string(seg) : std::string()));
        if (out.upper[h] < 0 || out.fore[h] < 0 || out.hand[h] < 0 || finger[h] < 0 || index[h] < 0 || pinky[h] < 0) {
            if (why) {
                *why = std::string("faltan huesos del brazo ") + sideName[h] + ":";
                for (const NifNode& n : skel.nodes)
                    if (lower(n.name).find(lower(b)) == 0) *why += " [" + n.name + "]";
            }
            out.upper[0] = -1;
            return false;
        }
    }

    // Formas de la cabeza: las que van sobre todo con el hueso de la cabeza (cabeza, ojos, pelo, sombreros)
    for (const NifShape& sh : out.model.shapes) {
        double headW = 0, total = 0;
        std::vector<bool> isHead(sh.skin.bones.size());
        for (size_t b = 0; b < sh.skin.bones.size(); ++b) {
            int n = b < sh.skin.node.size() ? sh.skin.node[b] : -1;
            isHead[b] = n >= 0 && n == out.head;
        }
        for (size_t v = 0; v * 4 < sh.skin.vBone.size(); ++v)
            for (int k = 0; k < 4; ++k) {
                float w = std::max(0.0f, sh.skin.vWeight[v * 4 + size_t(k)]);
                uint16_t bi = sh.skin.vBone[v * 4 + size_t(k)];
                total += w;
                if (bi < isHead.size() && isHead[bi]) headW += w;
            }
        out.visible.push_back(!(total > 0 && headW > 0.5 * total));
        std::string d = lower(sh.diffuse);
        out.glow.push_back(d.find("screenglare") != std::string::npos || d.find("fxwhite") != std::string::npos);
    }

    // Calibración de las manos con la pose de reposo. En el mando (agarre de OpenXR) el puño cerrado mira a -Z y el
    // pulgar queda arriba (+Y). En el esqueleto: de la muñeca al dedo corazón es "adelante", y del meñique al índice
    // (sus nudillos) es el lado del pulgar.
    std::vector<NifXform> rest;
    rigWorld(out.rig, 0, rest);
    for (int h = 0; h < 2; ++h) {
        const NifXform& hx = rest[size_t(out.hand[h])];
        V3 wrist = v3(hx.t), tip = v3(rest[size_t(finger[h])].t), side = v3(rest[size_t(index[h])].t) - v3(rest[size_t(pinky[h])].t);
        float rt[9];
        transpose(hx.r, rt);
        V3 fl = norm(apply(rt, tip - wrist));
        V3 tl = apply(rt, side);
        tl = norm(tl - fl * dot(tl, fl));
        float bl[9], blT[9], bc[9];
        columns(fl, tl, cross(fl, tl), bl);
        transpose(bl, blT);
        // Con el mando en la mano, los dedos no siguen a -Z del agarre: van más hacia abajo (si no, la mano
        // queda apuntando hacia arriba). Se inclinan kHandPitch alrededor del eje X del agarre.
        const float kHandPitch = 0.6f;  // ~35°
        const V3 F{0, -std::sin(kHandPitch), -std::cos(kHandPitch)}, T{0, std::cos(kHandPitch), -std::sin(kHandPitch)};
        columns(F, T, cross(F, T), bc);
        mul(bc, blT, out.gripToHand[h]);  // mano (hueso) -> agarre: rotación del hueso = agarre · esto
        // Centro de la palma: a medio camino entre la muñeca y la base del dedo corazón, en el espacio del hueso
        V3 mid = wrist + (tip - wrist) * 0.5f;
        NifXform inv = hx.inverse();
        float m[3] = {mid.x, mid.y, mid.z};
        inv.apply(m, out.palm[h]);
    }

    // Pantalla del Pip-Boy: las formas con textura ...\screen.dds que cuelgan del antebrazo izquierdo
    {
        std::vector<V3> pts;
        V3 nsum{0, 0, 0};
        for (const NifShape& sh : out.model.shapes) {
            std::string d = lower(sh.diffuse);
            if (d.size() < 11 || d.compare(d.size() - 11, 11, "\\screen.dds") != 0) continue;
            if (sh.skin.node.size() != 1 || sh.skin.node[0] != out.fore[0]) continue;
            const NifXform& toBone = sh.skin.boneSkin[0];
            size_t nv = sh.rawPositions.size() / 3;
            for (size_t v = 0; v < nv; ++v) {
                float p[3];
                toBone.apply(&sh.rawPositions[v * 3], p);
                pts.push_back(v3(p));
            }
            for (size_t t = 0; t + 2 < sh.indices.size(); t += 3) {
                float a[3], bb[3], c[3];
                toBone.apply(&sh.rawPositions[sh.indices[t] * 3], a);
                toBone.apply(&sh.rawPositions[sh.indices[t + 1] * 3], bb);
                toBone.apply(&sh.rawPositions[sh.indices[t + 2] * 3], c);
                nsum = nsum + cross(v3(bb) - v3(a), v3(c) - v3(a));  // ponderada por el área
            }
        }
        if (pts.size() >= 3 && len(nsum) > 1e-6f) {
            V3 n = norm(nsum);
            // Derecha del texto: a lo largo del antebrazo, hacia la mano
            V3 along = norm(v3(rest[size_t(out.hand[0])].t) - v3(rest[size_t(out.fore[0])].t));
            float rt[9];
            transpose(rest[size_t(out.fore[0])].r, rt);
            along = apply(rt, along);  // al espacio del hueso
            V3 right = along - n * dot(along, n);
            if (len(right) < 1e-3f) right = cross(n, V3{0, 0, 1});
            right = norm(right);
            V3 up = cross(n, right);
            V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f}, sum{0, 0, 0};
            for (V3 p : pts) sum = sum + p;
            V3 ctr = sum * (1.0f / float(pts.size()));
            float rmin = 1e30f, rmax = -1e30f, umin = 1e30f, umax = -1e30f, nmax = -1e30f;
            for (V3 p : pts) {
                V3 q = p - ctr;
                rmin = std::min(rmin, dot(q, right)); rmax = std::max(rmax, dot(q, right));
                umin = std::min(umin, dot(q, up));    umax = std::max(umax, dot(q, up));
                nmax = std::max(nmax, dot(q, n));
            }
            (void)lo; (void)hi;
            V3 c = ctr + right * (0.5f * (rmin + rmax)) + up * (0.5f * (umin + umax)) + n * nmax;
            const float cc[3] = {c.x, c.y, c.z}, rr[3] = {right.x, right.y, right.z}, uu[3] = {up.x, up.y, up.z},
                        nn[3] = {n.x, n.y, n.z};
            std::memcpy(out.screenCenter, cc, sizeof(cc));
            std::memcpy(out.screenRight, rr, sizeof(rr));
            std::memcpy(out.screenUp, uu, sizeof(uu));
            std::memcpy(out.screenNormal, nn, sizeof(nn));
            out.screenW = rmax - rmin;
            out.screenH = umax - umin;
            out.screenValid = out.screenW > 0.1f && out.screenH > 0.1f;
        }
    }
    return true;
}

namespace {

// Huesos que mueve la animación de andar (el resto del cuerpo va con el reposo)
bool isLegBone(const std::string& n) {
    return n.find("thigh") != std::string::npos || n.find("calf") != std::string::npos ||
           n.find("foot") != std::string::npos || n.find("toe") != std::string::npos ||
           n.find("pelvis") != std::string::npos;
}

// Suma ponderada de poses (cuaterniones alineados con el primero que llega; luego se normaliza)
struct PoseAcc {
    float t[3] = {0, 0, 0}, q[4] = {0, 0, 0, 0}, s = 0;
    float wt = 0, wr = 0, ws = 0;
};
void accumulate(std::map<std::string, PoseAcc>& acc, const std::map<std::string, KfKey>& pose, float wUpper, float wLeg) {
    for (const auto& [name, k] : pose) {
        float w = isLegBone(name) ? wLeg : wUpper;
        if (w <= 0) continue;
        PoseAcc& a = acc[name];
        if (k.hasT) {
            for (int i = 0; i < 3; ++i) a.t[i] += w * k.t[i];
            a.wt += w;
        }
        if (k.hasR) {
            float d = a.q[0] * k.q[0] + a.q[1] * k.q[1] + a.q[2] * k.q[2] + a.q[3] * k.q[3];
            float sg = d < 0 ? -1.0f : 1.0f;
            for (int i = 0; i < 4; ++i) a.q[i] += w * sg * k.q[i];
            a.wr += w;
        }
        if (k.hasS) {
            a.s += w * k.s;
            a.ws += w;
        }
    }
}
void resolve(const std::map<std::string, PoseAcc>& acc, std::map<std::string, KfKey>& out) {
    out.clear();
    for (const auto& [name, a] : acc) {
        KfKey k;
        if (a.wt > 0) {
            k.hasT = true;
            for (int i = 0; i < 3; ++i) k.t[i] = a.t[i] / a.wt;
        }
        float ql = std::sqrt(a.q[0] * a.q[0] + a.q[1] * a.q[1] + a.q[2] * a.q[2] + a.q[3] * a.q[3]);
        if (a.wr > 0 && ql > 1e-6f) {
            k.hasR = true;
            for (int i = 0; i < 4; ++i) k.q[i] = a.q[i] / ql;
        }
        if (a.ws > 0) {
            k.hasS = true;
            k.s = a.s / a.ws;
        }
        if (k.hasT || k.hasR || k.hasS) out[name] = k;
    }
}
void sampleLoop(const KfAnim& a, float t, std::map<std::string, KfKey>& out) {
    out.clear();
    if (a.duration <= 0) { a.sample(0, out); return; }
    t = std::fmod(t, a.duration);
    if (t < 0) t += a.duration;
    a.sample(t, out);
}

}  // namespace

// Avance de la animación: lo que se desplaza la raíz (Bip01) en horizontal en una vuelta, por segundo
float rootSpeed(const KfAnim& a) {
    if (a.duration <= 0) return 0;
    std::map<std::string, KfKey> p0, p1;
    a.sample(0, p0);
    a.sample(a.duration * 0.999f, p1);
    for (const char* n : {"bip01", "bip01 nonaccum"}) {
        auto i0 = p0.find(n), i1 = p1.find(n);
        if (i0 == p0.end() || i1 == p1.end() || !i0->second.hasT || !i1->second.hasT) continue;
        float dx = i1->second.t[0] - i0->second.t[0], dy = i1->second.t[1] - i0->second.t[1];
        float d = std::sqrt(dx * dx + dy * dy);
        if (d > 1) return d / a.duration;
    }
    return 0;
}


bool loadPlayerLocomotion(const GameData& data, PlayerBody& b, std::string* why) {
    static const char* const kNames[2][PlayerBody::kLocoCount] = {
        {"locomotion\\mtidle", "locomotion\\male\\mtforward", "locomotion\\male\\mtbackward",
         "locomotion\\male\\mtleft", "locomotion\\male\\mtright"},
        {"sneakmtidle", "sneakmtforward", "sneakmtbackward", "sneakmtleft", "sneakmtright"}};
    static const char* const kFast[2][PlayerBody::kLocoCount] = {
        {nullptr, "locomotion\\male\\mtfastforward", "locomotion\\male\\mtfastbackward",
         "locomotion\\male\\mtfastleft", "locomotion\\male\\mtfastright"},
        {nullptr, "sneakmtfastforward", "sneakmtfastbackward", "sneakmtfastleft", "sneakmtfastright"}};
    std::vector<uint8_t> bytes;
    int loaded = 0, wanted = 0;
    auto read = [&](const char* name, std::shared_ptr<const KfAnim>& out) {
        out.reset();
        if (!name) return;
        ++wanted;
        std::string path = std::string("meshes\\characters\\_male\\") + name + ".kf";
        auto a = std::make_shared<KfAnim>();
        if (data.read(path, bytes) && loadKf(bytes.data(), bytes.size(), *a, nullptr) && !a->tracks.empty()) {
            out = a;
            ++loaded;
        } else if (why) {
            *why += (why->empty() ? "" : ", ") + path;
        }
    };
    for (int p = 0; p < 2; ++p)
        for (int k = 0; k < PlayerBody::kLocoCount; ++k) {
            read(kNames[p][k], b.loco[p][k]);
            read(kFast[p][k], b.locoFast[p][k]);
        }
    for (int p = 0; p < 2; ++p)
        if (b.loco[p][PlayerBody::kLocoForward])
            if (float v = rootSpeed(*b.loco[p][PlayerBody::kLocoForward]); v > 10) b.locoSpeed[p] = v;
    for (int p = 0; p < 2; ++p)
        if (b.locoFast[p][PlayerBody::kLocoForward])
            if (float v = rootSpeed(*b.locoFast[p][PlayerBody::kLocoForward]); v > 10) b.locoFastSpeed[p] = v;
    // Cuánto bajan los ojos agachado: el hueso de la cabeza en el reposo de pie y en el agachado
    if (b.valid() && b.head >= 0 && b.loco[0][0] && b.loco[1][0]) {
        float z[2];
        for (int p = 0; p < 2; ++p) {
            std::map<std::string, KfKey> pose;
            sampleLoop(*b.loco[p][0], 0, pose);
            std::vector<NifXform> w;
            PoseFix fix = b.rig.fix;
            poseSkeleton(*b.rig.skeleton, pose, w, &fix);
            z[p] = w[size_t(b.head)].t[2];
        }
        b.crouchDrop = std::max(0.0f, z[0] - z[1]);
    }
    // Pies: al mezclar animaciones (el tronco de una, las piernas de otra) los pies pueden quedar en el aire o
    // bajo el suelo; se apoya el más bajo a la altura que tiene en el reposo de pie
    if (b.valid() && b.loco[0][0]) {
        b.feet[0] = b.rig.skeleton->findNode("Bip01 L Foot");
        b.feet[1] = b.rig.skeleton->findNode("Bip01 R Foot");
        if (b.feet[0] >= 0 && b.feet[1] >= 0) {
            std::map<std::string, KfKey> pose;
            sampleLoop(*b.loco[0][0], 0, pose);
            std::vector<NifXform> w;
            PoseFix fix = b.rig.fix;
            poseSkeleton(*b.rig.skeleton, pose, w, &fix);
            b.footRest = std::min(w[size_t(b.feet[0])].t[2], w[size_t(b.feet[1])].t[2]);
        }
    }
    // Fase de las de correr respecto a las de andar: la que mejor hace coincidir la separación de los pies
    if (b.valid() && b.feet[0] >= 0 && b.feet[1] >= 0) {
        constexpr int N = 24;
        auto feet = [&](const KfAnim& a, float (&d)[N][2]) {
            std::map<std::string, KfKey> pose;
            std::vector<NifXform> w;
            for (int i = 0; i < N; ++i) {
                sampleLoop(a, a.duration * float(i) / N, pose);
                PoseFix fix = b.rig.fix;
                poseSkeleton(*b.rig.skeleton, pose, w, &fix);
                for (int c = 0; c < 2; ++c) d[i][c] = w[size_t(b.feet[0])].t[c] - w[size_t(b.feet[1])].t[c];
            }
            for (int c = 0; c < 2; ++c) {  // sin la media: de lado, los pies nunca se cruzan del todo
                float m = 0;
                for (int i = 0; i < N; ++i) m += d[i][c] / N;
                for (int i = 0; i < N; ++i) d[i][c] -= m;
            }
        };
        for (int p = 0; p < 2; ++p)
            for (int k = PlayerBody::kLocoForward; k < PlayerBody::kLocoCount; ++k) {
                b.fastPhase[p][k] = 0;
                if (!b.loco[p][k] || !b.locoFast[p][k]) continue;
                float walk[N][2], fast[N][2], best = -1e30f;
                feet(*b.loco[p][k], walk);
                feet(*b.locoFast[p][k], fast);
                for (int s = 0; s < N; ++s) {
                    float sum = 0;
                    for (int i = 0; i < N; ++i)
                        for (int c = 0; c < 2; ++c) sum += walk[i][c] * fast[(i + s) % N][c];
                    if (sum > best) best = sum, b.fastPhase[p][k] = float(s) / N;
                }
            }
    }
    return loaded == wanted;
}

bool loadPlayerWeapon(const EsmFile& esm, const GameData& data, const std::string& edid, PlayerBody& b,
                      std::string* why) {
    b.weapon = {};
    b.weaponTexture.clear();
    b.weaponBone = -1;
    if (!b.valid()) { if (why) *why = "sin cuerpo"; return false; }
    const NifModel& skel = *b.rig.skeleton;
    int bone = skel.findNode("Weapon");
    if (bone < 0) { if (why) *why = "el esqueleto no tiene nodo Weapon"; return false; }
    const Record* w = esm.byEditorId(edid);
    if (!w || w->type != fourcc("WEAP")) { if (why) *why = "no está el arma " + edid; return false; }
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch, bytes;
    std::string model;
    if (esm.subRecords(*w, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("MODL")) {
                model.assign(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
                break;
            }
    if (model.empty()) { if (why) *why = edid + " sin modelo"; return false; }
    std::string key = BsaArchive::normalize(model);
    if (key.rfind("meshes\\", 0) != 0) key = "meshes\\" + key;
    if (!data.read(key, bytes) || !loadNif(bytes.data(), bytes.size(), b.weapon, why)) {
        if (why && why->empty()) *why = "no se pudo leer " + key;
        b.weapon = {};
        return false;
    }
    // Fuera lo que no se ve en la mano: formas con esqueleto (no hay), sin geometría y piezas que solo salen al recargar
    std::vector<NifShape> keep;
    for (NifShape& sh : b.weapon.shapes)
        if (!sh.positions.empty() && !sh.indices.empty() && !sh.startsHidden) keep.push_back(std::move(sh));
    b.weapon.shapes = std::move(keep);
    if (b.weapon.shapes.empty()) { if (why) *why = key + " sin formas"; return false; }
    for (const NifShape& sh : b.weapon.shapes) {
        if (sh.diffuse.empty()) { b.weaponTexture.push_back(-1); continue; }
        std::string tk = BsaArchive::normalize(sh.diffuse);
        if (tk.rfind("textures\\", 0) != 0) tk = "textures\\" + tk;
        auto it = std::find(b.textures.begin(), b.textures.end(), tk);
        b.weaponTexture.push_back(int(it - b.textures.begin()));
        if (it == b.textures.end()) b.textures.push_back(tk);
    }
    b.weaponName = edid;
    b.weaponBone = bone;

    // Boca del cañón y dirección del cañón: el eje dominante del origen a la boca
    int pn = b.weapon.findNode("ProjectileNode");
    // Punta: el vértice más lejano de la empuñadura (el origen del arma)
    V3 far{0, 20, 0};
    float farD = 0;
    for (const NifShape& sh : b.weapon.shapes)
        for (size_t i = 0; i + 2 < sh.positions.size(); i += 3) {
            V3 p = v3(&sh.positions[i]);
            float d = dot(p, p);
            if (d > farD) { farD = d; far = p; }
        }
    std::memcpy(b.tip, &far, sizeof(b.tip));
    // Sin boca de cañón (porra, bate): el arma apunta con la punta
    V3 m = far;
    if (pn >= 0) m = v3(b.weapon.nodes[size_t(pn)].world.t);
    std::memcpy(b.muzzle, &m, sizeof(b.muzzle));
    V3 ax{0, 1, 0};
    float ex = std::fabs(m.x), ey = std::fabs(m.y), ez = std::fabs(m.z);
    if (ex >= ey && ex >= ez) ax = V3{m.x > 0 ? 1.0f : -1.0f, 0, 0};
    else if (ez >= ey) ax = V3{0, 0, m.z > 0 ? 1.0f : -1.0f};
    else ax = V3{0, m.y > 0 ? 1.0f : -1.0f, 0};
    std::memcpy(b.barrel, &ax, sizeof(b.barrel));

    // El arma respecto a la mano en reposo
    std::vector<NifXform> rest;
    rigWorld(b.rig, 0, rest);
    NifXform rel = rest[size_t(b.hand[1])].inverse() * rest[size_t(bone)];
    std::memcpy(b.handToWeapon, rel.r, sizeof(rel.r));
    std::memcpy(b.handToWeapon + 9, rel.t, sizeof(rel.t));

    // Empuñada: el cañón va a la dirección de los dedos con el mando (F, como en buildPlayerBody) y el arriba del
    // arma a T. Arriba del arma: el eje +Z (o +Y si el cañón va por Z).
    const float kHandPitch = 0.6f;
    const V3 F{0, -std::sin(kHandPitch), -std::cos(kHandPitch)}, T{0, std::cos(kHandPitch), -std::sin(kHandPitch)};
    // El cañón va por encima de la empuñadura: lo que la boca se aparta del eje del cañón marca el arriba del arma
    V3 off = m - ax * dot(m, ax);
    V3 upL = std::fabs(ax.z) > 0.5f ? V3{0, 1, 0} : V3{0, 0, 1};
    if (len(off) > 0.5f) {
        float ox = std::fabs(off.x), oy = std::fabs(off.y), oz = std::fabs(off.z);
        if (ox >= oy && ox >= oz) upL = V3{off.x > 0 ? 1.0f : -1.0f, 0, 0};
        else if (oy >= oz) upL = V3{0, off.y > 0 ? 1.0f : -1.0f, 0};
        else upL = V3{0, 0, off.z > 0 ? 1.0f : -1.0f};
    }
    float wg[9], wl[9], wlT[9], weapG[9], relT[9];
    columns(F, T, cross(F, T), wg);
    columns(ax, upL, cross(ax, upL), wl);
    transpose(wl, wlT);
    mul(wg, wlT, weapG);                 // arma respecto al agarre
    transpose(rel.r, relT);
    mul(weapG, relT, b.gripToHandWeapon);  // mano respecto al agarre: mano = arma · rel⁻¹
    return true;
}

void weaponPoints(const PlayerBody& b, const NifXform& w, float muzzle[3], float dir[3], float grip[3], float tip[3]) {
    w.apply(b.muzzle, muzzle);
    w.applyDir(b.barrel, dir);
    float l = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (l > 1e-6f)
        for (int i = 0; i < 3; ++i) dir[i] /= l;
    const float zero[3] = {0, 0, 0};
    w.apply(zero, grip);
    w.apply(b.tip, tip);
}

void posePlayerBody(const PlayerBody& b, BodyPoseState& st, const BodyPoseInput& in, float t, std::vector<NifXform>& world) {
    const NifModel& skel = *b.rig.skeleton;
    std::vector<NifXform> act;

    // El cuerpo sigue a la cabeza solo cuando se gira más de ~35° (mirar a un lado no gira el tronco)
    const float kDeadZone = 0.6f;
    if (!st.init) {
        st.yaw = in.headYaw;
        st.init = true;
    }
    float d = std::remainder(in.headYaw - st.yaw, 6.2831853f);
    if (d > kDeadZone) st.yaw += d - kDeadZone;
    else if (d < -kDeadZone) st.yaw += d + kDeadZone;

    // Raíz: el hueso de la cabeza queda un poco por detrás de los ojos (así el cuello no tapa la vista) y los pies
    // en el suelo, o más abajo si el jugador se agacha. El cuerpo se escala a la altura del jugador: la de sus ojos
    // de pie (lo más alto de los últimos segundos; al agacharse no encoge, se hunde).
    const float kBehind = 10.0f, kEyeAboveHead = 8.0f;
    float eyeH = in.eye[2] - in.feetZ;
    if (st.standEye <= 0) st.standEye = eyeH;
    // Agachado (con el botón o de verdad): los ojos bajan. La altura de pie solo se olvida poco a poco si se está
    // de pie (si no, al rato agachado el cuerpo encogería).
    if (eyeH > st.standEye * 0.85f) st.standEye = std::max(eyeH, st.standEye * 0.9995f + eyeH * 0.0005f);
    else st.standEye = std::max(st.standEye, eyeH);

    // Pose del esqueleto (espacio del actor: pies en el origen, mirando a +Y)
    if (b.hasLocomotion()) {
        // Agachado: de 0 a 1 según lo que han bajado los ojos respecto a la bajada del agachado del juego
        float drop = b.crouchDrop > 1 ? b.crouchDrop * std::clamp(st.standEye / 128.0f, 0.7f, 1.3f) : 40.0f;
        float target = std::clamp((st.standEye - eyeH - drop * 0.2f) / (drop * 0.6f), 0.0f, 1.0f);
        float kSmooth = in.dt > 0 ? std::min(1.0f, in.dt * 8.0f) : 1.0f;
        st.crouch += (target - st.crouch) * kSmooth;
        // Movimiento respecto al cuerpo: adelante (-sin, cos) y derecha (cos, sin)
        float cy = std::cos(st.yaw), sy = std::sin(st.yaw);
        float vf = in.vel[0] * -sy + in.vel[1] * cy, vr = in.vel[0] * cy + in.vel[1] * sy;
        float speed = std::sqrt(vf * vf + vr * vr);
        st.move += ((speed > 5 ? 1.0f : 0.0f) - st.move) * kSmooth;
        // Fase del paso: la animación avanza lo que avanza el jugador
        // (vueltas por segundo = velocidad / lo que avanza una vuelta, que es su velocidad por lo que dura)
        const float run = std::clamp(in.run, 0.0f, 1.0f);
        auto cycle = [&](const std::shared_ptr<const KfAnim>* a, float sp) {
            const KfAnim* f = a[PlayerBody::kLocoForward].get();
            return std::max(1.0f, sp * (f && f->duration > 0 ? f->duration : 1.0f));
        };
        float rate = 0;
        for (int p = 0; p < 2; ++p) {
            const float walk = cycle(b.loco[p], b.locoSpeed[p]);
            const float fast = b.locoFast[p][PlayerBody::kLocoForward] ? cycle(b.locoFast[p], b.locoFastSpeed[p]) : walk;
            rate += (p == 0 ? 1 - st.crouch : st.crouch) * speed / (walk + (fast - walk) * run);
        }
        st.phase = std::fmod(st.phase + in.dt * std::min(rate, 3.0f), 1.0f);
        float dirW[PlayerBody::kLocoCount] = {0, 0, 0, 0, 0};
        float sum = std::fabs(vf) + std::fabs(vr);
        if (sum > 1e-3f) {
            dirW[PlayerBody::kLocoForward] = std::max(0.0f, vf) / sum;
            dirW[PlayerBody::kLocoBackward] = std::max(0.0f, -vf) / sum;
            dirW[PlayerBody::kLocoRight] = std::max(0.0f, vr) / sum;
            dirW[PlayerBody::kLocoLeft] = std::max(0.0f, -vr) / sum;
        } else {
            dirW[PlayerBody::kLocoForward] = 1;  // se está parando: termina el paso hacia delante
        }
        std::map<std::string, PoseAcc> acc;
        std::map<std::string, KfKey> pose;
        for (int p = 0; p < 2; ++p) {
            float pw = p == 0 ? 1 - st.crouch : st.crouch;
            if (pw <= 1e-3f) continue;
            for (int k = 0; k < PlayerBody::kLocoCount; ++k) {
                const KfAnim* a = b.loco[p][k].get();
                if (!a) a = b.loco[0][k].get();  // sin la agachada, la de pie
                if (!a) continue;
                float wUp = k == PlayerBody::kLocoIdle ? pw : 0;
                float wLeg = k == PlayerBody::kLocoIdle ? pw * (1 - st.move) : pw * st.move * dirW[k];
                if (wUp <= 1e-3f && wLeg <= 1e-3f) continue;
                if (k == PlayerBody::kLocoIdle) sampleLoop(*a, t, pose);
                else sampleLoop(*a, st.phase * a->duration, pose);
                const KfAnim* fast = b.locoFast[p][k].get();
                const float wFast = fast ? run : 0;
                accumulate(acc, pose, wUp, wLeg * (1 - wFast));
                if (wFast > 1e-3f) {
                    sampleLoop(*fast, (st.phase + b.fastPhase[p][k]) * fast->duration, pose);
                    accumulate(acc, pose, 0, wLeg * wFast);
                }
            }
        }
        resolve(acc, pose);
        PoseFix fix = b.rig.fix;
        poseSkeleton(skel, pose, act, &fix);
        if (b.feet[0] >= 0 && b.feet[1] >= 0) {
            float dz = b.footRest - std::min(act[size_t(b.feet[0])].t[2], act[size_t(b.feet[1])].t[2]);
            for (NifXform& x : act) x.t[2] += dz;
        }
    } else {
        rigWorld(b.rig, t, act);
    }
    // Radianes por falange: abierto (un poco curvado, como una mano relajada) y cerrado (~95° el dedo entero)
    const float kCurlOpen = 0.08f, kCurlClosed = 0.55f;
    const float kThumbOpen = 0.0f, kThumbClosed = 0.45f;
    NifXform root;
    float c = std::cos(st.yaw), s = std::sin(st.yaw);
    const float rz[9] = {c, -s, 0, s, c, 0, 0, 0, 1};
    std::memcpy(root.r, rz, sizeof(rz));
    V3 hb = b.head >= 0 ? v3(act[size_t(b.head)].t) : V3{0, 0, 115};
    float modelEye = hb.z + kEyeAboveHead;
    // La escala sale de la altura de pie del modelo (agachado, la cabeza del modelo está más baja)
    root.s = std::clamp(st.standEye / (modelEye + st.crouch * b.crouchDrop), 0.7f, 1.3f);
    V3 hbW = apply(rz, V3{hb.x, hb.y, 0}) * root.s;
    V3 fwd{-s, c, 0};
    root.t[0] = in.eye[0] - hbW.x - fwd.x * kBehind;
    root.t[1] = in.eye[1] - hbW.y - fwd.y * kBehind;
    root.t[2] = std::min(in.feetZ, in.eye[2] - modelEye * root.s);

    // Locales de la pose animada, para recolocar a los hijos de lo que mueva la IK
    std::vector<NifXform> local(act.size());
    for (size_t i = 0; i < act.size(); ++i) {
        int p = skel.nodes[i].parent;
        local[i] = p >= 0 ? act[size_t(p)].inverse() * act[i] : act[i];
    }

    NifXform rootInv = root.inverse();
    for (int h = 0; h < 2; ++h) {
        if (!in.hand[h]) continue;
        const int U = b.upper[h], F = b.fore[h], H = b.hand[h];
        // Objetivo en el espacio del actor: rotación de la mano y posición de la muñeca
        float gripA[9], handR[9];
        const bool armed = h == 1 && in.weaponDrawn && b.hasWeapon();
        // Retroceso y recarga: se gira y se mueve el agarre (en su espacio: X a un lado, el cañón va por
        // F = (0, -sin p, -cos p), como en loadPlayerWeapon) antes de poner la mano en él
        float gripRot[9], gripPos[3];
        std::memcpy(gripRot, in.handRot[h], sizeof(gripRot));
        std::memcpy(gripPos, in.handPos[h], sizeof(gripPos));
        if (armed && (in.weaponKick > 0.001f || in.weaponReload >= 0)) {
            const float kHandPitch = 0.6f;
            const V3 barrelF{0, -std::sin(kHandPitch), -std::cos(kHandPitch)};
            float bump = in.weaponReload >= 0 ? std::sin(3.14159265f * std::clamp(in.weaponReload, 0.0f, 1.0f)) : 0.0f;
            float pitch = 0.22f * in.weaponKick - 0.65f * bump;  // + el cañón sube
            float roll = 0.55f * bump;                           // gira el arma hacia dentro
            float rx[9], rf[9], tmp[9], loc[9];
            rotAxis(V3{1, 0, 0}, pitch, rx);
            rotAxis(barrelF, roll, rf);
            mul(rx, rf, loc);
            mul(in.handRot[h], loc, tmp);
            std::memcpy(gripRot, tmp, sizeof(gripRot));
            V3 fw = apply(in.handRot[h], barrelF);
            const float back = 2.5f * in.weaponKick + 4.0f * bump;
            gripPos[0] -= fw.x * back;
            gripPos[1] -= fw.y * back;
            gripPos[2] -= fw.z * back;
            gripPos[2] -= 7.0f * bump;
        }
        mul(rootInv.r, gripRot, gripA);
        mul(gripA, armed ? b.gripToHandWeapon : b.gripToHand[h], handR);
        float gp[3];
        rootInv.apply(gripPos, gp);
        V3 palmA = apply(handR, v3(b.palm[h])) * act[size_t(H)].s;
        V3 W = v3(gp) - palmA;

        V3 S = v3(act[size_t(U)].t), E0 = v3(act[size_t(F)].t), W0 = v3(act[size_t(H)].t);
        float l1 = len(E0 - S), l2 = len(W0 - E0);
        V3 toW = W - S;
        // Si el mando está más lejos de lo que llega el brazo, se estira hasta un 20 % (los brazos del jugador
        // suelen ser más largos que los del modelo); más allá, la mano se queda donde llega.
        float stretch = std::clamp(len(toW) / (l1 + l2), 1.0f, 1.2f);
        l1 *= stretch;
        l2 *= stretch;
        float dist = std::clamp(len(toW), std::fabs(l1 - l2) + 0.5f, (l1 + l2) * 0.999f);
        V3 dir = norm(toW);
        W = S + dir * dist;
        // Codo: hacia abajo, hacia fuera y un poco atrás
        V3 pole{h == 0 ? -0.6f : 0.6f, -0.4f, -1.0f};
        pole = pole - dir * dot(pole, dir);
        if (len(pole) < 1e-3f) pole = V3{0, -1, 0} - dir * dot(V3{0, -1, 0}, dir);
        pole = norm(pole);
        float a = (l1 * l1 - l2 * l2 + dist * dist) / (2 * dist);
        float hh = std::sqrt(std::max(0.0f, l1 * l1 - a * a));
        V3 E = S + dir * a + pole * hh;

        // Brazo: giro mínimo hasta el codo
        float q[9], r[9];
        fromTo(E0 - S, E - S, q);
        mul(q, act[size_t(U)].r, r);
        setRot(act[size_t(U)], r);
        propagate(skel, local, act, U);
        if (stretch > 1.0f) {  // brazo estirado: el codo va donde dice la IK
            std::memcpy(act[size_t(F)].t, &E, sizeof(float) * 3);
            propagate(skel, local, act, F);
        }

        // Antebrazo: con el giro de la muñeca (para que el Pip-Boy la siga) y apuntando a la muñeca
        float rf0T[9], lfh[9], lfhT[9], target[9];
        float rf0[9], rh0[9];
        std::memcpy(rf0, act[size_t(F)].r, sizeof(rf0));
        std::memcpy(rh0, act[size_t(H)].r, sizeof(rh0));
        transpose(rf0, rf0T);
        mul(rf0T, rh0, lfh);  // mano respecto al antebrazo, en reposo
        transpose(lfh, lfhT);
        mul(handR, lfhT, target);  // antebrazo que daría esa mano
        V3 dl = apply(rf0T, norm(v3(act[size_t(H)].t) - v3(act[size_t(F)].t)));  // eje del antebrazo (local)
        V3 cur = apply(target, dl);
        fromTo(cur, W - v3(act[size_t(F)].t), q);
        mul(q, target, r);
        setRot(act[size_t(F)], r);
        propagate(skel, local, act, F);
        if (stretch > 1.0f) {
            std::memcpy(act[size_t(H)].t, &W, sizeof(float) * 3);
            propagate(skel, local, act, H);
        }

        // Mano
        setRot(act[size_t(H)], handR);
        propagate(skel, local, act, H);

        // Dedos según el mando: cada falange gira hacia la palma (el eje es el lado del índice del agarre, +Y,
        // con el signo de cada mano). El índice sigue al gatillo y los otros tres al grip.
        V3 side{gripA[1], gripA[4], gripA[7]};  // columna Y del agarre
        V3 axis = h == 0 ? side * -1.0f : side;
        float curl[9];
        for (int f = 0; f < 4; ++f) {
            // Con el arma, los otros tres dedos la agarran siempre y el índice va al gatillo
            float amount = std::clamp(f == 0 ? (armed ? 0.3f + 0.5f * in.index[h] : in.index[h])
                                             : (armed ? 0.9f : in.grip[h]), 0.0f, 1.0f);
            rotAxis(axis, kCurlOpen + (kCurlClosed - kCurlOpen) * amount, curl);
            for (int seg = 0; seg < 3; ++seg) {
                int n = b.fingers[h][f][seg];
                if (n < 0) continue;
                mul(curl, act[size_t(n)].r, r);
                setRot(act[size_t(n)], r);
                propagate(skel, local, act, n);
            }
        }
        // Pulgar: hacia la palma si toca los botones o el stick; si no, estirado (pulgar arriba)
        V3 palmN = cross(axis, V3{gripA[2] * -1.0f, gripA[5] * -1.0f, gripA[8] * -1.0f});  // hacia la palma
        float th = armed ? 1.0f : std::clamp(in.thumb[h], 0.0f, 1.0f);
        for (int seg = 0; seg < 3; ++seg) {
            int n = b.thumbs[h][seg];
            int child = seg < 2 ? b.thumbs[h][seg + 1] : -1;
            if (n < 0 || child < 0) continue;
            V3 tdir = v3(act[size_t(child)].t) - v3(act[size_t(n)].t);
            V3 k = cross(tdir, palmN);
            if (len(k) < 1e-4f) continue;
            rotAxis(k, kThumbOpen + (kThumbClosed - kThumbOpen) * th * (seg == 0 ? 0.6f : 1.0f), curl);
            mul(curl, act[size_t(n)].r, r);
            setRot(act[size_t(n)], r);
            propagate(skel, local, act, n);
        }
    }

    // Arma: pegada a la mano con su pose de reposo (el nodo Weapon puede no colgar de la mano)
    if (b.hasWeapon()) {
        NifXform rel;
        std::memcpy(rel.r, b.handToWeapon, sizeof(rel.r));
        std::memcpy(rel.t, b.handToWeapon + 9, sizeof(rel.t));
        act[size_t(b.weaponBone)] = act[size_t(b.hand[1])] * rel;
    }

    world.resize(act.size());
    for (size_t i = 0; i < act.size(); ++i) world[i] = root * act[i];
}

}  // namespace f3
