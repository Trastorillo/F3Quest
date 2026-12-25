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
};
const f3::CellScene* lastScene = nullptr;
std::map<int, Uploaded> uploaded;

void upload(const f3::FaceRig& rig, const std::vector<GpuShape>& shapes, const float w[f3::kFaceMorphs]) {
    std::vector<float> pos;
    for (const f3::FaceShapeRig& r : rig.shapes) {
        const GpuShape* g = nullptr;
        for (const GpuShape& s : shapes)
            if (s.shape == r.shape) g = &s;
        // Solo las que se suben con las posiciones de los datos (piel en la GPU), que es donde van los deltas
        if (!g || !g->skinned || !g->vbo) continue;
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
        glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
        auto* buf = static_cast<uint8_t*>(glMapBufferRange(GL_ARRAY_BUFFER, 0, GLsizeiptr(nv * kStride), GL_MAP_WRITE_BIT));
        if (!buf) continue;
        for (size_t v = 0; v < nv; ++v) std::memcpy(buf + v * kStride, &pos[v * 3], 12);
        glUnmapBuffer(GL_ARRAY_BUFFER);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

}  // namespace

void faceAnimReset() {
    lastScene = nullptr;
    uploaded.clear();
}

void faceAnimFrame(const f3::CellScene& scene, const std::vector<std::vector<GpuShape>>& models, const float eye[3],
                   float dt) {
    f3::FaceAnimator& anim = f3::FaceAnimator::get();
    anim.update(dt);
    if (lastScene != &scene || uploaded.size() > 256) {
        lastScene = &scene;
        uploaded.clear();
    }
    // Los personajes cercanos con gestos; primero los que hablan (si comparten modelo, manda el que habla)
    struct Near { float d2; size_t pi; bool talks; };
    std::vector<Near> near;
    for (size_t pi = 0; pi < scene.placements.size(); ++pi) {
        const f3::Placement& p = scene.placements[pi];
        if (!p.actor || p.hidden || p.model < 0 || size_t(p.model) >= models.size()) continue;
        float dx = p.m[12] - eye[0], dy = p.m[13] - eye[1], dz = p.m[14] - eye[2];
        float d2 = dx * dx + dy * dy + dz * dz;
        bool talks = anim.speaking(p.refId);
        if (d2 > kMaxDist * kMaxDist && !talks) continue;
        near.push_back({d2, pi, talks});
    }
    std::sort(near.begin(), near.end(), [](const Near& a, const Near& b) {
        return a.talks != b.talks ? a.talks : a.d2 < b.d2;
    });
    if (near.size() > size_t(kMaxFaces)) near.resize(size_t(kMaxFaces));
    std::vector<int> done;
    float w[f3::kFaceMorphs];
    for (const Near& n : near) {
        const f3::Placement& p = scene.placements[n.pi];
        if (std::find(done.begin(), done.end(), p.model) != done.end()) continue;
        done.push_back(p.model);
        auto rig = f3::FaceRigs::get().find(scene.modelKeys[size_t(p.model)]);
        if (!rig) continue;
        anim.weights(p.refId, w);
        Uploaded& u = uploaded[p.model];
        bool same = u.any;
        for (int k = 0; k < f3::kFaceMorphs && same; ++k) same = std::fabs(u.w[k] - w[k]) < 0.01f;
        if (same) continue;
        upload(*rig, models[size_t(p.model)], w);
        std::memcpy(u.w, w, sizeof(w));
        u.any = true;
    }
}
