#include "player_body.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>

#include "data/bsa.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/combat_anim.h"
#include "world/idle.h"
#include "world/weapon.h"

namespace f3 {
namespace {

// Los ojos respecto al hueso de la cabeza (unidades del modelo). El cuerpo va un poco por detrás: el cuello no tapa la vista
constexpr float kBehind = 10.0f, kEyeAboveHead = 8.0f;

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

// De la rotación a (w = 0) a la b (w = 1) por el camino corto
void blendRot(const float* a, const float* b, float w, float* o) {
    float at[9], d[9], turn[9];
    transpose(a, at);
    mul(b, at, d);
    const V3 k{d[7] - d[5], d[2] - d[6], d[3] - d[1]};
    const float ang = std::atan2(len(k), d[0] + d[4] + d[8] - 1);
    if (len(k) < 1e-6f) { std::memcpy(o, b, sizeof(d)); return; }
    rotAxis(k, ang * w, turn);
    mul(turn, a, o);
}

// Lo que le falta a un pie para pisar (< 0: hundido), en el espacio del actor. Mira también la bola y la punta: al despegar el
// talón, con solo el tobillo a su altura los dedos quedaban enterrados
float soleClear(const PlayerBody& b, const std::vector<NifXform>& act, int k) {
    float best = 1e9f;
    for (const PlayerBody::SolePoint& p : b.sole[k]) {
        if (p.bone < 0) continue;
        float o[3];
        act[size_t(p.bone)].apply(p.at, o);
        best = std::min(best, o[2] - p.rest);
    }
    return best < 1e8f ? best : 0;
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

// De 0 (x <= a) a 1 (x >= b), sin esquinas
float ramp(float x, float a, float b) {
    x = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return x * x * (3 - 2 * x);
}

// Codo izquierdo: hacia dónde cae, alrededor de la línea del hombro a la muñeca (dir). rest: hacia abajo y un poco
// fuera, lo de siempre. fore: hacia dónde va el antebrazo si la muñeca no se dobla (sale de cómo está girado el mando);
// el codo se lleva al lado contrario, que es donde lo tiene el jugador. Así, con el antebrazo cruzado para mirar el
// Pip-Boy, el codo sale hacia fuera y la pantalla no queda torcida. Todo es continuo: con el brazo estirado (el mando no
// dice nada del codo) o si saldría una postura imposible, vuelve poco a poco a rest.
V3 leftElbowPole(V3 dir, V3 rest, V3 fore) {
    const float kOut = 1.75f, kIn = 0.35f;  // radianes: lo más que sube hacia fuera y lo más que se mete hacia el cuerpo
    const V3 want = (fore - dir * dot(fore, dir)) * -1.0f;
    const float m = len(want);
    if (m < 1e-4f) return rest;
    // + hacia fuera (el lado izquierdo, visto desde el hombro hacia la mano)
    const V3 out = cross(dir, rest);
    const float ang = std::atan2(dot(want, out), dot(want, rest));
    const float lim = ang > 0 ? kOut : kIn;
    const float soft = lim * std::tanh(ang / lim);  // se frena al acercarse al límite, sin esquina
    // Con ang = ±180º las dos vueltas valen igual: ahí no cuenta, para que no salte de un lado al otro
    const float a = soft * ramp(m, 0.05f, 0.45f) * (1 - ramp(std::fabs(ang), 2.0f, 3.0f));
    return rest * std::cos(a) + out * std::sin(a);
}

// Pone la rotación de un nodo (mundo) sin mover su origen
void setRot(NifXform& x, const float* r) { std::memcpy(x.r, r, sizeof(x.r)); }

// Malla de la pantalla del Pip-Boy en el espacio del panel (ejes right, up, n con escala k y centro at), con las
// coordenadas de textura del menú: x, y, z, u, v por vértice. El marco y los botones del modelo tapan los bordes de esa
// malla; el menú se reparte en el rectángulo que queda libre visto de frente, y lo de fuera repite su borde (el fondo).
std::vector<float> menuOnScreen(const NifModel& m, const NifShape& screen, int bone, V3 right, V3 up, V3 n, V3 at, float k) {
    auto panel = [&](const NifShape& sh, uint16_t i) {
        float p[3];
        sh.skin.boneSkin[0].apply(&sh.rawPositions[i * 3u], p);
        const V3 q = (v3(p) - at) * (1.0f / k);
        return V3{dot(q, right), dot(q, up), dot(q, n)};
    };
    V3 lo{1e30f, 1e30f, 0}, hi{-1e30f, -1e30f, 0};
    for (uint16_t i : screen.indices) {
        const V3 p = panel(screen, i);
        lo.x = std::min(lo.x, p.x), hi.x = std::max(hi.x, p.x);
        lo.y = std::min(lo.y, p.y), hi.y = std::max(hi.y, p.y);
    }
    if (!(hi.x > lo.x && hi.y > lo.y)) return {};
    // Altura de la pantalla y de lo demás en una rejilla vista de frente
    constexpr int N = 96;
    const float none = -1e30f;
    std::vector<float> scr(N * N, none), top(N * N, none);
    auto raster = [&](const NifShape& sh, std::vector<float>& z) {
        for (size_t t = 0; t + 2 < sh.indices.size(); t += 3) {
            V3 p[3];
            for (size_t j = 0; j < 3; ++j) {
                p[j] = panel(sh, sh.indices[t + j]);
                p[j].x = (p[j].x - lo.x) / (hi.x - lo.x) * N - 0.5f;
                p[j].y = (p[j].y - lo.y) / (hi.y - lo.y) * N - 0.5f;
            }
            const float area = (p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[2].x - p[0].x) * (p[1].y - p[0].y);
            if (std::fabs(area) < 1e-6f) continue;
            const int x0 = std::max(0, int(std::ceil(std::min({p[0].x, p[1].x, p[2].x})))), x1 = std::min(N - 1, int(std::floor(std::max({p[0].x, p[1].x, p[2].x}))));
            const int y0 = std::max(0, int(std::ceil(std::min({p[0].y, p[1].y, p[2].y})))), y1 = std::min(N - 1, int(std::floor(std::max({p[0].y, p[1].y, p[2].y}))));
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const float b = ((float(x) - p[0].x) * (p[2].y - p[0].y) - (p[2].x - p[0].x) * (float(y) - p[0].y)) / area;
                    const float c = ((p[1].x - p[0].x) * (float(y) - p[0].y) - (float(x) - p[0].x) * (p[1].y - p[0].y)) / area;
                    if (b < -1e-4f || c < -1e-4f || b + c > 1.0002f) continue;
                    float& o = z[size_t(y * N + x)];
                    o = std::max(o, p[0].z + (p[1].z - p[0].z) * b + (p[2].z - p[0].z) * c);
                }
        }
    };
    raster(screen, scr);
    for (const NifShape& sh : m.shapes) {
        const std::string nm = lower(sh.name);
        if (&sh == &screen || sh.alphaBlend || sh.skin.node.size() != 1 || sh.skin.node[0] != bone || nm.rfind("screenlit", 0) == 0) continue;
        raster(sh, top);
    }
    // Rectángulo del menú: se quita el lado más tapado hasta que ninguno lo está en más de kCorner (las esquinas
    // redondeadas sí se tapan: ahí el menú no lleva letras o les falta un pico)
    const float kCorner = 0.10f;
    int x0 = 0, x1 = N - 1, y0 = 0, y1 = N - 1;
    auto covered = [&](int ax, int bx, int ay, int by) {
        int c = 0;
        for (int y = ay; y <= by; ++y)
            for (int x = ax; x <= bx; ++x) {
                const size_t i = size_t(y * N + x);
                c += !(scr[i] > none && top[i] < scr[i] + 0.002f);
            }
        return float(c) / float((bx - ax + 1) * (by - ay + 1));
    };
    while (x1 - x0 > N / 2 && y1 - y0 > N / 2) {
        const float side[4] = {covered(x0, x0, y0, y1), covered(x1, x1, y0, y1), covered(x0, x1, y0, y0), covered(x0, x1, y1, y1)};
        const int worst = int(std::max_element(side, side + 4) - side);
        if (side[worst] <= kCorner) break;
        (worst == 0 ? x0 : worst == 1 ? x1 : worst == 2 ? y0 : y1) += worst % 2 ? -1 : 1;
    }
    const float cx = (hi.x - lo.x) / N, cy = (hi.y - lo.y) / N;
    const float u0 = lo.x + cx * float(x0), u1 = lo.x + cx * float(x1 + 1), v0 = lo.y + cy * float(y0), v1 = lo.y + cy * float(y1 + 1);
    std::vector<float> mesh;
    for (uint16_t i : screen.indices) {
        const V3 p = panel(screen, i);
        for (float f : {p.x, p.y, p.z + 0.08f / k, (p.x - u0) / (u1 - u0), (v1 - p.y) / (v1 - v0)}) mesh.push_back(f);
    }
    return mesh;
}

// Agranda el Pip-Boy respecto al antebrazo: sus formas son rígidas y van con ese hueso, así que basta con su paso de malla a
// hueso; todo lo que se mide después (pantalla, panel y malla del menú) sale ya con el tamaño nuevo.
void scalePipboy(PlayerBody& b, float k) {
    // El punto que no se mueve: a lo largo, el borde de la mano (crece hacia el codo y no se mete en la muñeca); a lo
    // ancho, el centro del brazo; a lo alto, la piel de encima del antebrazo (sigue apoyado en él)
    V3 at{-1e30f, -0.4f, 2.4f};
    for (const NifShape& sh : b.model.shapes)
        if (pipboyShape(b, sh) && lower(sh.name).rfind("pipboyarm", 0) == 0)
            for (size_t v = 0; v + 2 < sh.rawPositions.size(); v += 3) {
                float p[3];
                sh.skin.boneSkin[0].apply(&sh.rawPositions[v], p);
                at.x = std::max(at.x, p[0]);
            }
    if (at.x < -1e29f) return;
    std::memcpy(b.pipboyPivot, &at, sizeof(b.pipboyPivot));
    if (std::fabs(k - 1) < 1e-4f) return;
    for (NifShape& sh : b.model.shapes) {
        if (!pipboyShape(b, sh)) continue;
        NifXform& x = sh.skin.boneSkin[0];
        for (int i = 0; i < 3; ++i) x.t[i] = (&at.x)[i] + (x.t[i] - (&at.x)[i]) * k;
        x.s *= k;
    }
}

}  // namespace

float PipboySize::value = PipboySize::kDefault;

float PipboySize::parse(const char* text) {
    std::string s = text ? text : "";
    std::replace(s.begin(), s.end(), ',', '.');
    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    if (end == s.c_str() || !std::isfinite(v) || v <= 0) return kDefault;
    return std::clamp(v, kMin, kMax);
}

bool pipboyShape(const PlayerBody& b, const NifShape& sh) {
    return sh.skin.node.size() == 1 && sh.skin.node[0] == b.fore[0] && !sh.skin.boneSkin.empty();
}

namespace {
bool fingerTurns(const PlayerBody& b, int h, const KfAnim& a, float out[5][3][9], float t = 0);
// En espejo, los huesos de la derecha llevan la Z al revés
void mirrorTurn(const float* a, float* o) {
    for (int i = 0; i < 9; ++i) o[i] = a[i] * ((i / 3 == 2) != (i % 3 == 2) ? -1.0f : 1.0f);
}

// Cómo coge el juego un estimulante al ponérselo: su objeto de animación trae el mismo modelo ya colocado respecto a la
// mano izquierda, y la animación, los dedos
void loadStimpakHold(const EsmFile& esm, const GameData& data, PlayerBody& b) {
    // Sin esos ficheros: en el centro de la palma, con la aguja (la -Z del modelo) hacia el meñique
    NifXform left;
    left.r[4] = left.r[8] = -1;
    std::memcpy(left.t, b.palm[0], sizeof(left.t));
    std::vector<uint8_t> bytes, scratch;
    std::vector<SubRecord> subs;
    std::string key;
    if (const Record* r = esm.byEditorId("AnimStempax"); r && esm.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("MODL")) key = BsaArchive::normalize(std::string(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size)));
    if (!key.empty() && key.rfind("meshes\\", 0) != 0) key = "meshes\\" + key;
    if (NifModel m; !key.empty() && data.read(key, bytes) && loadNif(bytes.data(), bytes.size(), m, nullptr) && !m.shapes.empty()) {
        const NifShape& sh = m.shapes[0];
        left = sh.parentNode >= 0 ? m.nodes[size_t(sh.parentNode)].world * sh.local : sh.local;
    }
    b.stimHold[0] = left;
    // En la derecha, el espejo; y como el espejo de un modelo no es un giro, se le da la vuelta de lado a lado (X), que casi
    // es simétrico: la esfera mira igual que en la izquierda y la aguja va al mismo lado de la mano
    NifXform& right = b.stimHold[1];
    right = left;
    right.t[2] = -left.t[2];
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col) right.r[row * 3 + col] = left.r[row * 3 + col] * (row == 2 ? -1.0f : 1.0f) * (col == 0 ? -1.0f : 1.0f);
    KfAnim a;
    b.hasStimFingers = data.read("meshes\\characters\\_male\\idleanims\\3rdp_specialidle_stempak.kf", bytes) && loadKf(bytes.data(), bytes.size(), a) &&
                       fingerTurns(b, 0, a, b.stimFingers[0], a.duration * 0.5f);
    for (int f = 0; f < 5 && b.hasStimFingers; ++f)
        for (int seg = 0; seg < 3; ++seg) mirrorTurn(b.stimFingers[0][f][seg], b.stimFingers[1][f][seg]);
}
}  // namespace

void stimpakPlace(const PlayerBody& b, int h, const NifXform& hand, float out[16]) {
    const NifXform x = hand * b.stimHold[h];
    for (int col = 0; col < 3; ++col)
        for (int row = 0; row < 3; ++row) out[col * 4 + row] = x.s * x.r[row * 3 + col];
    out[3] = out[7] = out[11] = 0, out[15] = 1;
    std::memcpy(&out[12], x.t, sizeof(x.t));
}

bool buildPlayerBody(const EsmFile& esm, const GameData& data, PlayerBody& out, std::string* why) {
    std::vector<uint32_t> extra;
    if (const Record* suit = esm.byEditorId("VaultSuit101"); suit && suit->type == fourcc("ARMO")) extra.push_back(suit->formId);
    return buildPlayerBody(esm, data, out, extra, why);
}

bool buildPlayerBody(const EsmFile& esm, const GameData& data, PlayerBody& out, const std::vector<uint32_t>& outfit,
                     std::string* why, bool onlyOutfit, const ActorLook* look) {
    out = {};
    const Record* npc = esm.byFormId(kPlayerNpc);
    if (!npc || npc->type != fourcc("NPC_")) { if (why) *why = "no está el NPC_ Player"; return false; }
    std::vector<uint32_t> extra = outfit;
    ActorBuilder builder(esm, data);
    builder.onlyExtraItems = onlyOutfit;
    builder.closeHands = true;
    std::string key;
    if (!builder.build(*npc, out.model, key, out.scale, out.rig, why, &extra, look)) return false;
    if (!out.rig.skeleton) { if (why) *why = "sin esqueleto"; return false; }
    const NifModel& skel = *out.rig.skeleton;

    // Texturas
    for (const NifShape& sh : out.model.shapes) {
        addMapTextures(out.textures, sh);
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

    scalePipboy(out, PipboySize::value);

    // Formas de la cabeza: las que van sobre todo con el hueso de la cabeza (cabeza, ojos, pelo, sombreros)
    // La ropa trae dos mangas izquierdas, una para llevar el Pip-Boy (PipBoyOn) y otra sin él (PipBoyOff): solo va la que
    // toca. Con las dos, la de sin Pip-Boy tapaba la pantalla (servoarmaduras, algunas ropas de mercenario).
    bool wearsPipboy = false;
    for (const NifShape& sh : out.model.shapes) wearsPipboy = wearsPipboy || pipboyShape(out, sh);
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
        const bool otherSleeve = lower(sh.name).rfind(wearsPipboy ? "pipboyoff" : "pipboyon", 0) == 0;
        const bool ofHead = total > 0 && headW > 0.5 * total;
        out.visible.push_back(!ofHead && !otherSleeve);
        out.headShape.push_back(ofHead && !otherSleeve);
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
        std::memcpy(out.handAxes[h], bl, sizeof(bl));
        transpose(bl, blT);
        // Con el mando en la mano, los dedos no siguen a -Z del agarre: van más hacia abajo (si no, la mano
        // queda apuntando hacia arriba). Se inclinan kHandPitch alrededor del eje X del agarre.
        const float kHandPitch = 0.6f;  // ~35°
        const V3 F{0, -std::sin(kHandPitch), -std::cos(kHandPitch)}, T{0, std::cos(kHandPitch), -std::sin(kHandPitch)};
        columns(F, T, cross(F, T), bc);
        mul(bc, blT, out.gripToHand[h]);  // mano (hueso) -> agarre: rotación del hueso = agarre · esto
        // Los dedos se cierran alrededor de la línea de los nudillos y no del agarre: la mano va inclinada kHandPitch
        // respecto a él, y con su eje se torcían de lado al cerrarse. Perpendicular al largo de la mano (el eje X de su hueso)
        const V3 along{1, 0, 0}, kn = norm(tl - along * tl.x), k = h == 0 ? kn * -1.0f : kn, pn = cross(k, along);
        std::memcpy(out.knuckles[h], &k, sizeof(out.knuckles[h]));
        std::memcpy(out.palmN[h], &pn, sizeof(out.palmN[h]));
        // Centro de la palma: a medio camino entre la muñeca y la base del dedo corazón, en el espacio del hueso
        V3 mid = wrist + (tip - wrist) * 0.5f;
        NifXform inv = hx.inverse();
        float m[3] = {mid.x, mid.y, mid.z};
        inv.apply(m, out.palm[h]);
    }

    loadStimpakHold(esm, data, out);

    // Muñeca al mirar el Pip-Boy: la del original en primera persona. Sin ella, la del reposo
    {
        float foreT[9];
        const NifXform *f = &rest[size_t(out.fore[0])], *hd = &rest[size_t(out.hand[0])];
        std::vector<uint8_t> bytes;
        NifModel first;
        std::map<std::string, KfKey> pose;
        std::vector<NifXform> w;
        if (data.read("meshes\\characters\\_1stperson\\skeleton.nif", bytes) && loadNif(bytes.data(), bytes.size(), first, nullptr) &&
            data.read("meshes\\characters\\_1stperson\\locomotion\\male\\pipboy.kf", bytes) &&
            loadKfFirstFrame(bytes.data(), bytes.size(), pose, nullptr)) {
            const int fi = first.findNode("Bip01 L Forearm"), hi = first.findNode("Bip01 L Hand");
            if (fi >= 0 && hi >= 0) {
                poseSkeleton(first, pose, w);
                f = &w[size_t(fi)];
                hd = &w[size_t(hi)];
            }
        }
        transpose(hd->r, foreT);
        mul(foreT, f->r, out.handToFore);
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
            // Panel del menú: un poco por encima de la pantalla para que no se meta en ella
            const float k = std::max(0.01f, std::min(out.screenH, out.screenW / 1.5f) * 0.95f);
            const V3 at = c + n * 0.15f;
            const V3 ax[4] = {right * k, up * k, n * k, at};
            for (int j = 0; j < 4; ++j) {
                const float col[4] = {ax[j].x, ax[j].y, ax[j].z, j == 3 ? 1.0f : 0.0f};
                std::memcpy(out.screenPanel + j * 4, col, sizeof(col));
            }
            for (const NifShape& sh : out.model.shapes) {
                if (lower(sh.name).rfind("pipboyscreen", 0) != 0 || sh.skin.node.size() != 1 || sh.skin.node[0] != out.fore[0]) continue;
                out.screenMesh = menuOnScreen(out.model, sh, out.fore[0], right, up, n, at, k);
                break;
            }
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


namespace {
// Giro de cada falange de una mano respecto a la anterior (0-3 índice a meñique, 4 pulgar) en una pose del esqueleto
bool fingerTurns(const PlayerBody& b, int h, const KfAnim& a, float out[5][3][9], float t) {
    std::map<std::string, KfKey> pose;
    a.sample(t, pose);
    std::vector<NifXform> w;
    poseSkeleton(*b.rig.skeleton, pose, w);
    for (int f = 0; f < 5; ++f)
        for (int seg = 0; seg < 3; ++seg) {
            const int n = f < 4 ? b.fingers[h][f][seg] : b.thumbs[h][seg];
            const int p = n >= 0 ? b.rig.skeleton->nodes[size_t(n)].parent : -1;
            if (p < 0) return false;
            std::memcpy(out[f][seg], (w[size_t(p)].inverse() * w[size_t(n)]).r, sizeof(out[f][seg]));
        }
    return true;
}
}  // namespace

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
    // Mano relajada: la izquierda del reposo de pie, que es también la que el juego deja libre al empuñar una pistola
    // (1hpaim.kf). La derecha de ese reposo va más cerrada.
    b.hasRelaxed = b.valid() && b.loco[0][0] && fingerTurns(b, 0, *b.loco[0][0], b.relaxed[0]);
    if (b.hasRelaxed)
        for (int f = 0; f < 5; ++f)
            for (int seg = 0; seg < 3; ++seg) mirrorTurn(b.relaxed[0][f][seg], b.relaxed[1][f][seg]);
    float fist[5][3][9];
    KfAnim fistKf;
    b.hasFistThumb = b.valid() && data.read("meshes\\characters\\_male\\h2haim.kf", bytes) &&
                     loadKf(bytes.data(), bytes.size(), fistKf) && fingerTurns(b, 0, fistKf, fist);
    if (b.hasFistThumb)
        for (int seg = 0; seg < 3; ++seg) {
            std::memcpy(b.fistThumb[0][seg], fist[4][seg], sizeof(fist[4][seg]));
            mirrorTurn(fist[4][seg], b.fistThumb[1][seg]);
        }
    // Bisagra del pulgar: alrededor de lo que gira la última falange del reposo al puño, en el espacio del hueso
    b.hasThumbHinge = b.hasFistThumb && b.hasRelaxed;
    for (int h = 0; h < 2 && b.hasThumbHinge; ++h)
        for (int seg = 0; seg < 3; ++seg) {
            float open[9], turn[9];
            transpose(b.relaxed[h][4][2], open);
            mul(open, b.fistThumb[h][2], turn);
            const V3 k = norm({0, turn[2] - turn[6], turn[3] - turn[1]});
            std::memcpy(b.thumbHinge[h][seg], &k, sizeof(b.thumbHinge[h][seg]));
        }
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
        for (int k = 0; k < 2; ++k) {
            const std::string side = k == 0 ? "Bip01 L " : "Bip01 R ";
            b.thigh[k] = b.rig.skeleton->findNode(side + "Thigh");
            b.calf[k] = b.rig.skeleton->findNode(side + "Calf");
        }
        if (b.feet[0] >= 0 && b.feet[1] >= 0) {
            std::map<std::string, KfKey> pose;
            sampleLoop(*b.loco[0][0], 0, pose);
            std::vector<NifXform> w;
            PoseFix fix = b.rig.fix;
            poseSkeleton(*b.rig.skeleton, pose, w, &fix);
            b.footRest = std::min(w[size_t(b.feet[0])].t[2], w[size_t(b.feet[1])].t[2]);
            for (int k = 0; k < 2; ++k) {
                const NifXform& ankle = w[size_t(b.feet[k])];
                b.sole[k][0] = {b.feet[k], {0, 0, 0}, ankle.t[2]};
                const int toe = b.rig.skeleton->findNode(k == 0 ? "Bip01 L Toe0" : "Bip01 R Toe0");
                if (toe < 0) continue;
                const NifXform& ball = w[size_t(toe)];
                b.sole[k][1] = {toe, {0, 0, 0}, ball.t[2]};
                // La punta: lo que sigue el dedo del pie más allá de la bola
                V3 way = v3(ball.t) - v3(ankle.t);
                way.z = 0;
                const V3 tip = v3(ball.t) + norm(way) * 6.0f;
                b.sole[k][2] = {toe, {0, 0, 0}, tip.z};
                ball.inverse().apply(&tip.x, b.sole[k][2].at);
            }
            if (b.head >= 0) b.eyeHeight = w[size_t(b.head)].t[2] + kEyeAboveHead;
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

namespace {
// Lo que gira cada falange (grados) de la mano relajada al puño cerrado, de índice a meñique: la diferencia entre el reposo
// del juego (mtidle.kf) y su puño (h2haim.kf)
constexpr float kFist[4][3] = {{72, 73, 72}, {65, 65, 65}, {63, 64, 63}, {59, 62, 60}};
// Sin las animaciones del arma (no debería faltar ninguna), lo que se cierra la mano al empuñarla
constexpr float kFistArmed = 0.7f;

}  // namespace

std::string rigidFromSkin(NifModel& m) {
    std::string hold;
    std::vector<NifShape> keep;
    for (NifShape& sh : m.shapes) {
        if (!sh.skinned) { keep.push_back(std::move(sh)); continue; }
        if (lower(sh.diffuse).find("textures\\characters\\") != std::string::npos) continue;  // la mano
        const NifSkin& sk = sh.skin;
        const size_t nv = sh.rawPositions.size() / 3;
        std::vector<int> main(nv, -1);  // hueso que más pesa en cada vértice
        std::vector<size_t> count(sk.bones.size());
        for (size_t v = 0; v < nv && v * 4 + 3 < sk.vBone.size(); ++v) {
            float best = 0;
            for (size_t k = 0; k < 4; ++k)
                if (sk.vWeight[v * 4 + k] > best) best = sk.vWeight[v * 4 + k], main[v] = int(sk.vBone[v * 4 + k]);
            if (main[v] >= 0 && size_t(main[v]) < count.size()) ++count[size_t(main[v])];
        }
        int bone = -1;
        for (size_t i = 0; i < count.size(); ++i)
            if (count[i] && lower(sk.bones[i]).rfind("bip01 r ", 0) == 0 && (bone < 0 || count[i] > count[size_t(bone)])) bone = int(i);
        if (bone < 0 || (!hold.empty() && lower(hold) != lower(sk.bones[size_t(bone)]))) continue;
        hold = sk.bones[size_t(bone)];
        const auto right = [&](size_t v) { return v < nv && main[v] >= 0 && lower(sk.bones[size_t(main[v])]).rfind("bip01 r ", 0) == 0; };
        // Solo los vértices de la derecha: los de la otra mano, además, contarían para la punta del arma
        std::vector<int> to(nv, -1);
        size_t n = 0;
        for (size_t v = 0; v < nv; ++v)
            if (right(v)) to[v] = int(n++);
        const auto pick = [&](auto& a, size_t c) {
            if (a.size() != nv * c) return;
            for (size_t v = 0; v < nv; ++v)
                if (to[v] >= 0)
                    for (size_t k = 0; k < c; ++k) a[size_t(to[v]) * c + k] = a[v * c + k];
            a.resize(n * c);
        };
        const NifXform toBone = sk.boneSkin[size_t(bone)];
        sh.positions = sh.rawPositions;
        if (sh.rawNormals.size() == nv * 3) sh.normals = sh.rawNormals;
        for (size_t v = 0; v < nv; ++v) {
            float o[3];
            toBone.apply(&sh.positions[v * 3], o);
            std::memcpy(&sh.positions[v * 3], o, sizeof(o));
            if (sh.normals.size() != nv * 3) continue;
            toBone.applyDir(&sh.normals[v * 3], o);
            std::memcpy(&sh.normals[v * 3], o, sizeof(o));
        }
        if (!sh.rawTangents.empty()) turnTangents(toBone, sh.rawTangents, sh.tangents);
        sh.rawTangents.clear();
        pick(sh.positions, 3);
        pick(sh.tangents, 4);
        pick(sh.normals, 3);
        pick(sh.uvs, 2);
        pick(sh.colors, 4);
        size_t w = 0;
        for (size_t i = 0; i + 2 < sh.indices.size(); i += 3) {
            const size_t t[3] = {sh.indices[i], sh.indices[i + 1], sh.indices[i + 2]};
            if (!right(t[0]) || !right(t[1]) || !right(t[2])) continue;
            for (size_t k = 0; k < 3; ++k) sh.indices[w++] = uint16_t(to[t[k]]);
        }
        sh.indices.resize(w);
        sh.skinned = false;
        sh.skin = {};
        sh.rawPositions.clear();
        sh.rawNormals.clear();
        if (w) keep.push_back(std::move(sh));
    }
    m.shapes = std::move(keep);
    return hold;
}

std::string gloveModel(const EsmFile& esm, const GameData& data, const WeaponStats& w, std::string& bone) {
    bone.clear();
    if (w.anim != kAnimHandToHand) return {};
    std::vector<uint8_t> bytes;
    for (const std::string& one : w.model.empty() ? bipedModels(esm, w.formId) : std::vector<std::string>{w.model}) {
        std::string key = BsaArchive::normalize(one);
        if (key.rfind("meshes\\", 0) != 0) key = "meshes\\" + key;
        NifModel m;
        if (!data.read(key, bytes) || !loadNif(bytes.data(), bytes.size(), m, nullptr)) continue;
        bone = rigidFromSkin(m);
        if (!bone.empty() && !m.shapes.empty()) return key;
        bone.clear();
    }
    return {};
}

bool loadPlayerWeapon(const EsmFile& esm, const GameData& data, const std::string& edid, PlayerBody& b,
                      std::string* why) {
    b.weapon = {};
    b.weaponTexture.clear();
    b.weaponBone = b.weaponHold = -1;
    b.weaponGrip[1] = 0;
    b.gun = b.hasWeaponFingers = b.hasForeGrip = false;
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
    WeaponStats ws;
    readWeapon(esm, w->formId, ws);
    if (std::string bone; model.empty()) model = gloveModel(esm, data, ws, bone);
    if (model.empty()) { if (why) *why = edid + " sin modelo"; return false; }
    std::string key = BsaArchive::normalize(model);
    if (key.rfind("meshes\\", 0) != 0) key = "meshes\\" + key;
    if (!data.read(key, bytes) || !loadNif(bytes.data(), bytes.size(), b.weapon, why)) {
        if (why && why->empty()) *why = "no se pudo leer " + key;
        b.weapon = {};
        return false;
    }
    closeTextures(esm, data, w->formId, b.weapon);
    // La porra y la navaja vienen plegadas: en la mano va como la deja la animación de sacarla
    if (ws.anim == kAnimMelee1H || ws.anim == kAnimMelee2H) {
        KfAnim equip;
        if (data.read(weaponEquipPath(weaponAnimPrefix(int(ws.anim))), bytes) && loadKf(bytes.data(), bytes.size(), equip)) unfoldWeapon(equip, b.weapon);
    }
    const std::string skinBone = rigidFromSkin(b.weapon);
    // Fuera lo que no se ve en la mano: formas sin geometría, piezas que solo salen al recargar, la mochila de las armas
    // pesadas (va a la espalda) y lo que no tiene sombreador, que el juego no pinta (como en loadHeldModel)
    const auto inPack = [&](int n) {
        for (; n > 0; n = b.weapon.nodes[size_t(n)].parent)
            if (b.weapon.nodes[size_t(n)].name == "Backpack") return true;
        return false;
    };
    std::vector<NifShape> keep;
    for (NifShape& sh : b.weapon.shapes)
        if (!sh.positions.empty() && !sh.indices.empty() && !sh.startsHidden && !inPack(sh.parentNode) &&
            sh.propertyTypes.find("Shader") != std::string::npos)
            keep.push_back(std::move(sh));
    b.weapon.shapes = std::move(keep);
    if (b.weapon.shapes.empty()) { if (why) *why = key + " sin formas"; return false; }
    for (const NifShape& sh : b.weapon.shapes) {
        addMapTextures(b.textures, sh);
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
    b.weaponHold = b.hand[1];
    std::vector<NifXform> rest;
    rigWorld(b.rig, 0, rest);
    NifXform rel = rest[size_t(b.hand[1])].inverse() * rest[size_t(bone)];
    const auto keepHold = [&](const NifXform& x) {
        std::memcpy(b.holdToWeapon, x.r, sizeof(x.r));
        std::memcpy(b.holdToWeapon + 9, x.t, sizeof(x.t));
    };
    keepHold(rel);

    // Dedos: los de la animación del juego de tener en la mano esa clase de arma
    if (KfAnim aimKf; data.read(std::string("meshes\\characters\\_male\\") + weaponAnimPrefix(int(ws.anim)) + "aim.kf", bytes) &&
                      loadKf(bytes.data(), bytes.size(), aimKf)) {
        b.hasWeaponFingers = fingerTurns(b, 1, aimKf, b.weaponFingers);
        std::map<std::string, KfKey> pose;
        aimKf.sample(0, pose);
        std::vector<NifXform> aw;
        poseSkeleton(skel, pose, aw);
        float palm[3];
        aw[size_t(b.hand[0])].apply(b.palm[0], palm);
        // Si apuntar no mueve el nodo del arma (las pesadas), está donde la dejó sacarla (como en CombatWorld::weaponPlace)
        NifXform at = aw[size_t(bone)];
        KfAnim equip;
        WeaponHold hold;
        if (std::none_of(aimKf.tracks.begin(), aimKf.tracks.end(), [](const KfTrack& k) { return k.node == "weapon"; }) &&
            data.read(weaponEquipPath(weaponAnimPrefix(int(ws.anim))), bytes) && loadKf(bytes.data(), bytes.size(), equip) && readWeaponHold(equip, hold))
            if (const int n = skel.findNode(hold.bone); n >= 0) at = aw[size_t(n)] * hold.local;
        at.inverse().apply(palm, b.foreGrip);
        b.hasForeGrip = true;
    }
    for (int k = 0; k < 3; ++k) b.foreBox[0][k] = 1e9f, b.foreBox[1][k] = -1e9f;
    for (const NifShape& sh : b.weapon.shapes)
        for (size_t i = 0; i + 2 < sh.positions.size(); i += 3)
            for (int k = 0; k < 3; ++k)
                b.foreBox[0][k] = std::min(b.foreBox[0][k], sh.positions[i + size_t(k)]), b.foreBox[1][k] = std::max(b.foreBox[1][k], sh.positions[i + size_t(k)]);
    for (int k = 0; k < 3; ++k) {
        if (b.barrel[k] > 0.5f) b.foreBox[0][k] = std::max(b.foreBox[0][k], 0.0f);
        if (b.barrel[k] < -0.5f) b.foreBox[1][k] = std::min(b.foreBox[1][k], 0.0f);
    }

    // Sin cañón (bate, cuchillo, puños, granadas, minas): la mano va como sin arma y es el arma la que se coloca en ella,
    // donde la deja la animación de sacarla del juego. Llevar el bate a donde apuntan los dedos, como un cañón, doblaba la
    // muñeca 90°: en un puño cerrado el mango va atravesado.
    if (ws.anim == kAnimHandToHand || ws.anim == kAnimMelee1H || ws.anim == kAnimMelee2H || ws.anim >= kAnimGrenadeThrow) {
        KfAnim equip;
        WeaponHold hold;
        const std::string kf = std::string("meshes\\characters\\_male\\") + weaponAnimPrefix(int(ws.anim)) + "equip.kf";
        if (data.read(kf, bytes) && loadKf(bytes.data(), bytes.size(), equip) && readWeaponHold(equip, hold)) {
            const int n = skel.findNode(hold.bone);
            if (n >= 0) {
                b.weaponHold = n;
                keepHold(hold.local);
                rel = rest[size_t(b.hand[1])].inverse() * rest[size_t(n)] * hold.local;
            }
        }
        // La animación a dos manos pone la derecha en la caña. Con un solo mando se sujeta
        // por el mango (pomo en Y=-18). Deslizar por su eje conserva el giro de la muñeca.
        if (b.weaponHold == b.hand[1] &&
            (key == "meshes\\weapons\\2handmelee\\baseballbat.nif" ||
             key == "meshes\\weapons\\2handmelee\\baseballbatdirty.nif")) {
            float palm[3];
            rel.inverse().apply(b.palm[1], palm);
            b.weaponGrip[1] = -9.0f;
            for (int i = 0; i < 3; ++i)
                rel.t[i] += rel.r[3 * i + 1] * rel.s * (palm[1] - b.weaponGrip[1]);
            keepHold(rel);
        }
        // Las de malla con esqueleto van en el hueso de su piel (el dedo), no donde dice la animación
        if (const int n = skinBone.empty() ? -1 : skel.findNode(skinBone); n >= 0) {
            b.weaponHold = n;
            keepHold(NifXform());
            rel = rest[size_t(b.hand[1])].inverse() * rest[size_t(n)];
        }
        // De puño: se pega con los nudillos. Lo más lejano del servopuño es la boca por la que entra el brazo, en el codo
        if (const int k = b.fingers[1][1][1]; ws.anim == kAnimHandToHand && k >= 0) {
            (rest[size_t(b.hand[1])] * rel).inverse().apply(rest[size_t(k)].t, b.tip);
            std::memcpy(b.muzzle, b.tip, sizeof(b.muzzle));
        }
        std::memcpy(b.gripToHandWeapon, b.gripToHand[1], sizeof(b.gripToHandWeapon));
        // Apuntar (lanzar, V.A.T.S.) sigue siendo hacia donde apunta el mando: esa dirección, en el espacio del arma
        float weapR[9], weapT[9];
        mul(b.gripToHandWeapon, rel.r, weapR);
        transpose(weapR, weapT);
        V3 aim{0, -std::sin(0.6f), -std::cos(0.6f)};  // F, como abajo
        // En las que cuelgan de un dedo, con el dedo como lo deja posePlayerBody al empuñarlas
        for (int f = 0; f < 5 && !skinBone.empty() && b.hasWeaponFingers; ++f)
            for (int seg = 0; seg < 3; ++seg)
                if ((f < 4 ? b.fingers[1][f][seg] : b.thumbs[1][seg]) == b.weaponHold) {
                    float r[9];
                    std::memcpy(r, b.gripToHandWeapon, sizeof(r));
                    for (int k = 0; k <= seg; ++k) mul(r, b.weaponFingers[f][k], r);
                    transpose(r, weapT);
                }
        const V3 dir = norm(apply(weapT, aim));
        std::memcpy(b.barrel, &dir, sizeof(b.barrel));
        return true;
    }

    // Empuñada: el cañón va a la dirección de los dedos con el mando (F, como en buildPlayerBody) y el arriba del
    // arma a T. posePlayerBody gira luego mano y arma juntas hasta donde apunta el mando de verdad.
    // Arriba del arma: el eje +Z (o +Y si el cañón va por Z).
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
    b.gun = true;
    return true;
}

bool HandAim::update(const float forward[3]) {
    V3 f = v3(forward);
    const float l = len(f);
    if (!(l > 0.5f && l < 2.0f)) return false;  // también si no es un número
    f = f * (1 / l);
    if (f.z > 0) return false;  // a más de 90° del agarre: no puede ser
    if (measured && dot(f, v3(dir)) > 0.99985f) {  // la misma, a menos de 1°
        other_ = 0;
        return false;
    }
    if (measured && ++other_ < 30) return false;
    std::memcpy(dir, &f, sizeof(dir));
    measured = true;
    other_ = 0;
    return true;
}
float HandAim::downDeg() const { return std::atan2(-dir[1], -dir[2]) * 57.29578f; }
float HandAim::leftDeg() const { return std::asin(std::clamp(-dir[0], -1.0f, 1.0f)) * 57.29578f; }

void weaponPoints(const PlayerBody& b, const NifXform& w, float muzzle[3], float dir[3], float grip[3], float tip[3]) {
    w.apply(b.muzzle, muzzle);
    w.applyDir(b.barrel, dir);
    float l = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (l > 1e-6f)
        for (int i = 0; i < 3; ++i) dir[i] /= l;
    w.apply(b.weaponGrip, grip);
    w.apply(b.tip, tip);
}

float weaponGap(const PlayerBody& b, const NifXform& weapon, const float p[3]) {
    if (!b.gun) return 1e9f;
    float q[3], d2 = 0;
    weapon.inverse().apply(p, q);
    for (int k = 0; k < 3; ++k) {
        const float d = std::max({b.foreBox[0][k] - q[k], q[k] - b.foreBox[1][k], 0.0f});
        d2 += d * d;
    }
    return std::sqrt(d2) * weapon.s;
}

bool loadPlayerSeat(const GameData& data, const std::string& kf, PlayerBody& b) {
    b.seat.reset();
    if (kf.empty() || !b.valid() || b.head < 0) return false;
    std::vector<uint8_t> bytes;
    std::string path = BsaArchive::normalize(kf);
    if (path.rfind("meshes\\", 0) != 0) path = "meshes\\" + path;
    auto a = std::make_shared<KfAnim>();
    if (!data.read(path, bytes) || !loadKf(bytes.data(), bytes.size(), *a) || a->tracks.empty()) return false;
    std::vector<NifXform> w;
    poseIdle(*b.rig.skeleton, *a, 0, w);
    const float* h = w[size_t(b.head)].t;
    b.seatEye[0] = h[0], b.seatEye[1] = h[1] + kBehind, b.seatEye[2] = h[2] + kEyeAboveHead;
    b.seat = a;
    return true;
}

namespace {

// Cada pie, a su suelo: la animación deja los pies como si el suelo fuera llano y los ojos estuvieran justo a la altura del
// personaje. Con los ojos algo más bajos (encogido en el sofá, el vaivén de andar) o en cuesta, se quedaban enterrados. Se
// dobla la rodilla (IK de dos huesos) hasta que el pie está a la misma altura sobre su suelo que en la animación, y la
// planta se inclina con él, como hace el juego (bhkRagdollController::DoFootIK).
void plantFeet(const PlayerBody& b, BodyPoseState& st, const BodyPoseInput& in, const std::vector<NifXform>& local,
               std::vector<NifXform>& act, NifXform& root) {
    if (!b.hasLocomotion()) return;
    for (int k = 0; k < 2; ++k)
        if (b.thigh[k] < 0 || b.calf[k] < 0 || b.feet[k] < 0) return;
    const float s = root.s;
    const float kReach = 24.0f * s + std::fabs(in.stepLag);  // lo más que se busca el suelo de un pie por encima o por debajo del del jugador
    float height[2], clear[2];       // en la animación: altura del tobillo, y lo que le falta a la planta para pisar
    for (int k = 0; k < 2; ++k) {
        const float* f = act[size_t(b.feet[k])].t;
        height[k] = f[2] * s;
        clear[k] = soleClear(b, act, k);
        float at[3], lift = 0, tilt[2] = {0, 0};
        root.apply(f, at);
        const auto ground = [&](float dx, float dy, float& z) {
            if (!in.ground || !in.ground(at[0] + dx, at[1] + dy, in.feetZ + kReach, in.feetZ - kReach, z)) return false;
            z -= in.feetZ;
            return true;
        };
        if (ground(0, 0, lift)) {
            // Inclinación, entre el talón y la punta y de lado a lado; en el canto de un escalón no la hay
            const float d = 7.0f * s;
            float a, c;
            float over = 0;  // lo que el suelo de alrededor asoma por encima del plano de la planta
            for (int i = 0; i < 2; ++i) {
                if (!ground(i ? 0 : d, i ? d : 0, a) || !ground(i ? 0 : -d, i ? -d : 0, c)) continue;
                if (std::fabs(a + c - 2 * lift) < 3 * s) tilt[i] = (c - a) / (2 * d), over = std::max(over, (a + c) / 2 - lift);
                else if (std::max(a, c) - lift < 10 * s) over = std::max(over, std::max(a, c) - lift);
            }
            lift += over;
        }
        const float smooth = st.grounded && in.dt > 0 ? std::min(1.0f, in.dt * 15.0f) : 1.0f;
        st.footLift[k] += (lift - st.footLift[k]) * smooth;
        for (int i = 0; i < 2; ++i) st.footTilt[k][i] += (std::clamp(tilt[i], -0.6f, 0.6f) - st.footTilt[k][i]) * smooth;
    }
    st.grounded = true;
    // Cuesta abajo la pierna casi estirada no llega: el cuerpo baja un poco (la cabeza no se ve)
    root.t[2] -= std::clamp(-std::min(st.footLift[0], st.footLift[1]), 0.0f, 5.0f * s);
    for (int k = 0; k < 2; ++k) {
        const int T = b.thigh[k], C = b.calf[k], F = b.feet[k];
        const V3 H = v3(act[size_t(T)].t), K0 = v3(act[size_t(C)].t), A0 = v3(act[size_t(F)].t);
        V3 A = A0;
        // Volando no hay suelo que buscar: el pie, donde cuelga
        A.z = (1 - st.air) * (in.feetZ + st.footLift[k] + height[k] - root.t[2]) / s + st.air * A0.z;
        float foot[9];
        std::memcpy(foot, act[size_t(F)].r, sizeof(foot));
        if (std::fabs(A.z - A0.z) > 0.01f) {
            const float l1 = len(K0 - H), l2 = len(A0 - K0);
            const V3 to = A - H;
            const float dist = std::clamp(len(to), std::fabs(l1 - l2) + 1.0f, (l1 + l2) * 0.999f);
            const V3 dir = norm(to);
            A = H + dir * dist;
            // La rodilla sigue hacia donde la lleva la animación; con la pierna recta, hacia delante
            V3 pole = K0 - H;
            pole = pole - norm(A0 - H) * dot(pole, norm(A0 - H)) + V3{0, 2, 0};
            pole = norm(pole - dir * dot(pole, dir));
            const float a = (l1 * l1 - l2 * l2 + dist * dist) / (2 * dist);
            const V3 K = H + dir * a + pole * std::sqrt(std::max(0.0f, l1 * l1 - a * a));
            float q[9], r[9];
            fromTo(K0 - H, K - H, q);
            mul(q, act[size_t(T)].r, r);
            setRot(act[size_t(T)], r);
            propagate(*b.rig.skeleton, local, act, T);
            const V3 k1 = v3(act[size_t(C)].t);
            fromTo(v3(act[size_t(F)].t) - k1, A - k1, q);
            mul(q, act[size_t(C)].r, r);
            setRot(act[size_t(C)], r);
            propagate(*b.rig.skeleton, local, act, C);
        }
        // La planta: como en la animación, girada con el suelo cuando el pie está cerca de él
        const float w = 1 - ramp(clear[k], 1.0f, 8.0f);
        const V3 up{st.footTilt[k][0] * w, st.footTilt[k][1] * w, 1};  // en el mundo
        float back[9], q[9], r[9];
        transpose(root.r, back);
        fromTo(V3{0, 0, 1}, apply(back, up), q);
        mul(q, foot, r);
        setRot(act[size_t(F)], r);
        propagate(*b.rig.skeleton, local, act, F);
    }
}

// Volando, las piernas cuelgan de las caderas: rodillas algo dobladas, puntas hacia abajo, un vaivén suave (cada una a su aire) y,
// al avanzar, se quedan un poco atrás. No es una animación del juego, que no vuela: los ángulos (radianes) son a ojo
void dangleLegs(const PlayerBody& b, const BodyPoseState& st, float t, const std::vector<NifXform>& local, std::vector<NifXform>& act) {
    const float back = 0.35f * std::clamp(st.airVel[0] / 300, -1.0f, 1.0f), side = 0.2f * std::clamp(st.airVel[1] / 300, -1.0f, 1.0f);
    for (int k = 0; k < 2; ++k) {
        if (b.thigh[k] < 0 || b.calf[k] < 0 || b.feet[k] < 0) continue;
        const float sway = std::sin(t * 1.7f + float(k) * 2.1f), late = std::sin(t * 1.7f + float(k) * 2.1f - 0.8f);
        // Alrededor de X (la derecha): + lleva hacia delante lo que cuelga
        const float turn[3] = {(k ? 0.26f : 0.16f) + 0.05f * sway - back, (k ? -0.5f : -0.36f) + 0.07f * late, -0.35f};
        const int bones[3] = {b.thigh[k], b.calf[k], b.feet[k]};
        for (int i = 0; i < 3; ++i) {
            float q[9], r[9];
            rotAxis(V3{1, 0, 0}, turn[i] * st.air, q);
            mul(q, act[size_t(bones[i])].r, r);
            if (i == 0) {
                rotAxis(V3{0, 1, 0}, side * st.air, q);
                mul(q, r, r);
            }
            setRot(act[size_t(bones[i])], r);
            propagate(*b.rig.skeleton, local, act, bones[i]);
        }
    }
}

}  // namespace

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

    // El cuerpo mide siempre lo del personaje, estén donde estén los ojos del jugador (de llevarlos a su altura se encarga
    // EyeHeight). Cuelga de la cabeza; si los ojos bajan, se agacha y dobla las rodillas, con los pies en el suelo.
    const float eyeH = in.eye[2] - in.feetZ;
    const float scale = in.scale > 0 ? in.scale : b.scale;
    const bool seated = in.seated && b.seat;
    if (seated) st.yaw = in.seatYaw, st.crouch = st.move = st.air = st.airGo = 0;

    // Pose del esqueleto (espacio del actor: pies en el origen, mirando a +Y)
    if (seated) {
        poseIdle(skel, *b.seat, b.seat->duration > 0 ? std::fmod(t, b.seat->duration) : 0.0f, act);
    } else if (b.hasLocomotion()) {
        // Agachado: de 0 a 1 según lo que han bajado los ojos respecto a la bajada del agachado del juego
        float drop = (b.crouchDrop > 1 ? b.crouchDrop : 40.0f) * scale;
        float target = std::clamp((b.eyeHeight * scale - eyeH - drop * 0.2f) / (drop * 0.6f), 0.0f, 1.0f);
        if (in.air) target = 0;  // sin suelo no se agacha: con los ojos más bajos, cuelga más abajo
        float kSmooth = in.dt > 0 ? std::min(1.0f, in.dt * 8.0f) : 1.0f;
        st.crouch += (target - st.crouch) * kSmooth;
        // Movimiento respecto al cuerpo: adelante (-sin, cos) y derecha (cos, sin)
        float cy = std::cos(st.yaw), sy = std::sin(st.yaw);
        float vf = in.vel[0] * -sy + in.vel[1] * cy, vr = in.vel[0] * cy + in.vel[1] * sy;
        float speed = std::sqrt(vf * vf + vr * vr);
        st.move += ((speed > 5 && !in.air ? 1.0f : 0.0f) - st.move) * kSmooth;
        const float airStep = in.dt > 0 ? in.dt * 4 : 1.0f;
        st.airGo = std::clamp(st.airGo + (in.air ? airStep : -airStep), 0.0f, 1.0f);
        st.air = st.airGo * st.airGo * (3 - 2 * st.airGo);
        const float lag = in.dt > 0 ? std::min(1.0f, in.dt * 4) : 1.0f;
        st.airVel[0] += ((in.air ? vf : 0) - st.airVel[0]) * lag, st.airVel[1] += ((in.air ? vr : 0) - st.airVel[1]) * lag;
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
            const float dz = -std::min(soleClear(b, act, 0), soleClear(b, act, 1));
            for (NifXform& x : act) x.t[2] += dz;
        }
    } else {
        rigWorld(b.rig, t, act);
    }
    const float kThumbClosed = 0.45f;
    NifXform root;
    float c = std::cos(st.yaw), s = std::sin(st.yaw);
    const float rz[9] = {c, -s, 0, s, c, 0, 0, 0, 1};
    std::memcpy(root.r, rz, sizeof(rz));
    V3 hb = b.head >= 0 ? v3(act[size_t(b.head)].t) : V3{0, 0, 115};
    float modelEye = hb.z + kEyeAboveHead;
    root.s = scale;
    V3 hbW = apply(rz, V3{hb.x, hb.y, 0}) * root.s;
    V3 fwd{-s, c, 0};
    if (seated) {
        std::memcpy(root.t, in.seatPos, sizeof(root.t));
    } else {
        root.t[0] = in.eye[0] - hbW.x - fwd.x * kBehind * scale;
        root.t[1] = in.eye[1] - hbW.y - fwd.y * kBehind * scale;
        // Al correr o andar agachado la animación baja la cabeza más que los ojos del jugador: el cuerpo sube con ellos (las
        // piernas, que ahí van dobladas, llegan al suelo), o los hombros quedarían bajos para los brazos
        root.t[2] = std::min(in.feetZ + 6.0f * scale * std::max(st.move, st.crouch), in.eye[2] - modelEye * root.s);
        root.t[2] += (in.eye[2] - modelEye * root.s - root.t[2]) * st.air;  // volando cuelga de la cabeza
    }

    // Locales de la pose animada, para recolocar a los hijos de lo que mueva la IK
    std::vector<NifXform> local(act.size());
    const auto locals = [&] {
        for (size_t i = 0; i < act.size(); ++i) {
            int p = skel.nodes[i].parent;
            local[i] = p >= 0 ? act[size_t(p)].inverse() * act[i] : act[i];
        }
    };
    locals();
    if (!seated && st.air > 1e-3f) dangleLegs(b, st, t, local, act), locals();

    if (!seated) plantFeet(b, st, in, local, act, root);

    NifXform rootInv = root.inverse();
    NifXform stillHand;       // la mano derecha sin el gesto del arma, en el espacio del actor
    bool gestured = false;
    for (int h = 0; h < 2; ++h) {
        if (!in.hand[h]) continue;
        const int U = b.upper[h], F = b.fore[h], H = b.hand[h];
        // Objetivo en el espacio del actor: rotación de la mano y posición de la muñeca
        float gripA[9], handR[9];
        const bool armed = h == 1 && in.weaponDrawn && b.hasWeapon();
        // Con cañón, la mano y el arma giran juntas hasta que el cañón va por donde apunta el mando, con el arriba del arma
        // en el plano vertical del agarre. Sin él todo se queda en F = (0, -sin p, -cos p), como en loadPlayerWeapon
        const bool gun = armed && b.gun;
        const float kHandPitch = 0.6f;
        const V3 F0{0, -std::sin(kHandPitch), -std::cos(kHandPitch)}, T0{0, std::cos(kHandPitch), -std::sin(kHandPitch)};
        const V3 barrelF = gun ? norm(v3(in.aim)) : F0;
        const V3 barrelT = gun ? norm(V3{0, -barrelF.z, barrelF.y}) : T0;
        float toAim[9];
        if (gun) {
            float from[9], fromT[9], to[9];
            columns(F0, T0, cross(F0, T0), from);
            columns(barrelF, barrelT, cross(barrelF, barrelT), to);
            transpose(from, fromT);
            mul(to, fromT, toAim);
        }
        // Retroceso y recarga: se gira y se mueve el agarre antes de poner la mano en él
        float gripRot[9], gripPos[3];
        std::memcpy(gripRot, in.handRot[h], sizeof(gripRot));
        std::memcpy(gripPos, in.handPos[h], sizeof(gripPos));
        if (armed && (in.weaponKick > 0.001f || in.weaponReload >= 0)) {
            float bump = in.weaponReload >= 0 ? std::sin(3.14159265f * std::clamp(in.weaponReload, 0.0f, 1.0f)) : 0.0f;
            float pitch = 0.22f * in.weaponKick - 0.65f * bump;  // + el cañón sube
            float roll = 0.55f * bump;                           // gira el arma hacia dentro
            float rx[9], rf[9], tmp[9], loc[9];
            rotAxis(gun ? cross(barrelF, barrelT) : V3{1, 0, 0}, pitch, rx);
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
            gestured = gun;
        }
        if (gun) mul(gripRot, toAim, gripRot);
        mul(rootInv.r, gripRot, gripA);
        mul(gripA, armed ? b.gripToHandWeapon : b.gripToHand[h], handR);
        float gp[3];
        rootInv.apply(gripPos, gp);
        V3 palmA = apply(handR, v3(b.palm[h])) * act[size_t(H)].s;
        V3 W = v3(gp) - palmA;

        V3 foreDir{0, 0, 0};  // izquierdo: hacia dónde va el antebrazo que sigue a la mano sin doblar la muñeca
        if (h == 0) {
            float foreR[9];
            mul(handR, b.handToFore, foreR);
            foreDir = V3{foreR[0], foreR[3], foreR[6]};
            // El hombro acompaña: al llevar la mano al otro lado se adelanta con la clavícula. Sin esto el hombro del
            // modelo queda detrás del del jugador, el brazo llega casi estirado y el codo no puede salir hacia fuera.
            const int C = skel.nodes[size_t(U)].parent;
            if (C >= 0 && skel.nodes[size_t(C)].name.find("Clavicle") != std::string::npos) {
                const V3 cl = v3(act[size_t(C)].t), sh = v3(act[size_t(U)].t), el = v3(act[size_t(F)].t);
                const float up = len(el - sh), lo = len(v3(act[size_t(H)].t) - el);
                const V3 a = sh - cl, to = W - foreDir * lo - cl;  // hacia donde quedaría el codo
                const V3 k = cross(a, to);
                const float kMax = 0.55f;  // ~30°
                const float ang = kMax * std::tanh(std::atan2(len(k), dot(a, to)) / kMax) * ramp(len(W - foreDir * lo - sh) / up, 1.0f, 1.4f);  // solo si no llega
                if (len(k) > 1e-3f && ang > 1e-4f) {
                    float turn[9], cr[9];
                    rotAxis(k, ang, turn);
                    mul(turn, act[size_t(C)].r, cr);
                    setRot(act[size_t(C)], cr);
                    propagate(skel, local, act, C);
                }
            }
        }

        V3 S = v3(act[size_t(U)].t), E0 = v3(act[size_t(F)].t), W0 = v3(act[size_t(H)].t);
        float l1 = len(E0 - S), l2 = len(W0 - E0);
        V3 toW = W - S;
        // Si el mando está más lejos de lo que llega el brazo, se estira hasta un 20 % (los brazos del jugador
        // suelen ser más largos que los del modelo); más allá, la mano se queda donde llega.
        // El izquierdo se alarga lo justo para que, además de llegar, el antebrazo siga a la mano: con el brazo estirado
        // es lo mismo, y con la muñeca delante del pecho le queda codo.
        float need = len(toW) / (l1 + l2);
        if (h == 0) need /= std::max(0.8f, dot(foreDir, norm(toW)));
        const float stretch = std::clamp(need, 1.0f, 1.2f);
        l1 *= stretch;
        l2 *= stretch;
        float dist = std::clamp(len(toW), std::fabs(l1 - l2) + 0.5f, (l1 + l2) * 0.999f);
        V3 dir = norm(toW);
        W = S + dir * dist;
        if (gestured && h == 1) {  // la misma cuenta con el agarre donde está de verdad
            float g[9];
            mul(in.handRot[h], toAim, g);
            mul(rootInv.r, g, g);
            mul(g, b.gripToHandWeapon, stillHand.r);
            stillHand.s = act[size_t(H)].s;
            rootInv.apply(in.handPos[h], gp);
            const V3 to = v3(gp) - apply(stillHand.r, v3(b.palm[h])) * stillHand.s - S;
            const float full = len(E0 - S) + len(W0 - E0), far = full * std::clamp(len(to) / full, 1.0f, 1.2f) * 0.999f;
            const V3 at = S + norm(to) * std::min(len(to), far);
            std::memcpy(stillHand.t, &at, sizeof(stillHand.t));
        }
        // Codo: hacia abajo, hacia fuera y un poco atrás
        V3 pole{h == 0 ? -0.6f : 0.6f, -0.4f, -1.0f};
        // Izquierdo cruzado por delante del cuerpo (muñeca más a la derecha que el hombro): más hacia fuera
        if (h == 0) pole.x -= 0.6f * ramp(W.x - S.x, 4.0f, 18.0f);
        pole = pole - dir * dot(pole, dir);
        if (len(pole) < 1e-3f) pole = V3{0, -1, 0} - dir * dot(V3{0, -1, 0}, dir);
        pole = norm(pole);
        if (h == 0) pole = leftElbowPole(dir, pole, foreDir);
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

        // Sin mandos: cada falange, hacia donde va la de verdad. Los huesos van a lo largo de su X; la bisagra dice cómo giran
        // sobre sí mismos
        if (in.real[h] && !armed && in.stim != h) {
            float axesW[9];
            mul(handR, b.handAxes[h], axesW);
            for (int f = 0; f < 5; ++f)
                for (int seg = 0; seg < 3; ++seg) {
                    const int n = f == 4 ? b.thumbs[h][seg] : b.fingers[h][f][seg];
                    if (n < 0) continue;
                    const V3 d = norm(apply(axesW, v3(in.realDir[h][f][seg]))), want = apply(axesW, v3(in.realHinge[h][f][seg]));
                    // La misma bisagra en el hueso: los nudillos en los dedos (en el reposo del esqueleto) y la suya en el pulgar
                    V3 own = v3(b.knuckles[h]);
                    if (f == 4 && b.hasThumbHinge) own = v3(b.thumbHinge[h][seg]);
                    own = norm({0, own.y, own.z});
                    const V3 k = norm(want - d * dot(want, d));
                    float to[9], from[9], fromT[9];
                    columns(d, k, cross(d, k), to);
                    columns({1, 0, 0}, own, cross({1, 0, 0}, own), from);
                    transpose(from, fromT);
                    mul(to, fromT, r);
                    setRot(act[size_t(n)], r);
                    propagate(skel, local, act, n);
                }
            continue;
        }

        // Dedos: cada falange parte de la mano relajada del juego (con un arma, de la que la empuña) y se cierra girando
        // alrededor de los nudillos. El eje va con la mano, no con el mando, así que los dedos bajan paralelos a ella en
        // cualquier postura; y no cuenta la animación del cuerpo, que ya los trae doblados (más aún agachado).
        const V3 axis = apply(handR, v3(b.knuckles[h])), palmN = apply(handR, v3(b.palmN[h]));
        const bool holds = armed && b.hasWeaponFingers;
        const bool stim = in.stim == h && b.hasStimFingers && !armed;
        const float (*base)[3][9] = holds ? b.weaponFingers : stim ? b.stimFingers[h] : b.hasRelaxed ? b.relaxed[h] : nullptr;
        // Pone la falange como en base respecto a la anterior y la gira ang alrededor de k
        const auto phalanx = [&](int f, int seg, int n, V3 k, float ang) {
            const int p = skel.nodes[size_t(n)].parent;
            if (base && p >= 0) mul(act[size_t(p)].r, base[f][seg], r);
            else std::memcpy(r, act[size_t(n)].r, sizeof(r));
            float curl[9];
            rotAxis(k, ang, curl);
            mul(curl, r, r);
            setRot(act[size_t(n)], r);
            propagate(skel, local, act, n);
        };
        // El índice sigue al gatillo y los otros tres al grip. Sin apretar, el grip llega como kGripRest y el dedo apoyado en
        // el gatillo, como kTouch (android/main.cpp)
        const float kGripRest = 0.15f, kTouch = 0.35f;
        const float trigger = std::clamp(in.index[h], 0.0f, 1.0f), squeeze = std::clamp((in.grip[h] - kGripRest) / (1 - kGripRest), 0.0f, 1.0f);
        for (int f = 0; f < 4; ++f) {
            // Apoyado en el gatillo el índice queda en línea con los otros dedos relajados, y de ahí al puño sin saltos
            float closed = f == 0 ? trigger * trigger * std::sqrt(trigger) : squeeze;
            if (armed) closed = holds ? 0 : kFistArmed;
            if (stim) closed = 0;
            for (int seg = 0; seg < 3; ++seg) {
                const int n = b.fingers[h][f][seg];
                if (n < 0) continue;
                float deg = kFist[f][seg] * closed;
                if (gun && holds && f == 0) deg = 12.0f * (trigger - kTouch);  // aprieta el gatillo del arma
                phalanx(f, seg, n, axis, deg / 57.29578f);
            }
        }
        // Pulgar: hacia la palma si toca los botones o el stick; si no, relajado. Con el grip apretado, por encima de los
        // dedos cerrados, como en el puño del juego
        const float th = stim ? 0.0f : armed ? (holds ? 0.0f : 1.0f) : std::clamp(in.thumb[h], 0.0f, 1.0f);
        for (int seg = 0; seg < 3; ++seg) {
            const int n = b.thumbs[h][seg], child = seg < 2 ? b.thumbs[h][seg + 1] : -1;
            if (n < 0) continue;
            phalanx(4, seg, n, axis, 0);
            if (child < 0) continue;
            const V3 k = cross(v3(act[size_t(child)].t) - v3(act[size_t(n)].t), palmN);
            if (len(k) > 1e-4f) phalanx(4, seg, n, k, kThumbClosed * th * (seg == 0 ? 0.6f : 1.0f));
        }
        const float wrap = armed || !b.hasFistThumb ? 0.0f : th * squeeze;
        if (wrap > 0) {
            float rel[3][9];
            const int* bones = b.thumbs[h];
            const bool all = bones[0] >= 0 && bones[1] >= 0 && bones[2] >= 0;
            for (int seg = 0; seg < 3 && all; ++seg)
                std::memcpy(rel[seg], (act[size_t(skel.nodes[size_t(bones[seg])].parent)].inverse() * act[size_t(bones[seg])]).r, sizeof(rel[seg]));
            for (int seg = 0; seg < 3 && all; ++seg) {
                blendRot(rel[seg], b.fistThumb[h][seg], wrap, r);
                mul(act[size_t(skel.nodes[size_t(bones[seg])].parent)].r, r, r);
                setRot(act[size_t(bones[seg])], r);
                propagate(skel, local, act, bones[seg]);
            }
        }
    }

    // Arma: pegada a la mano (o al antebrazo) con su pose (el nodo Weapon puede no colgar de ella)
    if (b.hasWeapon()) {
        NifXform rel;
        std::memcpy(rel.r, b.holdToWeapon, sizeof(rel.r));
        std::memcpy(rel.t, b.holdToWeapon + 9, sizeof(rel.t));
        NifXform& w = act[size_t(b.weaponBone)];
        w = act[size_t(b.weaponHold)] * rel;
        // Con el brazo estirado (ver arriba) la muñeca se separa del antebrazo: lo que cuelga de él (el servopuño) va con
        // ella, o se quedaría atrás y asomaría la mano entera
        const int F = b.fore[1], H = b.hand[1];
        if (skel.nodes[size_t(b.weaponHold)].parent == F && b.weaponHold != H && skel.nodes[size_t(H)].parent == F) {
            float wrist[3];
            act[size_t(F)].apply(local[size_t(H)].t, wrist);
            for (int k = 0; k < 3; ++k) w.t[k] += act[size_t(H)].t[k] - wrist[k];
        }
    }

    world.resize(act.size());
    for (size_t i = 0; i < act.size(); ++i) world[i] = root * act[i];
    if (b.hasWeapon()) {
        st.weaponStill = world[size_t(b.weaponBone)];
        if (gestured) {
            NifXform rel;
            std::memcpy(rel.r, b.holdToWeapon, sizeof(rel.r));
            std::memcpy(rel.t, b.holdToWeapon + 9, sizeof(rel.t));
            st.weaponStill = root * (stillHand * rel);
        }
    }
}

}  // namespace f3
