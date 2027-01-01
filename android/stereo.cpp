#include "stereo.h"

#include <EGL/egl.h>
#include <GLES2/gl2ext.h>

#include <algorithm>
#include <cstring>

#include "log.h"
#include "world/stereo_math.h"

namespace f3x {
namespace {

using TextureMultiview = void (*)(GLenum, GLenum, GLuint, GLint, GLint, GLsizei);
using TextureMultisampleMultiview = void (*)(GLenum, GLenum, GLuint, GLint, GLsizei, GLint, GLsizei);
TextureMultiview textureMultiview = nullptr;
TextureMultisampleMultiview textureMultisampleMultiview = nullptr;

bool has(const char* name) {
    GLint n = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (GLint i = 0; i < n; ++i)
        if (const auto* s = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, GLuint(i))); s && !std::strcmp(s, name)) return true;
    return false;
}

struct Block {  // std140, como en vs()
    float fix[2][16];
    float at[2][4];   // del ojo izquierdo a cada uno, en el mundo del juego
    float fov[2][4];  // tangentes: izquierda, abajo, derecha, arriba
    float distant[4];  // lo lejano: cuánta diferencia entre ojos, y si se ve en el derecho
};

}  // namespace

Stereo& Stereo::get() {
    static Stereo s;
    return s;
}

void Stereo::init(bool wanted, GLuint color, int width, int height) {
    *this = Stereo();  // Android puede abrir otra vez el juego en el mismo proceso
    glGenFramebuffers(1, &fbo_);
    glGenBuffers(1, &ubo_);
    glGenTextures(1, &depth_);
    glBindTexture(GL_TEXTURE_2D_ARRAY, depth_);
    glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_DEPTH_COMPONENT24, width, height, 2);
    for (GLenum p : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D_ARRAY, p, GL_NEAREST);
    for (GLenum p : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D_ARRAY, p, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);

    textureMultiview = reinterpret_cast<TextureMultiview>(eglGetProcAddress("glFramebufferTextureMultiviewOVR"));
    textureMultisampleMultiview = reinterpret_cast<TextureMultisampleMultiview>(eglGetProcAddress("glFramebufferTextureMultisampleMultiviewOVR"));
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    on_ = wanted && has("GL_OVR_multiview2") && textureMultiview;
    on_ = on_ && attach(color, 1);
    if (on_ && has("GL_OVR_multiview_multisampled_render_to_texture") && textureMultisampleMultiview) {
        GLint most = 1;
        glGetIntegerv(GL_MAX_SAMPLES, &most);
        for (int s : {2, 4})
            if (s <= most && attach(color, s)) maxSamples_ = s;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    while (glGetError() != GL_NO_ERROR) {}
    F3LOG(ANDROID_LOG_INFO, "ojos: %s; suavizado hasta %dx%s", on_ ? "los dos a la vez" : wanted ? "uno detrás de otro (sin multivista)" : "uno detrás de otro (compatibilidad)",
          maxSamples_, " (antes de elegir perfil)");
}

bool Stereo::enableMultiviewDepth(GLuint color, int width, int height) {
    if (!on_ || maxSamples_ < 2 || !has("GL_ARM_shader_framebuffer_fetch_depth_stencil") ||
        !has("GL_EXT_multisampled_render_to_texture2")) return false;
    glGenFramebuffers(1, &mvFbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, mvFbo_);
    const bool ready = attach(color, 2) && mvDepth_.init(width, height, textureMultisampleMultiview);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!ready) {
        glDeleteFramebuffers(1, &mvFbo_);
        mvFbo_ = 0;
        return false;
    }
    maxSamples_ = 2;
    F3LOG(ANDROID_LOG_INFO, "ojos: los dos a la vez, MSAA 2x y profundidad de la muestra más cercana para SpaceWarp");
    return true;
}

bool Stereo::fits(GLuint color) {
    if (!multiviewDepth()) return false;
    glBindFramebuffer(GL_FRAMEBUFFER, mvFbo_);
    const bool whole = attach(color, maxSamples_);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return whole;
}

bool Stereo::enableEyeResolve(int width, int height, GLenum format) {
    if (on_ || !resolve_.init(width, height, format)) {
        F3LOG(ANDROID_LOG_ERROR, "ojos: Performance no disponible, se mantiene una muestra");
        return false;
    }
    maxSamples_ = resolve_.samples();
    F3LOG(ANDROID_LOG_INFO, "ojos: Performance, MSAA %dx por ojo y copia de profundidad para SpaceWarp", maxSamples_);
    return true;
}

bool Stereo::attach(GLuint color, int samples) {
    for (const auto& [where, tex] : {std::pair<GLenum, GLuint>{GL_COLOR_ATTACHMENT0, color}, {GL_DEPTH_ATTACHMENT, depth_}}) {
        if (samples > 1) textureMultisampleMultiview(GL_FRAMEBUFFER, where, tex, 0, samples, 0, 2);
        else textureMultiview(GL_FRAMEBUFFER, where, tex, 0, 0, 2);
    }
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

void Stereo::bind(GLuint color, int eye, int samples) {
    glBindFramebuffer(GL_FRAMEBUFFER, multiviewDepth() ? mvFbo_ : fbo_);
    bool ok;
    if (on_) {
        if (multiviewDepth()) mvDepth_.begin();
        ok = attach(color, std::clamp(samples, 1, maxSamples_));
    } else {
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, color, 0, eye);
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, depth_, 0, eye);
        ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
    resolving_ = ok && explicitResolve() && samples > 1;
    if (resolving_) resolve_.begin();
    if (!ok && bad_++ == 0) F3LOG(ANDROID_LOG_ERROR, "ojos: no se puede pintar en la imagen (suavizado %dx)", samples);
}

void Stereo::cleared() {
    if (on_ && multiviewDepth()) mvDepth_.cleared();
}

void Stereo::finish(bool keepDepth) {
    if (resolving_) {
        const GLenum err = resolve_.finish(fbo_, keepDepth);
        if (err != GL_NO_ERROR) {
            F3LOG(ANDROID_LOG_ERROR, "ojos: error GL 0x%x, se desactiva MSAA por ojo", unsigned(err));
            resolveFailed_ = true;
            maxSamples_ = 1;
        }
        return;
    }
    const bool both = multiviewDepth(), copied = both && keepDepth;
    if (copied) {
        const GLenum err = mvDepth_.capture();
        if (err != GL_NO_ERROR) {
            F3LOG(ANDROID_LOG_ERROR, "ojos: error 0x%x al copiar profundidad en multivista, se desactiva MSAA", unsigned(err));
            resolveFailed_ = true;
            maxSamples_ = 1;
        }
        keepDepth = false;
    }
    if (both) {
        mvDepth_.done();
        const GLenum copy = GL_COLOR_ATTACHMENT1;  // sin SpaceWarp nadie la lee
        if (!copied) glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &copy);
    }
    const GLenum depth = GL_DEPTH_ATTACHMENT;
    if (!keepDepth) glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &depth);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Stereo::frame(const float projection[2][16], const float view[2][16], const float at[2][3]) {
    Block b;
    for (int e = 0; e < 2; ++e) {
        f3::eyeToEye(projection[0], view[0], projection[e], view[e], fix_[e]);
        for (int i = 0; i < 16; ++i) b.fix[e][i] = float(fix_[e][i]);
        for (int k = 0; k < 3; ++k) b.at[e][k] = at[e][k] - at[0][k];
        b.at[e][3] = 0;
        const float* p = projection[e];
        b.fov[e][0] = (p[8] - 1) / p[0], b.fov[e][2] = (p[8] + 1) / p[0];
        b.fov[e][1] = (p[9] - 1) / p[5], b.fov[e][3] = (p[9] + 1) / p[5];
    }
    b.distant[0] = flat_ ? 0.0f : 1.0f, b.distant[1] = oneEye_ ? 0.0f : 1.0f, b.distant[2] = b.distant[3] = 0;
    if (!on_) return;
    glBindBuffer(GL_UNIFORM_BUFFER, ubo_);
    glBufferData(GL_UNIFORM_BUFFER, sizeof b, &b, GL_STREAM_DRAW);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, ubo_);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
}

void Stereo::right(const float left[16], float out[16]) const { f3::eyeMatrix(fix_[1], left, out); }

EyesFrustum Stereo::frustum(const float left[16]) const {
    float r[16];
    if (on_) right(left, r);
    return {Frustum(left), Frustum(on_ ? r : left), on_};
}

std::string Stereo::vs(const std::string& src) const {
    static const char* const kOne = "#define TO_EYE(p) (p)\n#define EYE_OF(e) (e)\n#define FOV_OF(f) (f)\n#define FAR_EYE(p) (p)\n#define SKY_EYE(p) (p)\n";
    static const char* const kBoth =
        "#extension GL_OVR_multiview2 : require\n"
        "layout(num_views = 2) in;\n"
        "layout(std140) uniform Stereo { highp mat4 uStereoFix[2]; highp vec4 uStereoAt[2]; highp vec4 uStereoFov[2]; highp vec4 uStereoFar; };\n"
        "highp vec4 stereoEye(highp vec4 p) { return uStereoFix[gl_ViewID_OVR] * vec4(p.xy, 1.0, p.w); }\n"
        "highp vec4 stereoShown(highp vec4 p) { return gl_ViewID_OVR > 0u && uStereoFar.y < 0.5 ? vec4(2.0, 2.0, 2.0, 1.0) : p; }\n"
        "highp vec4 stereoFar(highp vec4 p) {\n"
        "    highp vec4 q = stereoEye(p);\n"
        "    q.xy -= uStereoFix[gl_ViewID_OVR][2].xy * (1.0 - uStereoFar.x);\n"
        "    return stereoShown(q);\n"
        "}\n"
        "#define TO_EYE(p) stereoEye(p)\n"
        "#define FAR_EYE(p) stereoFar(p)\n"
        "#define SKY_EYE(p) stereoShown(stereoEye(p))\n"
        "#define EYE_OF(e) ((e) + uStereoAt[gl_ViewID_OVR].xyz)\n"
        "#define FOV_OF(f) uStereoFov[gl_ViewID_OVR]\n";
    const size_t line = src.find('\n') + 1;  // tras #version
    return src.substr(0, line) + (on_ ? kBoth : kOne) + src.substr(line);
}

}  // namespace f3x
