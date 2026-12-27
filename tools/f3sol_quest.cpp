// Prueba EGL sin ventana para Quest: el mapa de las sombras del sol (android/sun_gl.h) contra el del procesador (SunDepth), y lo
// que cuesta. Una rejilla de puntos sobre un suelo con cajas: los dos tienen que decir lo mismo de cada uno.
#include <EGL/egl.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "../android/sun_gl.h"

static GLuint program(const std::string& vs, const std::string& fs) {
    const GLuint p = glCreateProgram();
    for (int i = 0; i < 2; ++i) {
        const char* text = (i ? fs : vs).c_str();
        const GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
        glShaderSource(s, 1, &text, nullptr), glCompileShader(s), glAttachShader(p, s);
        char log[600] = "";
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        if (log[0]) std::printf("%s\n", log);
    }
    glLinkProgram(p);
    return p;
}
static double ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

int main() {
    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLConfig cfg;
    EGLint n;
    EGLint attrs[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    EGLint size[] = {EGL_WIDTH, 32, EGL_HEIGHT, 32, EGL_NONE}, api[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    if (!eglInitialize(display, nullptr, nullptr) || !eglChooseConfig(display, attrs, &cfg, 1, &n) || !n) return 2;
    EGLContext ctx = eglCreateContext(display, cfg, EGL_NO_CONTEXT, api);
    EGLSurface surface = eglCreatePbufferSurface(display, cfg, size);
    if (!eglMakeCurrent(display, surface, surface, ctx)) return 3;

    // Cajas de distinto alto, en el sitio de Springvale
    const float mid[3] = {-4177, -12599, 12100};
    f3::CellScene scene;
    scene.models.resize(1);
    f3::NifShape box;
    for (int i = 0; i < 8; ++i) box.positions.insert(box.positions.end(), {i & 1 ? 1.0f : -1.0f, i & 2 ? 1.0f : -1.0f, i & 4 ? 1.0f : 0.0f});
    box.indices = {0, 1, 3, 0, 3, 2, 4, 6, 7, 4, 7, 5, 0, 4, 5, 0, 5, 1, 2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 5, 7, 1, 7, 3};
    scene.models[0].shapes.push_back(box);
    scene.shapeTexture = {{-1}};
    scene.modelKeys = {"caja"};
    for (int i = 0; i < 900; ++i) {
        f3::Placement p;
        p.model = 0;
        const float w = 30 + float(i * 7 % 60), h = 60 + float(i * 37 % 500), x = mid[0] + float(i % 30 - 15) * 390 + 80, y = mid[1] + float(i / 30 - 15) * 390 + 80;
        const float m[16] = {w, 0, 0, 0, 0, w, 0, 0, 0, 0, h, 0, x, y, mid[2], 1};
        std::memcpy(p.m, m, sizeof m);
        p.center[0] = x, p.center[1] = y, p.center[2] = mid[2] + h / 2, p.radius = std::sqrt(2 * w * w + h * h / 4);
        scene.placements.push_back(p);
    }
    GLuint vao, buf[2];
    glGenVertexArrays(1, &vao), glBindVertexArray(vao), glGenBuffers(2, buf);
    glBindBuffer(GL_ARRAY_BUFFER, buf[0]), glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(box.positions.size() * 4), box.positions.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buf[1]), glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(box.indices.size() * 2), box.indices.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0), glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, nullptr);
    glBindVertexArray(0);

    // El suelo visto desde arriba, un píxel por punto
    constexpr int kW = 1680, kH = 1760;
    const std::string defines = "#define RELIEF 1\n" + fxgl::sunDefines(), head = "#version 300 es\n" + defines;
    const GLuint prog = program(head + fxgl::sunVertexCode() + R"(
out highp float vDist;
uniform highp float uFar;
uniform highp vec4 uSpan;
uniform highp float uZ;
void main() {
    vec2 p = vec2(float(gl_VertexID & 1) * 2.0 - 1.0, float(gl_VertexID >> 1) * 2.0 - 1.0);
    vDist = uFar;
    sunAt(vec3(uSpan.xy + p * uSpan.zw, uZ), vec3(0.0, 0.0, 1.0));
    gl_Position = vec4(p, 0.0, 1.0);
})", head + "precision mediump float;\nin highp float vDist;\n" + fxgl::sunFragmentCode() + "uniform int uSkip;\nout vec4 o;\nvoid main() { o = vec4(uSkip == 1 ? vSunAt : vec3(sunSeen()), 1.0); }");
    GLuint image, fbo;
    glGenTextures(1, &image), glBindTexture(GL_TEXTURE_2D, image), glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, kW, kH);
    glGenFramebuffers(1, &fbo), glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, image, 0);
    const float span = f3::SunShadow::kReach * 1.05f, shade[3] = {0, 0, 0};
    fxgl::SunUniforms uniforms;
    uniforms.find(prog);
    fxgl::SunMap map;
    int bad = 0;
    std::vector<uint8_t> px(size_t(kW) * kH * 4);
    const float suns[3][3] = {{-0.48f, -0.29f, 0.83f}, {0.79f, -0.20f, 0.58f}, {-0.90f, -0.14f, 0.40f}};
    for (int turn = 0; turn < 3; ++turn) {  // tres mapas seguidos: cambian de textura
        float sun[3];
        const float l = std::sqrt(suns[turn][0] * suns[turn][0] + suns[turn][1] * suns[turn][1] + suns[turn][2] * suns[turn][2]);
        for (int k = 0; k < 3; ++k) sun[k] = suns[turn][k] / l;
        double t0 = ms(), worst = 0;
        map.start(mid, sun);
        if (!map.ok()) return 5;
        for (size_t at = 0; at < scene.placements.size();) {
            const double t = ms();
            map.begin();
            for (size_t end = std::min(at + 80, scene.placements.size()); at < end; ++at) map.place(scene.placements[at].m), map.draw(vao, GLsizei(box.indices.size()), 0, -1);
            map.end(at >= scene.placements.size());
            glFinish();
            worst = std::max(worst, ms() - t);
        }
        const double made = ms() - t0;
        f3::SunDepth cpu;
        cpu.build(map.now(), scene, {});
        glBindFramebuffer(GL_FRAMEBUFFER, fbo), glViewport(0, 0, kW, kH);
        glDisable(GL_DEPTH_TEST), glDisable(GL_CULL_FACE);
        glUseProgram(prog);
        uniforms.set(map.now().m, 1, f3::SunShadow::kNear, shade), map.bind();
        glUniform4f(glGetUniformLocation(prog, "uSpan"), mid[0], mid[1], span, span), glUniform1f(glGetUniformLocation(prog, "uZ"), mid[2]);
        // Sin leer, de lejos (una lectura, y apagándose), a medias y de cerca (cuatro)
        const float fars[4] = {0, f3::SunShadow::kReach * 0.93f, f3::SunShadow::kNear - f3::SunShadow::kBlend * 0.4f, 0};
        double cost[4];
        long far = 0, dark = 0, all = 0;
        for (int way = 0; way < 4; ++way) {
            glUniform1i(glGetUniformLocation(prog, "uSkip"), way == 0), glUniform1f(glGetUniformLocation(prog, "uFar"), fars[way]);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4), glFinish();
            const double t = ms();
            for (int i = 0; i < 40; ++i) glDrawArrays(GL_TRIANGLE_STRIP, 0, 4), glFlush();
            glFinish();
            cost[way] = (ms() - t) / 40;
            if (!way) continue;
            glReadPixels(0, 0, kW, kH, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        for (int y = 2; y < kH; y += 5)
            for (int x = 2; x < kW; x += 5) {
                const float at[3] = {mid[0] + ((float(x) + 0.5f) / kW * 2 - 1) * span, mid[1] + ((float(y) + 0.5f) / kH * 2 - 1) * span, mid[2]}, up[3] = {0, 0, 1};
                const float want = cpu.seen(at, up, fars[way]), got = float(px[(size_t(y) * kW + size_t(x)) * 4]) / 255;
                ++all, dark += want < 0.5f, far += std::fabs(want - got) > 0.3f;
            }
        }
        const bool fail = far * 100 > all || dark * 20 < all || glGetError() != GL_NO_ERROR;
        bad += fail;
        std::printf("sol %.2f %.2f %.2f: %ld puntos, %ld en sombra, %ld distintos; mapa en %.1f ms (%d trozos, el peor %.1f); leerlo en %dx%d: de lejos %.2f ms, a medias %.2f, de cerca %.2f (sin leer, %.2f)%s\n", double(sun[0]), double(sun[1]),
                    double(sun[2]), all, dark, far, made, map.pieces, worst, kW, kH, cost[1], cost[2], cost[3], cost[0], fail ? "  MAL" : "");
    }
    // Un trozo del mapa, con bolas de 600 triángulos: 350 de una vez, o 20000 y 8000 triángulos por fotograma
    std::vector<float> ball;
    std::vector<uint16_t> tris;
    for (int i = 0; i <= 15; ++i)
        for (int j = 0; j <= 20; ++j) {
            const float t = float(i) * 3.14159f / 15, u = float(j) * 6.28319f / 20;
            ball.insert(ball.end(), {std::sin(t) * std::cos(u), std::sin(t) * std::sin(u), std::cos(t)});
        }
    for (int i = 0; i < 15; ++i)
        for (int j = 0; j < 20; ++j) {
            const uint16_t k = uint16_t(i * 21 + j);
            tris.insert(tris.end(), {k, uint16_t(k + 21), uint16_t(k + 1), uint16_t(k + 1), uint16_t(k + 21), uint16_t(k + 22)});
        }
    glGenVertexArrays(1, &vao), glBindVertexArray(vao), glGenBuffers(2, buf);
    glBindBuffer(GL_ARRAY_BUFFER, buf[0]), glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(ball.size() * 4), ball.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buf[1]), glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(tris.size() * 2), tris.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0), glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, nullptr);
    glBindVertexArray(0);
    const float up[3] = {0.4f, 0.3f, 0.866f};
    for (const size_t many : {size_t(350), size_t(33), size_t(13)}) {
        double took[2] = {};
        for (int round = 0; round < 2; ++round) {  // la primera, para calentar
            const double t = ms();
            for (int i = 0; i < 40; ++i) {
                map.start(mid, up), map.begin();
                for (size_t at = 0; at < many; ++at) map.place(scene.placements[(at + size_t(i) * many) % scene.placements.size()].m), map.draw(vao, GLsizei(tris.size()), 0, -1);
                map.end(true), glFlush();
            }
            glFinish();
            took[round] = (ms() - t) / 40;
        }
        std::printf("trozo de %zu triangulos: %.2f ms\n", many * tris.size() / 3, took[1]);
    }
    std::printf("fallos: %d\n", bad);
    return bad != 0;
}
