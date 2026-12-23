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
//   8. V.A.T.S.: ci.vats = gatillo izquierdo, ci.stick = stick derecho; app.animTime += dt * timeScale(); con
//      vatsActive() los sticks no mueven al jugador.
//   7. Equipar un arma (EquipItem de un WEAP en el jugador): combat()->equipPlayerWeapon(formId) y
//      f3::loadPlayerWeapon(...) con su editor ID para cambiar el modelo de la mano.
#include "combat_vr.h"

#include <GLES3/gl3.h>
#include <android/log.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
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
#include "vr_text.h"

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

// Modelos del juego (armas de los personajes, granadas, minas): textura por forma, sin esqueleto, opacos con recorte
// por alfa y la luz de la celda.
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
uniform float uAlphaRef;
uniform vec4 uTint;
in vec2 vUv;
in vec4 vColor;
out vec4 oColor;
void main() {
    vec4 t = uHasTex == 1 ? texture(uTex, vUv) : vec4(1.0);
    t *= vColor;
    if (t.a < uAlphaRef) discard;
    oColor = vec4(t.rgb * uTint.rgb, 1.0);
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
    bool blend = false, alphaTest = false, doubleSided = false;
    float alphaRef = 0.5f;
};
struct GpuModel {
    bool ok = false;
    std::vector<GpuPart> parts;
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
    GLint muMvp = -1, muHasTex = -1, muAlphaRef = -1, muTint = -1;
    std::map<std::string, GpuModel> models;
    std::map<std::string, GLuint> textures;
    std::vector<f3::HeldWeapon> held;
    int loadsThisFrame = 0;
    // Cartel de V.A.T.S.
    vrtext::Canvas canvas;
    vrtext::Panel panel;
    std::string panelText;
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
    d->world->onShake = [this](float a, float s) {
        if (shake) shake(a, s);
    };
    d->world->onImageEffect = [this](uint32_t imad, float k) {
        if (imageEffect) imageEffect(imad, k);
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
    pi.running = in.running;
    pi.trigger = in.trigger;
    pi.triggerBlocked = in.triggerBlocked;
    pi.reload = in.reload;
    pi.vats = in.vats;
    pi.fight = in.fight;
    pi.grab = in.grab, pi.handPose = in.handPose;
    std::memcpy(pi.hand, in.hand, sizeof(pi.hand));
    pi.stick[0] = in.stick[0], pi.stick[1] = in.stick[1];
    if (in.weaponShown && in.body && in.body->hasWeapon()) {
        pi.weaponPose = true;
        f3::weaponPoints(*in.body, in.weaponWorld, pi.muzzle, pi.aim, pi.grip, pi.tip);
    }
    d->world->playerInput(pi);
}

void CombatVr::tickWithoutGame(float dt) {
    if (d->world) d->world->tick(dt * d->world->timeScale());
}

float CombatVr::timeScale() const { return d->world ? d->world->timeScale() : 1.0f; }
bool CombatVr::vatsActive() const { return d->world && d->world->vatsMode() != 0; }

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
    f3::NifModel m;
    std::string why;
    if (!f3::loadHeldModel(*data, key, m, &why)) {
        CLOGI("combate: no se pudo leer %s %s", key.c_str(), why.c_str());
        return nullptr;
    }
    for (const f3::NifShape& sh : m.shapes) {
        if (sh.positions.empty() || sh.indices.empty() || sh.skinned) continue;
        if (sh.startsHidden && key.find("\\weapons\\") != std::string::npos) continue;  // piezas de la recarga
        const size_t nv = sh.positions.size() / 3;
        std::vector<ModelVtx> v(nv);
        for (size_t i = 0; i < nv; ++i) {
            std::memcpy(v[i].p, &sh.positions[i * 3], sizeof(v[i].p));
            v[i].uv[0] = sh.uvs.size() >= (i + 1) * 2 ? sh.uvs[i * 2] : 0.0f;
            v[i].uv[1] = sh.uvs.size() >= (i + 1) * 2 ? sh.uvs[i * 2 + 1] : 0.0f;
            for (int k = 0; k < 4; ++k) v[i].c[k] = sh.colors.size() >= (i + 1) * 4 ? sh.colors[i * 4 + size_t(k)] : 255;
        }
        GpuPart p;
        p.count = GLsizei(sh.indices.size());
        p.tex = texture(sh.diffuse);
        p.blend = sh.alphaBlend;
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
    d->muAlphaRef = glGetUniformLocation(d->mprog, "uAlphaRef");
    d->muTint = glGetUniformLocation(d->mprog, "uTint");
    glUseProgram(d->mprog);
    glUniform1i(glGetUniformLocation(d->mprog, "uTex"), 0);
    glUseProgram(0);
    d->canvas.resize(320, 208);
    d->panel.init(320, 208);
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
}  // namespace

void CombatVr::drawModel(const void* gm, const float worldToClip[16], const float model[16], const float tint[4]) {
    const GpuModel& g = *static_cast<const GpuModel*>(gm);
    float mvp[16];
    mul4(worldToClip, model, mvp);
    glUniformMatrix4fv(d->muMvp, 1, GL_FALSE, mvp);
    glUniform4fv(d->muTint, 1, tint);
    for (const GpuPart& p : g.parts) {
        glUniform1f(d->muAlphaRef, p.alphaTest ? p.alphaRef : 0.02f);
        glUniform1i(d->muHasTex, p.tex ? 1 : 0);
        glBindTexture(GL_TEXTURE_2D, p.tex);
        if (p.doubleSided) glDisable(GL_CULL_FACE);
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
            drawModel(g, worldToClip, h.m, tint);
        }
        if (any) glEnable(GL_CULL_FACE);
    }
    auto& v = d->verts;
    v.clear();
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
    // La luz que parpadea en las minas. Lo demás (fogonazos, impactos, sangre, explosiones) va en world/fx_burst.h
    for (const f3::CombatEffect& e : d->world->effects()) {
        const float life = std::clamp(1.0f - e.age / std::max(e.life, 1e-3f), 0.0f, 1.0f);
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
        const float c[4] = {e.color[0], e.color[1], e.color[2], life};
        float sx[3] = {ax[0] * s, ax[1] * s, ax[2] * s}, sy[3] = {ay[0] * s, ay[1] * s, ay[2] * s};
        quad(e.pos, sx, sy, c);
    }
    // V.A.T.S.: una luz verde en cada parte (grande en la elegida)
    const int vatsMode = d->world->vatsMode();
    if (vatsMode == 1) {
        const auto& ts = d->world->vatsTargets();
        for (size_t i = 0; i < ts.size(); ++i)
            for (size_t k = 0; k < ts[i].parts.size(); ++k) {
                const auto& vp = ts[i].parts[k];
                const bool sel = int(i) == d->world->vatsTargetIndex() && int(k) == d->world->vatsPartIndex();
                float toEye[3] = {eyeWorld[0] - vp.pos[0], eyeWorld[1] - vp.pos[1], eyeWorld[2] - vp.pos[2]};
                float l = std::sqrt(toEye[0] * toEye[0] + toEye[1] * toEye[1] + toEye[2] * toEye[2]);
                if (l < 1) continue;
                float ax[3] = {-toEye[1] / l, toEye[0] / l, 0};
                float al = std::max(1e-3f, std::sqrt(ax[0] * ax[0] + ax[1] * ax[1]));
                for (float& x : ax) x /= al;
                float ay[3] = {0, 0, 1};
                const float r = sel ? 4.0f : 2.0f;
                float sx[3] = {ax[0] * r, ax[1] * r, 0}, sy[3] = {0, 0, r};
                (void)ay;
                const float c[4] = {0.3f, 1.0f, 0.4f, sel ? 0.9f : (vp.chance > 0 ? 0.45f : 0.15f)};
                quad(vp.pos, sx, sy, c);
            }
    }
    float flash = d->world->damageFlash();
    if (v.empty() && flash <= 0.01f) {
        if (vatsMode == 1) drawVatsPanel(worldToClip, eyeWorld);
        return;
    }

    glUseProgram(d->prog);
    glBindVertexArray(d->vao);
    glBindBuffer(GL_ARRAY_BUFFER, d->vbo);
    glEnable(GL_BLEND);
    glDepthMask(GL_FALSE);
    if (!v.empty()) {
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);  // brillos: aditivo
        glUniformMatrix4fv(d->uMvp, 1, GL_FALSE, worldToClip);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(v.size() * sizeof(Vtx)), v.data(), GL_STREAM_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, GLsizei(v.size()));
    }
    if (flash > 0.01f) {
        // Bordes en rojo oscuro; el centro queda casi limpio. Un cuadrado en recorte, fijo a la vista
        glDisable(GL_DEPTH_TEST);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        glUniformMatrix4fv(d->uMvp, 1, GL_FALSE, id);
        // Anillo: cuatro bandas que se apagan hacia el centro. Se usa la mancha al revés: uv grande en el centro.
        auto& o = d->verts;
        o.clear();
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
    if (vatsMode == 1) drawVatsPanel(worldToClip, eyeWorld);
}

// Cartel de V.A.T.S. junto a la parte elegida, mirando al ojo: blanco, partes con su probabilidad (y cuántos
// disparos lleva cada una en la cola), puntos de acción y qué hace cada botón
void CombatVr::drawVatsPanel(const float worldToClip[16], const float eyeWorld[3]) {
    const auto& ts = d->world->vatsTargets();
    const int ti = d->world->vatsTargetIndex(), pi = d->world->vatsPartIndex();
    if (ti >= int(ts.size()) || !d->panel.program) return;
    const auto& t = ts[size_t(ti)];
    char buf[96];
    std::snprintf(buf, sizeof buf, "PA %d/%d", int(d->world->vatsPointsLeft()), int(d->world->maxActionPoints()));
    std::string text = vrtext::plain(t.name) + "\n" + buf + "\n";
    for (size_t k = 0; k < t.parts.size(); ++k) {
        int queued = 0;
        for (const auto& s : d->world->vatsShots()) queued += s.ref == t.ref && s.limb == t.parts[k].limb;
        std::snprintf(buf, sizeof buf, "%s%-12.12s %3d%%%s", int(k) == pi ? ">" : " ", vrtext::plain(t.parts[k].name).c_str(),
                      int(std::lround(t.parts[k].chance * 100)), queued ? (" X" + std::to_string(queued)).c_str() : "");
        text += buf;
        text += "\n";
    }
    text += d->world->vatsShots().empty() ? "GATILLO: APUNTAR" : "GATILLO IZQ.: DISPARAR";
    if (text != d->panelText) {
        d->panelText = text;
        const uint8_t bg[4] = {0, 18, 6, 200}, ink[4] = {90, 255, 120, 255};
        d->canvas.fill(0, 0, d->canvas.w, d->canvas.h, bg);
        int y = 6;
        size_t at = 0;
        while (at < text.size()) {
            size_t nl = text.find('\n', at);
            if (nl == std::string::npos) nl = text.size();
            d->canvas.text(6, y, text.substr(at, nl - at), ink, 2);
            y += 16;
            at = nl + 1;
        }
        d->panel.upload(d->canvas);
    }
    // Junto a la parte elegida, un poco hacia el ojo y a la derecha
    const float* q = t.parts[size_t(std::min(pi, int(t.parts.size()) - 1))].pos;
    float toEye[3] = {eyeWorld[0] - q[0], eyeWorld[1] - q[1], eyeWorld[2] - q[2]};
    float l = std::sqrt(toEye[0] * toEye[0] + toEye[1] * toEye[1] + toEye[2] * toEye[2]);
    if (l < 1) return;
    for (float& x : toEye) x /= l;
    float right[3] = {-toEye[1], toEye[0], 0};
    float rl = std::max(1e-3f, std::sqrt(right[0] * right[0] + right[1] * right[1]));
    for (float& x : right) x /= rl;
    // Más lejos, más grande (que se lea igual): unos 0,35 m a 3 m
    const float w = std::clamp(l * 0.18f, 18.0f, 140.0f), h = w * float(d->canvas.h) / float(d->canvas.w);
    float up[3] = {toEye[1] * right[2] - toEye[2] * right[1], toEye[2] * right[0] - toEye[0] * right[2],
                   toEye[0] * right[1] - toEye[1] * right[0]};
    float c[3];
    for (int k = 0; k < 3; ++k) c[k] = q[k] + toEye[k] * std::min(40.0f, l * 0.3f) - right[k] * (w * 0.5f + 6);
    const float m[16] = {right[0] * w, right[1] * w, right[2] * w, 0, up[0] * h, up[1] * h, up[2] * h, 0,
                         toEye[0], toEye[1], toEye[2], 0, c[0], c[1], c[2], 1};
    float mvp[16];
    mul4(worldToClip, m, mvp);
    d->panel.draw(mvp);
}
