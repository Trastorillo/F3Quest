#include "net/seal.h"

#include <cstring>
#include <random>

namespace f3net {
namespace {

uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
void put32(uint8_t* p, uint32_t v) { p[0] = uint8_t(v), p[1] = uint8_t(v >> 8), p[2] = uint8_t(v >> 16), p[3] = uint8_t(v >> 24); }
uint32_t turn(uint32_t v, int n) { return v << n | v >> (32 - n); }

void block(const Key& key, const Nonce& nonce, uint32_t counter, uint8_t out[64]) {
    uint32_t s[16] = {0x61707865, 0x3320646e, 0x79622d32, 0x6b206574}, x[16];
    for (int i = 0; i < 8; ++i) s[4 + i] = le32(&key[size_t(i) * 4]);
    s[12] = counter;
    for (int i = 0; i < 3; ++i) s[13 + i] = le32(&nonce[size_t(i) * 4]);
    std::memcpy(x, s, sizeof x);
    auto quarter = [&](int a, int b, int c, int d) {
        x[a] += x[b], x[d] = turn(x[d] ^ x[a], 16);
        x[c] += x[d], x[b] = turn(x[b] ^ x[c], 12);
        x[a] += x[b], x[d] = turn(x[d] ^ x[a], 8);
        x[c] += x[d], x[b] = turn(x[b] ^ x[c], 7);
    };
    for (int i = 0; i < 10; ++i) {
        quarter(0, 4, 8, 12), quarter(1, 5, 9, 13), quarter(2, 6, 10, 14), quarter(3, 7, 11, 15);
        quarter(0, 5, 10, 15), quarter(1, 6, 11, 12), quarter(2, 7, 8, 13), quarter(3, 4, 9, 14);
    }
    for (int i = 0; i < 16; ++i) put32(out + i * 4, x[i] + s[i]);
}

void stream(const Key& key, const Nonce& nonce, const uint8_t* in, size_t n, uint8_t* out) {
    uint8_t k[64];
    for (size_t at = 0; at < n; at += 64) {
        block(key, nonce, uint32_t(1 + at / 64), k);
        for (size_t i = 0; i < 64 && at + i < n; ++i) out[at + i] = uint8_t(in[at + i] ^ k[i]);
    }
}

// Cuentas módulo 2^130 - 5, en cinco trozos de 26 bits
struct Poly {
    uint32_t r[5], h[5] = {}, pad[4];
    explicit Poly(const uint8_t k[32]) {
        r[0] = le32(k) & 0x3ffffff;
        r[1] = le32(k + 3) >> 2 & 0x3ffff03;
        r[2] = le32(k + 6) >> 4 & 0x3ffc0ff;
        r[3] = le32(k + 9) >> 6 & 0x3f03fff;
        r[4] = le32(k + 12) >> 8 & 0x00fffff;
        for (int i = 0; i < 4; ++i) pad[i] = le32(k + 16 + i * 4);
    }
    // Se completa con ceros hasta 16, como pide la norma para cada parte
    void add(const uint8_t* p, size_t n) {
        for (size_t at = 0; at < n; at += 16) {
            uint8_t b[16] = {};
            std::memcpy(b, p + at, n - at < 16 ? n - at : 16);
            h[0] += le32(b) & 0x3ffffff;
            h[1] += le32(b + 3) >> 2 & 0x3ffffff;
            h[2] += le32(b + 6) >> 4 & 0x3ffffff;
            h[3] += le32(b + 9) >> 6;
            h[4] += le32(b + 12) >> 8 | 1u << 24;
            uint64_t d[5];
            for (int i = 0; i < 5; ++i) {
                d[i] = 0;
                for (int j = 0; j < 5; ++j) d[i] += uint64_t(h[j]) * (j <= i ? r[i - j] : r[5 + i - j] * 5);
            }
            uint64_t c = 0;
            for (int i = 0; i < 5; ++i) d[i] += c, h[i] = uint32_t(d[i]) & 0x3ffffff, c = d[i] >> 26;
            h[0] += uint32_t(c * 5);
            h[1] += h[0] >> 26, h[0] &= 0x3ffffff;
        }
    }
    void end(uint8_t tag[16]) {
        uint32_t c = 0;
        for (int k = 0; k < 2; ++k)
            for (int i = 0; i < 5; ++i) h[i] += c, c = h[i] >> 26, h[i] &= 0x3ffffff, h[0] += i == 4 ? c * 5 : 0, c = i == 4 ? 0 : c;
        h[1] += h[0] >> 26, h[0] &= 0x3ffffff;
        // Si h >= 2^130 - 5, se resta
        uint32_t g[5];
        c = 5;
        for (int i = 0; i < 5; ++i) g[i] = h[i] + c, c = g[i] >> 26, g[i] &= 0x3ffffff;
        const uint32_t mask = 0u - c;
        for (int i = 0; i < 5; ++i) h[i] = (h[i] & ~mask) | (g[i] & mask);
        const uint32_t w[4] = {h[0] | h[1] << 26, h[1] >> 6 | h[2] << 20, h[2] >> 12 | h[3] << 14, h[3] >> 18 | h[4] << 8};
        uint64_t f = 0;
        for (int i = 0; i < 4; ++i) f = uint64_t(w[i]) + pad[i] + (f >> 32), put32(tag + i * 4, uint32_t(f));
    }
};

void sign(const Key& key, const Nonce& nonce, const std::vector<uint8_t>& head, const uint8_t* data, size_t n, uint8_t tag[16]) {
    uint8_t first[64], sizes[16] = {};
    block(key, nonce, 0, first);
    Poly p(first);
    p.add(head.data(), head.size());
    p.add(data, n);
    put32(sizes, uint32_t(head.size())), put32(sizes + 8, uint32_t(n));
    p.add(sizes, 16);
    p.end(tag);
}

}  // namespace

void randomBytes(uint8_t* out, size_t n) {
    std::random_device rd;  // en Android, /dev/urandom; en Windows, rand_s
    for (size_t i = 0; i < n; ++i) out[i] = uint8_t(rd());
}

std::vector<uint8_t> seal(const Key& key, const Nonce& nonce, const std::vector<uint8_t>& head, const std::vector<uint8_t>& plain) {
    std::vector<uint8_t> out(plain.size() + kSealTag);
    stream(key, nonce, plain.data(), plain.size(), out.data());
    sign(key, nonce, head, out.data(), plain.size(), out.data() + plain.size());
    return out;
}

bool unseal(const Key& key, const Nonce& nonce, const std::vector<uint8_t>& head, const uint8_t* data, size_t n, std::vector<uint8_t>& plain) {
    if (n < kSealTag) return false;
    uint8_t tag[16], diff = 0;
    sign(key, nonce, head, data, n - kSealTag, tag);
    for (size_t i = 0; i < 16; ++i) diff |= uint8_t(tag[i] ^ data[n - kSealTag + i]);
    if (diff) return false;
    plain.resize(n - kSealTag);
    stream(key, nonce, data, plain.size(), plain.data());
    return true;
}

}  // namespace f3net
