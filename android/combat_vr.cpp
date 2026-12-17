// Llamadas desde main.cpp (las hace el hilo infancia o el coordinador):
//   1. Al tener el ESM y los BSA:      app.combat.init(app.esm, *app.gd); app.combat.haptic = [&app](float a, float s) {
//                                           haptic(app, a, int(s * 1000)); };
//      y al montar el GameWorld:       hooks.combat = app.combat.combat();   (GameWorld::setHooks)
//   2. Al quedar lista una celda interior: app.combat.setScene(&app.loaded->scene, &app.loaded->collision);
//      al salir al exterior o cambiar: app.combat.setScene(nullptr, nullptr) antes de soltar la escena.
//   3. initGl() una vez con el contexto de GL.
//   4. Cada fotograma, después de updateBody: app.combat.update({dt, app.animTime, pies, ojos, app.weaponShown,
//      &body, app.weaponWorld, gatillo derecho, apuntando a puerta/objeto, X}); si no hay partida, tickWithoutGame(dt).
//   5. En updatePalettes: if (!app.combat.actorPose(int(pi), world)) f3::rigWorld(...);
//   6. En cada ojo, después de la escena: app.combat.draw(proyección · vista · mundo->STAGE, ojo en el mundo).
//   7. Equipar un arma (EquipItem de un WEAP en el jugador): combat()->equipPlayerWeapon(formId) y
//      f3::loadPlayerWeapon(...) con su editor ID para cambiar el modelo de la mano.
#include "combat_vr.h"

#include <GLES3/gl3.h>
#include <android/log.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "audio_android.h"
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

}  // namespace

struct CombatVr::Impl {
    std::shared_ptr<const f3::EsmFile> esm;
    std::unique_ptr<f3::CombatWorld> world;
    GLuint prog = 0, vbo = 0, vao = 0;
    GLint uMvp = -1;
    std::vector<Vtx> verts;
    f3::CellScene* scene = nullptr;
};

CombatVr::CombatVr() : d(new Impl) {}
CombatVr::~CombatVr() = default;

void CombatVr::init(std::shared_ptr<const f3::EsmFile> esm, const f3::GameData& data) {
    d->esm = esm;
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
}

void CombatVr::draw(const float worldToClip[16], const float eyeWorld[3]) {
    if (!d->world || !d->prog) return;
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
    for (const f3::CombatEffect& e : d->world->effects()) {
        float life = std::clamp(1.0f - e.age / std::max(e.life, 1e-3f), 0.0f, 1.0f);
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
            case f3::CombatEffect::kBlood: {
                const float c[4] = {0.45f, 0.02f, 0.02f, 0.85f * life};
                std::memcpy(col, c, sizeof(col));
                float k = s * (1.0f + 1.5f * (1 - life));
                float sx[3] = {ax[0] * k, ax[1] * k, ax[2] * k}, sy[3] = {ay[0] * k, ay[1] * k, ay[2] * k};
                quad(e.pos, sx, sy, col);
                break;
            }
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
    float flash = d->world->damageFlash();
    if (v.empty() && flash <= 0.01f) return;

    glUseProgram(d->prog);
    glBindVertexArray(d->vao);
    glBindBuffer(GL_ARRAY_BUFFER, d->vbo);
    glEnable(GL_BLEND);
    glDepthMask(GL_FALSE);
    if (!v.empty()) {
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);  // brillos: aditivo (la sangre apenas suma; se ve por el tinte)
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
