#include "log.h"
#include "video_vr.h"
#include "stereo.h"


#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#include "audio/decode.h"
#include "audio_android.h"
#include "bink_video.h"

#define VLOGI(...) F3LOG(ANDROID_LOG_INFO, __VA_ARGS__)
#define VLOGE(...) F3LOG(ANDROID_LOG_ERROR, __VA_ARGS__)

namespace {

double nowSeconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// El sonido del vídeo, como si fuera música: mientras se decodifica, silencio en vez de "se acabó"
class VideoSound : public f3::audio::Stream {
public:
    explicit VideoSound(std::shared_ptr<f3v::BinkVideo> v) : v_(std::move(v)) {}
    int rate() const override { return v_->audioRate(); }
    int channels() const override { return v_->audioChannels(); }
    size_t read(int16_t* out, size_t frames) override {
        size_t n = v_->readAudio(out, frames);
        if (n < frames && !v_->decodingDone()) {
            std::fill(out + n * size_t(channels()), out + frames * size_t(channels()), int16_t(0));
            n = frames;
        }
        return n;
    }

private:
    std::shared_ptr<f3v::BinkVideo> v_;
};

GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        VLOGE("vídeo: shader: %s", log);
    }
    return s;
}

const char* kVs = R"(#version 300 es
uniform mat4 uMvp;
out vec2 vUv;
void main() {
    vec2 p = vec2(float(gl_VertexID & 1), float((gl_VertexID >> 1) & 1));
    vUv = vec2(p.x, 1.0 - p.y);
    gl_Position = TO_EYE(uMvp * vec4(p * 2.0 - 1.0, 0.0, 1.0));
}
)";
// YUV de los vídeos (BT.601, rango de estudio) a RGB
const char* kFs = R"(#version 300 es
precision mediump float;
uniform sampler2D uY, uU, uV;
in vec2 vUv;
out vec4 o;
void main() {
    float y = (texture(uY, vUv).r - 0.0625) * 1.164;
    float u = texture(uU, vUv).r - 0.5, v = texture(uV, vUv).r - 0.5;
    o = vec4(clamp(vec3(y + 1.596 * v, y - 0.392 * u - 0.813 * v, y + 2.017 * u), 0.0, 1.0), 1.0);
}
)";

}  // namespace

VideoVr::VideoVr() = default;
VideoVr::~VideoVr() { finish(); }

bool VideoVr::start(int fd, std::function<void()> done) {
    finish();
    auto v = std::make_shared<f3v::BinkVideo>();
    std::string err;
    if (!v->open(fd, &err)) {
        VLOGE("vídeo: %s", err.c_str());
        return false;
    }
    VLOGI("vídeo: %dx%d, %.1f s, sonido %d Hz x%d", v->width(), v->height(), v->duration(), v->audioRate(), v->audioChannels());
    video_ = v;
    done_ = std::move(done);
    start_ = -1;
    skipLatched_ = true;
    anchored_ = false;
    hasFrame_ = false;
    return true;
}

void VideoVr::finish() {
    if (!video_) return;
    f3a::videoSound(nullptr);
    video_->close();
    video_.reset();
    auto d = std::move(done_);
    done_ = nullptr;
    if (d) d();
}

void VideoVr::upload(const f3v::Frame& f) {
    if (!prog_) {
        GLuint vs = compileShader(GL_VERTEX_SHADER, f3x::Stereo::get().vs(kVs).c_str()), fs = compileShader(GL_FRAGMENT_SHADER, kFs);
        prog_ = glCreateProgram();
        glAttachShader(prog_, vs);
        glAttachShader(prog_, fs);
        glLinkProgram(prog_);
        glDeleteShader(vs);
        glDeleteShader(fs);
        uMvp_ = glGetUniformLocation(prog_, "uMvp");
        glUseProgram(prog_);
        glUniform1i(glGetUniformLocation(prog_, "uY"), 0);
        glUniform1i(glGetUniformLocation(prog_, "uU"), 1);
        glUniform1i(glGetUniformLocation(prog_, "uV"), 2);
        glGenVertexArrays(1, &vao_);
        glGenTextures(3, tex_);
    }
    const int w[3] = {f.width, (f.width + 1) / 2, (f.width + 1) / 2};
    const int h[3] = {f.height, (f.height + 1) / 2, (f.height + 1) / 2};
    const std::vector<uint8_t>* p[3] = {&f.y, &f.u, &f.v};
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (int i = 0; i < 3; ++i) {
        glBindTexture(GL_TEXTURE_2D, tex_[i]);
        if (f.width == texW_ && f.height == texH_) {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w[i], h[i], GL_RED, GL_UNSIGNED_BYTE, p[i]->data());
            continue;
        }
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, w[i], h[i], 0, GL_RED, GL_UNSIGNED_BYTE, p[i]->data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    texW_ = f.width;
    texH_ = f.height;
    hasFrame_ = true;
}

void VideoVr::update(const XrPosef& head, bool skip) {
    if (!video_) return;
    if (!anchored_) {
        // La pantalla, delante de donde se mira al empezar, a la altura de los ojos
        const XrQuaternionf& q = head.orientation;
        const float fx = -2 * (q.x * q.z + q.w * q.y), fz = -(1 - 2 * (q.x * q.x + q.y * q.y));
        yaw_ = std::atan2(-fx, -fz);
        anchor_[0] = head.position.x;
        anchor_[1] = head.position.y;
        anchor_[2] = head.position.z;
        anchored_ = true;
    }
    const double now = nowSeconds();
    f3v::Frame f;
    if (start_ < 0) {
        // Empieza cuando ya hay imagen, y el sonido a la vez
        if (!video_->frameAt(0, f) && !video_->finished()) return;
        start_ = now;
        if (video_->audioRate() > 0) f3a::videoSound(std::make_unique<VideoSound>(video_));
        if (!f.y.empty()) upload(f);
    }
    const bool skipNow = skip && !skipLatched_ && now - start_ > 1.0;
    skipLatched_ = skip;
    if (skipNow || video_->finished()) {
        VLOGI("vídeo: %s", skipNow ? "saltado" : "acabado");
        finish();
        return;
    }
    if (video_->frameAt(now - start_, f) && !f.y.empty()) upload(f);
}

void VideoVr::draw(const float eyeVp[16]) {
    if (!video_ || !hasFrame_ || !prog_) return;
    // Pantalla de 3,2 m de ancho a 3 m (como una sala de cine), con la proporción del vídeo
    const float dist = 3.0f, width = 3.2f, height = width * float(texH_) / float(std::max(1, texW_));
    const float fx = -std::sin(yaw_), fz = -std::cos(yaw_), rx = -fz, rz = fx;
    const float c[3] = {anchor_[0] + fx * dist, anchor_[1], anchor_[2] + fz * dist};
    const float model[16] = {rx * width * 0.5f, 0, rz * width * 0.5f, 0, 0, height * 0.5f, 0, 0, -fx, 0, -fz, 0, c[0], c[1], c[2], 1};
    float mvp[16];
    for (int col = 0; col < 4; ++col)
        for (int r = 0; r < 4; ++r) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += eyeVp[k * 4 + r] * model[col * 4 + k];
            mvp[col * 4 + r] = s;
        }
    glUseProgram(prog_);
    glUniformMatrix4fv(uMvp_, 1, GL_FALSE, mvp);
    for (int i = 0; i < 3; ++i) {
        glActiveTexture(GLenum(GL_TEXTURE0 + i));
        glBindTexture(GL_TEXTURE_2D, tex_[i]);
    }
    glActiveTexture(GL_TEXTURE0);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
    glEnable(GL_DEPTH_TEST);
}
