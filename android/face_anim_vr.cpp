#include "face_anim_vr.h"

#include <GLES3/gl3.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

#include "world/cell.h"
#include "world/face_anim.h"

namespace {

constexpr float kMaxDist = 700.0f;  // ~10 m
constexpr int kMaxFaces = 8;
constexpr size_t kStride = 44;      // como makeGpuShape: la posición va en los 12 primeros bytes

// Por modelo: los pesos que tiene puestos ahora en la GPU (para no volver a subir lo mismo)
struct Uploaded {
    float w[f3::kFaceMorphs] = {};
    bool any = false;
    GLuint vbo = 0;  // de quién eran: al soltar una celda, otro modelo puede quedarse con su sitio
};
const void* lastPlace = nullptr;
std::map<const void*, Uploaded> uploaded;

void upload(const f3::FaceRig& rig, const std::vector<std::pair<int, GLuint>>& shapes, const float w[f3::kFaceMorphs]) {
    std::vector<float> pos;
    for (const f3::FaceShapeRig& r : rig.shapes) {
        GLuint vbo = 0;
        for (const auto& [shape, id] : shapes)
            if (shape == r.shape) vbo = id;
        if (!vbo) continue;
        pos = r.base;
        size_t nv = pos.size() / 3;
        for (int k = 0; k < f3::kFaceMorphs; ++k) {
            float wk = w[k];
            if (wk == 0) continue;
            const std::vector<uint32_t>& idx = r.idx[k];
            const float* d = r.d[k].data();
            for (size_t i = 0; i < idx.size(); ++i) {
                float* p = &pos[size_t(idx[i]) * 3];
                p[0] += wk * d[i * 3];
                p[1] += wk * d[i * 3 + 1];
                p[2] += wk * d[i * 3 + 2];
            }
        }
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        auto* buf = static_cast<uint8_t*>(glMapBufferRange(GL_ARRAY_BUFFER, 0, GLsizeiptr(nv * kStride), GL_MAP_WRITE_BIT));
        if (!buf) continue;
        for (size_t v = 0; v < nv; ++v) std::memcpy(buf + v * kStride, &pos[v * 3], 12);
        glUnmapBuffer(GL_ARRAY_BUFFER);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

}  // namespace

void faceAnimReset() {
    lastPlace = nullptr;
    uploaded.clear();
}

bool faceIsNear(uint32_t ref, const float at[3], const float eye[3], FaceNear& out) {
    const float dx = at[0] - eye[0], dy = at[1] - eye[1], dz = at[2] - eye[2];
    out.d2 = dx * dx + dy * dy + dz * dz;
    out.ref = ref;
    out.talks = f3::FaceAnimator::get().speaking(ref);
    return out.talks || out.d2 <= kMaxDist * kMaxDist;
}

void faceAnimNear(std::vector<FaceNear>& near, float dt) {
    f3::FaceAnimator& anim = f3::FaceAnimator::get();
    anim.update(dt);
    if (uploaded.size() > 256) uploaded.clear();
    // Primero los que hablan (si comparten modelo, manda el que habla)
    std::sort(near.begin(), near.end(), [](const FaceNear& a, const FaceNear& b) { return a.talks != b.talks ? a.talks : a.d2 < b.d2; });
    if (near.size() > size_t(kMaxFaces)) near.resize(size_t(kMaxFaces));
    std::vector<const void*> done;
    float w[f3::kFaceMorphs];
    for (const FaceNear& n : near) {
        if (n.shapes.empty() || std::find(done.begin(), done.end(), n.model) != done.end()) continue;
        done.push_back(n.model);
        auto rig = f3::FaceRigs::get().find(*n.key);
        if (!rig) continue;
        anim.weights(n.ref, w);
        Uploaded& u = uploaded[n.model];
        bool same = u.any && u.vbo == n.shapes[0].second;
        for (int k = 0; k < f3::kFaceMorphs && same; ++k) same = std::fabs(u.w[k] - w[k]) < 0.01f;
        if (same) continue;
        upload(*rig, n.shapes, w);
        std::memcpy(u.w, w, sizeof(w));
        u.any = true, u.vbo = n.shapes[0].second;
    }
}

void faceAnimFrame(const f3::CellScene& scene, const std::vector<std::vector<GpuShape>>& models, const float eye[3],
                   float dt) {
    if (lastPlace != &scene) {
        lastPlace = &scene;
        uploaded.clear();
    }
    std::vector<FaceNear> near;
    for (const f3::Placement& p : scene.placements) {
        if (!p.actor || p.hidden || p.model < 0 || size_t(p.model) >= models.size() || size_t(p.model) >= scene.modelKeys.size()) continue;
        FaceNear n;
        if (!faceIsNear(p.refId, &p.m[12], eye, n)) continue;
        n.model = &models[size_t(p.model)], n.key = &scene.modelKeys[size_t(p.model)];
        // Solo las que se suben con las posiciones de los datos (piel en la GPU), que es donde van los deltas
        for (const GpuShape& g : models[size_t(p.model)])
            if (g.skinned && g.vbo) n.shapes.push_back({g.shape, g.vbo});
        near.push_back(std::move(n));
    }
    faceAnimNear(near, dt);
}
