#include "game_files.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>

#include "esm.h"

namespace f3 {
namespace {

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

bool isDir(const std::string& p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0 && (st.st_mode & S_IFDIR);
}

bool isFile(const std::string& p) {
    FILE* f = std::fopen(p.c_str(), "rb");
    if (f) std::fclose(f);
    return f != nullptr;
}

std::string stem(const std::string& plugin) {
    size_t dot = plugin.find_last_of('.');
    return dot == std::string::npos ? plugin : plugin.substr(0, dot);
}

}  // namespace

const std::vector<std::string>& gamePlugins() {
    static const std::vector<std::string> k = {"Fallout3.esm",     "Anchorage.esm",    "ThePitt.esm",
                                               "BrokenSteel.esm",  "PointLookout.esm", "Zeta.esm"};
    return k;
}

std::vector<std::string> pluginArchives(const std::string& plugin) {
    if (lower(plugin) == "fallout3.esm") return {"Fallout - Meshes.bsa", "Fallout - Textures.bsa", "Fallout - Misc.bsa"};
    return {stem(plugin) + " - Main.bsa"};
}

std::vector<std::string> pluginSoundArchives(const std::string& plugin) {
    if (lower(plugin) == "fallout3.esm") return {"Fallout - Sound.bsa", "Fallout - Voices.bsa", "Fallout - MenuVoices.bsa"};
    return {stem(plugin) + " - Main.bsa", stem(plugin) + " - Sounds.bsa"};
}

std::string gameDataDir(const std::string& path) {
    if (isDir(path)) return path;
    size_t sl = path.find_last_of("/\\");
    return sl == std::string::npos ? "." : path.substr(0, sl);
}

bool loadGame(EsmFile& esm, const std::string& path, std::string* error, std::vector<std::string>* missing) {
    std::string dir = gameDataDir(path);
    if (!isDir(path)) {
        size_t sl = path.find_last_of("/\\");
        std::string name = sl == std::string::npos ? path : path.substr(sl + 1);
        if (lower(name) != "fallout3.esm") return esm.load(path, error);  // un plugin suelto
    }
    if (!esm.load(dir + "/Fallout3.esm", error)) return false;
    const char* noDlc = std::getenv("F3_SIN_DLC");
    if (noDlc && *noDlc && std::strcmp(noDlc, "0") != 0) return true;
    for (size_t i = 1; i < gamePlugins().size(); ++i) {
        const std::string p = dir + "/" + gamePlugins()[i];
        if (!isFile(p)) {
            if (missing) missing->push_back(gamePlugins()[i]);
            continue;
        }
        std::string err;
        if (!esm.addPlugin(p, &err)) {
            if (error) *error = err;
            return false;
        }
    }
    return true;
}

}  // namespace f3
