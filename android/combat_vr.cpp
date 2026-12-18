// Llamadas desde main.cpp (las hace el hilo infancia o el coordinador):
//   1. Al tener el ESM y los BSA:      app.combat.init(app.esm, *app.gd); app.combat.haptic = [&app](float a, float s) {
//                                           haptic(app, a, int(s * 1000)); };
//      y al montar el GameWorld:       hooks.combat = app.combat.combat();   (GameWorld::setHooks)
//   2. Al quedar lista una celda interior: app.combat.setScene(&app.loaded->scene, &app.loaded->collision);
//      al salir al exterior o cambiar: app.combat.setScene(nullptr, nullptr) antes de soltar la escena.
//   3. initGl() una vez con el contexto de GL.
//   4. Cada fotograma, después de updateBody: app.combat.update({dt, app.animTime, pies, ojos, app.weaponShown,
//      &body, app.weaponWorld, gatillo derecho, apuntando a puerta/objeto, X}); si no hay partida, tickWithoutGame(dt).
//   5. En updatePalettes: if (!app.combat.actorPose(int(pi), world)) f3::rigWorld(...); y luego, con la pose que
//      sea, app.combat.notePose(&scene, int(pi), world) (también en el exterior, en exterior.actorPose).
//      En updateBody: in.weaponKick = app.combat.recoil(); in.weaponReload = app.combat.reloadProgress();
//   6. En cada ojo, después de la escena: app.combat.draw(proyección · vista · mundo->STAGE, ojo en el mundo).
//   7. Equipar un arma (EquipItem de un WEAP en el jugador): combat()->equipPlayerWeapon(formId) y
//      f3::loadPlayerWeapon(...) con su editor ID para cambiar el modelo de la mano.
#include "combat_vr.h"

#include <GLES3/gl3.h>
#include <android/log.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include <map>
#include <string>

#include "audio_android.h"
#include "data/bsa.h"
#include "data/dds.h"
#include "data/esm.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/combat.h"
#include "world/player_body.h"

#define CLOGI(...) __android_log_print(ANDROID_LOG_INFO, "F3Quest", __VA_ARGS__)

namespace {

const char* kVs = R"(#version 300 es
uniform mat4 uMvp;
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec4 aColor;
layout(location = 2) in vec2 aUv;
out vec4 vColor;
out vec2 vUv;
void main() {
    vColor = aColor;
    vUv = aUv;
    gl_Position = uMvp * vec4(aPos, 1.0);
}
)";
// Mancha redonda que se apaga hacia el borde (uv de -1 a 1); con uv.y fijo a 0 es una línea (trazadora)
const char* kFs = R"(#version 300 es
precision mediump float;
in vec4 vColor;
in vec2 vUv;
out vec4 oColor;
void main() {
    float r = length(vUv);
    float a = clamp(1.0 - r, 0.0, 1.0);
    oColor = vec4(vColor.rgb, vColor.a * a * a);
}
)";

// Modelos del juego (armas de los personajes, fogonazos, impactos): textura por forma, sin esqueleto.
// uMode 0: opaco con recorte por alfa y luz de la celda; 1: tal cual (brillos aditivos, humo); 2: mancha que tiñe
// (sangre): el color uTint con la forma de la textura.
const char* kModelVs = R"(#version 300 es
uniform mat4 uMvp;
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aColor;
out vec2 vUv;
out vec4 vColor;
void main() {
    vUv = aUv;
    vColor = aColor;
    gl_Position = uMvp * vec4(aPos, 1.0);
}
)";
const char* kModelFs = R"(#version 300 es
precision mediump float;
uniform sampler2D uTex;
uniform int uHasTex;
uniform int uMode;
uniform float uAlphaRef;
uniform vec4 uTint;
in vec2 vUv;
in vec4 vColor;
out vec4 oColor;
void main() {
    vec4 t = uHasTex == 1 ? texture(uTex, vUv) : vec4(1.0);
    t *= vColor;
    if (uMode == 0) {
        if (t.a < uAlphaRef) discard;
        oColor = vec4(t.rgb * uTint.rgb, 1.0);
    } else if (uMode == 1) {
        oColor = vec4(t.rgb * uTint.rgb, t.a * uTint.a);
    } else {
        float m = t.a * max(t.r, max(t.g, t.b));
        oColor = vec4(uTint.rgb, m * uTint.a);
    }
}
)";

GLuint compile(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        CLOGI("combate: shader: %s", log);
    }
    return s;
}

struct Vtx {
    float p[3];
    float c[4];
    float uv[2];
};

struct ModelVtx {
    float p[3];
    float uv[2];
    uint8_t c[4];
};

// Un modelo del juego subido a la GPU
struct GpuPart {
    GLuint vao = 0, vbo = 0, ibo = 0;
    GLsizei count = 0;
    GLuint tex = 0;
    bool blend = false, additive = false, alphaTest = false, doubleSided = false;
    float alphaRef = 0.5f;
};
struct GpuModel {
    bool ok = false;
    std::vector<GpuPart> parts;
    float fwd[3] = {0, 0, 1};  // eje del modelo hacia donde sale el efecto (del origen a su centro)
    bool hasFwd = false;
};

}  // namespace

struct CombatVr::Impl {
    std::shared_ptr<const f3::EsmFile> esm;
    const f3::GameData* data = nullptr;
    std::unique_ptr<f3::CombatWorld> world;
    GLuint prog = 0, vbo = 0, vao = 0;
    GLint uMvp = -1;
    std::vector<Vtx> verts;
    f3::CellScene* scene = nullptr;
    // Modelos
    GLuint mprog = 0;
    GLint muMvp = -1, muHasTex = -1, muMode = -1, muAlphaRef = -1, muTint = -1;
    std::map<std::string, GpuModel> models;
    std::map<std::string, GLuint> textures;
    std::vector<f3::HeldWeapon> held;
    int loadsThisFrame = 0;

    GLuint texture(const std::string& path);
    const GpuModel* model(const std::string& path);
};

CombatVr::CombatVr() : d(new Impl) {}
CombatVr::~CombatVr() = default;

void CombatVr::init(std::shared_ptr<const f3::EsmFile> esm, const f3::GameData& data) {
    d->esm = esm;
    d->data = &data;
    d->world = std::make_unique<f3::CombatWorld>(*esm, data);
    d->world->onSound = [](uint32_t soun, const float* pos) { f3a::sound(soun, pos); };
    d->world->onHaptic = [this](float a, float s) {
        if (haptic) haptic(a, s);
    };
    d->world->onPlayerDeath = [this] {
        CLOGI("combate: el jugador ha muerto");
        if (onPlayerDeath) onPlayerDeath();
    };
    d->world->log = [](const std::string& s) { CLOGI("%s", s.c_str()); };
}

f3::CombatWorld* CombatVr::combat() { return d->world.get(); }

void CombatVr::setScene(f3::CellScene* scene, f3::CollisionWorld* cw) {
    d->scene = scene;
    if (d->world) d->world->setScene(scene, cw);
}

bool CombatVr::weaponReady() const {
    const f3::WeaponStats* w = d->world ? d->world->playerWeapon() : nullptr;
    return w && !w->melee();
}

void CombatVr::update(const CombatVrInput& in) {
    if (!d->world) return;
    d->world->setAnimTime(in.animTime);
    f3::PlayerCombatInput pi;
    std::memcpy(pi.feet, in.feet, sizeof(pi.feet));
    std::memcpy(pi.eye, in.eye, sizeof(pi.eye));
    pi.trigger = in.trigger;
    pi.triggerBlocked = in.triggerBlocked;
    pi.reload = in.reload;
    if (in.weaponShown && in.body && in.body->hasWeapon()) {
        pi.weaponPose = true;
        f3::weaponPoints(*in.body, in.weaponWorld, pi.muzzle, pi.aim, pi.grip, pi.tip);
    }
    d->world->playerInput(pi);
}

void CombatVr::tickWithoutGame(float dt) {
    if (d->world) d->world->tick(dt);
}

void CombatVr::addArea(f3::CellScene* scene, f3::CollisionWorld* cw) {
    if (d->world) d->world->addArea(scene, cw);
}
void CombatVr::removeArea(const f3::CellScene* scene) {
    if (d->world) d->world->removeArea(scene);
}

bool CombatVr::actorPose(const f3::CellScene* scene, int placement, std::vector<f3::NifXform>& world) {
    return d->world && d->world->actorPose(scene, placement, world);
}

void CombatVr::notePose(const f3::CellScene* scene, int placement, const std::vector<f3::NifXform>& world) {
    if (d->world) d->world->notePose(scene, placement, world);
}

float CombatVr::recoil() const { return d->world ? d->world->playerRecoil() : 0.0f; }
float CombatVr::reloadProgress() const { return d->world ? d->world->playerReloadProgress() : -1.0f; }

GLuint CombatVr::Impl::texture(const std::string& path) {
    if (path.empty() || !data) return 0;
    std::string key = f3::BsaArchive::normalize(path);
    if (key.rfind("textures\\", 0) != 0) key = "textures\\" + key;
    auto it = textures.find(key);
    if (it != textures.end()) return it->second;
    GLuint t = 0;
    std::vector<uint8_t> bytes;
    f3::Image im;
    if (data->read(key, bytes) && f3::decodeDds(bytes.data(), bytes.size(), im, 512) && im.width > 0 && !im.rgba.empty()) {
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, im.width, im.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, im.rgba.data());
        glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    } else {
        CLOGI("combate: sin textura %s", key.c_str());
    }
    textures[key] = t;
    return t;
}

// Lee y sube un modelo la primera vez que se pide (como mucho dos por fotograma, para no dar tirones)
const GpuModel* CombatVr::Impl::model(const std::string& path) {
    if (path.empty() || !data) return nullptr;
    std::string key = f3::BsaArchive::normalize(path);
    if (key.rfind("meshes\\", 0) != 0) key = "meshes\\" + key;
    auto it = models.find(key);
    if (it != models.end()) return it->second.ok ? &it->second : nullptr;
    if (loadsThisFrame >= 2) return nullptr;
    ++loadsThisFrame;
    GpuModel& g = models[key];
    std::vector<uint8_t> bytes;
    f3::NifModel m;
    std::string why;
    if (!data->read(key, bytes) || !f3::loadNif(bytes.data(), bytes.size(), m, &why)) {
        CLOGI("combate: no se pudo leer %s %s", key.c_str(), why.c_str());
        return nullptr;
    }
    double c[3] = {0, 0, 0};
    size_t n = 0;
    for (const f3::NifShape& sh : m.shapes) {
        if (sh.positions.empty() || sh.indices.empty() || sh.skinned) continue;
        const size_t nv = sh.positions.size() / 3;
        std::vector<ModelVtx> v(nv);
        for (size_t i = 0; i < nv; ++i) {
            std::memcpy(v[i].p, &sh.positions[i * 3], sizeof(v[i].p));
            v[i].uv[0] = sh.uvs.size() >= (i + 1) * 2 ? sh.uvs[i * 2] : 0.0f;
            v[i].uv[1] = sh.uvs.size() >= (i + 1) * 2 ? sh.uvs[i * 2 + 1] : 0.0f;
            for (int k = 0; k < 4; ++k) v[i].c[k] = sh.colors.size() >= (i + 1) * 4 ? sh.colors[i * 4 + size_t(k)] : 255;
            for (int k = 0; k < 3; ++k) c[k] += v[i].p[k];
            ++n;
        }
        GpuPart p;
        p.count = GLsizei(sh.indices.size());
        p.tex = texture(sh.diffuse);
        p.blend = sh.alphaBlend;
        p.additive = sh.alphaBlend && sh.blendDst == 0;  // ONE: brillo
        p.alphaTest = sh.alphaTest;
        p.alphaRef = sh.alphaTest ? sh.alphaRef / 255.0f : 0.02f;
        p.doubleSided = sh.doubleSided || sh.alphaBlend;
        glGenVertexArrays(1, &p.vao);
        glGenBuffers(1, &p.vbo);
        glGenBuffers(1, &p.ibo);
        glBindVertexArray(p.vao);
        glBindBuffer(GL_ARRAY_BUFFER, p.vbo);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(v.size() * sizeof(ModelVtx)), v.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, p.ibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(sh.indices.size() * 2), sh.indices.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(ModelVtx), reinterpret_cast<void*>(offsetof(ModelVtx, p)));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(ModelVtx), reinterpret_cast<void*>(offsetof(ModelVtx, uv)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(ModelVtx), reinterpret_cast<void*>(offsetof(ModelVtx, c)));
        glBindVertexArray(0);
        g.parts.push_back(p);
    }
    if (n) {
        float f[3] = {float(c[0] / n), float(c[1] / n), float(c[2] / n)};
        float l = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
        if (l > 1.0f) {
            for (int k = 0; k < 3; ++k) g.fwd[k] = f[k] / l;
            g.hasFwd = true;
        }
    }
    g.ok = !g.parts.empty();
    CLOGI("combate: modelo %s, %zu formas", key.c_str(), g.parts.size());
    return g.ok ? &g : nullptr;
}

void CombatVr::initGl() {
    GLuint vs = compile(GL_VERTEX_SHADER, kVs), fs = compile(GL_FRAGMENT_SHADER, kFs);
    d->prog = glCreateProgram();
    glAttachShader(d->prog, vs);
    glAttachShader(d->prog, fs);
    glLinkProgram(d->prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    d->uMvp = glGetUniformLocation(d->prog, "uMvp");
    glGenVertexArrays(1, &d->vao);
    glGenBuffers(1, &d->vbo);
    glBindVertexArray(d->vao);
    glBindBuffer(GL_ARRAY_BUFFER, d->vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vtx), reinterpret_cast<void*>(offsetof(Vtx, p)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(Vtx), reinterpret_cast<void*>(offsetof(Vtx, c)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vtx), reinterpret_cast<void*>(offsetof(Vtx, uv)));
    glBindVertexArray(0);

    GLuint mvs = compile(GL_VERTEX_SHADER, kModelVs), mfs = compile(GL_FRAGMENT_SHADER, kModelFs);
    d->mprog = glCreateProgram();
    glAttachShader(d->mprog, mvs);
    glAttachShader(d->mprog, mfs);
    glLinkProgram(d->mprog);
    glDeleteShader(mvs);
    glDeleteShader(mfs);
    d->muMvp = glGetUniformLocation(d->mprog, "uMvp");
    d->muHasTex = glGetUniformLocation(d->mprog, "uHasTex");
    d->muMode = glGetUniformLocation(d->mprog, "uMode");
    d->muAlphaRef = glGetUniformLocation(d->mprog, "uAlphaRef");
    d->muTint = glGetUniformLocation(d->mprog, "uTint");
    glUseProgram(d->mprog);
    glUniform1i(glGetUniformLocation(d->mprog, "uTex"), 0);
    glUseProgram(0);
}

namespace {
// out = a · b (4×4 en columnas)
void mul4(const float* a, const float* b, float* out) {
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            float v = 0;
            for (int k = 0; k < 4; ++k) v += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = v;
        }
}
// Matriz que lleva el eje 'from' del modelo a 'to' (unitarios) y lo pone en p con escala s
void orient(const float* from, const float* to, const float* p, float s, float* m) {
    // Base del modelo: from y dos perpendiculares; base del mundo: to y dos perpendiculares, con el mismo giro
    auto basis = [](const float* a, float* b, float* c) {
        float up[3] = {0, 0, 1};
        if (std::fabs(a[2]) > 0.9f) up[0] = 1, up[2] = 0;
        b[0] = up[1] * a[2] - up[2] * a[1], b[1] = up[2] * a[0] - up[0] * a[2], b[2] = up[0] * a[1] - up[1] * a[0];
        float l = std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
        for (int k = 0; k < 3; ++k) b[k] /= l;
        c[0] = a[1] * b[2] - a[2] * b[1], c[1] = a[2] * b[0] - a[0] * b[2], c[2] = a[0] * b[1] - a[1] * b[0];
    };
    float fb[3], fc[3], tb[3], tc[3];
    basis(from, fb, fc);
    basis(to, tb, tc);
    // R = T · Fᵀ (columnas de T: to, tb, tc; filas de Fᵀ: from, fb, fc)
    for (int c = 0; c < 3; ++c)
        for (int r = 0; r < 3; ++r) m[c * 4 + r] = s * (to[r] * from[c] + tb[r] * fb[c] + tc[r] * fc[c]);
    m[3] = m[7] = m[11] = 0;
    m[12] = p[0], m[13] = p[1], m[14] = p[2], m[15] = 1;
}
}  // namespace

void CombatVr::drawModel(const void* gm, const float worldToClip[16], const float model[16], int mode, const float tint[4]) {
    const GpuModel& g = *static_cast<const GpuModel*>(gm);
    float mvp[16];
    mul4(worldToClip, model, mvp);
    glUniformMatrix4fv(d->muMvp, 1, GL_FALSE, mvp);
    glUniform4fv(d->muTint, 1, tint);
    for (const GpuPart& p : g.parts) {
        int m = mode;
        if (mode == 1) {
            glBlendFunc(GL_SRC_ALPHA, p.additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
        }
        glUniform1i(d->muMode, m);
        glUniform1f(d->muAlphaRef, mode == 0 ? (p.alphaTest ? p.alphaRef : 0.02f) : 0.0f);
        glUniform1i(d->muHasTex, p.tex ? 1 : 0);
        glBindTexture(GL_TEXTURE_2D, p.tex);
        if (p.doubleSided || mode != 0) glDisable(GL_CULL_FACE);
        else glEnable(GL_CULL_FACE);
        glBindVertexArray(p.vao);
        glDrawElements(GL_TRIANGLES, p.count, GL_UNSIGNED_SHORT, nullptr);
    }
    glBindVertexArray(0);
}

void CombatVr::draw(const float worldToClip[16], const float eyeWorld[3]) {
    if (!d->world || !d->prog) return;
    d->loadsThisFrame = 0;
    // Armas de los personajes (en la mano o en la funda): opacas, con la luz de su celda
    if (d->mprog) {
        d->world->heldWeapons(d->held);
        bool any = false;
        for (const f3::HeldWeapon& h : d->held) {
            const GpuModel* g = d->model(h.model);
            if (!g) continue;
            if (!any) {
                glUseProgram(d->mprog);
                glActiveTexture(GL_TEXTURE0);
                glDisable(GL_BLEND);
                glDepthMask(GL_TRUE);
                any = true;
            }
            const float* a = h.scene ? h.scene->ambient : nullptr;
            const float* dl = h.scene ? h.scene->directional : nullptr;
            float tint[4] = {0.45f, 0.45f, 0.45f, 1};
            if (a)
                for (int k = 0; k < 3; ++k) tint[k] = std::clamp(0.3f + a[k] * 1.5f + (dl ? dl[k] * 0.4f : 0.0f), 0.25f, 1.2f);
            drawModel(g, worldToClip, h.m, 0, tint);
        }
        if (any) glEnable(GL_CULL_FACE);
    }
    auto& v = d->verts;
    v.clear();
    bool modelFx = false;
    auto quad = [&](const float* c, const float* ax, const float* ay, const float* col) {
        // Dos triángulos con uv de -1 a 1
        const float k[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        Vtx q[4];
        for (int i = 0; i < 4; ++i) {
            for (int j = 0; j < 3; ++j) q[i].p[j] = c[j] + ax[j] * k[i][0] + ay[j] * k[i][1];
            std::memcpy(q[i].c, col, sizeof(q[i].c));
            q[i].uv[0] = k[i][0];
            q[i].uv[1] = k[i][1];
        }
        for (int i : {0, 1, 2, 0, 2, 3}) v.push_back(q[i]);
    };
    for (const f3::CombatEffect& e : d->world->effects()) {
        float life = std::clamp(1.0f - e.age / std::max(e.life, 1e-3f), 0.0f, 1.0f);
        if (!e.model.empty() && d->mprog && e.kind != f3::CombatEffect::kTracer) {
            if (const GpuModel* g = d->model(e.model)) {
                if (!modelFx) {
                    glUseProgram(d->mprog);
                    glActiveTexture(GL_TEXTURE0);
                    glEnable(GL_BLEND);
                    glDepthMask(GL_FALSE);
                    modelFx = true;
                }
                // El modelo sale hacia su eje (el fogonazo, hacia donde dispara; el impacto, hacia fuera de la pared)
                const float zAxis[3] = {0, 0, 1};
                float m[16];
                const bool blood = e.kind == f3::CombatEffect::kBlood;
                float grow = blood ? 0.8f + 0.6f * (1 - life) : 1.0f;
                orient(g->hasFwd ? g->fwd : zAxis, e.dir, e.pos, grow, m);
                if (blood) {
                    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                    const float red[4] = {0.32f, 0.01f, 0.01f, 0.95f * std::min(1.0f, life * 2)};
                    const float bug[4] = {0.38f, 0.42f, 0.10f, 0.9f * std::min(1.0f, life * 2)};
                    drawModel(g, worldToClip, m, 2, e.bug ? bug : red);
                } else {
                    const float tint[4] = {1, 1, 1, std::min(1.0f, life * 1.5f)};
                    drawModel(g, worldToClip, m, 1, tint);
                }
                continue;
            }
        }
        // Ejes de la mancha: perpendiculares a la línea de vista
        float toEye[3] = {eyeWorld[0] - e.pos[0], eyeWorld[1] - e.pos[1], eyeWorld[2] - e.pos[2]};
        float l = std::sqrt(toEye[0] * toEye[0] + toEye[1] * toEye[1] + toEye[2] * toEye[2]);
        if (l < 1e-3f) continue;
        for (float& x : toEye) x /= l;
        float up[3] = {0, 0, 1};
        float ax[3] = {up[1] * toEye[2] - up[2] * toEye[1], up[2] * toEye[0] - up[0] * toEye[2], up[0] * toEye[1] - up[1] * toEye[0]};
        float al = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
        if (al < 1e-3f) { ax[0] = 1; ax[1] = 0; ax[2] = 0; al = 1; }
        for (float& x : ax) x /= al;
        float ay[3] = {toEye[1] * ax[2] - toEye[2] * ax[1], toEye[2] * ax[0] - toEye[0] * ax[2], toEye[0] * ax[1] - toEye[1] * ax[0]};
        float s = e.size;
        float col[4];
        switch (e.kind) {
            case f3::CombatEffect::kMuzzleFlash: {
                const float c[4] = {1.0f, 0.75f, 0.35f, 1.0f * life};
                std::memcpy(col, c, sizeof(col));
                // Un poco delante de la boca, y otra mancha estirada a lo largo del disparo
                float p[3] = {e.pos[0] + e.dir[0] * s * 0.6f, e.pos[1] + e.dir[1] * s * 0.6f, e.pos[2] + e.dir[2] * s * 0.6f};
                float sx[3] = {ax[0] * s, ax[1] * s, ax[2] * s}, sy[3] = {ay[0] * s, ay[1] * s, ay[2] * s};
                quad(p, sx, sy, col);
                float lx[3] = {e.dir[0] * s * 1.4f, e.dir[1] * s * 1.4f, e.dir[2] * s * 1.4f};
                float px[3] = {ay[0] * s * 0.35f, ay[1] * s * 0.35f, ay[2] * s * 0.35f};
                float p2[3] = {e.pos[0] + e.dir[0] * s * 1.2f, e.pos[1] + e.dir[1] * s * 1.2f, e.pos[2] + e.dir[2] * s * 1.2f};
                quad(p2, lx, px, col);
                break;
            }
            case f3::CombatEffect::kImpact: {
                const float c[4] = {1.0f, 0.85f, 0.5f, 0.9f * life};
                std::memcpy(col, c, sizeof(col));
                float k = s * (1.0f + (1 - life));
                float sx[3] = {ax[0] * k, ax[1] * k, ax[2] * k}, sy[3] = {ay[0] * k, ay[1] * k, ay[2] * k};
                float p[3] = {e.pos[0] + e.dir[0], e.pos[1] + e.dir[1], e.pos[2] + e.dir[2]};
                quad(p, sx, sy, col);
                break;
            }
            case f3::CombatEffect::kBlood:
                break;  // se pinta aparte, con mezcla normal (sumada no se vería)
            case f3::CombatEffect::kTracer: {
                const float c[4] = {1.0f, 0.9f, 0.6f, 0.6f * life};
                std::memcpy(col, c, sizeof(col));
                float mid[3], half[3];
                for (int j = 0; j < 3; ++j) {
                    mid[j] = (e.pos[j] + e.end[j]) * 0.5f;
                    half[j] = (e.end[j] - e.pos[j]) * 0.5f;
                }
                float w[3] = {ay[0] * 0.6f, ay[1] * 0.6f, ay[2] * 0.6f};
                quad(mid, half, w, col);
                break;
            }
        }
    }
    if (modelFx) {
        glEnable(GL_CULL_FACE);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }
    // Sangre sin modelo: manchas rojas con mezcla normal
    std::vector<Vtx> blood;
    for (const f3::CombatEffect& e : d->world->effects()) {
        if (e.kind != f3::CombatEffect::kBlood) continue;
        if (!e.model.empty()) {
            std::string key = f3::BsaArchive::normalize(e.model);
            if (key.rfind("meshes\\", 0) != 0) key = "meshes\\" + key;
            auto it = d->models.find(key);
            if (it != d->models.end() && it->second.ok) continue;  // ya pintada con su modelo
        }
        float life = std::clamp(1.0f - e.age / std::max(e.life, 1e-3f), 0.0f, 1.0f);
        float toEye[3] = {eyeWorld[0] - e.pos[0], eyeWorld[1] - e.pos[1], eyeWorld[2] - e.pos[2]};
        float l = std::sqrt(toEye[0] * toEye[0] + toEye[1] * toEye[1] + toEye[2] * toEye[2]);
        if (l < 1e-3f) continue;
        for (float& x : toEye) x /= l;
        float ax[3] = {-toEye[1], toEye[0], 0};
        float al = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1]);
        if (al < 1e-3f) ax[0] = 1, ax[1] = 0, al = 1;
        for (float& x : ax) x /= al;
        float ay[3] = {toEye[1] * ax[2] - toEye[2] * ax[1], toEye[2] * ax[0] - toEye[0] * ax[2], toEye[0] * ax[1] - toEye[1] * ax[0]};
        float k = e.size * (1.0f + 1.5f * (1 - life));
        const float col[4] = {e.bug ? 0.35f : 0.4f, e.bug ? 0.4f : 0.02f, e.bug ? 0.1f : 0.02f, 0.9f * life};
        const float kk[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        Vtx q[4];
        for (int i = 0; i < 4; ++i) {
            for (int j = 0; j < 3; ++j) q[i].p[j] = e.pos[j] + (ax[j] * kk[i][0] + ay[j] * kk[i][1]) * k;
            std::memcpy(q[i].c, col, sizeof(q[i].c));
            q[i].uv[0] = kk[i][0];
            q[i].uv[1] = kk[i][1];
        }
        for (int i : {0, 1, 2, 0, 2, 3}) blood.push_back(q[i]);
    }
    float flash = d->world->damageFlash();
    if (v.empty() && blood.empty() && flash <= 0.01f) return;

    glUseProgram(d->prog);
    glBindVertexArray(d->vao);
    glBindBuffer(GL_ARRAY_BUFFER, d->vbo);
    glEnable(GL_BLEND);
    glDepthMask(GL_FALSE);
    if (!blood.empty()) {
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glUniformMatrix4fv(d->uMvp, 1, GL_FALSE, worldToClip);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(blood.size() * sizeof(Vtx)), blood.data(), GL_STREAM_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, GLsizei(blood.size()));
    }
    if (!v.empty()) {
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);  // brillos: aditivo
        glUniformMatrix4fv(d->uMvp, 1, GL_FALSE, worldToClip);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(v.size() * sizeof(Vtx)), v.data(), GL_STREAM_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, GLsizei(v.size()));
    }
    if (flash > 0.01f) {
        // Tinte rojo a toda la vista, más fuerte en los bordes: un cuadrado grande en recorte, uv desde el centro
        glDisable(GL_DEPTH_TEST);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        glUniformMatrix4fv(d->uMvp, 1, GL_FALSE, id);
        // Anillo: cuatro bandas que se apagan hacia el centro. Se usa la mancha al revés: uv grande en el centro.
        std::vector<Vtx> o;
        const float a = std::min(0.55f, flash * 0.55f);
        const float pts[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        Vtx q[5];
        for (int i = 0; i < 4; ++i) {
            q[i] = Vtx{{pts[i][0], pts[i][1], 0.5f}, {0.6f, 0.0f, 0.0f, a}, {0, 0}};  // borde: uv 0 = opaco
        }
        q[4] = Vtx{{0, 0, 0.5f}, {0.6f, 0.0f, 0.0f, a * 0.35f}, {0.5f, 0}};  // centro: más claro
        for (int i = 0; i < 4; ++i) {
            o.push_back(q[i]);
            o.push_back(q[(i + 1) % 4]);
            o.push_back(q[4]);
        }
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(o.size() * sizeof(Vtx)), o.data(), GL_STREAM_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, GLsizei(o.size()));
        glEnable(GL_DEPTH_TEST);
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glBindVertexArray(0);
}
