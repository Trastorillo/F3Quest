#include "player_body.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#include "data/bsa.h"
#include "world/actor.h"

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
    out = {};
    const Record* npc = esm.byFormId(kPlayerNpc);
    if (!npc || npc->type != fourcc("NPC_")) { if (why) *why = "no está el NPC_ Player"; return false; }
    std::vector<uint32_t> extra;
    if (const Record* suit = esm.byEditorId("VaultSuit101"); suit && suit->type == fourcc("ARMO")) extra.push_back(suit->formId);
    ActorBuilder builder(esm, data);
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
        const V3 F{0, 0, -1}, T{0, 1, 0};
        columns(F, T, cross(F, T), bc);
        mul(bc, blT, out.gripToHand[h]);  // mano (hueso) -> agarre: rotación del hueso = agarre · esto
        // Centro de la palma: a medio camino entre la muñeca y la base del dedo corazón, en el espacio del hueso
        V3 mid = wrist + (tip - wrist) * 0.5f;
        NifXform inv = hx.inverse();
        float m[3] = {mid.x, mid.y, mid.z};
        inv.apply(m, out.palm[h]);
    }
    return true;
}

void posePlayerBody(const PlayerBody& b, BodyPoseState& st, const BodyPoseInput& in, float t, std::vector<NifXform>& world) {
    const NifModel& skel = *b.rig.skeleton;
    std::vector<NifXform> act;
    rigWorld(b.rig, t, act);  // espacio del actor: pies en el origen, mirando a +Y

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
    // en el suelo, o más abajo si el jugador se agacha.
    const float kBehind = 10.0f, kEyeAboveHead = 8.0f;
    const float kFingerCurl = 0.5f;  // radianes por falange (~29°, unos 85° el dedo entero)
    NifXform root;
    root.s = b.scale;
    float c = std::cos(st.yaw), s = std::sin(st.yaw);
    const float rz[9] = {c, -s, 0, s, c, 0, 0, 0, 1};
    std::memcpy(root.r, rz, sizeof(rz));
    V3 hb = b.head >= 0 ? v3(act[size_t(b.head)].t) : V3{0, 0, 115};
    V3 hbW = apply(rz, V3{hb.x, hb.y, 0}) * b.scale;
    V3 fwd{-s, c, 0};
    root.t[0] = in.eye[0] - hbW.x - fwd.x * kBehind;
    root.t[1] = in.eye[1] - hbW.y - fwd.y * kBehind;
    root.t[2] = std::min(in.feetZ, in.eye[2] - (hb.z + kEyeAboveHead) * b.scale);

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
        mul(rootInv.r, in.handRot[h], gripA);
        mul(gripA, b.gripToHand[h], handR);
        float gp[3];
        rootInv.apply(in.handPos[h], gp);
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

        // Dedos medio cerrados alrededor del mando: cada falange gira hacia la palma (el eje es el lado del índice
        // del agarre, +Y, con el signo de cada mano). El pulgar se queda como está, encima del mando.
        V3 side{gripA[1], gripA[4], gripA[7]};  // columna Y del agarre
        V3 axis = h == 0 ? side * -1.0f : side;
        float curl[9];
        rotAxis(axis, kFingerCurl, curl);
        for (int f = 0; f < 4; ++f)
            for (int seg = 0; seg < 3; ++seg) {
                int n = b.fingers[h][f][seg];
                if (n < 0) continue;
                mul(curl, act[size_t(n)].r, r);
                setRot(act[size_t(n)], r);
                propagate(skel, local, act, n);
            }    }

    world.resize(act.size());
    for (size_t i = 0; i < act.size(); ++i) world[i] = root * act[i];
}

}  // namespace f3
