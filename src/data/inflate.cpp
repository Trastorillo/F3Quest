#include "inflate.h"

#include <cstring>

namespace f3 {
namespace {

struct BitReader {
    const uint8_t* p;
    size_t len;
    size_t pos = 0;
    uint32_t bitBuf = 0;
    int bitCnt = 0;
    bool error = false;

    int bits(int need) {
        uint32_t val = bitBuf;
        while (bitCnt < need) {
            if (pos >= len) { error = true; return 0; }
            val |= uint32_t(p[pos++]) << bitCnt;
            bitCnt += 8;
        }
        bitBuf = val >> need;
        bitCnt -= need;
        return int(val & ((1u << need) - 1));
    }
};

// Tabla de Huffman canónica: número de códigos por longitud y símbolos ordenados.
struct Huffman {
    uint16_t count[16];
    uint16_t symbol[288];
};

int buildHuffman(Huffman& h, const uint8_t* lengths, int n) {
    std::memset(h.count, 0, sizeof(h.count));
    for (int s = 0; s < n; ++s) h.count[lengths[s]]++;
    if (h.count[0] == n) return 0;
    int left = 1;
    for (int len = 1; len < 16; ++len) {
        left <<= 1;
        left -= h.count[len];
        if (left < 0) return -1;  // sobresuscrito
    }
    uint16_t offs[16];
    offs[1] = 0;
    for (int len = 1; len < 15; ++len) offs[len + 1] = offs[len] + h.count[len];
    for (int s = 0; s < n; ++s)
        if (lengths[s] != 0) h.symbol[offs[lengths[s]]++] = uint16_t(s);
    return left;
}

int decodeSym(BitReader& br, const Huffman& h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; ++len) {
        code |= br.bits(1);
        if (br.error) return -1;
        int count = h.count[len];
        if (code - count < first) return h.symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

const uint16_t kLenBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                               35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
const uint8_t kLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const uint16_t kDistBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
                                257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
const uint8_t kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

bool codes(BitReader& br, std::vector<uint8_t>& out, const Huffman& lit, const Huffman& dist, size_t enough) {
    while (out.size() < enough) {
        int sym = decodeSym(br, lit);
        if (sym < 0) return false;
        if (sym < 256) {
            out.push_back(uint8_t(sym));
        } else if (sym == 256) {
            return true;
        } else {
            sym -= 257;
            if (sym >= 29) return false;
            int len = kLenBase[sym] + br.bits(kLenExtra[sym]);
            int ds = decodeSym(br, dist);
            if (ds < 0 || ds >= 30) return false;
            size_t d = kDistBase[ds] + size_t(br.bits(kDistExtra[ds]));
            if (br.error || d > out.size()) return false;
            size_t from = out.size() - d;
            for (int i = 0; i < len; ++i) out.push_back(out[from + i]);
        }
    }
    return true;
}

struct FixedTables {
    Huffman lit, dist;
    FixedTables() {
        uint8_t l[288];
        int s = 0;
        for (; s < 144; ++s) l[s] = 8;
        for (; s < 256; ++s) l[s] = 9;
        for (; s < 280; ++s) l[s] = 7;
        for (; s < 288; ++s) l[s] = 8;
        buildHuffman(lit, l, 288);
        for (s = 0; s < 30; ++s) l[s] = 5;
        buildHuffman(dist, l, 30);
    }
};

bool fixedBlock(BitReader& br, std::vector<uint8_t>& out, size_t enough) {
    static const FixedTables t;  // inicialización segura entre hilos
    return codes(br, out, t.lit, t.dist, enough);
}

bool dynamicBlock(BitReader& br, std::vector<uint8_t>& out, size_t enough) {
    static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    int nlen = br.bits(5) + 257;
    int ndist = br.bits(5) + 1;
    int ncode = br.bits(4) + 4;
    if (br.error || nlen > 286 || ndist > 30) return false;
    uint8_t lengths[320] = {};
    for (int i = 0; i < ncode; ++i) lengths[order[i]] = uint8_t(br.bits(3));
    Huffman lencode;
    if (buildHuffman(lencode, lengths, 19) != 0) return false;
    int idx = 0;
    while (idx < nlen + ndist) {
        int sym = decodeSym(br, lencode);
        if (sym < 0) return false;
        if (sym < 16) {
            lengths[idx++] = uint8_t(sym);
        } else {
            uint8_t len = 0;
            int rep;
            if (sym == 16) {
                if (idx == 0) return false;
                len = lengths[idx - 1];
                rep = 3 + br.bits(2);
            } else if (sym == 17) {
                rep = 3 + br.bits(3);
            } else {
                rep = 11 + br.bits(7);
            }
            if (idx + rep > nlen + ndist) return false;
            while (rep--) lengths[idx++] = len;
        }
    }
    if (lengths[256] == 0) return false;
    Huffman lit, dist;
    int e = buildHuffman(lit, lengths, nlen);
    if (e < 0 || (e > 0 && nlen - lit.count[0] != 1)) return false;
    e = buildHuffman(dist, lengths + nlen, ndist);
    if (e < 0 || (e > 0 && ndist - dist.count[0] != 1)) return false;
    return codes(br, out, lit, dist, enough);
}

// enough: con esos bytes basta, y se para ahí
bool inflateUntil(const uint8_t* src, size_t srcLen, std::vector<uint8_t>& out, size_t enough) {
    out.clear();
    if (srcLen < 2) return false;
    if ((src[0] & 0x0F) != 8 || ((src[0] << 8) | src[1]) % 31 != 0) return false;
    if (src[1] & 0x20) return false;  // diccionario predefinido: no se usa
    BitReader br{src + 2, srcLen - 2};
    int last;
    do {
        last = br.bits(1);
        int type = br.bits(2);
        if (br.error) return false;
        if (type == 0) {
            br.bitBuf = 0;
            br.bitCnt = 0;
            if (br.pos + 4 > br.len) return false;
            unsigned len = br.p[br.pos] | (br.p[br.pos + 1] << 8);
            unsigned nlen = br.p[br.pos + 2] | (br.p[br.pos + 3] << 8);
            br.pos += 4;
            if (len != (~nlen & 0xFFFF) || br.pos + len > br.len) return false;
            out.insert(out.end(), br.p + br.pos, br.p + br.pos + len);
            br.pos += len;
        } else if (type == 1) {
            if (!fixedBlock(br, out, enough)) return false;
        } else if (type == 2) {
            if (!dynamicBlock(br, out, enough)) return false;
        } else {
            return false;
        }
    } while (!last && out.size() < enough);
    return true;
}

}  // namespace

bool zlibInflate(const uint8_t* src, size_t srcLen, std::vector<uint8_t>& out, size_t expected) {
    if (expected) out.reserve(expected);
    return inflateUntil(src, srcLen, out, SIZE_MAX) && (expected == 0 || out.size() == expected);
}

bool zlibInflateHead(const uint8_t* src, size_t srcLen, std::vector<uint8_t>& out, size_t enough) {
    return inflateUntil(src, srcLen, out, enough);
}

}  // namespace f3
