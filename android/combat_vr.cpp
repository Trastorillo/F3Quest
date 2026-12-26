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
#include "log.h"
#include "combat_vr.h"
#include "space_warp.h"
#include "stereo.h"

#include <GLES3/gl3.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <future>
#include <map>
#include <string>

#include "audio_android.h"
#include "data/bsa.h"
#include "data/dds.h"
#include "data/esm.h"
#include "world/vr_hands.h"
#include "world/ammo_label.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/combat.h"
#include "world/player_body.h"
#include "world/aim_dot.h"
#include "world/vats_view.h"
#include "vr_text.h"

#define CLOGI(...) F3LOG(ANDROID_LOG_INFO, __VA_ARGS__)

namespace {

const char* kVs = R"(#version 300 es
uniform mat4 uMvp;
uniform int uFlat;  // 1: aPos ya es de recorte, igual en los dos ojos
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec4 aColor;
layout(location = 2) in vec2 aUv;
out vec4 vColor;
out vec2 vUv;
void main() {
    vColor = aColor;
    vUv = aUv;
    gl_Position = uFlat == 1 ? vec4(aPos, 1.0) : TO_EYE(uMvp * vec4(aPos, 1.0));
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
    gl_Position = TO_EYE(uMvp * vec4(aPos, 1.0));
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

// El blanco de V.A.T.S. en el modo Classic: sin textura, del color del visor (la luz, como f3::vatsLight)
const char* kVatsVs = R"(#version 300 es
uniform mat4 uMvp;
uniform float uLimb;
uniform float uPulse;
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in float aLimb;
out float vLight;
void main() {
    float face = abs(aNormal.z), rim = (1.0 - face) * (1.0 - face);
    vLight = 0.09 + 0.22 * max(0.0, aNormal.y * 0.5 + 0.5) * face + 0.5 * rim;
    if (abs(aLimb - uLimb) < 0.5) vLight += 0.25 + 0.3 * uPulse;
    gl_Position = TO_EYE(uMvp * vec4(aPos, 1.0));
}
)";
const char* kVatsFs = R"(#version 300 es
precision mediump float;
uniform vec3 uColor;
in float vLight;
out vec4 oColor;
void main() { oColor = vec4(min(uColor * vLight, vec3(1.0)), 1.0); }
)";

// Punto rojo de la puntería (world/aim_dot.h): lleno, con el borde suave y el centro algo más claro
const char* kDotFs = R"(#version 300 es
precision mediump float;
in vec4 vColor;
in vec2 vUv;
out vec4 oColor;
void main() {
    float r = length(vUv);
    oColor = vec4(mix(vec3(1.0, 0.25, 0.18), vColor.rgb, smoothstep(0.0, 0.5, r)), vColor.a * (1.0 - smoothstep(0.6, 1.0, r)));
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
    f3::HolsterFit holster, hand;  // cómo va colgado del cuerpo y cómo se lleva en el puño
    std::vector<GpuPart> parts;
};

}  // namespace

// out = a · b (4×4 en columnas)
static void mul4(const float* a, const float* b, float* out) {
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            float v = 0;
            for (int k = 0; k < 4; ++k) v += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = v;
        }
}

struct CombatVr::Impl {
    std::shared_ptr<const f3::EsmFile> esm;
    const f3::GameData* data = nullptr;
    std::unique_ptr<f3::CombatWorld> world;
    GLuint prog = 0, vbo = 0, vao = 0;
    GLint uMvp = -1, uFlat = -1;
    GLuint dotProg = 0;
    GLint dotMvp = -1;
    bool dotOn = false;
    f3::CombatWorld::AimDot dot;
    std::vector<Vtx> verts;
    f3::CellScene* scene = nullptr;
    // Modelos
    GLuint mprog = 0;
    GLint muMvp = -1, muHasTex = -1, muAlphaRef = -1, muTint = -1;
    std::map<std::string, GpuModel> models;
    std::map<std::string, GLuint> textures;
    std::vector<f3::HeldWeapon> held;
    std::vector<Worn> worn;
    const f3::CellScene* wornLight = nullptr;
    float wornHead[3] = {0, 0, 0}, wornYaw = 0, wornScale = 1;
    int loadsThisFrame = 0;
    // Cartel de V.A.T.S.
    vrtext::Canvas canvas;
    vrtext::Panel panel;
    std::string panelText;
    // V.A.T.S. como el original (world/vats_view.h). Todo se queda donde estaba la cabeza al entrar
    GLuint vprog = 0, vvao = 0, vvbo = 0, vibo = 0;
    GLint vuMvp = -1, vuLimb = -1, vuPulse = -1, vuColor = -1;
    float rgb[3] = {255, 255, 255}, vatsSize = 1, vatsMetres = 1.2f, vatsCap = 1.2f;
    float vatsHead[3] = {0, 0, 0}, vatsYaw = 0, vatsStageYaw = 0;
    bool vatsIn = false, vatsHidden = false;
    f3::VatsModel mesh;
    uint32_t meshRef = 0, labelsRef = 0, drawingRef = 0;  // de quién es la malla, y de quién los rótulos
    GLsizei meshCount = 0;
    std::vector<float> veil;
    vrtext::Canvas labels;
    vrtext::Panel labelsPanel;
    f3::VatsScreen screen;
    bool drawn = false;                          // screen ya está pintado o pintándose
    std::shared_ptr<f3::VatsView> view;
    // Las balas junto al arma (world/ammo_label.h)
    std::unique_ptr<f3::AmmoLabel> ammo;
    vrtext::Canvas ammoCanvas;
    vrtext::Panel ammoPanel;
    std::string ammoText;
    float ammoRgb[3] = {0, 0, 0}, ammoAt[16] = {};
    bool ammoOn = false;
    std::future<std::vector<uint8_t>> drawing;   // en otro hilo: no se pierden fotogramas
    float vatsFar() const { return std::min(vatsMetres, vatsCap / (1 + mesh.depth)); }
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
    d->world->onLeftHaptic = [this](float a, float s) {
        if (leftHaptic) leftHaptic(a, s);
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
    d->world->log = [](const std::string& s) { F3LOG_ONLY("%s", s.c_str()); };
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
    std::memcpy(pi.fistPose, in.fistPose, sizeof(pi.fistPose)), std::memcpy(pi.fist, in.fist, sizeof(pi.fist));
    pi.grab = in.grab, pi.handPose = in.handPose;
    std::memcpy(pi.hand, in.hand, sizeof(pi.hand));
    pi.stick[0] = in.stick[0], pi.stick[1] = in.stick[1];
    pi.leftStick[0] = in.leftStick[0], pi.leftStick[1] = in.leftStick[1];
    pi.accept = in.accept, pi.back = in.back;
    pi.look[0] = -std::sin(in.headYaw), pi.look[1] = std::cos(in.headYaw);
    if (in.weaponShown && in.body && in.body->hasWeapon()) {
        pi.weaponPose = true;
        float grip[3], tip[3];
        f3::weaponPoints(*in.body, in.weaponWorld, pi.seenMuzzle, pi.seenAim, grip, tip);
        pi.seen = true;
        f3::weaponPoints(*in.body, in.weaponStill, pi.muzzle, pi.aim, pi.grip, pi.tip);
    }
    d->world->playerInput(pi);
    // Con un menú delante la bala espera
    d->world->bulletTick(in.menus && d->world->bulletBusy() ? 0 : std::min(in.frameDt, 0.1f));
    d->dotOn = in.aimDot && d->world->playerAimDot(d->dot);
    updateVatsScreen(in);
    updateAmmo(in);
}

void CombatVr::setAmmoAlpha(float a) { d->ammoPanel.alpha = a; }

void CombatVr::updateAmmo(const CombatVrInput& in) {
    const bool was = d->ammoOn;
    d->ammoOn = false;
    placeAmmo(in);
    if (d->ammoOn != was) F3LOG_ONLY("balas junto al arma: %s", d->ammoOn ? d->ammoText.c_str() : "no se ven");
}

void CombatVr::placeAmmo(const CombatVrInput& in) {
    if (!in.ammo || !in.weaponShown || !in.body || !in.body->hasWeapon() || !d->ammoPanel.program || d->world->vatsMode() != 0) return;
    const std::string text = f3::ammoText(*d->world);
    if (text.empty()) return;
    if (!d->ammo) d->ammo = std::make_unique<f3::AmmoLabel>(*d->data);
    if (!d->ammo->ready()) return;
    if (text != d->ammoText || std::memcmp(d->ammoRgb, d->rgb, sizeof d->rgb) != 0) {
        d->ammoText = text;
        std::memcpy(d->ammoRgb, d->rgb, sizeof d->rgb);
        d->ammo->render(text, d->rgb, d->ammoCanvas.px);
        d->ammoPanel.upload(d->ammoCanvas);
    }
    d->ammo->place(*in.body, in.weaponStill, in.head, in.headYaw, d->ammoAt);
    d->ammoOn = true;
}

void CombatVr::drawAmmo(const float worldToClip[16]) {
    if (!d->ammoOn) return;
    float mvp[16];
    mul4(worldToClip, d->ammoAt, mvp);
    d->ammoPanel.draw(mvp);
}

void CombatVr::setVatsLook(const float rgb[3], float size, float metres) {
    if (std::memcmp(d->rgb, rgb, sizeof d->rgb) != 0) d->drawn = false;
    std::memcpy(d->rgb, rgb, sizeof d->rgb);
    d->vatsSize = size, d->vatsMetres = metres;
}
void CombatVr::setVatsDistance(float metres) { d->vatsCap = metres; }
bool CombatVr::vatsScreenShown() const {
    return d->world && d->world->vatsClassic && d->world->vatsMode() == 1 && d->vatsIn && !d->vatsHidden;
}
f3::TextPanel CombatVr::vatsPanel() const {
    // Hasta el fondo de la malla: nada de ella debe meterse en una pared
    const float dist = d->vatsMetres * (1 + d->mesh.depth), side = f3::VatsView::kSpan * d->vatsSize * dist;
    return f3::TextPanel::upright(d->vatsStageYaw, side, side, dist, -0.05f * dist);
}

// Lo que cambia al elegir: la malla, al cambiar de blanco; los rótulos, con cada cosa (se pintan en otro hilo)
void CombatVr::updateVatsScreen(const CombatVrInput& in) {
    f3::CombatWorld& w = *d->world;
    if (!w.vatsClassic || !d->vprog) {
        d->vatsIn = false;
        return;
    }
    d->vatsHidden = in.menus;
    if (d->drawing.valid() && d->drawing.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        d->labels.px = d->drawing.get();
        if (d->labels.px.size() == size_t(d->labels.w) * size_t(d->labels.h) * 4) d->labelsPanel.upload(d->labels), d->labelsRef = d->drawingRef;
    }
    const std::array<float, 3> rgb{d->rgb[0], d->rgb[1], d->rgb[2]};
    auto paint = [this, rgb](uint32_t ref) {
        d->drawingRef = ref, d->drawn = true;
        d->drawing = std::async(std::launch::async, [v = d->view, s = d->screen, rgb] {
            std::vector<uint8_t> px;
            v->render(s, rgb.data(), px);
            return px;
        });
    };
    if (!d->view) {
        // Al elegir el modo: se leen ya el menú, las letras y los dibujos, y al entrar no hay que esperar
        d->view = std::make_shared<f3::VatsView>(*d->data);
        d->drawingRef = 0;
        d->drawing = std::async(std::launch::async, [v = d->view, rgb] {
            std::vector<uint8_t> px;
            std::string err;
            if (!v->load(&err)) CLOGI("V.A.T.S.: %s", err.c_str());
            v->render({}, rgb.data(), px);
            return px;
        });
    }
    const auto& ts = w.vatsTargets();
    if (w.vatsMode() != 1 || size_t(w.vatsTargetIndex()) >= ts.size()) {
        d->vatsIn = false;
        return;
    }
    const f3::CombatWorld::VatsTarget& t = ts[size_t(w.vatsTargetIndex())];
    if (!d->vatsIn) {
        d->vatsIn = true, d->drawn = false;
        d->meshRef = d->labelsRef = 0;
        std::memcpy(d->vatsHead, in.head, sizeof d->vatsHead);
        const float turn = wallRay ? f3::vatsSide(wallRay, in.head, in.headYaw, d->vatsMetres, d->vatsSize) : -f3::VatsView::kSide * 3.14159265f / 180;
        d->vatsYaw = in.headYaw + turn, d->vatsStageYaw = in.stageYaw + turn;
    }
    if (d->meshRef != t.ref) {
        d->meshRef = t.ref;
        const bool ok = d->mesh.build(w, t, d->vatsHead);
        d->meshCount = ok ? GLsizei(d->mesh.indices.size()) : 0;
        d->veil = f3::vatsVeil(d->mesh.depth);
        if (ok) {
            glBindVertexArray(d->vvao);
            glBindBuffer(GL_ARRAY_BUFFER, d->vvbo);
            glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(d->mesh.verts.size() * sizeof(f3::VatsVertex)), d->mesh.verts.data(), GL_STATIC_DRAW);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, d->vibo);
            glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(d->mesh.indices.size() * 4), d->mesh.indices.data(), GL_STATIC_DRAW);
            glBindVertexArray(0);
        }
    }
    if (f3::VatsScreen s = f3::VatsScreen::of(w, d->mesh); !(s == d->screen)) d->screen = std::move(s), d->drawn = false;
    if (!d->drawn && !d->drawing.valid()) paint(t.ref);
}

void CombatVr::drawVatsScreen(const float worldToClip[16]) {
    float place[16], mvp[16];
    f3::vatsPlace(d->vatsHead, d->vatsYaw, d->vatsFar(), d->vatsSize, place);
    mul4(worldToClip, place, mvp);
    auto& v = d->verts;
    v.clear();
    for (size_t i = 0; i + 3 < d->veil.size(); i += 4)
        v.push_back({{d->veil[i], d->veil[i + 1], d->veil[i + 2]}, {0, 0, 0, d->veil[i + 3]}, {0, 0}});
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glUseProgram(d->prog);
    glUniformMatrix4fv(d->uMvp, 1, GL_FALSE, mvp);
    glBindVertexArray(d->vao);
    glBindBuffer(GL_ARRAY_BUFFER, d->vbo);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(v.size() * sizeof(Vtx)), v.data(), GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, GLsizei(v.size()));
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    if (d->meshCount) {
        const auto& t = d->world->vatsTargets()[size_t(d->world->vatsTargetIndex())];
        const size_t part = size_t(d->world->vatsPartIndex());
        const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        glUseProgram(d->vprog);
        glUniformMatrix4fv(d->vuMvp, 1, GL_FALSE, mvp);
        glUniform1f(d->vuLimb, part < t.parts.size() ? float(t.parts[part].limb) : -1.0f);
        glUniform1f(d->vuPulse, 0.5f + 0.5f * float(std::sin(std::fmod(now, 1.0) * 6.2831853)));
        glUniform3f(d->vuColor, std::pow(d->rgb[0] / 255, 2.2f), std::pow(d->rgb[1] / 255, 2.2f), std::pow(d->rgb[2] / 255, 2.2f));
        glBindVertexArray(d->vvao);
        glDrawElements(GL_TRIANGLES, d->meshCount, GL_UNSIGNED_INT, nullptr);
    }
    glBindVertexArray(0);
    if (d->labelsRef != d->meshRef) return;  // aún se están pintando los de este blanco
    for (int i = 0; i < 8; ++i) place[i] *= f3::VatsView::kSpan;
    mul4(worldToClip, place, mvp);
    d->labelsPanel.draw(mvp);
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
    g.holster = f3::holsterFit(m), g.hand = f3::handFit(m);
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
    GLuint vs = compile(GL_VERTEX_SHADER, f3x::Stereo::get().vs(kVs).c_str()), fs = compile(GL_FRAGMENT_SHADER, kFs);
    d->prog = glCreateProgram();
    glAttachShader(d->prog, vs);
    glAttachShader(d->prog, fs);
    glLinkProgram(d->prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    d->uMvp = glGetUniformLocation(d->prog, "uMvp"), d->uFlat = glGetUniformLocation(d->prog, "uFlat");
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

    GLuint dvs = compile(GL_VERTEX_SHADER, f3x::Stereo::get().vs(kVs).c_str()), dfs = compile(GL_FRAGMENT_SHADER, kDotFs);
    d->dotProg = glCreateProgram();
    glAttachShader(d->dotProg, dvs);
    glAttachShader(d->dotProg, dfs);
    glLinkProgram(d->dotProg);
    glDeleteShader(dvs);
    glDeleteShader(dfs);
    d->dotMvp = glGetUniformLocation(d->dotProg, "uMvp");

    GLuint mvs = compile(GL_VERTEX_SHADER, f3x::Stereo::get().vs(kModelVs).c_str()), mfs = compile(GL_FRAGMENT_SHADER, kModelFs);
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

    GLuint vvs = compile(GL_VERTEX_SHADER, f3x::Stereo::get().vs(kVatsVs).c_str()), vfs = compile(GL_FRAGMENT_SHADER, kVatsFs);
    d->vprog = glCreateProgram();
    glAttachShader(d->vprog, vvs);
    glAttachShader(d->vprog, vfs);
    glLinkProgram(d->vprog);
    glDeleteShader(vvs);
    glDeleteShader(vfs);
    d->vuMvp = glGetUniformLocation(d->vprog, "uMvp");
    d->vuLimb = glGetUniformLocation(d->vprog, "uLimb");
    d->vuPulse = glGetUniformLocation(d->vprog, "uPulse");
    d->vuColor = glGetUniformLocation(d->vprog, "uColor");
    glGenVertexArrays(1, &d->vvao);
    glGenBuffers(1, &d->vvbo);
    glGenBuffers(1, &d->vibo);
    glBindVertexArray(d->vvao);
    glBindBuffer(GL_ARRAY_BUFFER, d->vvbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, d->vibo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(f3::VatsVertex), reinterpret_cast<void*>(offsetof(f3::VatsVertex, p)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(f3::VatsVertex), reinterpret_cast<void*>(offsetof(f3::VatsVertex, n)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, sizeof(f3::VatsVertex), reinterpret_cast<void*>(offsetof(f3::VatsVertex, limb)));
    glBindVertexArray(0);
    d->labels.w = f3::VatsView::kW, d->labels.h = f3::VatsView::kH;
    d->labelsPanel.init(f3::VatsView::kW, f3::VatsView::kH);
    d->ammoCanvas.resize(f3::AmmoLabel::kW, f3::AmmoLabel::kH);
    d->ammoPanel.init(f3::AmmoLabel::kW, f3::AmmoLabel::kH);
}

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

void CombatVr::setWorn(std::vector<Worn> worn, const f3::CellScene* light, const float head[3], float yaw, float scale) {
    d->worn = std::move(worn);
    d->wornLight = light;
    std::memcpy(d->wornHead, head, sizeof(d->wornHead));
    d->wornYaw = yaw, d->wornScale = scale;
}

void CombatVr::draw(const float worldToClip[16], const float eyeWorld[3]) {
    if (!d->world || !d->prog) return;
    d->loadsThisFrame = 0;
    // Armas de los personajes (en la mano o en la funda): opacas, con la luz de su celda
    if (d->mprog) {
        d->world->heldWeapons(d->held);
        for (const Worn& w : d->worn)
            if (const GpuModel* g = d->model(w.model)) {
                f3::HeldWeapon h;
                h.scene = d->wornLight, h.model = w.model;
                if (w.slot >= 0) f3::holsterPlace(g->holster, w.slot, d->wornHead, d->wornYaw, d->wornScale, h.m);
                else f3::heldPlace(g->hand, w.pos, w.rot, 1, h.m);
                d->held.push_back(std::move(h));
            }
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
            if (f3x::SpaceWarp& warp = f3x::SpaceWarp::get(); warp.recording())  // por su sitio en la lista: casi siempre el mismo
                for (size_t i = 0; i < g->parts.size(); ++i)
                    if (const GpuPart& p = g->parts[i]; !p.blend)
                        warp.addWorld(f3x::warpKey(g, size_t(&h - d->held.data()), int(i)), p.vao, p.count, h.m, nullptr, p.doubleSided, nullptr, p.tex,
                                      p.alphaTest ? p.alphaRef : -1);
        }
        if (any) glEnable(GL_CULL_FACE);
    }
    if (float q[4][3]; d->dotOn && f3::aimDotQuad(d->dot.pos, eyeWorld, q)) {
        Vtx o[6];
        const int order[6] = {0, 1, 2, 0, 2, 3};
        for (int i = 0; i < 6; ++i) {
            const int k = order[i];
            o[i] = Vtx{{q[k][0], q[k][1], q[k][2]}, {1.0f, 0.01f, 0.01f, 1.0f}, {k == 1 || k == 2 ? 1.0f : -1.0f, k >= 2 ? 1.0f : -1.0f}};
        }
        glUseProgram(d->dotProg);
        glUniformMatrix4fv(d->dotMvp, 1, GL_FALSE, worldToClip);
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glBindVertexArray(d->vao);
        glBindBuffer(GL_ARRAY_BUFFER, d->vbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof(o), o, GL_STREAM_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        glBindVertexArray(0);
        glDisable(GL_BLEND);
        glEnable(GL_CULL_FACE);
        glDepthMask(GL_TRUE);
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
    const bool vatsScreen = vatsScreenShown();
    const int vatsMode = d->world->vatsClassic ? 0 : d->world->vatsMode();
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
        drawAmmo(worldToClip);
        if (vatsMode == 1) drawVatsPanel(worldToClip, eyeWorld);
        if (vatsScreen) drawVatsScreen(worldToClip);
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
        glUniform1i(d->uFlat, 1);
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
        glUniform1i(d->uFlat, 0);
        glEnable(GL_DEPTH_TEST);
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glBindVertexArray(0);
    drawAmmo(worldToClip);
    if (vatsMode == 1) drawVatsPanel(worldToClip, eyeWorld);
    if (vatsScreen) drawVatsScreen(worldToClip);
}

// Cartel de V.A.T.S. junto a la parte elegida, mirando al ojo: blanco, partes con su probabilidad (y cuántos
// disparos lleva cada una en la cola), puntos de acción y qué hace cada botón
void CombatVr::drawVatsPanel(const float worldToClip[16], const float eyeWorld[3]) {
    const auto& ts = d->world->vatsTargets();
    const int ti = d->world->vatsTargetIndex(), pi = d->world->vatsPartIndex();
    if (ti >= int(ts.size()) || !d->panel.program) return;
    const auto& t = ts[size_t(ti)];
    char buf[96];
    std::snprintf(buf, sizeof buf, "AP %d/%d", int(d->world->vatsPointsLeft()), int(d->world->maxActionPoints()));
    std::string text = vrtext::plain(t.name) + "\n" + buf + "\n";
    for (size_t k = 0; k < t.parts.size(); ++k) {
        int queued = 0;
        for (const auto& s : d->world->vatsShots()) queued += s.ref == t.ref && s.limb == t.parts[k].limb;
        std::snprintf(buf, sizeof buf, "%s%-12.12s %3d%%%s", int(k) == pi ? ">" : " ", vrtext::plain(t.parts[k].name).c_str(),
                      int(std::lround(t.parts[k].chance * 100)), queued ? (" X" + std::to_string(queued)).c_str() : "");
        text += buf;
        text += "\n";
    }
    text += d->world->vatsShots().empty() ? "TRIGGER: TARGET" : "LEFT TRIGGER: FIRE";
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
