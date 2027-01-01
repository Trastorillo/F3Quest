#include "data/own_textures.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <memory>

#include "data/bsa.h"
#include "data/dds.h"
#include "data/nif.h"

namespace f3 {
namespace {

constexpr size_t kHeader = 128;
uint32_t get(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }
void put(std::vector<uint8_t>& d, size_t at, uint32_t v) { std::memcpy(&d[at], &v, 4); }

// Las que hacen otra cosa con sus puntos que pintarlos: los menús, recortados por sitios fijos, y las caras, que se hornean con
// mapas a juego
bool apart(const std::string& path) {
    for (const char* p : {"textures\\interface\\", "textures\\characters\\facemods\\", "textures\\facegen\\", "textures\\vats\\"})
        if (!path.compare(0, std::strlen(p), p)) return true;
    return false;
}

// A la mitad, punto a punto, hasta caber
void halve(Image& im, int side) {
    while (im.width > side || im.height > side) {
        const int w = std::max(1, im.width / 2), h = std::max(1, im.height / 2);
        std::vector<uint8_t> to(size_t(w) * size_t(h) * 4);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                for (int k = 0; k < 4; ++k) {
                    int sum = 0;
                    for (int dy = 0; dy < 2; ++dy)
                        for (int dx = 0; dx < 2; ++dx)
                            sum += im.rgba[(size_t(std::min(y * 2 + dy, im.height - 1)) * size_t(im.width) + size_t(std::min(x * 2 + dx, im.width - 1))) * 4 + size_t(k)];
                    to[(size_t(y) * size_t(w) + size_t(x)) * 4 + size_t(k)] = uint8_t((sum + 2) / 4);
                }
        im.rgba = std::move(to), im.width = w, im.height = h;
    }
}

// Sin comprimir y con un solo nivel: los demás los hace la gráfica
std::vector<uint8_t> bare(const Image& im, bool alpha) {
    std::vector<uint8_t> d(kHeader, 0);
    std::memcpy(d.data(), "DDS ", 4);
    put(d, 4, 124), put(d, 8, 0x100F), put(d, 12, uint32_t(im.height)), put(d, 16, uint32_t(im.width)), put(d, 20, uint32_t(im.width) * 4), put(d, 28, 1);
    put(d, 76, 32), put(d, 80, alpha ? 0x41 : 0x40), put(d, 88, 32);
    put(d, 92, 0xFF), put(d, 96, 0xFF00), put(d, 100, 0xFF0000), put(d, 104, alpha ? 0xFF000000u : 0), put(d, 108, 0x1000);
    d.insert(d.end(), im.rgba.begin(), im.rgba.end());
    return d;
}

}  // namespace

void OwnTextures::set(const std::vector<std::string>& names, std::function<std::FILE*(int)> open) {
    index_.clear(), open_ = std::move(open);
    for (size_t i = 0; i < names.size(); ++i) {
        const std::string p = BsaArchive::normalize("textures\\" + names[i]);
        if (p.size() > 4 && !p.compare(p.size() - 4, 4, ".dds") && !apart(p)) index_[p] = int(i);
    }
}

bool OwnTextures::read(const std::string& path, std::vector<uint8_t>& out, int side) const {
    const auto it = index_.find(path);
    if (it == index_.end() || !open_) return false;
    const auto fail = [&] { return ++failed_, out.clear(), false; };
    const std::unique_ptr<std::FILE, int (*)(std::FILE*)> f(open_(it->second), std::fclose);
    if (!f) return fail();
    std::fseek(f.get(), 0, SEEK_END);
    const long all = std::ftell(f.get());
    std::vector<uint8_t> d(kHeader);
    if (all <= long(kHeader) || std::fseek(f.get(), 0, SEEK_SET) || std::fread(d.data(), 1, kHeader, f.get()) != kHeader || std::memcmp(d.data(), "DDS ", 4)) return fail();
    const size_t size = size_t(all);
    int h = int(get(&d[12])), w = int(get(&d[16]));
    const uint32_t flags = get(&d[80]), code = get(&d[84]);
    const size_t block = !(flags & 4) ? 0 : code == 0x31545844 ? 8 : code == 0x33545844 || code == 0x35545844 ? 16 : 0;
    uint32_t mips = std::max(1u, get(&d[28]));
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192) return fail();
    if (isReliefPath(path)) side = std::min(side, kRelief);
    const bool cube = (get(&d[112]) & 0x200) != 0;
    if (block && !cube && mips > 2 && !(w % 4) && !(h % 4)) {
        // Lo normal: se salta lo que sobra y se lee de ahí al final
        size_t skip = 0;
        while (mips > 1 && (w > side || h > side)) {
            skip += size_t((w + 3) / 4) * size_t((h + 3) / 4) * block;
            w = std::max(1, w / 2), h = std::max(1, h / 2), --mips;
        }
        if ((w % 4) || (h % 4) || kHeader + skip + size_t((w + 3) / 4) * size_t((h + 3) / 4) * block > size) return fail();
        put(d, 12, uint32_t(h)), put(d, 16, uint32_t(w)), put(d, 20, uint32_t(size_t((w + 3) / 4) * size_t((h + 3) / 4) * block)), put(d, 28, mips);
        const size_t rest = size - kHeader - skip;
        d.resize(kHeader + rest);
        if (std::fseek(f.get(), long(kHeader + skip), SEEK_SET) || std::fread(&d[kHeader], 1, rest, f.get()) != rest) return fail();
        out = std::move(d), ++served_;
        return true;
    }
    d.resize(size);
    if (std::fread(&d[kHeader], 1, size - kHeader, f.get()) != size - kHeader) return fail();
    if (!cube) {
        // Sin sus niveles pequeños, o sin comprimir: se reduce aquí
        Image im;
        if (!decodeDds(d.data(), size, im, mips > 1 ? std::min(side, kBare) : 8192)) return fail();
        halve(im, std::min(side, kBare));
        bool alpha = ddsHasAlpha(d.data(), size);
        if (!isReliefPath(path)) for (size_t i = 3; !alpha && i < im.rgba.size(); i += 4) alpha = im.rgba[i] < 255;
        d = bare(im, alpha);
    }
    out = std::move(d), ++served_;
    return true;
}

bool openOwnTextures(OwnTextures& own, const std::string& folder) {
    namespace fs = std::filesystem;
    std::error_code e;
    std::vector<std::string> names;
    auto paths = std::make_shared<std::vector<std::string>>();
    for (fs::recursive_directory_iterator i(folder, e), end; !e && i != end; i.increment(e))
        if (i->is_regular_file(e)) names.push_back(fs::relative(i->path(), folder, e).string()), paths->push_back(i->path().string());
    own.set(names, [paths](int i) { return std::fopen((*paths)[size_t(i)].c_str(), "rb"); });
    return own.count() > 0;
}

}  // namespace f3
