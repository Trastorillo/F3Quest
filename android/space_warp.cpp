#include "log.h"
#include "space_warp.h"
#include "stereo.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sys/system_properties.h>

namespace f3x {

namespace {

#define WLOGI(...) F3LOG(ANDROID_LOG_INFO, __VA_ARGS__)
#define WLOGE(...) F3LOG(ANDROID_LOG_ERROR, __VA_ARGS__)

constexpr int kBones = 192;               // filas de uBones, como en los programas de personajes
constexpr double kJumpMetres = 1.0;       // de un fotograma a otro, más que esto es un salto de sitio
constexpr double kJumpCos = 0.985;        // y más de 10 grados, un giro a golpes
constexpr float kWiden = 0.75f;          // lo que se ensanchan las manos, en puntos de la imagen de movimiento
constexpr float kNewPlace = 150;          // unidades del juego: un objeto que aparece en otro sitio no ha ido hasta allí

// Lo quieto: del punto de la pantalla y su profundidad, dónde estaba en el fotograma anterior
const char* kStillVs = R"(#version 300 es
void main() {
    vec2 p = vec2(float((gl_VertexID & 1) * 4 - 1), float((gl_VertexID & 2) * 2 - 1));
    gl_Position = vec4(p, 0.0, 1.0);
})";
const char* kStillFs = R"(#version 300 es
precision highp float;
precision highp sampler2DArray;
uniform sampler2DArray uDepth;
uniform vec4 uSize;   // la de esta imagen y la del trozo pintado de la escena
uniform ivec3 uFrom;  // dónde empieza ese trozo, y la capa del ojo
uniform mat4 uBack;   // recorte de ahora -> recorte del anterior
uniform int uPair;    // 1: la cercanía de cada muestra, en vez de la profundidad (f3::nearestDepth)
uniform int uInside;     // 1: subido a algo que se mueve; lo que cae en su caja va con él
uniform mat4 uCraft;     // recorte de ahora -> el aparato
uniform mat4 uCraftBack; // recorte de ahora -> recorte del anterior, para lo que va con el aparato
uniform vec3 uLow, uTop;
out vec4 oMotion;
float depthAt(vec2 at) {
    vec2 seen = texelFetch(uDepth, uFrom + ivec3(clamp(at, vec2(0.0), vec2(0.9999)) * uSize.zw, 0), 0).rg;
    return uPair == 1 ? 1.0 - max(seen.x, seen.y) * (2.0 / 1024.0 * 0.999) : seen.r;
}
void main() {
    vec2 at = gl_FragCoord.xy / uSize.xy;
    float d = depthAt(at);
    bool craft = false;
    if (uInside == 1) {
        // Un marco fino de la ventana cae entre dos puntos de esta imagen, cuatro veces más pequeña, y se iría con el paisaje: vale
        // si pasa por aquí o por los lados
        for (int i = 0; i < 9; ++i) {
            vec2 to = at + vec2(float(i % 3 - 1), float(i / 3 - 1)) * 0.5 / uSize.xy;
            float e = depthAt(to);
            vec4 p = uCraft * vec4(vec3(to, e) * 2.0 - 1.0, 1.0);
            p.xyz /= p.w;
            if (e <= d && all(greaterThan(p.xyz, uLow)) && all(lessThan(p.xyz, uTop))) d = e, craft = true;
        }
    }
    vec3 now = vec3(at, d) * 2.0 - 1.0;
    vec4 b = (craft ? uCraftBack : uBack) * vec4(now, 1.0);
    oMotion = vec4(b.w > 0.0 ? now - b.xyz / b.w : vec3(0.0), 1.0);
    gl_FragDepth = d;
})";

// Lo que se mueve: cada vértice, donde está y donde estaba. La piel, como en los programas de los personajes
const char* kMoveVs = R"(#version 300 es
precision highp float;
layout(location=0) in vec4 aPos;
layout(location=1) in vec2 aUv1;
layout(location=2) in vec2 aUv2;
layout(location=4) in vec4 aBone;
layout(location=5) in vec4 aWeight;
layout(std140) uniform Bones { vec4 uBones[192]; vec4 uOld[192]; };
uniform mat4 uNow, uBefore;
uniform int uSkinned, uUv, uFlat;
uniform vec2 uShift;  // para ensanchar el borde: se pinta corrido, con el movimiento de siempre
out vec4 vNow, vBefore;
out vec2 vUv;
void main() {
    vUv = uUv == 1 ? aUv1 : uUv == 2 ? aUv2 : aPos.zw;
    vec4 p = vec4(aPos.xy, uFlat == 1 ? 0.0 : aPos.z, 1.0);
    vec4 a = p, b = p;
    if (uSkinned == 1) {
        float tw = aWeight.x + aWeight.y + aWeight.z + aWeight.w;
        vec4 wt = tw > 0.0 ? aWeight / tw : vec4(1.0, 0.0, 0.0, 0.0);
        a.xyz = b.xyz = vec3(0.0);
        for (int k = 0; k < 4; ++k) {
            int i = int(aBone[k]) * 3;
            a.xyz += wt[k] * vec3(dot(uBones[i], p), dot(uBones[i + 1], p), dot(uBones[i + 2], p));
            b.xyz += wt[k] * vec3(dot(uOld[i], p), dot(uOld[i + 1], p), dot(uOld[i + 2], p));
        }
    }
    vNow = uNow * a;
    vBefore = uBefore * b;
    gl_Position = vec4(vNow.xy + uShift * vNow.w, vNow.zw);
})";
const char* kMoveFs = R"(#version 300 es
precision highp float;
in vec4 vNow, vBefore;
in vec2 vUv;
uniform sampler2D uTex;
uniform float uAlpha;
uniform int uSpread;  // 1: un rótulo. Vale si hay letra en este punto o en los de al lado: las rayas finas caen entre dos centros
out vec4 oMotion;
void main() {
    if (uSpread == 1) {
        vec2 dx = dFdx(vUv) * 0.5, dy = dFdy(vUv) * 0.5;
        float a = 0.0;
        for (int y = -2; y <= 2; ++y)
            for (int x = -2; x <= 2; ++x) a = max(a, textureLod(uTex, vUv + dx * float(x) + dy * float(y), 0.0).a);
        if (a < uAlpha) discard;
    } else if (uAlpha >= 0.0 && texture(uTex, vUv).a < uAlpha) discard;
    oMotion = vec4(vBefore.w > 0.0 ? vNow.xyz / vNow.w - vBefore.xyz / vBefore.w : vec3(0.0), 1.0);
})";

void mul(const double* a, const double* b, double* out) {  // out = a * b
    double r[16];
    for (int c = 0; c < 4; ++c)
        for (int i = 0; i < 4; ++i) {
            double v = 0;
            for (int k = 0; k < 4; ++k) v += a[k * 4 + i] * b[c * 4 + k];
            r[c * 4 + i] = v;
        }
    std::memcpy(out, r, sizeof r);
}
void widen(const float* a, double* out) {
    for (int i = 0; i < 16; ++i) out[i] = double(a[i]);
}
void narrow(const double* a, float* out) {
    for (int i = 0; i < 16; ++i) out[i] = float(a[i]);
}
void mulF(const double* a, const float* b, float* out) {
    double w[16];
    widen(b, w);
    mul(a, w, w);
    narrow(w, out);
}

// Inversa por Gauss-Jordan con pivote. false: no tiene
bool invert(const double* m, double* out) {
    double a[4][8];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 8; ++c) a[r][c] = c < 4 ? m[c * 4 + r] : c - 4 == r ? 1.0 : 0.0;
    for (int c = 0; c < 4; ++c) {
        int p = c;
        for (int r = c + 1; r < 4; ++r)
            if (std::fabs(a[r][c]) > std::fabs(a[p][c])) p = r;
        if (!(std::fabs(a[p][c]) > 1e-30)) return false;
        if (p != c)
            for (int k = 0; k < 8; ++k) std::swap(a[p][k], a[c][k]);
        const double d = a[c][c];
        for (double& v : a[c]) v /= d;
        for (int r = 0; r < 4; ++r) {
            if (r == c) continue;
            const double f = a[r][c];
            for (int k = 0; k < 8; ++k) a[r][k] -= f * a[c][k];
        }
    }
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) out[c * 4 + r] = a[r][c + 4];
    return true;
}

XrPosef poseOf(const double* m) {
    XrPosef p;
    p.position = {float(m[12]), float(m[13]), float(m[14])};
    const double xx = m[0], yy = m[5], zz = m[10];
    double q[4];  // x, y, z, w
    if (const double t = xx + yy + zz; t > 0) {
        const double s = std::sqrt(t + 1) * 2;
        q[3] = s / 4, q[0] = (m[6] - m[9]) / s, q[1] = (m[8] - m[2]) / s, q[2] = (m[1] - m[4]) / s;
    } else if (xx > yy && xx > zz) {
        const double s = std::sqrt(1 + xx - yy - zz) * 2;
        q[3] = (m[6] - m[9]) / s, q[0] = s / 4, q[1] = (m[4] + m[1]) / s, q[2] = (m[8] + m[2]) / s;
    } else if (yy > zz) {
        const double s = std::sqrt(1 + yy - xx - zz) * 2;
        q[3] = (m[8] - m[2]) / s, q[0] = (m[4] + m[1]) / s, q[1] = s / 4, q[2] = (m[9] + m[6]) / s;
    } else {
        const double s = std::sqrt(1 + zz - xx - yy) * 2;
        q[3] = (m[1] - m[4]) / s, q[0] = (m[8] + m[2]) / s, q[1] = (m[9] + m[6]) / s, q[2] = s / 4;
    }
    const double l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    p.orientation = {float(q[0] / l), float(q[1] / l), float(q[2] / l), float(q[3] / l)};
    return p;
}

}  // namespace

SpaceWarp& SpaceWarp::get() {
    static SpaceWarp w;
    return w;
}

GLuint SpaceWarp::program(const char* vs, const char* fs) {
    const GLuint p = glCreateProgram();
    char log[1024] = "";
    for (const auto& [type, src] : {std::pair<GLenum, const char*>{GL_VERTEX_SHADER, vs}, {GL_FRAGMENT_SHADER, fs}}) {
        const GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            glGetShaderInfoLog(s, sizeof log, nullptr, log);
            WLOGE("SpaceWarp, shader: %s", log);
        }
        glAttachShader(p, s);
        glDeleteShader(s);
    }
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (ok) return p;
    glGetProgramInfoLog(p, sizeof log, nullptr, log);
    WLOGE("SpaceWarp, programa: %s", log);
    glDeleteProgram(p);
    return 0;
}

bool SpaceWarp::chain(Chain& c, int64_t format, XrSwapchainUsageFlags usage) {
    XrSwapchainCreateInfo ci{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    ci.usageFlags = usage | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    ci.format = format;
    ci.sampleCount = ci.faceCount = ci.arraySize = ci.mipCount = 1;
    ci.width = uint32_t(width_);
    ci.height = uint32_t(height_);
    if (XR_FAILED(xrCreateSwapchain(session_, &ci, &c.handle))) return false;
    uint32_t n = 0;
    xrEnumerateSwapchainImages(c.handle, 0, &n, nullptr);
    std::vector<XrSwapchainImageOpenGLESKHR> images(n, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR});
    if (XR_FAILED(xrEnumerateSwapchainImages(c.handle, n, &n, reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data())))) return false;
    for (const auto& i : images) c.images.push_back(i.image);
    return !c.images.empty();
}

bool SpaceWarp::init(XrInstance instance, XrSystemId system, XrSession session, const std::vector<int64_t>& formats, int width, int height) {
    *this = SpaceWarp();  // Android puede abrir otra vez el juego en el mismo proceso: lo de la sesión anterior ya no vale
    session_ = session;
    XrSystemSpaceWarpPropertiesFB warp{XR_TYPE_SYSTEM_SPACE_WARP_PROPERTIES_FB};
    XrSystemProperties props{XR_TYPE_SYSTEM_PROPERTIES};
    props.next = &warp;
    if (XR_FAILED(xrGetSystemProperties(instance, system, &props))) return false;
    width_ = int(warp.recommendedMotionVectorImageRectWidth), height_ = int(warp.recommendedMotionVectorImageRectHeight);
    const auto pick = [&](std::initializer_list<int64_t> want) -> int64_t {
        for (int64_t f : want)
            if (std::find(formats.begin(), formats.end(), f) != formats.end()) return f;
        return 0;
    };
    const int64_t color = pick({GL_RGBA16F}), depth = pick({GL_DEPTH_COMPONENT24, GL_DEPTH24_STENCIL8, GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT16});
    bool ok = width_ > 0 && height_ > 0 && color && depth;
    for (Eye& e : eyes_)
        ok = ok && chain(e.motion, color, XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT) &&
             chain(e.depth, depth, XR_SWAPCHAIN_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    ok = ok && (stillProg_ = program(kStillVs, kStillFs)) && (moveProg_ = program(kMoveVs, kMoveFs));
    if (!ok) {
        WLOGI("SpaceWarp: no disponible (%dx%d, formatos 0x%x y 0x%x)", width_, height_, unsigned(color), unsigned(depth));
        return false;
    }
    uBack_ = glGetUniformLocation(stillProg_, "uBack"), uSize_ = glGetUniformLocation(stillProg_, "uSize"), uFrom_ = glGetUniformLocation(stillProg_, "uFrom");
    uPair_ = glGetUniformLocation(stillProg_, "uPair");
    uInside_ = glGetUniformLocation(stillProg_, "uInside"), uCraft_ = glGetUniformLocation(stillProg_, "uCraft"), uCraftBack_ = glGetUniformLocation(stillProg_, "uCraftBack");
    uLow_ = glGetUniformLocation(stillProg_, "uLow"), uTop_ = glGetUniformLocation(stillProg_, "uTop");
    uNow_ = glGetUniformLocation(moveProg_, "uNow"), uBefore_ = glGetUniformLocation(moveProg_, "uBefore");
    uSkinned_ = glGetUniformLocation(moveProg_, "uSkinned"), uUv_ = glGetUniformLocation(moveProg_, "uUv");
    uAlpha_ = glGetUniformLocation(moveProg_, "uAlpha"), uFlat_ = glGetUniformLocation(moveProg_, "uFlat");
    uShift_ = glGetUniformLocation(moveProg_, "uShift"), uSpread_ = glGetUniformLocation(moveProg_, "uSpread");
    glUniformBlockBinding(moveProg_, glGetUniformBlockIndex(moveProg_, "Bones"), 1);  // el 0 es de stereo.h
    glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &align_);
    glGenFramebuffers(1, &fbo_);
    glGenVertexArrays(1, &empty_);
    glGenBuffers(1, &ubo_);
    WLOGI("SpaceWarp: disponible, movimiento a %dx%d (la escena, a %dx%d)", width_, height_, width, height);
    return ready_ = true;
}

void SpaceWarp::frame(bool on, const float worldToStage[16]) {
    before_ = on_ && eyes_[0].drawn && eyes_[1].drawn;
    on_ = on && ready_;
    eye_ = -1, riding_ = inside_ = false;
    if (!on_) {
        if (!items_.empty() || !rigid_.empty() || !labels_.empty()) items_.clear(), rigid_.clear(), labels_.clear();
        return;
    }
    if (++frame_ % 512 == 0) forget();
    std::memcpy(prevStage_, stage_, sizeof stage_);
    widen(worldToStage, stage_);
    double back[16];
    if (!before_ || !invert(stage_, back)) std::memcpy(prevStage_, stage_, sizeof stage_), before_ = false;
    if (before_) mul(prevStage_, back, delta_);
    else for (int i = 0; i < 16; ++i) delta_[i] = i % 5 == 0;
    for (Eye& e : eyes_) e.drawn = false;
}

void SpaceWarp::ride(const float craft[16], const float lo[3], const float hi[3]) {
    if (!on_) return;
    if (rode_ != frame_ - 1) {
        char v[PROP_VALUE_MAX] = "";
        mode_ = __system_property_get("debug.f3q.warp", v) > 0 ? std::atoi(v) : 0;
        WLOGI("SpaceWarp: subido a un aparato, de (%.0f %.0f %.0f) a (%.0f %.0f %.0f), modo %d", double(lo[0]), double(lo[1]), double(lo[2]), double(hi[0]), double(hi[1]), double(hi[2]), mode_);
    }
    std::memcpy(prevCraft_, craft_, sizeof craft_);
    widen(craft, craft_);
    riding_ = true, inside_ = before_ && rode_ == frame_ - 1;
    rode_ = frame_;
    std::memcpy(box_[0], lo, sizeof box_[0]), std::memcpy(box_[1], hi, sizeof box_[1]);
}

// Lo que hace mucho que no se pinta
void SpaceWarp::forget() {
    for (auto* m : {&items_, &rigid_})
        for (auto i = m->begin(); i != m->end();) i = frame_ - i->second.frame > 200 ? m->erase(i) : std::next(i);
    for (auto i = labels_.begin(); i != labels_.end();) i = frame_ - i->second.frame[0] > 200 ? labels_.erase(i) : std::next(i);
}

void SpaceWarp::place(int eye, const float projection[16], const float view[16], float nearZ, float farZ) {
    if (!on_) return;
    Eye& e = eyes_[eye];
    e.nearZ = nearZ, e.farZ = farZ;
    std::memcpy(e.prevClip, e.clip, sizeof e.clip);
    double p[16], v[16];
    widen(projection, p), widen(view, v);
    mul(p, v, e.clip);
    mul(e.clip, stage_, e.world);
    if (!before_) std::memcpy(e.prevClip, e.clip, sizeof e.clip);
    mul(e.prevClip, prevStage_, e.prevWorld);
}

void SpaceWarp::begin(int eye, bool both) {
    if (!on_) return;
    eye_ = eye, both_ = both;
    draws_.clear();
}

const float* SpaceWarp::moved(uint64_t key, const float model[16]) {
    Item& r = rigid_[key];
    if (r.frame != frame_) {
        // De un fotograma al siguiente; si no estaba, no se sabe
        r.known = r.frame == frame_ - 1 && std::memcmp(r.now, model, sizeof r.now) != 0;
        r.frame = frame_;
        std::memcpy(r.before, r.now, sizeof r.now);
        std::memcpy(r.now, model, sizeof r.now);
    }
    return r.known ? r.before : nullptr;
}

void SpaceWarp::addWorld(uint64_t key, GLuint vao, GLsizei count, const float model[16], const std::vector<float>* bones, bool doubleSided,
                         const float* was, GLuint tex, float alphaRef, bool wide) {
    if (!recording()) return;
    Item& r = items_[key];
    if (r.frame != frame_) {  // el segundo ojo pinta lo mismo
        r.known = r.frame == frame_ - 1;
        r.frame = frame_;
        std::memcpy(r.before, r.now, sizeof r.now);
        std::memcpy(r.now, model, sizeof r.now);
        r.bonesBefore.swap(r.bones);
        if (bones) r.bones = *bones;
        else r.bones.clear();
        if (!r.known && was) std::memcpy(r.before, was, sizeof r.before), r.known = true;  // estaba quieto hasta ahora
        const float dx = r.now[12] - r.before[12], dy = r.now[13] - r.before[13], dz = r.now[14] - r.before[14];
        if (!r.known || dx * dx + dy * dy + dz * dz > kNewPlace * kNewPlace || r.bones.size() != r.bonesBefore.size())
            std::memcpy(r.before, r.now, sizeof r.now), r.bonesBefore = r.bones;
    }
    Draw d;
    d.item = &r;
    d.vao = vao, d.count = count, d.doubleSided = doubleSided, d.wide = wide, d.tex = tex, d.alphaRef = tex ? alphaRef : -1;
    draws_.push_back(d);
}

void SpaceWarp::addLabel(uint64_t key, GLuint vao, GLsizei count, const float mvp[16], GLuint tex, Uv uv) {
    if (!recording()) return;
    Label& l = labels_[key];
    for (int e = eye_; e <= (both_ ? 1 : eye_); ++e) {
        l.known[e] = l.frame[e] == frame_ - 1;
        l.frame[e] = frame_;
        std::memcpy(l.before[e], l.now[e], sizeof l.now[e]);
        if (e != eye_) Stereo::get().right(mvp, l.now[e]);
        else std::memcpy(l.now[e], mvp, sizeof l.now[e]);
        if (!l.known[e]) std::memcpy(l.before[e], l.now[e], sizeof l.now[e]);
    }
    Draw d;
    d.label = &l;
    d.vao = vao, d.count = count, d.doubleSided = true, d.tex = tex, d.alphaRef = 0.3f, d.uv = int(uv);
    draws_.push_back(d);
}

int SpaceWarp::acquire(Chain& c) {
    uint32_t i = 0;
    XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    if (XR_FAILED(xrAcquireSwapchainImage(c.handle, &ai, &i))) return -1;
    XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = XR_INFINITE_DURATION;
    xrWaitSwapchainImage(c.handle, &wi);
    return i < c.images.size() ? int(i) : -1;
}

void SpaceWarp::still(const Eye& e, int eye) {
    double inv[16], back[16];
    float m[16];
    if (!invert(e.clip, inv)) return;
    mul(delta_, inv, back);
    mul(e.prevClip, back, back);
    narrow(back, m);
    glUseProgram(stillProg_);
    glUniformMatrix4fv(uBack_, 1, GL_FALSE, m);
    glUniform4f(uSize_, float(width_), float(height_), float(rect_[2]), float(rect_[3]));
    glUniform3i(uFrom_, rect_[0], rect_[1], eye);
    glUniform1i(uPair_, Stereo::get().depthPair() ? 1 : 0);
    double toCraft[16], home[16];
    const bool in = inside_ && !(mode_ & 2) && invert(e.world, inv) && invert(craft_, home);
    if (in) {
        mul(home, inv, toCraft);
        narrow(toCraft, m);
        glUniformMatrix4fv(uCraft_, 1, GL_FALSE, m);
        mul(prevCraft_, toCraft, back);
        mul(e.prevWorld, back, back);
        narrow(back, m);
        glUniformMatrix4fv(uCraftBack_, 1, GL_FALSE, m);
        glUniform3fv(uLow_, 1, box_[0]), glUniform3fv(uTop_, 1, box_[1]);
    }
    glUniform1i(uInside_, in ? 1 : 0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, sceneDepth_);
    glDepthFunc(GL_ALWAYS);
    glDisable(GL_CULL_FACE);
    glBindVertexArray(empty_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
}

void SpaceWarp::moving(const Eye& e, int eye) {
    if (draws_.empty()) return;
    // Los huesos de todos, de una vez: los de ahora y los de antes de cada forma, seguidos
    const size_t block = size_t(kBones) * 4 * 2, step = (block * 4 + size_t(align_) - 1) / size_t(align_) * size_t(align_) / 4;
    size_t skinned = 0;
    for (const Draw& d : draws_) skinned += d.item && !d.item->bones.empty();
    bones_.assign(std::max<size_t>(skinned, 1) * step, 0.0f);
    size_t at = 0;
    for (const Draw& d : draws_) {
        if (!d.item || d.item->bones.empty()) continue;
        const size_t n = std::min(d.item->bones.size(), size_t(kBones) * 4);
        std::memcpy(&bones_[at * step], d.item->bones.data(), n * 4);
        std::memcpy(&bones_[at * step + size_t(kBones) * 4], d.item->bonesBefore.data(), n * 4);
        ++at;
    }
    glBindBuffer(GL_UNIFORM_BUFFER, ubo_);
    glBufferData(GL_UNIFORM_BUFFER, GLsizeiptr(bones_.size() * 4), bones_.data(), GL_STREAM_DRAW);
    glBindBufferRange(GL_UNIFORM_BUFFER, 1, ubo_, 0, GLsizeiptr(block * 4));
    glUseProgram(moveProg_);
    glEnable(GL_POLYGON_OFFSET_FILL);
    // Su profundidad ya está puesta, sacada de la imagen grande: un poco por delante, para que no se quede en la duda
    glPolygonOffset(-2, -16);
    at = 0;
    for (const Draw& d : draws_) {
        float now[16], before[16];
        if (d.item) {
            mulF(e.world, d.item->now, now);
            mulF(e.prevWorld, d.item->before, before);
        } else {
            std::memcpy(now, d.label->now[eye], sizeof now);
            std::memcpy(before, d.label->before[eye], sizeof before);
        }
        glUniformMatrix4fv(uNow_, 1, GL_FALSE, now);
        glUniformMatrix4fv(uBefore_, 1, GL_FALSE, before);
        const bool skin = d.item && !d.item->bones.empty();
        if (skin) glBindBufferRange(GL_UNIFORM_BUFFER, 1, ubo_, GLintptr(at++ * step * 4), GLsizeiptr(block * 4));
        glUniform1i(uSkinned_, skin ? 1 : 0);
        glUniform1i(uUv_, d.uv);
        glUniform1i(uFlat_, d.uv == int(Uv::kPosZw) ? 1 : 0);
        glUniform1f(uAlpha_, d.alphaRef);
        glUniform1i(uSpread_, d.label ? 1 : 0);
        glBindTexture(GL_TEXTURE_2D, d.tex);
        glDepthFunc(d.item ? GL_LEQUAL : GL_ALWAYS);
        if (d.doubleSided) glDisable(GL_CULL_FACE);
        else glEnable(GL_CULL_FACE);
        glBindVertexArray(d.vao);
        // Lo ensanchado, corrido hacia las cuatro esquinas y al final en su sitio
        for (int i = d.wide ? 0 : 4; i < 5; ++i) {
            const float s = i < 4 ? kWiden * 2 : 0;  // la pantalla mide 2 de lado
            glUniform2f(uShift_, (i & 1 ? s : -s) / float(width_), (i & 2 ? s : -s) / float(height_));
            if (d.item) glDrawElements(GL_TRIANGLES, d.count, GL_UNSIGNED_SHORT, nullptr);
            else glDrawArrays(GL_TRIANGLES, 0, d.count);
        }
    }
    glDisable(GL_POLYGON_OFFSET_FILL);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
}

void SpaceWarp::end(GLuint depth, int x, int y, int w, int h) {
    if (!recording()) return;
    const int first = eye_, last = both_ ? 1 : eye_;
    eye_ = -1;
    sceneDepth_ = depth;
    rect_[0] = x, rect_[1] = y, rect_[2] = w, rect_[3] = h;
    for (int e = first; e <= last; ++e) write(e);
}

void SpaceWarp::write(int eye) {
    Eye& e = eyes_[eye];
    const int motion = acquire(e.motion), depth = acquire(e.depth);
    if (motion >= 0 && depth >= 0) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, e.motion.images[size_t(motion)], 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, e.depth.images[size_t(depth)], 0);
        if (const GLenum s = glCheckFramebufferStatus(GL_FRAMEBUFFER); s != GL_FRAMEBUFFER_COMPLETE) {
            WLOGE("SpaceWarp: no se puede pintar el movimiento (0x%x), se apaga", s);
            ready_ = false;
        } else {
            glViewport(0, 0, width_, height_);
            glDisable(GL_BLEND);
            glDepthMask(GL_TRUE);
            glEnable(GL_DEPTH_TEST);
            glFrontFace(GL_CCW);
            glCullFace(GL_BACK);
            glClearColor(0, 0, 0, 0);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glActiveTexture(GL_TEXTURE0);
            still(e, eye);
            moving(e, eye);
            glDepthFunc(GL_LESS);
            glDisable(GL_CULL_FACE);
            glBindTexture(GL_TEXTURE_2D, 0);
            glBindVertexArray(0);
            glUseProgram(0);
            e.drawn = true;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    if (motion >= 0) xrReleaseSwapchainImage(e.motion.handle, &ri);
    if (depth >= 0) xrReleaseSwapchainImage(e.depth.handle, &ri);
}

void SpaceWarp::attach(XrCompositionLayerProjectionView views[2]) {
    if (!on_ || !ready_ || !eyes_[0].drawn || !eyes_[1].drawn) return;
    // Un salto de sitio o un giro a golpes: de ahí no se puede sacar el fotograma de en medio
    const XrVector3f& h = views[0].pose.position;
    double d2 = 0;
    for (int i = 0; i < 3; ++i) {
        const double v = delta_[i] * double(h.x) + delta_[4 + i] * double(h.y) + delta_[8 + i] * double(h.z) + delta_[12 + i] - double(i == 0 ? h.x : i == 1 ? h.y : h.z);
        d2 += v * v;
    }
    const double cosTurn = (delta_[0] + delta_[5] + delta_[10] - 1) / 2;
    const bool skip = !before_ || d2 > kJumpMetres * kJumpMetres || cosTurn < kJumpCos;
    for (int i = 0; i < 2; ++i) {
        Eye& e = eyes_[i];
        XrCompositionLayerSpaceWarpInfoFB& w = info_[i];
        w = {XR_TYPE_COMPOSITION_LAYER_SPACE_WARP_INFO_FB};
        if (skip) w.layerFlags = XR_COMPOSITION_LAYER_SPACE_WARP_INFO_FRAME_SKIP_BIT_FB;
        w.motionVectorSubImage.swapchain = e.motion.handle;
        w.depthSubImage.swapchain = e.depth.handle;
        w.motionVectorSubImage.imageRect = w.depthSubImage.imageRect = {{0, 0}, {width_, height_}};
        // Subido, el mundo es lo que se mueve y no la capa: lo que tiene a medio metro va con él, y con medio metro de avance por
        // fotograma las gafas lo deformaban. El movimiento del paisaje ya va entero, punto por punto, en la imagen
        w.appSpaceDeltaPose = poseOf(delta_);
        if (riding_ && !(mode_ & 1)) w.appSpaceDeltaPose = {{0, 0, 0, 1}, {0, 0, 0}};
        w.minDepth = 0, w.maxDepth = 1;
        w.nearZ = e.nearZ, w.farZ = e.farZ;
        w.next = views[i].next;
        views[i].next = &info_[i];
    }
}

}  // namespace f3x
