// f3info pipboy <carpeta Data> modelos: medidas de los modelos del Pip-Boy (el del jugador y el de los personajes),
// las piezas de cada uno y su pantalla, y cómo lo sujeta el original en primera persona (pipboy.kf).
// f3info pipboy <carpeta Data> posturas [salida [menu.rgb]] [--mujer | --nino]: brazo izquierdo del jugador en posturas de mirar el Pip-Boy (sentado y
// de pie). Cada una parte de un brazo de verdad (hombro, codo y muñeca) del que se saca dónde y cómo estaría el mando;
// se posa el cuerpo solo con el mando y se mide qué parte de la pantalla se ve desde los ojos, cuánto mira hacia ellos,
// cuánto se tuerce el texto y lo que se aparta el codo del de verdad. Con salida, un PNG por postura desde los ojos.
// Con las opciones --tamano=1.3 (PipboySize), --ropa=EDID, --arma=EDID, y "medidas" en vez de "posturas": tamaño del
// Pip-Boy, del brazo y de la manga en el espacio del antebrazo.
// f3info pipboy <carpeta Data> continuo: levantar y bajar el brazo, y miles de posturas con un cambio mínimo del mando:
// el codo no puede dar saltos.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/nif.h"
#include "preview.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/facegen.h"
#include "world/player_body.h"

using namespace f3;

namespace {

bool openData(const std::string& dir, EsmFile& esm, GameData& gd) {
    std::string err;
    if (!esm.load(dir + "/Fallout3.esm", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return false; }
    for (const char* n : {"Fallout - Meshes.bsa", "Fallout - Textures.bsa", "Fallout - Misc.bsa"}) {
        auto a = std::make_unique<BsaArchive>();
        if (!a->open(dir + "/" + n, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return false; }
        gd.addArchive(std::move(a));
    }
    return true;
}

struct Box {
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    void add(const float* p) {
        for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]);
    }
};

int models(const GameData& gd) {
    std::vector<uint8_t> bytes;
    std::string err;
    for (const char* n : {"pipboyarm.nif", "pipboyarmfemale.nif", "pipboyarmnpc.nif", "pipboyarmfemalenpc.nif"}) {
        NifModel m;
        if (!gd.read(std::string("meshes\\pipboy3000\\") + n, bytes) || !loadNif(bytes.data(), bytes.size(), m, &err)) {
            std::printf("%s: %s\n", n, err.c_str());
            continue;
        }
        Box all;
        size_t tris = 0;
        for (const NifShape& s : m.shapes) {
            tris += s.indices.size() / 3;
            for (size_t v = 0; v + 2 < s.positions.size(); v += 3) all.add(&s.positions[v]);
        }
        std::printf("== %s: %zu formas, %zu triángulos, %.2f x %.2f x %.2f (%.2f..%.2f, %.2f..%.2f, %.2f..%.2f)\n", n, m.shapes.size(), tris,
                    all.hi[0] - all.lo[0], all.hi[1] - all.lo[1], all.hi[2] - all.lo[2], all.lo[0], all.hi[0], all.lo[1], all.hi[1], all.lo[2], all.hi[2]);
        for (const NifNode& nd : m.nodes)
            std::printf("  nodo '%s' padre %d t (%.2f %.2f %.2f) escala %.3f\n", nd.name.c_str(), nd.parent, nd.world.t[0], nd.world.t[1], nd.world.t[2], nd.world.s);
        // Vértices de la pantalla y sus coordenadas de textura
        if (std::getenv("PIP_DEBUG"))
            for (const NifShape& s : m.shapes)
                if (s.name.rfind("pipboyscreen", 0) == 0)
                    for (size_t v = 0; v * 3 < s.positions.size(); ++v)
                        std::printf("    v%zu (%.2f %.2f %.2f) uv (%.3f %.3f)\n", v, s.positions[v * 3], s.positions[v * 3 + 1], s.positions[v * 3 + 2], s.uvs[v * 2], s.uvs[v * 2 + 1]);
        for (const NifShape& s : m.shapes) {
            Box b;
            for (size_t v = 0; v + 2 < s.positions.size(); v += 3) b.add(&s.positions[v]);
            std::printf("  '%s' en '%s'%s: (%.2f..%.2f, %.2f..%.2f, %.2f..%.2f) %s\n", s.name.c_str(),
                        s.parentNode >= 0 ? m.nodes[size_t(s.parentNode)].name.c_str() : "", s.startsHidden ? " [oculta]" : "", b.lo[0], b.hi[0], b.lo[1], b.hi[1], b.lo[2],
                        b.hi[2], s.diffuse.c_str());
        }
    }
    // El original: esqueleto de primera persona con la pose de mirar el Pip-Boy
    NifModel sk;
    if (!gd.read("meshes\\characters\\_1stperson\\skeleton.nif", bytes) || !loadNif(bytes.data(), bytes.size(), sk, &err)) {
        std::printf("sin esqueleto de primera persona\n");
        return 1;
    }
    for (const char* k : {"locomotion\\male\\pipboy.kf", "locomotion\\female\\pipboyfemale.kf"}) {
        std::map<std::string, KfKey> pose;
        if (!gd.read(std::string("meshes\\characters\\_1stperson\\") + k, bytes) || !loadKfFirstFrame(bytes.data(), bytes.size(), pose, &err)) continue;
        std::vector<NifXform> w;
        poseSkeleton(sk, pose, w);
        std::printf("== %s\n", k);
        for (size_t i = 0; i < sk.nodes.size(); ++i) {
            const std::string& nm = sk.nodes[i].name;
            if (nm.find(" L ") == std::string::npos && nm.find("Camera") == std::string::npos && nm.find("Head") == std::string::npos && w[i].s == 1) continue;
            if (nm.find("Finger") != std::string::npos || nm.find("Thumb") != std::string::npos) continue;
            std::printf("  %-22s (%7.2f %7.2f %7.2f) escala %.3f  X (%.2f %.2f %.2f) Y (%.2f %.2f %.2f) Z (%.2f %.2f %.2f)\n", nm.c_str(), w[i].t[0], w[i].t[1],
                        w[i].t[2], w[i].s, w[i].r[0], w[i].r[3], w[i].r[6], w[i].r[1], w[i].r[4], w[i].r[7], w[i].r[2], w[i].r[5], w[i].r[8]);
        }
    }
    return 0;
}

// ---------------------------------------------------------------- posturas
struct V {
    float x = 0, y = 0, z = 0;
};
V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V operator*(V a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float len(V a) { return std::sqrt(dot(a, a)); }
V norm(V a) { return a * (1.0f / std::max(1e-6f, len(a))); }
V vec(const float* p) { return {p[0], p[1], p[2]}; }
struct M {
    float r[9];
};
M cols(V a, V b, V c) { return {{a.x, b.x, c.x, a.y, b.y, c.y, a.z, b.z, c.z}}; }
M mat(const float* r) { M m; std::memcpy(m.r, r, sizeof(m.r)); return m; }
M T(const M& a) { return {{a.r[0], a.r[3], a.r[6], a.r[1], a.r[4], a.r[7], a.r[2], a.r[5], a.r[8]}}; }
M operator*(const M& a, const M& b) {
    M o;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) o.r[i * 3 + j] = a.r[i * 3] * b.r[j] + a.r[i * 3 + 1] * b.r[3 + j] + a.r[i * 3 + 2] * b.r[6 + j];
    return o;
}
V operator*(const M& a, V v) {
    return {a.r[0] * v.x + a.r[1] * v.y + a.r[2] * v.z, a.r[3] * v.x + a.r[4] * v.y + a.r[5] * v.z, a.r[6] * v.x + a.r[7] * v.y + a.r[8] * v.z};
}
M axisRot(V k, float ang) {
    k = norm(k);
    const float c = std::cos(ang), s = std::sin(ang), v = 1 - c;
    return {{c + k.x * k.x * v, k.x * k.y * v - k.z * s, k.x * k.z * v + k.y * s, k.y * k.x * v + k.z * s, c + k.y * k.y * v, k.y * k.z * v - k.x * s,
             k.z * k.x * v - k.y * s, k.z * k.y * v + k.x * s, c + k.z * k.z * v}};
}
constexpr float kDeg = 57.29578f, kCm = 0.7f;  // 1 cm = 0,7 unidades

// Relación real entre antebrazo y mano al mirar el Pip-Boy: la de pipboy.kf (mano respecto al antebrazo)
bool gazeWrist(const GameData& gd, M& out) {
    std::vector<uint8_t> bytes;
    NifModel sk;
    std::map<std::string, KfKey> pose;
    std::string err;
    if (!gd.read("meshes\\characters\\_1stperson\\skeleton.nif", bytes) || !loadNif(bytes.data(), bytes.size(), sk, &err)) return false;
    if (!gd.read("meshes\\characters\\_1stperson\\locomotion\\male\\pipboy.kf", bytes) || !loadKfFirstFrame(bytes.data(), bytes.size(), pose, &err))
        return false;
    std::vector<NifXform> w;
    poseSkeleton(sk, pose, w);
    const int f = sk.findNode("Bip01 L Forearm"), h = sk.findNode("Bip01 L Hand");
    if (f < 0 || h < 0) return false;
    out = T(mat(w[size_t(f)].r)) * mat(w[size_t(h)].r);
    return true;
}

// Un brazo de verdad. Medidas en cm respecto a la cabeza mirando al frente (x derecha, y adelante, z arriba)
struct RealArm {
    const char* name;
    V wrist;             // muñeca
    V elbow;             // hacia dónde cae el codo
    float roll = 0;      // grados que la pantalla se aparta de mirar a los ojos, alrededor del antebrazo
    float bend = 0;      // grados que la muñeca se dobla hacia arriba (extensión) sobre la de pipboy.kf
    float side = 0;      // grados que la muñeca se dobla de lado
    float eyeHeight = 175;
    float leanY = 6, leanZ = -4;  // al mirar abajo los ojos avanzan y bajan; los hombros no
    bool look = true;    // se está mirando el Pip-Boy
    V right{24, 34, -52};  // agarre del mando derecho
};
const RealArm kArms[] = {
    {"sentado_pecho", {2, 30, -30}, {-1, -0.2f, -0.7f}},
    {"sentado_bajo", {0, 32, -45}, {-1, -0.3f, -0.6f}},
    {"sentado_piernas", {-6, 36, -55}, {-1, -0.4f, -0.5f}},
    {"sentado_cerca", {4, 24, -20}, {-1, 0, -0.8f}},
    {"sentado_lado", {-14, 36, -32}, {-0.8f, -0.2f, -1}},
    {"sentado_girado", {2, 30, -32}, {-1, -0.2f, -0.7f}, 30},
    {"sentado_girado2", {2, 30, -32}, {-1, -0.2f, -0.7f}, -30},
    {"sentado_doblada", {2, 30, -32}, {-1, -0.2f, -0.7f}, 0, 25},
    {"sentado_doblada2", {2, 30, -32}, {-1, -0.2f, -0.7f}, 0, -20, 15},
    {"sentado_codo_pegado", {2, 30, -32}, {-0.4f, -0.4f, -1}},
    {"sentado_codo_alto", {4, 28, -28}, {-1, 0.3f, -0.1f}},
    {"depie_pecho", {4, 32, -32}, {-1, -0.2f, -0.8f}, 0, 0, 0, 168},
    {"depie_alto", {2, 34, -18}, {-1, 0, -0.6f}, 0, 0, 0, 168},
    {"depie_bajo", {0, 34, -44}, {-1, -0.3f, -0.6f}, 0, 0, 0, 168},
    {"reposo_sentado", {-16, 30, -58}, {-0.5f, -0.8f, -0.8f}, 60, 0, 0, 175, 0, 0, false},
    {"reposo_depie", {-24, 8, -78}, {-0.3f, -1, 0}, 90, 0, 0, 168, 0, 0, false},
    {"apuntar_frente", {-10, 48, -26}, {-0.6f, -0.2f, -1}, 80, 0, 0, 175, 0, 0, false},
    {"sujetar_arma", {-2, 44, -26}, {-0.6f, -0.2f, -1}, 100, 0, 0, 175, 0, 0, false, {8, 36, -26}},
    {"codo_muy_doblado", {0, 18, -24}, {-0.8f, -0.1f, -1}},
};

struct ArmTruth {
    V eye, wrist, elbow;
    BodyPoseInput in;
};
// Mando que tendría en la mano ese brazo
ArmTruth realArm(const RealArm& a, const PlayerBody& b, const M& wristRel) {
    ArmTruth t;
    const V head{0, 0, a.eyeHeight * kCm};
    const V shoulder = head + V{-18, -9, -26} * kCm;
    t.eye = head + V{0, a.leanY, a.leanZ} * kCm;
    t.wrist = head + a.wrist * kCm;
    const float l1 = 29 * kCm, l2 = 26 * kCm;
    V d = t.wrist - shoulder;
    const float dist = std::clamp(len(d), 5.0f, (l1 + l2) * 0.995f);
    d = norm(d);
    t.wrist = shoulder + d * dist;
    V pole = norm(a.elbow - d * dot(a.elbow, d));
    const float along = (l1 * l1 - l2 * l2 + dist * dist) / (2 * dist);
    t.elbow = shoulder + d * along + pole * std::sqrt(std::max(0.0f, l1 * l1 - along * along));
    // Antebrazo como el hueso del juego: X hacia la mano, Z hacia donde mira la pantalla
    const V x = norm(t.wrist - t.elbow);
    V z = t.eye - t.wrist;
    z = norm(z - x * dot(z, x));
    z = axisRot(x, a.roll / kDeg) * z;
    const M fore = cols(x, cross(z, x), z);
    M hand = fore * wristRel;
    hand = axisRot(cross(z, x), -a.bend / kDeg) * axisRot(z, a.side / kDeg) * hand;
    const M grip = hand * T(mat(b.gripToHand[0]));
    const V pos = t.wrist + hand * vec(b.palm[0]);
    BodyPoseInput& in = t.in;
    std::memcpy(in.eye, &t.eye, sizeof(in.eye));
    in.headYaw = 0;
    in.feetZ = 0;
    in.hand[0] = in.hand[1] = true;
    std::memcpy(in.handPos[0], &pos, sizeof(in.handPos[0]));
    std::memcpy(in.handRot[0], grip.r, sizeof(in.handRot[0]));
    const float fist[9] = {1, 0, 0, 0, 0, -1, 0, 1, 0};
    const V right = head + a.right * kCm;
    std::memcpy(in.handPos[1], &right, sizeof(in.handPos[1]));
    std::memcpy(in.handRot[1], fist, sizeof(fist));
    return t;
}

// Formas del cuerpo ya deformadas con la pose (como el shader). which: qué formas son del cuerpo
NifModel skinBody(const PlayerBody& b, const std::vector<NifXform>& world, std::vector<int>& which) {
    NifModel out;
    std::vector<NifXform> pal;
    which.clear();
    for (size_t i = 0; i < b.model.shapes.size(); ++i) {
        if (!b.visible[i]) continue;
        NifShape sh = b.model.shapes[i];
        skinPalette(sh.skin, world, pal);
        const size_t nv = sh.rawPositions.size() / 3;
        const bool nrm = sh.rawNormals.size() == nv * 3;
        sh.positions.assign(nv * 3, 0.0f);
        if (nrm) sh.normals.assign(nv * 3, 0.0f);
        for (size_t v = 0; v < nv; ++v) {
            float tw = 0;
            for (int k = 0; k < 4; ++k) tw += std::max(0.0f, sh.skin.vWeight[v * 4 + size_t(k)]);
            for (int k = 0; k < 4; ++k) {
                const float w = std::max(0.0f, sh.skin.vWeight[v * 4 + size_t(k)]) / (tw > 0 ? tw : 1);
                if (w <= 0) continue;
                float o[3];
                pal[sh.skin.vBone[v * 4 + size_t(k)]].apply(&sh.rawPositions[v * 3], o);
                for (int q = 0; q < 3; ++q) sh.positions[v * 3 + size_t(q)] += w * o[q];
                if (!nrm) continue;
                pal[sh.skin.vBone[v * 4 + size_t(k)]].applyDir(&sh.rawNormals[v * 3], o);
                for (int q = 0; q < 3; ++q) sh.normals[v * 3 + size_t(q)] += w * o[q];
            }
        }
        sh.skinned = false;
        out.shapes.push_back(std::move(sh));
        which.push_back(int(i));
    }
    return out;
}

bool isScreen(const NifShape& s) {
    std::string n = s.name;
    for (char& c : n) c = char(std::tolower(uint8_t(c)));
    return n.rfind("pipboyscreen", 0) == 0;
}
// Lo que va encima de la pantalla en el modelo y no la tapa: brillo, cristal y la propia pantalla iluminada
bool isScreenLayer(const NifShape& s) {
    std::string n = s.name;
    for (char& c : n) c = char(std::tolower(uint8_t(c)));
    return isScreen(s) || n.rfind("glare", 0) == 0 || n.rfind("screenlit", 0) == 0 || n.rfind("pipboylighteffect", 0) == 0;
}

struct Seen {
    float visible = 0;  // parte de la pantalla sin nada delante y mirando hacia los ojos (0-1)
    float angle = 180;  // entre la normal de la pantalla y los ojos (0: de frente)
    float tilt = 0;     // giro del texto respecto a la horizontal de la vista
    float distance = 0; // cm
    V center;
};
Seen look(const PlayerBody& b, const NifModel& posed, const NifXform& fore, V eye) {
    Seen s;
    std::vector<V> pts, nrm;
    for (const NifShape& sh : posed.shapes)
        if (isScreen(sh))
            for (size_t t = 0; t + 2 < sh.indices.size(); t += 3) {
                const V A = vec(&sh.positions[sh.indices[t] * 3u]), B = vec(&sh.positions[sh.indices[t + 1] * 3u]), C = vec(&sh.positions[sh.indices[t + 2] * 3u]);
                pts.push_back((A + B + C) * (1.0f / 3));
                nrm.push_back(cross(B - A, C - A));  // ponderada por el área
            }
    float total = 0, seen = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        const float area = len(nrm[i]);
        total += area;
        const V d = pts[i] - eye;
        if (dot(d, nrm[i]) >= 0) continue;  // de espaldas
        bool hit = false;
        for (const NifShape& sh : posed.shapes) {
            if (hit) break;
            if (isScreenLayer(sh) || sh.alphaBlend) continue;
            for (size_t t = 0; t + 2 < sh.indices.size() && !hit; t += 3) {
                const V A = vec(&sh.positions[sh.indices[t] * 3u]), e1 = vec(&sh.positions[sh.indices[t + 1] * 3u]) - A,
                        e2 = vec(&sh.positions[sh.indices[t + 2] * 3u]) - A;
                const V p = cross(d, e2);
                const float det = dot(e1, p);
                if (std::fabs(det) < 1e-9f) continue;
                const V o = eye - A;
                const float u = dot(o, p) / det;
                if (u < 0 || u > 1) continue;
                const V q = cross(o, e1);
                const float v = dot(d, q) / det;
                if (v < 0 || u + v > 1) continue;
                const float k = dot(e2, q) / det;
                hit = k > 0.02f && k < 0.99f;
            }
        }
        if (!hit) seen += area;
    }
    s.visible = total > 0 ? seen / total : 0;
    float c[3], n[3], r[3];
    fore.apply(b.screenCenter, c);
    fore.applyDir(b.screenNormal, n);
    fore.applyDir(b.screenRight, r);
    s.center = vec(c);
    const V to = norm(eye - s.center), N = norm(vec(n)), R = norm(vec(r));
    s.angle = std::acos(std::clamp(dot(to, N), -1.0f, 1.0f)) * kDeg;
    // La vista mira a la pantalla con la cabeza derecha: su derecha es horizontal
    const V f = to * -1.0f, vr = norm(cross(f, V{0, 0, 1})), vu = cross(vr, f);
    s.tilt = std::atan2(dot(R, vu), dot(R, vr)) * kDeg;
    s.distance = len(eye - s.center) / kCm;
    return s;
}

// Cuánto se mete el Pip-Boy en lo demás: longitud (cm) de las líneas donde sus triángulos cortan a los de cada parte
struct Cross {
    float hand = 0, sleeve = 0, upper = 0, trunk = 0, right = 0, weapon = 0;
};
Cross crossing(const PlayerBody& b, const NifModel& posed, const std::vector<int>& which) {
    struct Tri { V p[3]; Box box; float Cross::*part; };
    auto tri = [](const NifShape& s, size_t t, float Cross::*part) {
        Tri o;
        o.part = part;
        for (size_t j = 0; j < 3; ++j) o.p[j] = vec(&s.positions[s.indices[t + j] * 3u]), o.box.add(&s.positions[s.indices[t + j] * 3u]);
        return o;
    };
    std::vector<Tri> pip, rest;
    Box all;
    for (size_t i = 0; i < posed.shapes.size(); ++i) {
        const NifShape& s = posed.shapes[i];
        const NifShape* o = which[i] >= 0 ? &b.model.shapes[size_t(which[i])] : nullptr;
        const bool isPip = o && pipboyShape(b, *o);
        if (isPip && (isScreenLayer(s) || s.name.rfind("PipBoyArm", 0) != 0)) continue;
        for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
            float Cross::*part = &Cross::weapon;
            if (o && !isPip) {
                const size_t v = s.indices[t] * 4u;
                size_t best = 0;
                for (size_t k = 1; k < 4; ++k) if (o->skin.vWeight[v + k] > o->skin.vWeight[v + best]) best = k;
                const int n = o->skin.node[o->skin.vBone[v + best]];
                const std::string nm = n >= 0 ? b.rig.skeleton->nodes[size_t(n)].name : "";
                auto has = [&](const char* w) { return nm.find(w) != std::string::npos; };
                part = has(" R ") && !has("Thigh") && !has("Calf") && !has("Foot") ? &Cross::right : has(" L Hand") || has(" L Finger") || has(" L Thumb") ? &Cross::hand
                       : has(" L Fore") ? &Cross::sleeve : has(" L Up") || has("LUp") ? &Cross::upper : &Cross::trunk;
            }
            Tri x = tri(s, t, part);
            if (isPip) for (const V& p : x.p) all.add(&p.x);
            (isPip ? pip : rest).push_back(x);
        }
    }
    auto apart = [](const Box& a, const Box& c) { for (int k = 0; k < 3; ++k) if (a.lo[k] > c.hi[k] || c.lo[k] > a.hi[k]) return true; return false; };
    // Puntos donde las aristas de a atraviesan c
    auto hits = [](const Tri& a, const Tri& c, std::vector<V>& out) {
        const V e1 = c.p[1] - c.p[0], e2 = c.p[2] - c.p[0];
        for (int j = 0; j < 3; ++j) {
            const V d = a.p[(j + 1) % 3] - a.p[j], p = cross(d, e2), o = a.p[j] - c.p[0], q = cross(o, e1);
            const float det = dot(e1, p);
            if (std::fabs(det) < 1e-9f) continue;
            const float u = dot(o, p) / det, v = dot(d, q) / det, k = dot(e2, q) / det;
            if (u >= 0 && v >= 0 && u + v <= 1 && k >= 0 && k <= 1) out.push_back(a.p[j] + d * k);
        }
    };
    Cross r;
    for (const Tri& c : rest) {
        if (apart(c.box, all)) continue;
        for (const Tri& a : pip) {
            if (apart(a.box, c.box)) continue;
            std::vector<V> pts;
            hits(a, c, pts), hits(c, a, pts);
            float l = 0;
            for (size_t i = 1; i < pts.size(); ++i) l = std::max(l, len(pts[i] - pts[0]));
            r.*c.part += l / kCm;
        }
    }
    return r;
}

// Añade el arma de la mano derecha, colocada con su nodo
void addWeapon(const PlayerBody& b, const std::vector<NifXform>& world, NifModel& posed, std::vector<int>& which) {
    if (!b.hasWeapon()) return;
    const NifXform& wx = world[size_t(b.weaponBone)];
    for (NifShape sh : b.weapon.shapes) {
        for (size_t v = 0; v + 2 < sh.positions.size(); v += 3) {
            float o[3];
            wx.apply(&sh.positions[v], o);
            std::memcpy(&sh.positions[v], o, sizeof(o));
        }
        for (size_t v = 0; v + 2 < sh.normals.size(); v += 3) {
            float o[3];
            wx.applyDir(&sh.normals[v], o);
            std::memcpy(&sh.normals[v], o, sizeof(o));
        }
        sh.skinned = false;
        posed.shapes.push_back(std::move(sh));
        which.push_back(-1);
    }
}

// Cómo se monta el cuerpo en las pruebas: con el mono, o con lo que diga --ropa, y el arma de --arma
struct Wear {
    std::vector<uint32_t> outfit;
    bool custom = false;
    std::string weapon;
    bool build(const EsmFile& esm, const GameData& gd, PlayerBody& b, std::string* err) const {
        if (!(custom ? buildPlayerBody(esm, gd, b, outfit, err, true) : buildPlayerBody(esm, gd, b, err))) return false;
        if (!weapon.empty() && !loadPlayerWeapon(esm, gd, weapon, b, err)) std::printf("arma: %s\n", err->c_str());
        return true;
    }
};

// menuRgb: imagen de 384 × 256 o de 1008 × 720 (RGB sin cabecera; panel de texto o página del Pip-Boy) que se pone en la pantalla como el menú de las gafas
int postures(const EsmFile& esm, const GameData& gd, const Wear& wear, const std::string& out, const std::string& menuRgb) {
    PlayerBody b;
    std::string err;
    M rel;
    if (!wear.build(esm, gd, b, &err) || !b.screenValid) { std::printf("cuerpo: %s\n", err.c_str()); return 1; }
    loadPlayerLocomotion(gd, b, &err);
    if (!gazeWrist(gd, rel)) { std::printf("falta pipboy.kf\n"); return 1; }
    std::vector<Image> imgs(b.textures.size());
    if (!out.empty()) {
        std::vector<uint8_t> buf;
        for (size_t i = 0; i < b.textures.size(); ++i)
            if (gd.read(b.textures[i], buf)) decodeDds(buf.data(), buf.size(), imgs[i], 1024);
    }
    std::printf("pantalla del menú: %zu triángulos de la malla del modelo, %.1f x %.1f cm\n", b.screenMesh.size() / 15, b.screenW / kCm, b.screenH / kCm);
    if (b.screenMesh.size() >= 10) {  // medidas del menú: de cómo cambian u y v con x e y en la malla
        float x[2] = {1e30f, -1e30f}, y[2] = {1e30f, -1e30f}, u[2] = {1e30f, -1e30f}, v[2] = {1e30f, -1e30f};
        for (size_t i = 0; i < b.screenMesh.size(); i += 5)
            for (auto [r, at] : {std::pair<float*, size_t>{x, 0}, {y, 1}, {u, 3}, {v, 4}})
                r[0] = std::min(r[0], b.screenMesh[i + at]), r[1] = std::max(r[1], b.screenMesh[i + at]);
        const float k = std::sqrt(b.screenPanel[0] * b.screenPanel[0] + b.screenPanel[1] * b.screenPanel[1] + b.screenPanel[2] * b.screenPanel[2]) / kCm;
        // Letra pequeña del menú del Pip-Boy: 720 líneas de alto, y sus mayúsculas, kCaps
        constexpr float kCaps = 22;  // medido en la página de armas
        const float high = (y[1] - y[0]) / (v[1] - v[0]) * k, px = high / 720;
        std::printf("mayúsculas de la letra pequeña: %.2f mm;", px * kCaps * 10);
        for (float d : {30.0f, 40.0f}) std::printf(" a %.0f cm, %.1f' y la página a %.0f píxeles por grado;", d, 2 * std::atan(px * kCaps / 2 / d) * kDeg * 60, 1 / (std::atan(px / d) * kDeg));
        std::printf("\n");
        std::printf("menú: %.1f x %.1f cm (plano: %.1f x %.1f)\n", (x[1] - x[0]) / (u[1] - u[0]) * k, (y[1] - y[0]) / (v[1] - v[0]) * k, 1.5f * k, k);
    }
    Image menu;
    if (FILE* f = menuRgb.empty() ? nullptr : std::fopen(menuRgb.c_str(), "rb")) {
        std::fseek(f, 0, SEEK_END);
        const bool page = std::ftell(f) == 1008 * 720 * 3;
        std::rewind(f);
        const int mw = page ? 1008 : 384, mh = page ? 720 : 256;
        std::vector<uint8_t> px(size_t(mw) * size_t(mh) * 3);
        if (std::fread(px.data(), 1, px.size(), f) == px.size()) {
            // Con su borde repetido alrededor, como GL_CLAMP_TO_EDGE
            menu.width = mw * 2, menu.height = mh * 2;
            menu.rgba.assign(size_t(menu.width) * size_t(menu.height) * 4, 255);
            for (int y = 0; y < mh * 2; ++y)
                for (int x = 0; x < mw * 2; ++x)
                    std::memcpy(&menu.rgba[size_t(y * mw * 2 + x) * 4], &px[size_t(std::clamp(y - mh / 2, 0, mh - 1) * mw + std::clamp(x - mw / 2, 0, mw - 1)) * 3], 3);
        }
        std::fclose(f);
    }
    std::printf("%-20s %8s %7s %7s %6s | %9s %9s %s\n", "postura", "se ve", "ángulo", "texto", "cm", "codo cm", "antebr.", "codo (cm desde los ojos)");
    Cross worst;
    // "texto" del brazo de verdad: lo que se torcería la pantalla solo por cómo la sujeta el jugador
    for (const RealArm& a : kArms) {
        const ArmTruth t = realArm(a, b, rel);
        BodyPoseState st;
        st.standEye = a.eyeHeight * kCm;
        std::vector<NifXform> world;
        BodyPoseInput in = t.in;
        in.weaponDrawn = b.hasWeapon();
        posePlayerBody(b, st, in, 0, world);
        std::vector<int> which;
        NifModel posed = skinBody(b, world, which);
        if (in.weaponDrawn) addWeapon(b, world, posed, which);
        const NifXform& fx = world[size_t(b.fore[0])];
        const Seen s = look(b, posed, fx, t.eye);
        const V E = vec(fx.t), W = vec(world[size_t(b.hand[0])].t);
        const float dirErr = std::acos(std::clamp(dot(norm(W - E), norm(t.wrist - t.elbow)), -1.0f, 1.0f)) * kDeg;
        const V e = (E - t.eye) * (1 / kCm);
        const V view = norm(t.wrist + norm(t.elbow - t.wrist) * (8 * kCm) - t.eye), vr = norm(cross(view, V{0, 0, 1})), rx = norm(t.wrist - t.elbow);
        const float realTilt = std::atan2(dot(rx, cross(vr, view)), dot(rx, vr)) * kDeg;
        const V re = (t.elbow - t.eye) * (1 / kCm);
        std::printf("%-20s %6.0f %% %6.0fº %6.0fº (real %3.0fº, codo %3.0f %3.0f %3.0f) %6.0f | %9.1f %8.0fº (%.0f %.0f %.0f), muñeca a %.1f cm del mando%s\n", a.name, s.visible * 100, s.angle, s.tilt, realTilt, re.x, re.y, re.z,
                    s.distance, len(E - t.elbow) / kCm, dirErr, e.x, e.y, e.z, len(W - t.wrist) / kCm, a.look ? "" : "  (sin mirar)");
        const Cross x = crossing(b, posed, which);
        std::printf("    corta (cm de línea): mano %.1f, manga %.1f, brazo %.1f, tronco y piernas %.1f, brazo derecho %.1f, arma %.1f\n", x.hand, x.sleeve, x.upper, x.trunk, x.right, x.weapon);
        for (float Cross::*m : {&Cross::hand, &Cross::sleeve, &Cross::upper, &Cross::trunk, &Cross::right, &Cross::weapon}) worst.*m = std::max(worst.*m, x.*m);
        if (std::getenv("PIP_DEBUG")) {
            const V S = vec(world[size_t(b.upper[0])].t), cl = vec(world[size_t(b.rig.skeleton->nodes[size_t(b.upper[0])].parent)].t), hs = (S - t.eye) * (1 / kCm), cs = (cl - t.eye) * (1 / kCm);
            std::printf("    hombro (%.0f %.0f %.0f) clavícula %s (%.0f %.0f %.0f), brazo %.1f + %.1f cm, hombro-muñeca %.1f; escala %.2f\n", hs.x, hs.y, hs.z,
                        b.rig.skeleton->nodes[size_t(b.rig.skeleton->nodes[size_t(b.upper[0])].parent)].name.c_str(), cs.x, cs.y, cs.z, len(E - S) / kCm, len(W - E) / kCm, len(W - S) / kCm, world[0].s);
        }
        if (out.empty()) continue;
        CellScene sc;
        std::vector<int> tex;
        size_t rigid = 0;
        for (int i : which) tex.push_back(i >= 0 ? b.shapeTexture[size_t(i)] : b.weaponTexture[rigid++]);
        sc.models.push_back(std::move(posed));
        sc.shapeTexture.push_back(tex);
        sc.modelRig.push_back(-1);
        sc.textures = b.textures;
        std::vector<Image> all = imgs;
        if (menu.width) {
            // Con el menú abierto no se pinta el brillo (como drawBody)
            NifModel& pm = sc.models[0];
            for (size_t i = pm.shapes.size(); i-- > 0;)
                if (which[i] >= 0 && b.glow[size_t(which[i])]) pm.shapes.erase(pm.shapes.begin() + long(i)), sc.shapeTexture[0].erase(sc.shapeTexture[0].begin() + long(i));
            std::vector<float> quad = {-.75f, -.5f, 0, 0, 1, .75f, -.5f, 0, 1, 1, .75f, .5f, 0, 1, 0, -.75f, -.5f, 0, 0, 1, .75f, .5f, 0, 1, 0, -.75f, .5f, 0, 0, 0};
            const std::vector<float>& mesh = b.screenMesh.empty() || std::getenv("PIP_PLANO") ? quad : b.screenMesh;
            NifShape sh;
            for (size_t i = 0; i + 4 < mesh.size(); i += 5) {
                float bone[3], w[3];
                for (size_t r = 0; r < 3; ++r)
                    bone[r] = b.screenPanel[r] * mesh[i] + b.screenPanel[4 + r] * mesh[i + 1] + b.screenPanel[8 + r] * mesh[i + 2] + b.screenPanel[12 + r];
                fx.apply(bone, w);
                sh.positions.insert(sh.positions.end(), w, w + 3);
                sh.uvs.push_back((mesh[i + 3] + 0.5f) / 2);  // la imagen lleva medio menú de borde a cada lado
                sh.uvs.push_back((mesh[i + 4] + 0.5f) / 2);
                sh.indices.push_back(uint16_t(sh.indices.size()));
            }
            sh.unlit = sh.doubleSided = true;
            pm.shapes.push_back(std::move(sh));
            sc.shapeTexture[0].push_back(int(sc.textures.size()));
            sc.textures.push_back("menu");
            all.push_back(menu);
        }
        Placement p;
        p.model = 0;
        std::memset(p.m, 0, sizeof(p.m));
        p.m[0] = p.m[5] = p.m[10] = p.m[15] = 1;
        p.center[2] = 80;
        p.radius = 150;
        sc.placements.push_back(p);
        for (float& v : sc.ambient) v = 0.6f;
        sc.directional[0] = sc.directional[1] = sc.directional[2] = 0.5f;
        sc.directionalDir[0] = 0.3f; sc.directionalDir[1] = 0.5f; sc.directionalDir[2] = 0.8f;
        PreviewCamera cam;
        std::memcpy(cam.pos, &t.eye, sizeof(cam.pos));
        const V f = a.look ? norm(s.center - t.eye) : norm(V{-0.2f, 0.8f, -0.9f});
        cam.heading = std::atan2(f.x, f.y);
        cam.pitch = std::asin(f.z);
        cam.fovDeg = 80;
        renderPreview(sc, all, cam, 800, 800, out + "_" + a.name + ".png");
        // Y el codo de cerca, desde la izquierda y arriba: si se mete en el brazo
        const V from = t.eye + V{-38, 22, 0} * kCm, to = norm(E * 0.6f + W * 0.4f - from);
        std::memcpy(cam.pos, &from, sizeof(cam.pos));
        cam.heading = std::atan2(to.x, to.y);
        cam.pitch = std::asin(to.z);
        cam.fovDeg = 50;
        renderPreview(sc, all, cam, 600, 600, out + "_" + a.name + "_codo.png");
    }
    std::printf("lo peor: mano %.1f, manga %.1f, brazo %.1f, tronco y piernas %.1f, brazo derecho %.1f, arma %.1f\n", worst.hand, worst.sleeve, worst.upper, worst.trunk, worst.right, worst.weapon);
    return 0;
}

// Pip-Boy y brazo en el espacio del hueso del antebrazo (X hacia la mano), en cm y en rodajas a lo largo de X
int measures(const EsmFile& esm, const GameData& gd, const Wear& wear) {
    std::printf("tamaño %.2f; lo que daría el fichero con:", PipboySize::value);
    for (const char* t : {"", "1.3", " 1,45\r\n", "1", "0", "-2", "hola", "9", "0.1", "nan"}) std::printf(" «%s» %.2f;", std::strcmp(t, " 1,45\r\n") ? t : "1,45", PipboySize::parse(t));
    std::printf("\n");
    PlayerBody b;
    std::string err;
    if (!wear.build(esm, gd, b, &err)) { std::printf("cuerpo: %s\n", err.c_str()); return 1; }
    std::vector<NifXform> rest;
    rigWorld(b.rig, 0, rest);
    const NifXform inv = rest[size_t(b.fore[0])].inverse();
    std::vector<int> which;
    NifModel posed = skinBody(b, rest, which);
    float h[3];
    inv.apply(rest[size_t(b.hand[0])].t, h);
    std::printf("muñeca en X = %.1f cm; pantalla %.1f x %.1f cm, centro (%.1f %.1f %.1f)\n", h[0] / kCm, b.screenW / kCm, b.screenH / kCm, b.screenCenter[0] / kCm, b.screenCenter[1] / kCm, b.screenCenter[2] / kCm);
    std::map<int, Box> slice[2];
    for (size_t i = 0; i < posed.shapes.size(); ++i) {
        const NifShape& orig = b.model.shapes[size_t(which[i])];
        const bool pip = pipboyShape(b, orig);
        Box all;
        for (size_t v = 0; v * 3 < posed.shapes[i].positions.size(); ++v) {
            float p[3];
            inv.apply(&posed.shapes[i].positions[v * 3], p);
            if (!pip) {  // solo lo que mueve sobre todo el brazo izquierdo
                float w = 0;
                for (size_t k = 0; k < 4; ++k) {
                    const int n = orig.skin.node[orig.skin.vBone[v * 4 + k]];
                    if (n >= 0 && b.rig.skeleton->nodes[size_t(n)].name.find(" L ") != std::string::npos) w += orig.skin.vWeight[v * 4 + k];
                }
                if (w < 0.5f || p[0] < -8 || p[0] > 40) continue;
            }
            for (float& c : p) c /= kCm;
            all.add(p);
            slice[pip][int(std::floor(p[0] / 2)) * 2].add(p);
        }
        if (all.lo[0] < 1e29f)
            std::printf("  %s %-28s X %5.1f..%5.1f  Y %5.1f..%5.1f  Z %5.1f..%5.1f  %s\n", pip ? "PIP  " : "brazo", orig.name.c_str(), all.lo[0], all.hi[0], all.lo[1], all.hi[1], all.lo[2], all.hi[2], orig.diffuse.c_str());
    }
    for (const auto& [x, s] : slice[0]) {
        std::printf("  X %3d: brazo Y %5.1f..%5.1f Z %5.1f..%5.1f", x, s.lo[1], s.hi[1], s.lo[2], s.hi[2]);
        if (const auto it = slice[1].find(x); it != slice[1].end()) std::printf("   Pip-Boy Y %5.1f..%5.1f Z %5.1f..%5.1f", it->second.lo[1], it->second.hi[1], it->second.lo[2], it->second.hi[2]);
        std::printf("\n");
    }
    return 0;
}

int continuity(const EsmFile& esm, const GameData& gd) {
    PlayerBody b;
    std::string err;
    M rel;
    if (!buildPlayerBody(esm, gd, b, &err)) { std::printf("cuerpo: %s\n", err.c_str()); return 1; }
    loadPlayerLocomotion(gd, b, &err);
    if (!gazeWrist(gd, rel)) return 1;
    auto elbow = [&](const BodyPoseInput& in, V& wrist, V& right, V& normal) {
        BodyPoseState st;
        st.standEye = 175 * kCm;
        std::vector<NifXform> w;
        posePlayerBody(b, st, in, 0, w);
        wrist = vec(w[size_t(b.hand[0])].t);
        right = vec(w[size_t(b.fore[1])].t);
        float n[3];
        w[size_t(b.fore[0])].applyDir(b.screenNormal, n);
        normal = vec(n);
        return vec(w[size_t(b.fore[0])].t);
    };
    int bad = 0;
    // Subir el brazo desde el reposo hasta mirarlo y bajarlo, a 72 fotogramas por segundo en 0,6 s
    auto named = [&](const char* n) { for (const RealArm& a : kArms) if (std::string(a.name) == n) return a; return kArms[0]; };
    for (const char* from : {"reposo_sentado", "reposo_depie", "apuntar_frente"})
        for (const char* to : {"sentado_pecho", "sentado_bajo", "sentado_cerca", "sentado_girado", "depie_alto"}) {
            const RealArm A = named(from), B = named(to);
            const int N = 43;
            V e0, w0, n0;
            float maxE = 0, maxW = 0, maxN = 0, maxAcc = 0;
            V d0;
            for (int i = 0; i <= N; ++i) {
                float k = float(i) / N;
                k = k * k * (3 - 2 * k);
                RealArm a = B;
                a.wrist = A.wrist + (B.wrist - A.wrist) * k;
                a.elbow = norm(A.elbow) + (norm(B.elbow) - norm(A.elbow)) * k;
                a.roll = A.roll + (B.roll - A.roll) * k;
                a.leanY = B.leanY * k, a.leanZ = B.leanZ * k;
                a.eyeHeight = 175;
                V w, r, n;
                const V e = elbow(realArm(a, b, rel).in, w, r, n);
                if (i) {
                    const V d = e - e0;
                    maxE = std::max(maxE, len(d) / kCm);
                    maxW = std::max(maxW, len(w - w0) / kCm);
                    maxN = std::max(maxN, std::acos(std::clamp(dot(norm(n), norm(n0)), -1.0f, 1.0f)) * kDeg);
                    if (i > 1) maxAcc = std::max(maxAcc, len(d - d0) / kCm);
                    d0 = d;
                }
                e0 = e, w0 = w, n0 = n;
            }
            const bool jump = maxAcc > 2.0f;
            bad += jump;
            std::printf("%-15s -> %-15s por fotograma: codo %.1f cm, muñeca %.1f cm, pantalla %.1fº; cambio brusco del codo %.1f cm%s\n", from, to, maxE, maxW, maxN,
                        maxAcc, jump ? "  SALTO" : "");
        }
    // Miles de posturas al azar que un brazo puede tener, con el mando movido 1 mm y girado 0,5º
    uint32_t seed = 12345;
    auto rnd = [&](float lo, float hi) {
        seed = seed * 1664525u + 1013904223u;
        return lo + (hi - lo) * float(seed >> 8) / float(1u << 24);
    };
    std::vector<float> move;
    const int kN = 12000;
    float rightMove = 0;
    for (int i = 0; i < kN; ++i) {
        RealArm a{"", {rnd(-45, 25), rnd(0, 55), rnd(-75, 0)}, {rnd(-1, -0.2f), rnd(-0.8f, 0.3f), rnd(-1, 0.2f)}, rnd(-120, 120), rnd(-40, 40), rnd(-25, 25)};
        BodyPoseInput in = realArm(a, b, rel).in;
        V w, r, n, r1, n1, w1;
        const V e = elbow(in, w, r, n);
        in.handPos[0][i % 3] += 0.1f * kCm;
        const V ax{rnd(-1, 1), rnd(-1, 1), rnd(-1, 1)};
        const M g = axisRot(ax, 0.5f / kDeg) * mat(in.handRot[0]);
        std::memcpy(in.handRot[0], g.r, sizeof(g.r));
        const V e1 = elbow(in, w1, r1, n1);
        move.push_back(len(e1 - e) / kCm);
        rightMove = std::max(rightMove, len(r1 - r));
    }
    std::sort(move.begin(), move.end());
    const size_t over = size_t(move.end() - std::upper_bound(move.begin(), move.end(), 2.0f));
    std::printf("%d posturas, mando movido 1 mm y 0,5º: el codo se mueve %.2f cm (mediana), %.2f (99 %%), %.2f (99,9 %%), %.2f (máximo); más de 2 cm: %zu; "
                "codo derecho %.3f\n", kN, move[move.size() / 2], move[move.size() * 99 / 100], move[move.size() * 999 / 1000], move.back(), over, rightMove);
    std::printf("%s\n", bad ? "HAY SALTOS" : "sin saltos al subir y bajar el brazo");
    return bad ? 1 : 0;
}

}  // namespace

int pipboyCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    EsmFile esm;
    GameData gd;
    if (!openData(argv[2], esm, gd)) return 1;
    // Al final, --mujer o --nino (el Pip-Boy de mujer es otro modelo), --tamano=1.3, --ropa=EDID (sin nada: --ropa=) y --arma=EDID
    Wear wear;
    while (argc > 4 && std::string(argv[argc - 1]).rfind("--", 0) == 0) {
        const std::string o = argv[--argc];
        if (o.rfind("--tamano=", 0) == 0) PipboySize::value = PipboySize::parse(o.c_str() + 9);
        if (o.rfind("--arma=", 0) == 0) wear.weapon = o.substr(7);
        if (o.rfind("--ropa=", 0) == 0) {
            wear.custom = true;
            for (const std::string& e : {o.substr(7), std::string("PipBoy"), std::string("PipBoyGlove")})
                if (const Record* r = esm.byEditorId(e)) wear.outfit.push_back(r->formId), std::printf("lleva %s\n", e.c_str());
        }
        if (o == "--mujer") FaceState::get().setPlayerFemale(esm, true);
        if (o == "--nino") FaceState::get().agePlayer(esm, -1);
    }
    if (std::string(argv[3]) == "modelos") return models(gd);
    if (std::string(argv[3]) == "posturas") return postures(esm, gd, wear, argc > 4 ? argv[4] : "", argc > 5 ? argv[5] : "");
    if (std::string(argv[3]) == "medidas") return measures(esm, gd, wear);
    if (std::string(argv[3]) == "continuo") return continuity(esm, gd);
    return 2;
}
