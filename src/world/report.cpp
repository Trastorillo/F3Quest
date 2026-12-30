#include "world/report.h"

#include <cctype>
#include <initializer_list>
#include <regex>
#include <sstream>

namespace f3 {
namespace {

bool holds(const std::string& s, std::initializer_list<const char*> words) {
    for (const char* w : words)
        if (s.find(w) != std::string::npos) return true;
    return false;
}

std::string encode(const std::string& s) {
    static const char* const kHex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += char(c);
        else out += '%', out += kHex[c >> 4], out += kHex[c & 15];
    }
    return out;
}

}  // namespace

std::string reportLog(const std::string& raw, bool brief) {
    static const std::regex ip4(R"((\d{1,3}\.){3}\d{1,3}(:\d+)?)"), ip6(R"([0-9a-fA-F]{1,4}(:[0-9a-fA-F]{0,4}){4,})");
    std::istringstream in(raw);
    std::string out, line;
    while (std::getline(in, line)) {
        if (holds(line, {"baliza", "Baliza", "anfitri", "visita", "Visita", "amigo", "Live Report", "Port Dev", "online", "content:", "://", " voz: abierta"})) continue;
        if (brief && holds(line, {" ms de ", " ms:", ", ms", " fps", "audio: ", "calor: ", "resplandores", "sombras", "efectos: ", "exterior: ", "reloj de la GPU", "contadores"})) continue;
        line = std::regex_replace(line, ip4, "[ip]");
        out += std::regex_replace(line, ip6, "[ip]") + "\n";
    }
    return out;
}

std::string reportUrl(const ReportInfo& i, const std::string& log) {
    std::string body = "**What happened?**\n\n\n**What were you doing just before?**\n\n\n---\nF3Quest " + i.version + ", " + i.headset;
    if (!i.place.empty()) body += "\nPlace: " + i.place;
    if (!i.state.empty()) body += "\n" + i.state;
    body += "\n\nThe full log is copied: paste it below (hold, then Paste).\n\n";
    const std::string open = "Last lines of the log:\n```\n", close = "```\n";
    const std::string start = "https://github.com/Trastorillo/F3Quest/issues/new?title=" + encode("[" + i.version + "] ") + "&body=" + encode(body + open);
    // Desde el final, por líneas enteras
    std::string tail;
    size_t at = log.size();
    while (at > 0) {
        const size_t nl = at < 2 ? std::string::npos : log.rfind('\n', at - 2), from = nl == std::string::npos ? 0 : nl + 1;
        const std::string line = encode(log.substr(from, at - from));
        if (start.size() + line.size() + tail.size() + encode(close).size() > kReportUrl) break;
        tail = line + tail;
        at = from;
    }
    return start + tail + encode(close);
}

}  // namespace f3
