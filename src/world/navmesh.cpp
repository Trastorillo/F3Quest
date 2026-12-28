#include "world/navmesh.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <queue>

namespace f3 {
namespace {

template <class T>
T rd(const uint8_t* p) {
    T v;
    std::memcpy(&v, p, sizeof v);
    return v;
}

float cross2(const float* a, const float* b, const float* c) {
    return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
}

float dist3(const NavPoint& a, const NavPoint& b) {
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return std::sqrt(x * x + y * y + z * z);
}

// Punto del triángulo más cercano en horizontal a (x, y), con su altura
void closestOnTri(const NavMesh& m, int t, float x, float y, NavPoint& out) {
    float z;
    if (m.heightAt(t, x, y, z)) {
        out = {x, y, z};
        return;
    }
    float best = 1e30f;
    for (int i = 0; i < 3; ++i) {
        const float* a = m.vert(m.tris[size_t(t)].v[i]);
        const float* b = m.vert(m.tris[size_t(t)].v[(i + 1) % 3]);
        float dx = b[0] - a[0], dy = b[1] - a[1], l = dx * dx + dy * dy;
        float u = l > 1e-6f ? std::clamp(((x - a[0]) * dx + (y - a[1]) * dy) / l, 0.0f, 1.0f) : 0.0f;
        float px = a[0] + dx * u, py = a[1] + dy * u, d = (px - x) * (px - x) + (py - y) * (py - y);
        if (d < best) {
            best = d;
            out = {px, py, a[2] + (b[2] - a[2]) * u};
        }
    }
}

}  // namespace

void NavMesh::centroid(int t, float out[3]) const {
    const Tri& tr = tris[size_t(t)];
    for (int k = 0; k < 3; ++k) out[k] = (vert(tr.v[0])[k] + vert(tr.v[1])[k] + vert(tr.v[2])[k]) / 3;
}

float NavMesh::depth(int t) const {
    float c[3];
    centroid(t, c);
    return water - c[2];
}

bool NavMesh::wet(int t) const {
    return (tris[size_t(t)].flags & kWater) != 0 || (water > kDry && depth(t) > 90);
}

bool NavMesh::heightAt(int t, float x, float y, float& z) const {
    const Tri& tr = tris[size_t(t)];
    const float *a = vert(tr.v[0]), *b = vert(tr.v[1]), *c = vert(tr.v[2]);
    const float p[2] = {x, y};
    float area = cross2(a, b, c);
    if (std::fabs(area) < 1e-3f) return false;
    float u = cross2(b, c, p) / area, v = cross2(c, a, p) / area, w = 1 - u - v;
    if (u < -1e-3f || v < -1e-3f || w < -1e-3f) return false;
    z = a[2] * u + b[2] * v + c[2] * w;
    return true;
}

NavWorld::NavWorld(const EsmFile& esm) : esm_(esm) {
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("NAVM") || (r.flags & 0x20)) continue;
        const Record* c = esm.cellOf(r);
        if (!c) continue;
        byCell_[c->formId].push_back(r.formId);
        cellOf_[r.formId] = c->formId;
    }
}

const std::vector<uint32_t>& NavWorld::ofCell(uint32_t cell) const {
    auto it = byCell_.find(cell);
    return it == byCell_.end() ? none_ : it->second;
}

const NavMesh* NavWorld::mesh(uint32_t id) {
    auto it = meshes_.find(id);
    if (it != meshes_.end()) return it->second.get();
    auto& slot = meshes_[id];
    auto co = cellOf_.find(id);
    const Record* r = co == cellOf_.end() ? nullptr : esm_.byFormId(id);
    if (!r) return nullptr;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm_.subRecords(*r, subs, scratch)) return nullptr;
    auto m = std::make_unique<NavMesh>();
    m->id = id;
    m->cell = co->second;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("NVVX")) {
            m->verts.resize(s.size / 12 * 3);
            std::memcpy(m->verts.data(), s.data, m->verts.size() * 4);
        } else if (s.type == fourcc("NVTR")) {
            m->tris.resize(s.size / 16);
            std::memcpy(m->tris.data(), s.data, m->tris.size() * 16);
        } else if (s.type == fourcc("NVEX")) {
            for (uint32_t i = 0; i + 10 <= s.size; i += 10) m->links.push_back({rd<uint32_t>(s.data + i + 4), rd<uint16_t>(s.data + i + 8)});
        } else if (s.type == fourcc("NVDP")) {
            for (uint32_t i = 0; i + 8 <= s.size; i += 8) m->doors.push_back({rd<uint32_t>(s.data + i), rd<uint16_t>(s.data + i + 4)});
        }
    }
    const size_t nv = m->verts.size() / 3;
    for (const NavMesh::Tri& t : m->tris)
        for (uint16_t v : t.v)
            if (v >= nv) return nullptr;
    if (m->tris.empty()) return nullptr;
    if (waterOf) m->water = waterOf(m->cell, m->verts.data());
    m->first = next_;
    next_ += uint32_t(m->tris.size());
    float hi[2] = {-1e30f, -1e30f};
    m->min[0] = m->min[1] = 1e30f;
    for (size_t i = 0; i < nv; ++i)
        for (int k = 0; k < 2; ++k) {
            m->min[k] = std::min(m->min[k], m->verts[i * 3 + size_t(k)]);
            hi[k] = std::max(hi[k], m->verts[i * 3 + size_t(k)]);
        }
    m->nx = int((hi[0] - m->min[0]) / NavMesh::kCell) + 1;
    m->ny = int((hi[1] - m->min[1]) / NavMesh::kCell) + 1;
    m->grid.resize(size_t(m->nx) * size_t(m->ny));
    for (size_t t = 0; t < m->tris.size(); ++t) {
        float lo[2] = {1e30f, 1e30f}, up[2] = {-1e30f, -1e30f};
        for (uint16_t v : m->tris[t].v)
            for (int k = 0; k < 2; ++k) {
                lo[k] = std::min(lo[k], m->vert(v)[k]);
                up[k] = std::max(up[k], m->vert(v)[k]);
            }
        for (int y = int((lo[1] - m->min[1]) / NavMesh::kCell); y <= int((up[1] - m->min[1]) / NavMesh::kCell); ++y)
            for (int x = int((lo[0] - m->min[0]) / NavMesh::kCell); x <= int((up[0] - m->min[0]) / NavMesh::kCell); ++x)
                m->grid[size_t(y) * size_t(m->nx) + size_t(x)].push_back(uint16_t(t));
    }
    slot = std::move(m);
    return slot.get();
}

NavWorld::Spot NavWorld::locate(const std::vector<uint32_t>& cells, const float p[3], float maxOff) {
    Spot best;
    best.off = maxOff;
    for (uint32_t c : cells)
        for (uint32_t id : ofCell(c)) {
            const NavMesh* m = mesh(id);
            if (!m) continue;
            auto idx = [&](float v, int k) { return int(std::floor((v - m->min[k]) / NavMesh::kCell)); };
            // Se mira la casilla del punto y luego alrededor, mientras pueda haber algo más cerca
            int cx = idx(p[0], 0), cy = idx(p[1], 1);
            int rings = int(maxOff / NavMesh::kCell) + 1;
            for (int r = 0; r <= rings && (r == 0 || float(r - 1) * NavMesh::kCell < best.off); ++r)
                for (int y = std::max(0, cy - r); y <= std::min(m->ny - 1, cy + r); ++y)
                    for (int x = std::max(0, cx - r); x <= std::min(m->nx - 1, cx + r); ++x) {
                        if (std::max(std::abs(x - cx), std::abs(y - cy)) != r) continue;
                        for (uint16_t t : m->grid[size_t(y) * size_t(m->nx) + size_t(x)]) {
                            NavPoint q;
                            closestOnTri(*m, t, p[0], p[1], q);
                            float dx = q[0] - p[0], dy = q[1] - p[1], dz = std::fabs(q[2] - p[2]);
                            float d = std::sqrt(dx * dx + dy * dy) + dz;  // la altura cuenta: no saltar de piso
                            if (d < best.off) {
                                best.off = d;
                                best.mesh = m;
                                best.tri = t;
                                best.p = q;
                            }
                        }
                    }
        }
    return best;
}

bool NavWorld::randomNear(const std::vector<uint32_t>& cells, const float p[3], float r, uint32_t seed, NavPoint& out, float deepest) {
    int n = 0;
    bool dry = false;
    const bool anywhere = r >= kWholeCell;  // sin punto de partida: a cualquier altura
    for (uint32_t c : cells)
        for (uint32_t id : ofCell(c)) {
            const NavMesh* m = mesh(id);
            if (!m) continue;
            for (int t = 0; t < int(m->tris.size()); ++t) {
                float q[3];
                m->centroid(t, q);
                float dx = q[0] - p[0], dy = q[1] - p[1];
                if (!anywhere && (dx * dx + dy * dy > r * r || std::fabs(q[2] - p[2]) > 300)) continue;
                if (const bool d = m->water - q[2] <= deepest; d != dry) {
                    if (dry) continue;
                    dry = true;
                    n = 0;
                }
                // Muestreo de embalse: todos con la misma probabilidad
                seed = seed * 1664525u + 1013904223u;
                if ((seed >> 8) % uint32_t(++n) == 0) out = {q[0], q[1], q[2]};
            }
        }
    return n > 0;
}

bool NavWorld::path(const Spot& a, const Spot& b, std::vector<NavPoint>& out, bool& complete, int maxNodes,
                    const std::function<float(const NavPoint&)>& penalty, float wade, bool* shore) {
    if (shore) *shore = false;
    out.clear();
    complete = false;
    lastNodes_ = 0;
    if (!a || !b) return false;
    struct Node {
        const NavMesh* mesh;
        int tri;
        float g;
        NavPoint at;       // punto medio del lado por el que se entra
        uint32_t from;
        int8_t side;       // lado del triángulo anterior por el que se ha salido
        bool closed;
    };
    std::unordered_map<uint32_t, Node> nodes;
    using Open = std::pair<float, uint32_t>;
    std::priority_queue<Open, std::vector<Open>, std::greater<Open>> open;
    const uint32_t kNone = 0xFFFFFFFFu;
    const uint32_t start = a.mesh->first + uint32_t(a.tri), goal = b.mesh->first + uint32_t(b.tri);
    nodes[start] = {a.mesh, a.tri, 0, a.p, kNone, -1, false};
    open.push({dist3(a.p, b.p), start});
    uint32_t best = start;
    float bestH = dist3(a.p, b.p);
    // Si ya está donde no hace pie puede seguir por lo hondo, para salir; desde la orilla, no se entra
    const auto tooDeep = [wade](const NavMesh& m, int t, const NavPoint& at) { return m.water - at[2] > wade || m.depth(t) > wade; };
    const bool sunk = wade > 0 && a.mesh->water - a.p[2] > wade * 1.15f;
    bool wall = false;
    while (!open.empty()) {
        uint32_t k = open.top().second;
        open.pop();
        Node& cur = nodes[k];
        if (cur.closed) continue;
        cur.closed = true;
        if (k == goal) {
            best = k;
            complete = true;
            break;
        }
        if (++lastNodes_ > maxNodes) break;
        const Node n = cur;
        const NavMesh::Tri& tr = n.mesh->tris[size_t(n.tri)];
        for (int i = 0; i < 3; ++i) {
            if (tr.n[i] < 0) continue;
            const NavMesh* nm = n.mesh;
            int nt = tr.n[i];
            if (tr.external(i)) {
                if (size_t(nt) >= n.mesh->links.size()) continue;
                const NavMesh::Link& l = n.mesh->links[size_t(nt)];
                nm = mesh(l.mesh);
                nt = l.tri;
            }
            if (!nm || size_t(nt) >= nm->tris.size() || (nm != n.mesh && disabled.count(nm->id))) continue;
            const uint32_t nk = nm->first + uint32_t(nt);
            const float *va = n.mesh->vert(tr.v[i]), *vb = n.mesh->vert(tr.v[(i + 1) % 3]);
            // Se entra por el punto del lado más cercano al actual (mejor que el medio en triángulos largos)
            float ex = vb[0] - va[0], ey = vb[1] - va[1], el = ex * ex + ey * ey;
            float u = el > 1e-6f ? std::clamp(((n.at[0] - va[0]) * ex + (n.at[1] - va[1]) * ey) / el, 0.2f, 0.8f) : 0.5f;
            NavPoint at = {va[0] + ex * u, va[1] + ey * u, va[2] + (vb[2] - va[2]) * u};
            float step = dist3(n.at, at);
            if (wade >= 0) {
                if (wade > 0 && tooDeep(*nm, nt, at) && !(sunk && (k == start || tooDeep(*n.mesh, n.tri, n.at)))) {
                    wall = true;
                    continue;
                }
                const bool from = n.mesh->wet(n.tri), to = nm->wet(nt);
                if (from || to) step *= from == to ? 4.0f : 5.0f;
            }
            float g = n.g + step;
            if (penalty) g += penalty(at);
            auto it = nodes.find(nk);
            if (it != nodes.end() && (it->second.closed || it->second.g <= g)) continue;
            nodes[nk] = {nm, nt, g, at, k, int8_t(i), false};
            float h = dist3(at, b.p);
            if (h < bestH) bestH = h, best = nk;
            open.push({g + h * 1.1f, nk});
        }
    }
    if (shore) *shore = wall && !complete;
    // Lados que se cruzan, de la salida a la llegada
    struct Portal { NavPoint l, r; };
    std::vector<Portal> portals;
    for (uint32_t k = best; k != start;) {
        const Node& n = nodes[k];
        const Node& p = nodes[n.from];
        const NavMesh::Tri& tr = p.mesh->tris[size_t(p.tri)];
        const float *va = p.mesh->vert(tr.v[n.side]), *vb = p.mesh->vert(tr.v[(n.side + 1) % 3]);
        float c[3];
        p.mesh->centroid(p.tri, c);
        Portal q{{va[0], va[1], va[2]}, {vb[0], vb[1], vb[2]}};
        if (cross2(c, va, vb) > 0) std::swap(q.l, q.r);  // visto desde el triángulo, l a la izquierda
        // Se estrecha para no rozar las esquinas
        float w = dist3(q.l, q.r), in = std::min(14.0f, w * 0.35f) / std::max(w, 1e-3f);
        NavPoint l = q.l, r = q.r;
        for (size_t i = 0; i < 3; ++i) {
            q.l[i] = l[i] + (r[i] - l[i]) * in;
            q.r[i] = r[i] + (l[i] - r[i]) * in;
        }
        portals.push_back(q);
        k = n.from;
    }
    std::reverse(portals.begin(), portals.end());
    const NavPoint end = complete ? b.p : nodes[best].at;
    // Embudo: las esquinas del camino más corto por esos lados
    std::vector<std::pair<NavPoint, size_t>> corners;  // punto y portal en el que está
    {
        NavPoint apex = a.p, left = a.p, right = a.p;
        size_t li = 0, ri = 0;
        auto area = [](const NavPoint& p, const NavPoint& q, const NavPoint& r) { return cross2(p.data(), q.data(), r.data()); };
        auto same = [](const NavPoint& p, const NavPoint& q) {
            float x = p[0] - q[0], y = p[1] - q[1];
            return x * x + y * y < 0.01f;
        };
        size_t guard = 0;
        for (size_t i = 0; i <= portals.size() && guard < portals.size() * 20 + 100; ++i, ++guard) {
            const NavPoint l = i < portals.size() ? portals[i].l : end, r = i < portals.size() ? portals[i].r : end;
            if (area(apex, right, r) >= 0) {
                if (same(apex, right) || area(apex, left, r) < 0) right = r, ri = i;
                else {
                    corners.push_back({left, li});
                    apex = left;
                    size_t at = li;
                    left = right = apex;
                    ri = li = at;
                    i = at;
                    continue;
                }
            }
            if (area(apex, left, l) <= 0) {
                if (same(apex, left) || area(apex, right, l) > 0) left = l, li = i;
                else {
                    corners.push_back({right, ri});
                    apex = right;
                    size_t at = ri;
                    left = right = apex;
                    li = ri = at;
                    i = at;
                    continue;
                }
            }
        }
        corners.push_back({end, portals.size()});
    }
    // Puntos intermedios donde cambia la altura (escaleras, cuestas)
    NavPoint from = a.p;
    size_t pi = 0;
    for (const auto& [c, at] : corners) {
        for (; pi < at && pi < portals.size(); ++pi) {
            const Portal& q = portals[pi];
            float dx = c[0] - from[0], dy = c[1] - from[1], ex = q.r[0] - q.l[0], ey = q.r[1] - q.l[1];
            float den = dx * ey - dy * ex;
            if (std::fabs(den) < 1e-3f) continue;
            float u = std::clamp(((from[0] - q.l[0]) * dy - (from[1] - q.l[1]) * dx) / -den, 0.0f, 1.0f);
            NavPoint m = {q.l[0] + ex * u, q.l[1] + ey * u, q.l[2] + (q.r[2] - q.l[2]) * u};
            const NavPoint& prev = out.empty() ? a.p : out.back();
            float tot = std::hypot(c[0] - prev[0], c[1] - prev[1]), part = std::hypot(m[0] - prev[0], m[1] - prev[1]);
            if (tot < 1 || part < 1) continue;
            if (std::fabs(prev[2] + (c[2] - prev[2]) * part / tot - m[2]) > 6) out.push_back(m);
        }
        out.push_back(c);
        from = c;
    }
    return true;
}

}  // namespace f3
