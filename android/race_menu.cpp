#include "log.h"
#include "race_menu.h"
#include "stereo.h"

#include <GLES3/gl3.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "data/bsa.h"
#include "data/dds.h"
#include "data/esm.h"
#include "vr_text.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/face_editor.h"
#include "world/facegen.h"

#define LOGI(...) F3LOG(ANDROID_LOG_INFO, __VA_ARGS__)

namespace {

constexpr int kW = 640, kH = 760;
constexpr int kVisibleRows = 20;
constexpr float kUnit = 0.0142875f;  // metros por unidad del juego
constexpr float kPreviewScale = 1.7f;

const uint8_t kPaper[4] = {6, 22, 10, 235};
const uint8_t kBar[4] = {20, 80, 36, 255};
const uint8_t kInk[4] = {60, 255, 120, 255};
const uint8_t kDim[4] = {40, 150, 75, 255};
const uint8_t kHead[4] = {255, 220, 120, 255};
const uint8_t kWhite[4] = {235, 235, 235, 255};

void mul(const float* a, const float* b, float* r) {  // r = a · b, en columnas
    for (int c = 0; c < 4; ++c)
        for (int rr = 0; rr < 4; ++rr) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a[k * 4 + rr] * b[c * 4 + k];
            r[c * 4 + rr] = s;
        }
}

float headYaw(const XrQuaternionf& q) {
    float fx = -2 * (q.x * q.z + q.w * q.y);
    float fz = -(1 - 2 * (q.x * q.x + q.y * q.y));
    return std::atan2(-fx, -fz);
}

GLuint compile(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        LOGI("editor de cara: shader: %s", log);
    }
    return s;
}

// Cabeza: posición, normal y uv en el espacio del actor; luz fija desde delante y arriba
const char* kVs = R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNrm;
layout(location=2) in vec2 aUv;
layout(location=3) in vec4 aCol;
uniform mat4 uMvp;
uniform mat3 uRot;
out vec2 vUv;
out vec3 vNrm;
out vec4 vCol;
void main() {
    vUv = aUv;
    vNrm = uRot * aNrm;
    vCol = aCol;
    gl_Position = TO_EYE(uMvp * vec4(aPos, 1.0));
})";
const char* kFs = R"(#version 300 es
precision mediump float;
in vec2 vUv;
in vec3 vNrm;
in vec4 vCol;
uniform sampler2D uTex;
uniform float uAlphaRef;
uniform vec3 uLight;
out vec4 oColor;
void main() {
    vec4 t = texture(uTex, vUv) * vCol;
    if (t.a < uAlphaRef) discard;
    vec3 n = normalize(vNrm);
    float d = max(dot(n, uLight), 0.0);
    oColor = vec4(t.rgb * (0.38 + 0.75 * d), 1.0);
})";

// Lo que monta el hilo: la cabeza lista para subir
struct HeadMesh {
    struct Part {
        std::vector<float> v;  // 12 floats por vértice: pos, normal, uv, color
        std::vector<uint16_t> idx;
        int image = -1;
        float alphaRef = 0;
    };
    std::vector<Part> parts;
    std::vector<f3::Image> images;
    float center[3] = {0, 0, 0};
};

}  // namespace

struct RaceMenuVr::Impl {
    std::shared_ptr<const f3::EsmFile> esm;
    const f3::GameData* data = nullptr;
    std::unique_ptr<f3::FaceEditor> editor;
    bool open = false;
    std::function<void()> done;
    f3::ActorLook original;

    // Panel
    bool gl = false;
    vrtext::Canvas canvas;
    vrtext::Panel panel;
    bool dirty = true;
    int scroll = 0;
    bool pointing = false;  // con un puntero, la lista no se mueve al señalar los de los extremos
    f3::MenuHits hits;
    float anchorYaw = 0;
    XrPosef anchorHead{};
    bool anchorSet = false;

    // Stick con repetición
    float holdX = 0, holdY = 0;
    bool prevSelect = false, prevBack = false;

    // Vista previa
    GLuint program = 0;
    GLint uMvp = -1, uRot = -1, uTex = -1, uAlphaRef = -1, uLight = -1;
    struct GpuPart {
        GLuint vao = 0, vbo = 0, ibo = 0;
        GLsizei count = 0;
        int tex = -1;
        float alphaRef = 0;
    };
    std::vector<GpuPart> gpu;
    std::vector<GLuint> textures;
    float center[3] = {0, 0, 0};
    float spin = 0;
    uint32_t builtRev = 0;
    std::mutex mu;
    std::shared_ptr<HeadMesh> ready;  // del hilo, por subir
    std::atomic<bool> building{false};
    std::thread worker;

    ~Impl() {
        if (worker.joinable()) worker.join();
    }

    void drawCanvas() {
        canvas.fill(0, 0, kW, kH, kPaper);
        canvas.text(16, 14, "FACE EDITOR", kHead, 3);
        canvas.fill(16, 44, kW - 16, 46, kInk);
        hits = {};
        if (!editor) return;
        const auto& rows = editor->rows();
        int sel = editor->selected();
        const int edge = pointing ? 0 : 1;
        if (sel < scroll + edge) scroll = std::max(0, sel - edge);
        if (sel >= scroll + kVisibleRows - edge) scroll = std::min(int(rows.size()) - kVisibleRows, sel - kVisibleRows + 1 + edge);
        if (int(rows.size()) > kVisibleRows) hits.step = 30.0f / kH;
        scroll = std::max(0, scroll);
        int y = 58;
        std::string fullLabel;
        for (int i = scroll; i < int(rows.size()) && i < scroll + kVisibleRows; ++i, y += 30) {
            const auto& r = rows[size_t(i)];
            bool header = r.kind == f3::FaceEditor::Kind::kHeader;
            if (i == sel) canvas.fill(10, y - 5, kW - 10, y + 21, kBar);
            std::string v = vrtext::plain(editor->valueText(size_t(i)));
            if (v.size() > 16) v.resize(16);
            if (!header) {
                const float y0 = float(y - 7) / kH, y1 = float(y + 23) / kH;
                hits.add(10.0f / kW, y0, float(kW - 10) / kW, y1, f3::MenuHit::kRow, i);
                if (!v.empty()) {
                    const float wide = float(v.size() + 4) * 12, mid = kW - 20 - wide / 2;
                    hits.add((mid - std::max(wide / 2, 60.0f)) / kW, y0, mid / kW, y1, f3::MenuHit::kLess, i);
                    hits.add(mid / kW, y0, float(kW - 10) / kW, y1, f3::MenuHit::kMore, i);
                }
            }
            if (i == sel && !v.empty()) v = "< " + v + " >";
            // La etiqueta, hasta donde empieza el valor; si no cabe entera, la de la fila elegida sale abajo
            std::string label = vrtext::plain(r.label);
            size_t room = size_t(std::max(4, (kW - 20 - int(v.size()) * 12 - 16 - 20) / 12));
            if (label.size() > room) {
                if (i == sel) fullLabel = label;
                label.resize(room - 1);
                label += ".";
            }
            canvas.text(20, y, label, header ? kHead : i == sel ? kWhite : kInk, 2);
            if (!v.empty()) canvas.text(kW - 20 - int(v.size()) * 12, y, v, i == sel ? kWhite : kDim, 2);
        }
        if (!fullLabel.empty()) {
            if (fullLabel.size() > size_t((kW - 40) / 12)) fullLabel.resize(size_t((kW - 40) / 12));
            canvas.text(20, kH - 74, fullLabel, kWhite, 2);
        }
        canvas.fill(16, kH - 46, kW - 16, kH - 44, kInk);
        const std::string foot = "STICK: SELECT AND CHANGE   A: DONE/RANDOM   B: EXIT";
        canvas.text(20, kH - 34, foot, kDim, 2);
        hits.footer(foot, float(kH - 42) / kH, 1, [](size_t i) { return float(20 + 12 * int(i)) / kW; });
    }

    void startBuild() {
        if (!editor || !data || !esm || building.load()) return;
        if (worker.joinable()) worker.join();
        builtRev = editor->revision();
        f3::ActorLook look = editor->look();
        building = true;
        auto esmRef = esm;
        const f3::GameData* gd = data;
        worker = std::thread([this, look, esmRef, gd] {
            auto mesh = std::make_shared<HeadMesh>();
            const f3::Record* npc = esmRef->byFormId(f3::kFacePlayerNpc);
            f3::NifModel m;
            std::string key, why;
            float scale = 1;
            f3::ActorRig rig;
            f3::ActorBuilder ab(*esmRef, *gd);
            if (npc && ab.build(*npc, m, key, scale, rig, &why, nullptr, &look, true)) {
                float mn[3] = {1e9f, 1e9f, 1e9f}, mx[3] = {-1e9f, -1e9f, -1e9f};
                std::vector<std::string> texPaths;
                for (const f3::NifShape& sh : m.shapes) {
                    size_t nv = sh.positions.size() / 3;
                    if (!nv || sh.indices.empty()) continue;
                    HeadMesh::Part p;
                    p.v.resize(nv * 12);
                    for (size_t v = 0; v < nv; ++v) {
                        float* o = &p.v[v * 12];
                        for (int k = 0; k < 3; ++k) {
                            o[k] = sh.positions[v * 3 + size_t(k)];
                            mn[k] = std::min(mn[k], o[k]);
                            mx[k] = std::max(mx[k], o[k]);
                            o[3 + k] = sh.normals.size() == nv * 3 ? sh.normals[v * 3 + size_t(k)] : 0.0f;
                        }
                        o[6] = sh.uvs.size() == nv * 2 ? sh.uvs[v * 2] : 0.0f;
                        o[7] = sh.uvs.size() == nv * 2 ? sh.uvs[v * 2 + 1] : 0.0f;
                        for (int k = 0; k < 4; ++k)
                            o[8 + k] = sh.colors.size() == nv * 4 ? sh.colors[v * 4 + size_t(k)] / 255.0f : 1.0f;
                    }
                    p.idx = sh.indices;
                    p.alphaRef = sh.alphaTest || sh.alphaBlend ? std::max(0.3f, sh.alphaRef / 255.0f) : 0.0f;
                    std::string t = f3::BsaArchive::normalize(sh.diffuse);
                    if (!t.empty() && t.rfind("textures\\", 0) != 0) t = "textures\\" + t;
                    auto it = std::find(texPaths.begin(), texPaths.end(), t);
                    if (it == texPaths.end()) {
                        texPaths.push_back(t);
                        f3::Image im;
                        std::vector<uint8_t> bytes;
                        if (!t.empty() && gd->read(t, bytes)) f3::decodeDds(bytes.data(), bytes.size(), im, 512);
                        mesh->images.push_back(std::move(im));
                        it = texPaths.end() - 1;
                    }
                    p.image = int(it - texPaths.begin());
                    mesh->parts.push_back(std::move(p));
                }
                // Centro: a media altura de la cara (algo por debajo de la mitad de la caja, que incluye el pelo)
                mesh->center[0] = (mn[0] + mx[0]) * 0.5f;
                mesh->center[1] = (mn[1] + mx[1]) * 0.5f;
                mesh->center[2] = mx[2] - std::min(30.0f, (mx[2] - mn[2])) * 0.5f;
            } else {
                LOGI("editor de cara: no se pudo montar la cabeza: %s", why.c_str());
            }
            {
                std::lock_guard<std::mutex> lk(mu);
                ready = mesh;
            }
            building = false;
        });
    }

    void uploadReady() {
        std::shared_ptr<HeadMesh> mesh;
        {
            std::lock_guard<std::mutex> lk(mu);
            mesh.swap(ready);
        }
        if (!mesh || !gl) return;
        freeGpu();
        for (const f3::Image& im : mesh->images) {
            GLuint t = 0;
            glGenTextures(1, &t);
            glBindTexture(GL_TEXTURE_2D, t);
            if (im.width > 0 && !im.rgba.empty()) {
                glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, im.width, im.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, im.rgba.data());
                glGenerateMipmap(GL_TEXTURE_2D);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            } else {
                const uint8_t grey[4] = {180, 160, 150, 255};
                glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, grey);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            }
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            textures.push_back(t);
        }
        for (const HeadMesh::Part& p : mesh->parts) {
            GpuPart g;
            glGenVertexArrays(1, &g.vao);
            glBindVertexArray(g.vao);
            glGenBuffers(1, &g.vbo);
            glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
            glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(p.v.size() * sizeof(float)), p.v.data(), GL_STATIC_DRAW);
            glGenBuffers(1, &g.ibo);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g.ibo);
            glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(p.idx.size() * 2), p.idx.data(), GL_STATIC_DRAW);
            const GLsizei stride = 48;
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)0);
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void*)12);
            glEnableVertexAttribArray(2);
            glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (void*)24);
            glEnableVertexAttribArray(3);
            glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, (void*)32);
            glBindVertexArray(0);
            g.count = GLsizei(p.idx.size());
            g.tex = p.image;
            g.alphaRef = p.alphaRef;
            gpu.push_back(g);
        }
        std::memcpy(center, mesh->center, sizeof(center));
    }

    void freeGpu() {
        for (GpuPart& g : gpu) {
            glDeleteVertexArrays(1, &g.vao);
            glDeleteBuffers(1, &g.vbo);
            glDeleteBuffers(1, &g.ibo);
        }
        gpu.clear();
        if (!textures.empty()) glDeleteTextures(GLsizei(textures.size()), textures.data());
        textures.clear();
    }

    // Base del panel (como los de game_vr): derecha, arriba y hacia el jugador
    void basis(float r[3], float f[3]) const {
        f[0] = -std::sin(anchorYaw), f[1] = 0, f[2] = -std::cos(anchorYaw);
        r[0] = -f[2], r[1] = 0, r[2] = f[0];
    }

    void close(bool keep) {
        if (!open) return;
        open = false;
        if (editor) {
            f3::ActorLook l = keep ? editor->look() : original;
            f3::FaceState::get().setPlayerLook(l);
            if (keep && l.female != original.female && onSex) onSex(l.female);
            F3LOG_ONLY("editor de cara: %s", f3::describeLook(*esm, l).c_str());
        }
        auto cb = std::move(done);
        done = nullptr;
        if (cb) cb();
    }

    std::function<void(bool)> onSex;
};

RaceMenuVr::RaceMenuVr() : d(new Impl) {}
RaceMenuVr::~RaceMenuVr() = default;

void RaceMenuVr::setData(std::shared_ptr<const f3::EsmFile> esm, const f3::GameData* data) {
    d->esm = std::move(esm);
    d->data = data;
}

bool RaceMenuVr::open(f3::GameMenu menu, int arg, std::function<void()> done) {
    (void)arg;
    if (menu != f3::GameMenu::kRace) return false;
    return show(std::move(done));
}

bool RaceMenuVr::show(std::function<void()> onClose) {
    if (!d->esm || !d->data) return false;
    if (d->open) d->close(true);
    f3::FaceState& fs = f3::FaceState::get();
    fs.ensurePlayer(*d->esm);
    f3::ActorLook look;
    if (!fs.playerLook(look)) return false;
    d->original = look;
    if (!d->editor) d->editor = std::make_unique<f3::FaceEditor>(*d->esm, *d->data);
    d->editor->begin(look);
    d->done = std::move(onClose);
    d->onSex = onSexChanged;
    d->open = true;
    d->anchorSet = false;
    d->dirty = true;
    d->scroll = 0;
    d->pointing = false;
    d->builtRev = 0;
    d->holdX = d->holdY = 0;
    d->prevSelect = d->prevBack = true;  // el botón que abrió el menú no cuenta
    return true;
}

bool RaceMenuVr::isOpen() const { return d->open; }
void RaceMenuVr::drop() { d->open = false, d->done = nullptr; }

void RaceMenuVr::initGl() {
    if (d->gl) return;
    d->canvas.resize(kW, kH);
    d->panel.init(kW, kH);
    d->program = glCreateProgram();
    glAttachShader(d->program, compile(GL_VERTEX_SHADER, f3x::Stereo::get().vs(kVs).c_str()));
    glAttachShader(d->program, compile(GL_FRAGMENT_SHADER, kFs));
    glLinkProgram(d->program);
    d->uMvp = glGetUniformLocation(d->program, "uMvp");
    d->uRot = glGetUniformLocation(d->program, "uRot");
    d->uTex = glGetUniformLocation(d->program, "uTex");
    d->uAlphaRef = glGetUniformLocation(d->program, "uAlphaRef");
    d->uLight = glGetUniformLocation(d->program, "uLight");
    d->gl = true;
}

void RaceMenuVr::update(float dt, const XrPosef& head, const RaceMenuInput& in) {
    Impl& s = *d;
    if (!s.open || !s.editor) return;
    if (!s.anchorSet) {
        s.anchorYaw = headYaw(head.orientation);
        s.anchorHead = head;
        s.anchorSet = true;
    }
    // Stick: un paso al empujar y, si se mantiene, uno cada 0,15 s pasado 0,4 s
    auto steps = [&](float v, float& hold) -> int {
        if (std::fabs(v) < 0.55f) { hold = 0; return 0; }
        int dir = v > 0 ? 1 : -1;
        float before = hold;
        hold += dt;
        if (before == 0) return dir;
        if (hold < 0.4f) return 0;
        int n0 = int((before - 0.4f) / 0.15f), n1 = int((hold - 0.4f) / 0.15f);
        return before < 0.4f ? dir : (n1 > n0 ? dir : 0);
    };
    int dy = steps(in.stickY, s.holdY);
    int dx = std::fabs(in.stickY) > std::fabs(in.stickX) ? 0 : steps(in.stickX, s.holdX);
    if (dy) { s.editor->move(-dy); s.dirty = true; }
    if (dx) { s.editor->change(dx); s.dirty = true; }
    if (in.select && !s.prevSelect) {
        if (s.editor->accept()) {
            s.prevSelect = in.select;
            s.close(true);
            return;
        }
        s.dirty = true;
    }
    if (in.back && !s.prevBack) {
        s.prevBack = in.back;
        s.close(false);
        return;
    }
    s.prevSelect = in.select;
    s.prevBack = in.back;
    s.spin += dt;
    if (s.editor->revision() != s.builtRev && !s.building.load()) s.startBuild();
    if (s.gl) {
        s.uploadReady();
        if (s.dirty) {
            s.drawCanvas();
            s.panel.upload(s.canvas);
            s.dirty = false;
        }
    }
}

// Panel: 0,62 m de ancho, 1,1 m delante, un poco a la izquierda
void RaceMenuVr::panelModel(float m[16]) const {
    float r[3], f[3];
    d->basis(r, f);
    const XrVector3f& hp = d->anchorHead.position;
    const float w = 0.62f * size_, h = w * kH / kW, dist = 1.1f * distance_, side = -0.30f * size_;
    const float at[16] = {r[0] * w, 0, r[2] * w, 0, 0, h, 0, 0, -f[0], 0, -f[2], 0, hp.x + f[0] * dist + r[0] * side, hp.y - 0.05f, hp.z + f[2] * dist + r[2] * side, 1};
    std::memcpy(m, at, sizeof at);
}

bool RaceMenuVr::pointPanel(f3::MenuPointer::Panel& p) const {
    if (!d->open || !d->gl || !d->anchorSet) return false;
    panelModel(model_);
    p.id = this, p.model = model_, p.hits = &d->hits, p.busy = d->dirty;
    return true;
}

void RaceMenuVr::point(const f3::MenuPointer::Out& o) {
    Impl& s = *d;
    if (!s.open || !s.editor || s.dirty) return;
    s.pointing = true;
    const auto select = [&](int row) {
        for (int guard = 0; s.editor->selected() != row && guard < 400; ++guard) {
            const int was = s.editor->selected();
            s.editor->move(row > was ? 1 : -1);
            if (s.editor->selected() == was || (row > was) != (row > s.editor->selected() || row == s.editor->selected())) break;
        }
        s.dirty = true;
    };
    if (o.settled >= 0 && o.settled != s.editor->selected()) select(o.settled);
    if (o.scroll) {
        s.scroll = std::clamp(s.scroll + o.scroll, 0, std::max(0, int(s.editor->rows().size()) - kVisibleRows));
        s.editor->move(o.scroll), s.dirty = true;
    }
    if (!o.click) return;
    if (o.hit.kind == f3::MenuHit::kButton && o.hit.index == 5) return s.close(false);
    if (o.hit.kind == f3::MenuHit::kLess || o.hit.kind == f3::MenuHit::kMore) {
        select(o.hit.index), s.editor->change(o.hit.kind == f3::MenuHit::kMore ? 1 : -1);
    } else if (o.hit.kind == f3::MenuHit::kRow) {
        select(o.hit.index);
        if (s.editor->accept()) return s.close(true);
    }
}

void RaceMenuVr::draw(const float eyeVp[16]) {
    Impl& s = *d;
    if (!s.open || !s.gl || !s.anchorSet) return;
    float r[3], f[3];
    s.basis(r, f);
    const XrVector3f& hp = s.anchorHead.position;
    {
        float m[16], mvp[16];
        panelModel(m);
        mul(eyeVp, m, mvp);
        s.panel.draw(mvp);
    }
    if (s.gpu.empty()) return;
    // Cabeza: a la derecha del panel, mirando al jugador y girando ±40°
    float k = kUnit * kPreviewScale * size_;
    float yaw = 0.7f * std::sin(s.spin * 0.6f);
    float cy = std::cos(yaw), sy = std::sin(yaw);
    // Actor (X derecha del actor, Y adelante, Z arriba) -> STAGE: su adelante hacia el jugador (-f), su derecha a
    // nuestra izquierda (-r), arriba igual; antes, el giro alrededor de Z
    float ax[3] = {-r[0] * cy - f[0] * sy, 0, -r[2] * cy - f[2] * sy};   // X del actor girado
    const float away = 0.9f * distance_, aside = 0.33f * size_;
    float ay[3] = {r[0] * sy - f[0] * cy, 0, r[2] * sy - f[2] * cy};     // Y del actor girado
    float c[3] = {hp.x + f[0] * away + r[0] * aside, hp.y - 0.02f, hp.z + f[2] * away + r[2] * aside};
    float m[16] = {ax[0] * k, 0, ax[2] * k, 0, ay[0] * k, 0, ay[2] * k, 0, 0, k, 0, 0, 0, 0, 0, 1};
    for (int i = 0; i < 3; ++i) m[12 + i] = c[i] - (m[i] * s.center[0] + m[4 + i] * s.center[1] + m[8 + i] * s.center[2]);
    float mvp[16];
    mul(eyeVp, m, mvp);
    float rot[9] = {ax[0], 0, ax[2], ay[0], 0, ay[2], 0, 1, 0};
    glUseProgram(s.program);
    glUniformMatrix4fv(s.uMvp, 1, GL_FALSE, mvp);
    glUniformMatrix3fv(s.uRot, 1, GL_FALSE, rot);
    glUniform1i(s.uTex, 0);
    // Luz desde el jugador, algo por arriba y a su derecha
    float L[3] = {-f[0] + 0.3f * r[0], 0.6f, -f[2] + 0.3f * r[2]};
    float ll = std::sqrt(L[0] * L[0] + L[1] * L[1] + L[2] * L[2]);
    glUniform3f(s.uLight, L[0] / ll, L[1] / ll, L[2] / ll);
    // Se deja el estado de GL como estaba
    GLboolean depth = glIsEnabled(GL_DEPTH_TEST), cull = glIsEnabled(GL_CULL_FACE), blend = glIsEnabled(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glActiveTexture(GL_TEXTURE0);
    for (const Impl::GpuPart& g : s.gpu) {
        glBindTexture(GL_TEXTURE_2D, g.tex >= 0 && size_t(g.tex) < s.textures.size() ? s.textures[size_t(g.tex)] : 0);
        glUniform1f(s.uAlphaRef, g.alphaRef);
        glBindVertexArray(g.vao);
        glDrawElements(GL_TRIANGLES, g.count, GL_UNSIGNED_SHORT, nullptr);
    }
    glBindVertexArray(0);
    if (!depth) glDisable(GL_DEPTH_TEST);
    if (cull) glEnable(GL_CULL_FACE);
    if (blend) glEnable(GL_BLEND);
}
