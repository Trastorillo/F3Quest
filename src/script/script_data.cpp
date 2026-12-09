#include "script/script_data.h"

#include <cstring>

namespace f3 {
namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }

std::string cstr(const SubRecord& s) {
    return std::string(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
}

}  // namespace

bool isScriptSub(uint32_t t) {
    return t == fourcc("SCHR") || t == fourcc("SCDA") || t == fourcc("SCTX") || t == fourcc("SLSD") ||
           t == fourcc("SCVR") || t == fourcc("SCRO") || t == fourcc("SCRV");
}

size_t readScriptSubs(const std::vector<SubRecord>& subs, size_t i, ScriptCode& out) {
    bool sawHeader = false;
    for (; i < subs.size() && isScriptSub(subs[i].type); ++i) {
        const SubRecord& s = subs[i];
        if (s.type == fourcc("SCHR")) {
            if (sawHeader) break;  // empieza otro guion pegado a este
            sawHeader = true;
            if (s.size >= 20) {
                out.varCount = rd32(s.data + 12);
                out.type = rd16(s.data + 16);
                out.flags = rd16(s.data + 18);
            }
        } else if (s.type == fourcc("SCDA")) {
            out.code.assign(s.data, s.data + s.size);
        } else if (s.type == fourcc("SCTX")) {
            out.source.assign(reinterpret_cast<const char*>(s.data), s.size);
        } else if (s.type == fourcc("SLSD")) {
            ScriptVar v;
            if (s.size >= 17) {
                v.index = rd32(s.data);
                v.isInt = (s.data[16] & 1) != 0;
            }
            out.vars.push_back(v);
        } else if (s.type == fourcc("SCVR")) {
            if (!out.vars.empty()) out.vars.back().name = cstr(s);
        } else if (s.type == fourcc("SCRO")) {
            if (s.size >= 4) out.refs.push_back({false, rd32(s.data)});
        } else if (s.type == fourcc("SCRV")) {
            if (s.size >= 4) out.refs.push_back({true, rd32(s.data)});
        }
    }
    return i;
}

bool loadScript(const EsmFile& esm, const Record& r, ScriptCode& out) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(r, subs, scratch)) return false;
    out = ScriptCode{};
    out.formId = r.formId;
    for (size_t i = 0; i < subs.size();) {
        if (subs[i].type == fourcc("EDID")) {
            out.edid = cstr(subs[i]);
            ++i;
        } else if (subs[i].type == fourcc("SCHR")) {
            i = readScriptSubs(subs, i, out);
        } else {
            ++i;
        }
    }
    return true;
}

}  // namespace f3
