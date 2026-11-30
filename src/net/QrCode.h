#pragma once
// Header-only ISO/IEC 18004 QR Code encoder (Byte mode, ECC Level L, Versions 1..5, max 106 bytes).

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace net {

struct QrMatrix {
    int size = 0;
    std::vector<uint8_t> modules;  // row-major, 1 = dark, 0 = light

    bool Empty() const { return size <= 0 || modules.size() != static_cast<size_t>(size * size); }
    bool At(int x, int y) const {
        if (x < 0 || y < 0 || x >= size || y >= size) return false;
        return modules[static_cast<size_t>(y * size + x)] != 0;
    }
};

namespace qr_detail {

inline uint8_t GfMul(uint8_t a, uint8_t b) {
    uint8_t r = 0;
    for (int i = 0; i < 8; ++i) {
        if (b & 1) r ^= a;
        const bool hi = (a & 0x80) != 0;
        a <<= 1;
        if (hi) a ^= 0x1D;
        b >>= 1;
    }
    return r;
}

inline std::vector<uint8_t> RsRemainder(const std::vector<uint8_t>& data, int ecCount) {
    std::vector<uint8_t> gen(static_cast<size_t>(ecCount), 0);
    gen.back() = 1;
    uint8_t root = 1;
    for (int i = 0; i < ecCount; ++i) {
        for (int j = 0; j < ecCount; ++j) {
            gen[static_cast<size_t>(j)] = GfMul(gen[static_cast<size_t>(j)], root);
            if (j + 1 < ecCount) gen[static_cast<size_t>(j)] ^= gen[static_cast<size_t>(j + 1)];
        }
        root = GfMul(root, 0x02);
    }

    std::vector<uint8_t> rem(static_cast<size_t>(ecCount), 0);
    for (uint8_t b : data) {
        const uint8_t factor = b ^ rem[0];
        std::rotate(rem.begin(), rem.begin() + 1, rem.end());
        rem.back() = 0;
        for (int j = 0; j < ecCount; ++j) rem[static_cast<size_t>(j)] ^= GfMul(gen[static_cast<size_t>(j)], factor);
    }
    return rem;
}

inline bool ApplyMask(int mask, int x, int y) {
    switch (mask) {
        case 0: return ((y + x) % 2) == 0;
        case 1: return (y % 2) == 0;
        case 2: return (x % 3) == 0;
        case 3: return ((y + x) % 3) == 0;
        case 4: return (((y / 2) + (x / 3)) % 2) == 0;
        case 5: return ((y * x) % 2) + ((y * x) % 3) == 0;
        case 6: return ((((y * x) % 2) + ((y * x) % 3)) % 2) == 0;
        default: return ((((y + x) % 2) + ((y * x) % 3)) % 2) == 0;
    }
}

inline int PenaltyScore(const std::vector<uint8_t>& m, int s) {
    auto at = [&](int x, int y) -> bool { return m[static_cast<size_t>(y * s + x)] != 0; };
    int score = 0;
    for (int y = 0; y < s; ++y) {
        int run = 1;
        for (int x = 1; x < s; ++x) {
            if (at(x, y) == at(x - 1, y)) {
                ++run;
            } else {
                if (run >= 5) score += 3 + (run - 5);
                run = 1;
            }
        }
        if (run >= 5) score += 3 + (run - 5);
    }
    for (int x = 0; x < s; ++x) {
        int run = 1;
        for (int y = 1; y < s; ++y) {
            if (at(x, y) == at(x, y - 1)) {
                ++run;
            } else {
                if (run >= 5) score += 3 + (run - 5);
                run = 1;
            }
        }
        if (run >= 5) score += 3 + (run - 5);
    }
    for (int y = 0; y < s - 1; ++y)
        for (int x = 0; x < s - 1; ++x) {
            const bool c = at(x, y);
            if (at(x + 1, y) == c && at(x, y + 1) == c && at(x + 1, y + 1) == c) score += 3;
        }
    int dark = 0;
    for (uint8_t v : m) dark += v ? 1 : 0;
    const int k = std::abs(dark * 100 / (s * s) - 50) / 5;
    score += k * 10;
    return score;
}

}  // namespace qr_detail

inline QrMatrix EncodeQr(std::string_view text) {
    struct VersionSpec {
        int version;
        int dataBytes;
        int ecBytes;
        int maxPayload;
    };
    static constexpr VersionSpec kVersions[] = {
        {1, 19, 7, 17},
        {2, 34, 10, 32},
        {3, 55, 15, 53},
        {4, 80, 20, 78},
        {5, 108, 26, 106},
    };
    if (text.empty()) return {};
    const VersionSpec* spec = nullptr;
    for (const VersionSpec& v : kVersions) {
        if (text.size() <= static_cast<size_t>(v.maxPayload)) {
            spec = &v;
            break;
        }
    }
    if (!spec) return {};

    const int size = 17 + 4 * spec->version;
    std::vector<uint8_t> fn(static_cast<size_t>(size * size), 0);
    std::vector<uint8_t> res(static_cast<size_t>(size * size), 0);

    auto setFn = [&](int x, int y, bool dark) {
        if (x < 0 || y < 0 || x >= size || y >= size) return;
        const size_t idx = static_cast<size_t>(y * size + x);
        res[idx] = 1;
        fn[idx] = dark ? 1 : 0;
    };

    auto drawFinder = [&](int ox, int oy) {
        for (int dy = -1; dy <= 7; ++dy) {
            for (int dx = -1; dx <= 7; ++dx) {
                const bool inBox = dx >= 0 && dx <= 6 && dy >= 0 && dy <= 6;
                const bool dark = inBox && (dx == 0 || dx == 6 || dy == 0 || dy == 6 ||
                                            (dx >= 2 && dx <= 4 && dy >= 2 && dy <= 4));
                setFn(ox + dx, oy + dy, dark);
            }
        }
    };
    drawFinder(0, 0);
    drawFinder(size - 7, 0);
    drawFinder(0, size - 7);

    if (spec->version >= 2) {
        const int c = size - 7;
        for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx)
                setFn(c + dx, c + dy, std::abs(dx) == 2 || std::abs(dy) == 2 || (dx == 0 && dy == 0));
    }

    for (int i = 8; i < size - 8; ++i) {
        const bool dark = (i % 2) == 0;
        if (!res[static_cast<size_t>(6 * size + i)]) setFn(i, 6, dark);
        if (!res[static_cast<size_t>(i * size + 6)]) setFn(6, i, dark);
    }
    setFn(8, 4 * spec->version + 9, true);

    // Reserve format strips.
    for (int i = 0; i <= 8; ++i) {
        if (!res[static_cast<size_t>(8 * size + i)]) setFn(i, 8, false);
        if (!res[static_cast<size_t>(i * size + 8)]) setFn(8, i, false);
    }
    for (int i = 0; i < 8; ++i) {
        setFn(size - 1 - i, 8, false);
        if (i < 7) setFn(8, size - 1 - i, false);
    }

    // Build data codewords: mode 0100 + len(8) + payload + terminator + padding.
    std::vector<uint8_t> data;
    data.reserve(static_cast<size_t>(spec->dataBytes));
    int bitBuf = 0, bitCount = 0;
    auto pushBits = [&](uint32_t val, int bits) {
        for (int i = bits - 1; i >= 0; --i) {
            bitBuf = (bitBuf << 1) | static_cast<int>((val >> i) & 1u);
            if (++bitCount == 8) {
                data.push_back(static_cast<uint8_t>(bitBuf));
                bitBuf = 0;
                bitCount = 0;
            }
        }
    };
    pushBits(0b0100, 4);
    pushBits(static_cast<uint32_t>(text.size()), 8);
    for (unsigned char ch : text) pushBits(ch, 8);
    const int remCapBits = spec->dataBytes * 8 - (static_cast<int>(data.size()) * 8 + bitCount);
    if (remCapBits > 0) pushBits(0, std::min(4, remCapBits));
    if (bitCount > 0) pushBits(0, 8 - bitCount);
    bool padEven = true;
    while (static_cast<int>(data.size()) < spec->dataBytes) {
        data.push_back(padEven ? 0xEC : 0x11);
        padEven = !padEven;
    }

    const std::vector<uint8_t> ecc = qr_detail::RsRemainder(data, spec->ecBytes);
    std::vector<uint8_t> codewords = std::move(data);
    codewords.insert(codewords.end(), ecc.begin(), ecc.end());

    // Place data+ECC bits in zigzag.
    std::vector<uint8_t> raw(static_cast<size_t>(size * size), 0);
    size_t bitIdx = 0;
    const size_t totalBits = codewords.size() * 8;
    int dirUp = 1;
    for (int col = size - 1; col >= 1; col -= 2) {
        if (col == 6) --col;
        for (int step = 0; step < size; ++step) {
            const int y = dirUp ? (size - 1 - step) : step;
            for (int dx = 0; dx < 2; ++dx) {
                const int x = col - dx;
                const size_t idx = static_cast<size_t>(y * size + x);
                if (res[idx]) continue;
                bool dark = false;
                if (bitIdx < totalBits) {
                    dark = ((codewords[bitIdx / 8] >> (7 - (bitIdx % 8))) & 1u) != 0;
                    ++bitIdx;
                }
                raw[idx] = dark ? 1 : 0;
            }
        }
        dirUp = !dirUp;
    }

    // Choose lowest-penalty mask and write exact BCH(15,5) format bits for ECC Level L.
    static constexpr uint16_t kFormatL[8] = {0x77C4, 0x72F3, 0x7DAA, 0x789D, 0x662F, 0x6318, 0x6C41, 0x6976};
    QrMatrix best;
    int bestPenalty = 0x7FFFFFFF;
    for (int mask = 0; mask < 8; ++mask) {
        std::vector<uint8_t> m = fn;
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const size_t idx = static_cast<size_t>(y * size + x);
                if (!res[idx]) m[idx] = raw[idx] ^ (qr_detail::ApplyMask(mask, x, y) ? 1 : 0);
            }
        }
        const uint16_t fmt = kFormatL[mask];
        for (int i = 0; i < 15; ++i) {
            const uint8_t b = ((fmt >> i) & 1u) ? 1 : 0;
            if (i < 6)
                m[static_cast<size_t>(i * size + 8)] = b;
            else if (i == 6)
                m[static_cast<size_t>(7 * size + 8)] = b;
            else if (i == 7)
                m[static_cast<size_t>(8 * size + 8)] = b;
            else if (i == 8)
                m[static_cast<size_t>(8 * size + 7)] = b;
            else
                m[static_cast<size_t>(8 * size + (14 - i))] = b;

            if (i < 8)
                m[static_cast<size_t>(8 * size + (size - 1 - i))] = b;
            else
                m[static_cast<size_t>((size - 15 + i) * size + 8)] = b;
        }
        const int pen = qr_detail::PenaltyScore(m, size);
        if (pen < bestPenalty) {
            bestPenalty = pen;
            best.size = size;
            best.modules = std::move(m);
        }
    }
    return best;
}

}  // namespace net
