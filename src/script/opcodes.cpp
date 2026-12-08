#include "script/opcodes.h"

#include <cstring>

namespace f3 {
namespace {

struct OpName {
    uint16_t op;
    const char* name;
};

// Ordenada por opcode
const OpName kOps[] = {
#include "script/opcodes_table.inc"
};

bool ieq(const char* a, const std::string& b) {
    size_t n = std::strlen(a);
    if (n != b.size()) return false;
    for (size_t i = 0; i < n; ++i) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = char(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = char(y - 'A' + 'a');
        if (x != y) return false;
    }
    return true;
}

}  // namespace

const char* opcodeName(uint16_t op) {
    size_t lo = 0, hi = sizeof(kOps) / sizeof(kOps[0]);
    while (lo < hi) {
        size_t m = (lo + hi) / 2;
        if (kOps[m].op < op) lo = m + 1;
        else hi = m;
    }
    return lo < sizeof(kOps) / sizeof(kOps[0]) && kOps[lo].op == op ? kOps[lo].name : nullptr;
}

uint16_t opcodeByName(const std::string& name) {
    for (const OpName& o : kOps)
        if (ieq(o.name, name)) return o.op;
    return 0;
}

}  // namespace f3
