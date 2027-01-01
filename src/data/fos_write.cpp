#include "data/fos_write.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "data/charset.h"
#include "data/esm.h"

namespace f3 {
namespace {

uint32_t u32At(const std::vector<uint8_t>& b, size_t at) {
    uint32_t v = 0;
    if (at + 4 <= b.size()) std::memcpy(&v, &b[at], 4);
    return v;
}
void setU32(std::vector<uint8_t>& b, size_t at, uint32_t v) { std::memcpy(&b[at], &v, 4); }

constexpr size_t kTable = 0x6E;  // lo que ocupa la tabla

}  // namespace

FosOut& FosOut::rawRef(uint32_t id) {
    const uint32_t c = patch_->code(id);
    bytes.push_back(uint8_t(c >> 16)), bytes.push_back(uint8_t(c >> 8)), bytes.push_back(uint8_t(c));
    return *this;
}

FosOut& FosOut::count(size_t n) {
    if (n < 64) raw(uint8_t(n << 2));
    else if (n < 16384) raw(uint16_t(n << 2 | 1));
    else raw(uint32_t(n << 2 | 2));
    return bar();
}

FosPatch::FosPatch(const FosFile& file, const EsmFile& esm) : level(file.level), place(file.place), played(file.played), stats(file.stats), file_(file) {
    order_.assign(esm.plugins().size(), -1);
    for (size_t i = 0; i < file.plugins.size(); ++i)
        if (const int here = esm.pluginIndex(file.plugins[i]); here >= 0 && size_t(here) < order_.size()) order_[size_t(here)] = int(i);
    const std::vector<uint8_t>& b = *file.bytes_;
    const size_t at = u32At(b, file.table_);
    const uint32_t n = u32At(b, at);
    ids_.reserve(n + 4096);
    for (uint32_t i = 0; i < n && at + 8 + size_t(i) * 4 <= b.size(); ++i) {
        ids_.push_back(u32At(b, at + 4 + size_t(i) * 4));
        if (ids_.back()) index_.emplace(ids_.back(), i + 1);
    }
    // El número de lo próximo que se cree: por encima de todo lo que ya hay
    FosReader t(file, b.data(), b.size());
    t.seek(u32At(b, file.table_ + 8));
    for (uint32_t i = u32At(b, file.table_ + 20); i && t.ok(); --i) {
        const uint32_t type = t.raw<uint32_t>(), size = t.raw<uint32_t>();
        if (type == 1) nextId_ = u32At(b, t.at()) & 0xFFFFFF;
        t.skip(size);
    }
    for (const FosForm& x : file.forms)
        if (x.created()) nextId_ = std::max(nextId_, (x.id & 0xFFFFFF) + 1);
}

bool FosPatch::knows(uint32_t id) const { return id >> 24 == 0xFF || (size_t(id >> 24) < order_.size() && order_[id >> 24] >= 0); }

uint32_t FosPatch::code(uint32_t id) {
    if (!id || !knows(id)) return 0;
    if (id >> 24 == 0xFF) return 2u << 22 | (id & 0x3FFFFF);
    const uint32_t there = uint32_t(order_[id >> 24]) << 24 | (id & 0xFFFFFF);
    const auto [it, fresh] = index_.emplace(there, uint32_t(ids_.size()) + 1);
    if (fresh) ids_.push_back(there);
    return it->second;
}

void FosPatch::player(uint32_t world, uint32_t cell, const float pos[3]) {
    moved_ = true, world_ = world, cell_ = cell;
    std::copy(pos, pos + 3, pos_);
}

void FosPatch::picture(const uint8_t* rgba, int w, int h) {
    const int W = file_.shotW, H = file_.shotH;
    if (!rgba || w < 1 || h < 1) return;
    shot_.resize(size_t(W) * size_t(H) * 3);
    const float scale = std::min(float(w) / float(W), float(h) / float(H));  // de la forma de la suya: se recorta lo que sobra
    const float left = (float(w) - scale * float(W)) / 2, top = (float(h) - scale * float(H)) / 2;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const int sx = std::clamp(int(left + (float(x) + 0.5f) * scale), 0, w - 1), sy = std::clamp(int(top + (float(y) + 0.5f) * scale), 0, h - 1);
            std::memcpy(&shot_[(size_t(y) * size_t(W) + size_t(x)) * 3], rgba + (size_t(sy) * size_t(w) + size_t(sx)) * 4, 3);
        }
}

void FosPatch::write(std::vector<uint8_t>& out, uint32_t ref, const Form& x) const {
    const size_t n = x.data.size();
    const int width = n < 256 ? 0 : n < 65536 ? 1 : 2;
    for (int s : {16, 8, 0}) out.push_back(uint8_t(ref >> s));
    for (int s : {0, 8, 16, 24}) out.push_back(uint8_t(x.flags >> s));
    out.push_back(uint8_t(x.type | width << 6)), out.push_back(uint8_t(file_.formVersion));
    for (int i = 0; i < (1 << width); ++i) out.push_back(uint8_t(n >> (8 * i)));
    out.insert(out.end(), x.data.begin(), x.data.end());
}

std::vector<uint8_t> FosPatch::build() {
    const std::vector<uint8_t>& b = *file_.bytes_;
    const size_t table = file_.table_;
    const size_t idsAt = u32At(b, table), restAt = u32At(b, table + 4), data1 = u32At(b, table + 8), changed = u32At(b, table + 12), data2 = u32At(b, table + 16);
    const uint32_t count1 = u32At(b, table + 20), count = u32At(b, table + 28);
    const size_t idsEnd = idsAt + 4 + size_t(u32At(b, idsAt)) * 4;
    // Todo va seguido y en este orden; si en alguna no es así, mejor no tocarla
    if (table + kTable != data1 || !(data1 <= changed && changed <= data2 && data2 <= idsAt && idsEnd <= restAt && restAt <= b.size())) return {};
    std::vector<uint8_t> out;
    out.reserve(b.size() + (1u << 20));
    auto put32 = [&](uint32_t v) { for (int s : {0, 8, 16, 24}) out.push_back(uint8_t(v >> s)); };

    // ---- la cabecera: se copia campo a campo, con otro nivel, otro sitio y otro tiempo
    FosReader r(file_, b.data(), b.size());
    auto text = [&] { const uint16_t n = r.get<uint16_t>(); if (n) r.skip(n), r.bar(); };
    bool good = false;
    size_t levelAt = 0, end = 0;
    for (int language = 0; language < 2 && !good; ++language) {
        r.seek(15);
        r.get<uint32_t>();
        if (language) r.skip(64), r.bar();
        const uint32_t w = r.get<uint32_t>(), h = r.get<uint32_t>();
        r.get<uint32_t>();
        text(), text();
        levelAt = r.at();
        const int lv = int(r.get<uint32_t>());
        text(), text();
        end = r.at();
        good = r.ok() && int(w) == file_.shotW && int(h) == file_.shotH && lv == file_.level;
    }
    if (!good || end > file_.head_) return {};
    std::vector<uint8_t> head(b.begin() + 15, b.begin() + long(levelAt));
    FosOut o(*this);
    o.u32(uint32_t(level));
    const int secs = int(played);
    char time[32];
    std::snprintf(time, sizeof time, "%03d.%02d.%02d", secs / 3600, secs / 60 % 60, secs % 60);
    for (const std::string& s : {utf8ToGameText(place), std::string(time)}) {
        o.put(uint16_t(s.size()));
        if (!s.empty()) o.copy(reinterpret_cast<const uint8_t*>(s.data()), reinterpret_cast<const uint8_t*>(s.data()) + s.size()).bar();
    }
    head.insert(head.end(), o.bytes.begin(), o.bytes.end());
    head.insert(head.end(), b.begin() + long(end), b.begin() + long(file_.head_));
    out.insert(out.end(), b.begin(), b.begin() + 11);
    put32(uint32_t(head.size()));
    out.insert(out.end(), head.begin(), head.end());
    const size_t px = size_t(file_.shotW) * size_t(file_.shotH) * 3;
    if (shot_.size() == px) out.insert(out.end(), shot_.begin(), shot_.end());
    else out.insert(out.end(), b.begin() + long(file_.head_), b.begin() + long(file_.head_ + px));
    out.insert(out.end(), b.begin() + long(file_.head_ + px), b.begin() + long(table));

    const size_t newTable = out.size();
    out.insert(out.end(), b.begin() + long(table), b.begin() + long(table + kTable));

    // ---- datos globales
    setU32(out, newTable + 8, uint32_t(out.size()));
    FosReader t(file_, b.data(), b.size());
    t.seek(data1);
    for (uint32_t i = 0; i < count1; ++i) {
        const uint32_t type = t.raw<uint32_t>(), size = t.raw<uint32_t>();
        const size_t at = t.at();
        t.skip(size);
        if (!t.ok()) return {};
        std::vector<uint8_t> d(b.begin() + long(at), b.begin() + long(at + size));
        FosReader g(file_, b.data() + at, size);
        if (type == 0 && size >= 5 + stats.size() * 5) {
            g.get<uint32_t>();
            for (uint32_t v : stats) std::memcpy(&d[g.at()], &v, 4), g.skip(5);
        } else if (type == 1 && moved_) {
            g.get<uint32_t>(), g.ref(), g.get<int32_t>(), g.get<int32_t>(), g.ref(), g.skip(12), g.bar();
            if (!g.ok()) return {};
            FosOut w(*this);
            w.u32(nextId_ | 0xFF000000u).ref(world_);
            for (int k : {0, 1}) w.put(world_ ? int32_t(std::floor(pos_[k] / 4096)) : 0);
            w.ref(cell_);
            for (float v : pos_) w.raw(v);
            w.bar().copy(b.data() + at + g.at(), b.data() + at + size);
            d = std::move(w.bytes);
        } else if (type == 3) {
            for (uint32_t k = g.count(); k && g.ok(); --k) {
                const auto it = globals.find(g.ref());
                if (g.ok() && it != globals.end() && g.left() >= 5) std::memcpy(&d[g.at()], &it->second, 4);
                g.skip(5);
            }
        }
        put32(type), put32(uint32_t(d.size()));
        out.insert(out.end(), d.begin(), d.end());
    }
    if (t.at() != changed) return {};

    // ---- las formas cambiadas
    setU32(out, newTable + 12, uint32_t(out.size()));
    for (uint32_t i = 0; i < count; ++i) {
        const size_t at = t.at();
        t.skip(7);
        const uint8_t kind = t.raw<uint8_t>();
        t.skip(1);
        const int width = kind >> 6;
        t.skip(width == 0 ? t.raw<uint8_t>() : width == 1 ? t.raw<uint16_t>() : t.raw<uint32_t>());
        if (!t.ok()) return {};
        const auto it = changed_.find(at);
        if (it == changed_.end()) out.insert(out.end(), b.begin() + long(at), b.begin() + long(t.at()));
        else write(out, uint32_t(b[at]) << 16 | uint32_t(b[at + 1]) << 8 | b[at + 2], it->second);
    }
    if (t.at() != data2) return {};
    for (const Form& x : added_) write(out, code(x.id), x);
    setU32(out, newTable + 28, count + uint32_t(added_.size()));
    setU32(out, newTable + 16, uint32_t(out.size()));
    out.insert(out.end(), b.begin() + long(data2), b.begin() + long(idsAt));

    setU32(out, newTable, uint32_t(out.size()));
    put32(uint32_t(ids_.size()));
    for (uint32_t id : ids_) put32(id);
    setU32(out, newTable + 4, uint32_t(out.size() + (restAt - idsEnd)));
    out.insert(out.end(), b.begin() + long(idsEnd), b.end());
    return out;
}

}  // namespace f3
