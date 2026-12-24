#include "world/script_edits.h"

#include <algorithm>
#include <mutex>

namespace f3 {
namespace {
std::mutex mutex_;
ScriptEdits edits_;
}  // namespace

ScriptEdits scriptEdits() {
    std::lock_guard<std::mutex> lk(mutex_);
    return edits_;
}

void setScriptEdits(const ScriptEdits& e) {
    std::lock_guard<std::mutex> lk(mutex_);
    edits_ = e;
}

void addToFormList(uint32_t list, uint32_t form) {
    if (!list || !form) return;
    std::lock_guard<std::mutex> lk(mutex_);
    auto& v = edits_.forms[list];
    if (std::find(v.begin(), v.end(), form) == v.end()) v.push_back(form);
}

void addToLeveledList(uint32_t list, uint32_t item, int level, int count) {
    if (!list || !item || count <= 0) return;
    std::lock_guard<std::mutex> lk(mutex_);
    edits_.items[list].push_back({level, item, count});
}

void remapWater(uint32_t from, uint32_t to) {
    if (!from || !to) return;
    std::lock_guard<std::mutex> lk(mutex_);
    if (from == to) edits_.water.erase(from);
    else edits_.water[from] = to;
}

std::vector<uint32_t> addedForms(uint32_t list) {
    std::lock_guard<std::mutex> lk(mutex_);
    auto it = edits_.forms.find(list);
    return it == edits_.forms.end() ? std::vector<uint32_t>{} : it->second;
}

std::vector<AddedItem> addedItems(uint32_t list) {
    std::lock_guard<std::mutex> lk(mutex_);
    auto it = edits_.items.find(list);
    return it == edits_.items.end() ? std::vector<AddedItem>{} : it->second;
}

uint32_t waterNow(uint32_t watr) {
    std::lock_guard<std::mutex> lk(mutex_);
    auto it = edits_.water.find(watr);
    return it == edits_.water.end() ? watr : it->second;
}

}  // namespace f3
