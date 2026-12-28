#include "world/leveled.h"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace f3 {
namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
int rd16s(const uint8_t* p) { return int16_t(p[0] | (p[1] << 8)); }

thread_local uint32_t tlRef = 0;
std::mutex mutex_;
std::unordered_map<uint32_t, LeveledSpawn> spawns_;
int playerLevel_ = 1;
std::unordered_map<uint32_t, double> globals_;

uint32_t mix(uint32_t h) {
    h ^= h >> 16;
    h *= 0x85ebca6bu;
    h ^= h >> 13;
    h *= 0xc2b2ae35u;
    return h ^ (h >> 16);
}

}  // namespace

LeveledScope::LeveledScope(uint32_t ref) : prev_(tlRef) { tlRef = ref; }
LeveledScope::~LeveledScope() { tlRef = prev_; }
uint32_t LeveledScope::current() { return tlRef; }

void setLeveledPlayerLevel(int level) {
    std::lock_guard<std::mutex> lk(mutex_);
    playerLevel_ = std::max(1, level);
}

LeveledSpawn currentSpawn() {
    std::lock_guard<std::mutex> lk(mutex_);
    if (!tlRef) return {playerLevel_, 0};
    LeveledSpawn& s = spawns_.emplace(tlRef, LeveledSpawn{0, 0}).first->second;
    if (s.level <= 0) s.level = playerLevel_;
    return s;
}

uint32_t spawnSeed(uint32_t salt) {
    if (!tlRef) return 0;
    return mix(tlRef * 2654435761u + currentSpawn().seed * 7919u + mix(salt));
}

void forgetSpawn(uint32_t ref) {
    std::lock_guard<std::mutex> lk(mutex_);
    LeveledSpawn& s = spawns_[ref];
    s.level = 0;
    ++s.seed;
}

std::map<uint32_t, std::pair<int, uint32_t>> dumpSpawns() {
    std::lock_guard<std::mutex> lk(mutex_);
    std::map<uint32_t, std::pair<int, uint32_t>> out;
    for (const auto& [id, s] : spawns_) out[id] = {s.level, s.seed};
    return out;
}

void restoreSpawns(const std::map<uint32_t, std::pair<int, uint32_t>>& m) {
    std::lock_guard<std::mutex> lk(mutex_);
    spawns_.clear();
    for (const auto& [id, s] : m) spawns_[id] = {s.first, s.second};
}

void setListGlobal(uint32_t glob, double value) {
    std::lock_guard<std::mutex> lk(mutex_);
    globals_[glob] = value;
}

double listGlobal(const EsmFile& esm, uint32_t glob) {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (auto it = globals_.find(glob); it != globals_.end()) return it->second;
    }
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (const Record* r = esm.byFormId(glob); r && r->type == fourcc("GLOB") && esm.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("FLTV") && s.size >= 4) {
                float v;
                std::memcpy(&v, s.data, 4);
                return v;
            }
    return 0;
}

uint32_t pickLeveled(const EsmFile& esm, uint32_t id, uint32_t wantType, int depth) {
    const Record* r = esm.byFormId(id);
    if (!r || depth > 6) return 0;
    if (r->type == wantType) return id;
    if (r->type != fourcc("LVLI") && r->type != fourcc("LVLN") && r->type != fourcc("LVLC")) return 0;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(*r, subs, scratch)) return 0;
    const int level = currentSpawn().level;
    uint8_t flags = 0;
    int best = -1, lowest = 1 << 20;
    std::vector<std::pair<int, uint32_t>> all;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("LVLF") && s.size >= 1) flags = s.data[0];
        else if (s.type == fourcc("LVLO") && s.size >= 8) {
            int lv = rd16s(s.data);
            all.push_back({lv, rd32(s.data + 4)});
            if (lv <= level) best = std::max(best, lv);
            lowest = std::min(lowest, lv);
        }
    }
    if (all.empty()) return 0;
    if (best < 0) best = lowest;  // nadie de ese nivel: los más flojos
    std::vector<uint32_t> ok;
    for (const auto& [lv, f] : all)
        if (lv == best || ((flags & 1) && lv <= level)) ok.push_back(f);  // 0x1: de todos los niveles hasta el suyo
    size_t first = spawnSeed(id) % ok.size();
    for (size_t k = 0; k < ok.size(); ++k)
        if (uint32_t got = pickLeveled(esm, ok[(first + k) % ok.size()], wantType, depth + 1)) return got;
    return 0;
}

bool usesLeveledTemplate(const EsmFile& esm, uint32_t base) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (int depth = 0; base && depth < 6; ++depth) {
        const Record* r = esm.byFormId(base);
        if (!r) return false;
        if (r->type == fourcc("LVLN") || r->type == fourcc("LVLC")) return true;
        if (!esm.subRecords(*r, subs, scratch)) return false;
        base = 0;
        for (const SubRecord& s : subs)
            if (s.type == fourcc("TPLT") && s.size >= 4) base = rd32(s.data);
    }
    return false;
}

}  // namespace f3
