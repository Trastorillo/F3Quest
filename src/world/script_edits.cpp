#include "world/script_edits.h"

#include <algorithm>
#include <mutex>

namespace f3 {
namespace {
struct State {
    std::mutex mutex;
    ScriptEdits edits;
};
State shared_;
thread_local State* apart_ = nullptr;
State& state() { return apart_ ? *apart_ : shared_; }
}  // namespace

std::shared_ptr<void> scriptEditsApart() {
    State* prev = apart_;
    apart_ = new State;
    return std::shared_ptr<void>(apart_, [prev](void* p) { apart_ = prev, delete static_cast<State*>(p); });
}

ScriptEdits scriptEdits() {
    State& st = state();
    std::lock_guard<std::mutex> lk(st.mutex);
    return st.edits;
}

void setScriptEdits(const ScriptEdits& e) {
    State& st = state();
    std::lock_guard<std::mutex> lk(st.mutex);
    st.edits = e;
}

void addToFormList(uint32_t list, uint32_t form) {
    if (!list || !form) return;
    State& st = state();
    std::lock_guard<std::mutex> lk(st.mutex);
    auto& v = st.edits.forms[list];
    if (std::find(v.begin(), v.end(), form) == v.end()) v.push_back(form);
}

void addToLeveledList(uint32_t list, uint32_t item, int level, int count) {
    if (!list || !item || count <= 0) return;
    State& st = state();
    std::lock_guard<std::mutex> lk(st.mutex);
    st.edits.items[list].push_back({level, item, count});
}

void remapWater(uint32_t from, uint32_t to) {
    if (!from || !to) return;
    State& st = state();
    std::lock_guard<std::mutex> lk(st.mutex);
    if (from == to) st.edits.water.erase(from);
    else st.edits.water[from] = to;
}

std::vector<uint32_t> addedForms(uint32_t list) {
    State& st = state();
    std::lock_guard<std::mutex> lk(st.mutex);
    auto it = st.edits.forms.find(list);
    return it == st.edits.forms.end() ? std::vector<uint32_t>{} : it->second;
}

std::vector<AddedItem> addedItems(uint32_t list) {
    State& st = state();
    std::lock_guard<std::mutex> lk(st.mutex);
    auto it = st.edits.items.find(list);
    return it == st.edits.items.end() ? std::vector<AddedItem>{} : it->second;
}

uint32_t waterNow(uint32_t watr) {
    State& st = state();
    std::lock_guard<std::mutex> lk(st.mutex);
    auto it = st.edits.water.find(watr);
    return it == st.edits.water.end() ? watr : it->second;
}

}  // namespace f3
