#include "dds.h"

#include <cstring>

namespace f3 {
namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }

void setErr(std::string* e, const std::string& m) {
    if (e) *e = m;
}

void color565(uint16_t c, uint8_t* o) {
    o[0] = uint8_t(((c >> 11) & 31) * 255 / 31);
    o[1] = uint8_t(((c >> 5) & 63) * 255 / 63);
    o[2] = uint8_t((c & 31) * 255 / 31);
    o[3] = 255;
}

// Bloque de color DXT (8 bytes) -> 16 píxeles RGBA
void colorBlock(const uint8_t* b, uint8_t px[16][4], bool dxt1) {
    uint16_t c0 = uint16_t(b[0] | (b[1] << 8)), c1 = uint16_t(b[2] | (b[3] << 8));
    uint8_t pal[4][4];
    color565(c0, pal[0]);
    color565(c1, pal[1]);
    if (c0 > c1 || !dxt1) {
        for (int k = 0; k < 3; ++k) {
            pal[2][k] = uint8_t((2 * pal[0][k] + pal[1][k]) / 3);
            pal[3][k] = uint8_t((pal[0][k] + 2 * pal[1][k]) / 3);
        }
        pal[2][3] = pal[3][3] = 255;
    } else {
        for (int k = 0; k < 3; ++k) pal[2][k] = uint8_t((pal[0][k] + pal[1][k]) / 2);
        pal[2][3] = 255;
        pal[3][0] = pal[3][1] = pal[3][2] = pal[3][3] = 0;
    }
    uint32_t bits = rd32(b + 4);
    for (int i = 0; i < 16; ++i) std::memcpy(px[i], pal[(bits >> (2 * i)) & 3], 4);
}

void alphaDxt5(const uint8_t* b, uint8_t px[16][4]) {
    uint8_t a[8];
    a[0] = b[0];
    a[1] = b[1];
    if (a[0] > a[1]) {
        for (int i = 1; i < 7; ++i) a[i + 1] = uint8_t(((7 - i) * a[0] + i * a[1]) / 7);
    } else {
        for (int i = 1; i < 5; ++i) a[i + 1] = uint8_t(((5 - i) * a[0] + i * a[1]) / 5);
        a[6] = 0;
        a[7] = 255;
    }
    uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) bits |= uint64_t(b[2 + i]) << (8 * i);
    for (int i = 0; i < 16; ++i) px[i][3] = a[(bits >> (3 * i)) & 7];
}

void alphaDxt3(const uint8_t* b, uint8_t px[16][4]) {
    for (int i = 0; i < 16; ++i) {
        int v = (b[i / 2] >> ((i & 1) * 4)) & 15;
        px[i][3] = uint8_t(v * 17);
    }
}

int shiftOf(uint32_t mask) {
    int s = 0;
    if (!mask) return 0;
    while (!(mask & 1)) { mask >>= 1; ++s; }
    return s;
}

uint8_t channel(uint32_t px, uint32_t mask) {
    if (!mask) return 255;
    uint32_t v = (px & mask) >> shiftOf(mask);
    uint32_t max = mask >> shiftOf(mask);
    return uint8_t(v * 255 / max);
}

}  // namespace

bool decodeDds(const uint8_t* data, size_t size, Image& out, int maxSize, std::string* error) {
    if (size < 128 || std::memcmp(data, "DDS ", 4) != 0) { setErr(error, "no es DDS"); return false; }
    int h = int(rd32(data + 12)), w = int(rd32(data + 16));
    uint32_t mips = rd32(data + 28);
    if (mips == 0) mips = 1;
    uint32_t pfFlags = rd32(data + 80), fourCC = rd32(data + 84), bpp = rd32(data + 88);
    uint32_t rm = rd32(data + 92), gm = rd32(data + 96), bm = rd32(data + 100), am = rd32(data + 104);
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192) { setErr(error, "tamaño DDS inválido"); return false; }

    enum { RAW, DXT1, DXT3, DXT5 } fmt;
    if (pfFlags & 4) {
        if (fourCC == 0x31545844) fmt = DXT1;
        else if (fourCC == 0x33545844) fmt = DXT3;
        else if (fourCC == 0x35545844) fmt = DXT5;
        else { setErr(error, "formato DDS comprimido no soportado"); return false; }
    } else {
        if (bpp != 32 && bpp != 24 && bpp != 16 && bpp != 8) { setErr(error, "DDS sin comprimir no soportado"); return false; }
        fmt = RAW;
    }
    auto levelSize = [&](int lw, int lh) -> size_t {
        if (fmt == RAW) return size_t(lw) * lh * (bpp / 8);
        size_t blocks = size_t((lw + 3) / 4) * size_t((lh + 3) / 4);
        return blocks * (fmt == DXT1 ? 8 : 16);
    };

    size_t off = 128;
    int lw = w, lh = h;
    for (uint32_t m = 0; m + 1 < mips && (lw > maxSize || lh > maxSize); ++m) {
        off += levelSize(lw, lh);
        lw = lw > 1 ? lw / 2 : 1;
        lh = lh > 1 ? lh / 2 : 1;
    }
    if (off + levelSize(lw, lh) > size) { setErr(error, "DDS truncado"); return false; }
    const uint8_t* src = data + off;
    out.width = lw;
    out.height = lh;
    out.rgba.assign(size_t(lw) * lh * 4, 255);

    if (fmt == RAW) {
        int bytes = int(bpp / 8);
        bool lum = (pfFlags & 0x20000) != 0;  // luminancia
        for (int i = 0; i < lw * lh; ++i) {
            uint32_t px = 0;
            std::memcpy(&px, src + size_t(i) * bytes, size_t(bytes));
            uint8_t* o = &out.rgba[size_t(i) * 4];
            if (lum) {
                o[0] = o[1] = o[2] = channel(px, rm);
                o[3] = (pfFlags & 1) ? channel(px, am) : 255;
            } else {
                o[0] = channel(px, rm);
                o[1] = channel(px, gm);
                o[2] = channel(px, bm);
                o[3] = (pfFlags & 1) ? channel(px, am) : 255;
            }
        }
        return true;
    }

    int bw = (lw + 3) / 4, bh = (lh + 3) / 4;
    size_t blockBytes = fmt == DXT1 ? 8 : 16;
    for (int by = 0; by < bh; ++by)
        for (int bx = 0; bx < bw; ++bx) {
            const uint8_t* b = src + (size_t(by) * bw + bx) * blockBytes;
            uint8_t px[16][4];
            if (fmt == DXT1) {
                colorBlock(b, px, true);
            } else {
                colorBlock(b + 8, px, false);
                if (fmt == DXT3) alphaDxt3(b, px);
                else alphaDxt5(b, px);
            }
            for (int y = 0; y < 4; ++y)
                for (int x = 0; x < 4; ++x) {
                    int X = bx * 4 + x, Y = by * 4 + y;
                    if (X < lw && Y < lh) std::memcpy(&out.rgba[(size_t(Y) * lw + X) * 4], px[y * 4 + x], 4);
                }
        }
    return true;
}

bool ddsBlocks(const uint8_t* data, size_t size, Image& out, int maxSize) {
    if (size < 128 || std::memcmp(data, "DDS ", 4) != 0) return false;
    int h = int(rd32(data + 12)), w = int(rd32(data + 16));
    uint32_t mips = rd32(data + 28);
    if (mips == 0) mips = 1;
    uint32_t pfFlags = rd32(data + 80), fourCC = rd32(data + 84);
    if (!(pfFlags & 4) || w <= 0 || h <= 0 || w > 8192 || h > 8192) return false;
    int fmt = fourCC == 0x31545844 ? 1 : fourCC == 0x33545844 ? 3 : fourCC == 0x35545844 ? 5 : 0;
    if (!fmt) return false;
    size_t blockBytes = fmt == 1 ? 8 : 16;
    auto levelSize = [&](int lw, int lh) { return size_t((lw + 3) / 4) * size_t((lh + 3) / 4) * blockBytes; };
    size_t off = 128;
    int lw = w, lh = h;
    uint32_t m = 0;
    for (; m + 1 < mips && (lw > maxSize || lh > maxSize); ++m) {
        off += levelSize(lw, lh);
        lw = lw > 1 ? lw / 2 : 1;
        lh = lh > 1 ? lh / 2 : 1;
    }
    // El nivel de arriba tiene que ser múltiplo de 4 (los pequeños de abajo no)
    if ((lw % 4) || (lh % 4)) return false;
    out = Image();
    out.width = lw;
    out.height = lh;
    out.dxt = fmt;
    for (; m < mips; ++m) {
        size_t ls = levelSize(lw, lh);
        if (off + ls > size) break;  // truncado: se usan los niveles que haya
        out.blocks.insert(out.blocks.end(), data + off, data + off + ls);
        out.mipSizes.push_back(uint32_t(ls));
        off += ls;
        if (lw == 1 && lh == 1) break;
        lw = lw > 1 ? lw / 2 : 1;
        lh = lh > 1 ? lh / 2 : 1;
    }
    if (out.mipSizes.empty()) {
        out = Image();
        return false;
    }
    return true;
}

bool ddsHasAlpha(const uint8_t* data, size_t size) {
    if (size < 128) return false;
    const uint32_t flags = rd32(data + 80);
    return flags & 4 ? rd32(data + 84) != 0x31545844 : (flags & 1) != 0;
}

bool decodeCube(const uint8_t* data, size_t size, Image faces[6], int maxSize) {
    if (size < 128 || std::memcmp(data, "DDS ", 4) != 0 || (rd32(data + 112) & 0xfe00) != 0xfe00 || (size - 128) % 6) return false;
    const size_t each = (size - 128) / 6;  // cada cara, con sus niveles detrás
    std::vector<uint8_t> one(data, data + 128 + each);
    for (size_t f = 0; f < 6; ++f) {
        std::memcpy(one.data() + 128, data + 128 + f * each, each);
        if (!decodeDds(one.data(), one.size(), faces[f], maxSize) || faces[f].width != faces[f].height || faces[f].width != faces[0].width) return false;
        faces[f].linear = true;
    }
    return true;
}

}  // namespace f3
