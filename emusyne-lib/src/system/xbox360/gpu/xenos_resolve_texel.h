#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

#include "helpers/int.h"

// A resolve's pixel as its destination holds it, for any pair of formats: the pairs that games were first seen with have paths of
// their own (xenos_resolve.comp's kinds 0 to 14), the rest go by this one (kind 15), which the shader follows step by step. The
// target's pixel as four values; times 2^bias; red and blue exchanged where asked; each into its field of the destination by the
// number type; the texel's bytes placed as the endian mode says. Or raw: the bits EDRAM holds, as they are.
namespace XBOX360::XENOS {

// RB_COPY_DEST_INFO and RB_COPY_CONTROL, as a resolve's pair of formats needs them.
struct resolve_pair {
    u32 source{}; // RB_COLOR_INFO's format
    u32 dest{}, number{}, endian{};
    i32 bias{};
    bool swap_rb{}, raw{}, depth{};

    static constexpr resolve_pair of(u32 source, bool depth, u32 control, u32 info) {
        return {source, (info >> 7) & 0x3f, (info >> 13) & 7, info & 7, static_cast<i32>(info << 10) >> 26, ((info >> 24) & 1) != 0, ((control >> 20) & 3) == 0, depth};
    }
};

// A destination format's fields from bit 0 up, none where the format is not known. (ColorFormat's numbers.)
struct resolve_fields {
    std::array<u8, 4> bits{};
    bool floats{};
    [[nodiscard]] constexpr u32 size() const { return bits[0] + bits[1] + bits[2] + bits[3]; }
    [[nodiscard]] constexpr u32 bytes_log2() const { return static_cast<u32>(std::countr_zero(size() / 8)); }
};
[[nodiscard]] constexpr resolve_fields resolve_fields_of(u32 format) {
    switch (format) {
        case 2: return {{8, 0, 0, 0}, false};
        case 3: return {{5, 5, 5, 1}, false};
        case 4: return {{5, 6, 5, 0}, false};
        case 5: return {{5, 5, 6, 0}, false};
        case 6: case 14: case 50: return {{8, 8, 8, 8}, false}; // (14 and 50: what a texture of it takes from it, its words the same)
        case 7: case 54: return {{10, 10, 10, 2}, false};
        case 10: return {{8, 8, 0, 0}, false};
        case 15: return {{4, 4, 4, 4}, false};
        case 16: case 55: return {{11, 11, 10, 0}, false};
        case 17: case 56: return {{10, 11, 11, 0}, false};
        case 24: return {{16, 0, 0, 0}, false};
        case 25: return {{16, 16, 0, 0}, false};
        case 26: return {{16, 16, 16, 16}, false};
        case 30: return {{16, 0, 0, 0}, true};
        case 31: return {{16, 16, 0, 0}, true};
        case 32: return {{16, 16, 16, 16}, true};
        case 36: return {{32, 0, 0, 0}, true};
        case 37: return {{32, 32, 0, 0}, true};
        case 38: return {{32, 32, 32, 32}, true};
        default: return {};
    }
}

// The bits a pixel of a target takes in EDRAM; 0 a format not known.
[[nodiscard]] constexpr u32 resolve_source_bits(u32 format) {
    switch (format) {
        case 0: case 1: case 2: case 3: case 4: case 6: case 0xc: case 0xe: return 32;
        case 5: case 7: case 0xf: return 64;
        default: return 0;
    }
}

// The pair has a path of its own (capture_resolve's own conditions for each).
[[nodiscard]] constexpr bool resolve_has_own_path(const resolve_pair &p) {
    if (p.endian > 3 || (p.raw && p.swap_rb)) return false;
    const bool floats = p.dest == 30 || p.dest == 31 || p.dest == 32;
    if (p.depth) return p.dest == 6 && (p.number == 0 || p.number == 2) && !p.bias;
    if (p.source == 0xf) return (p.dest == 37 || p.dest == 36 || p.dest == 31) && p.number == 7 && !p.swap_rb && !p.bias && !(p.raw && p.dest != 37);
    if (p.source == 4 || p.source == 6)
        return (((p.dest == 25 || p.dest == 24) && p.number <= 1) || ((p.dest == 31 || p.dest == 30) && p.number == 7)) && !p.swap_rb &&
               !(p.raw && !(p.source == 6 && p.dest == 31 && !p.bias));
    if (p.source == 2 || p.source == 3 || p.source == 5 || p.source == 7 || p.source == 0xc) {
        const bool numbers = p.dest == 26 || p.dest == 25 || p.dest == 24 || p.dest == 7 || p.dest == 6 || p.dest == 16 || p.dest == 17;
        return ((floats && p.number == 7) || (numbers && p.number <= 3)) && !(p.raw && !(p.source == 7 && p.dest == 32 && !p.bias));
    }
    if (p.bias) return false;
    if (p.source == 0xe) return p.number == 7 && !p.swap_rb && (p.dest == 36 || (p.dest == 30 && !p.raw));
    if (p.source > 1 || p.number) return false;
    return p.dest == 6 || (!p.raw && (p.dest == 2 || p.dest == 3 || p.dest == 4 || p.dest == 5 || p.dest == 7 || p.dest == 10 || p.dest == 15));
}

// What the general path does not know of the pair; null where it takes it.
[[nodiscard]] constexpr const char *resolve_pair_unknown(const resolve_pair &p) {
    if (p.depth) return "a depth resolve's format other than 8:8:8:8, or its bias, or its 64- or 128-bit endian swap";
    const resolve_fields f = resolve_fields_of(p.dest);
    if (!resolve_source_bits(p.source)) return "a resolve of a target in a format not known";
    if (!f.size()) return "a resolve into a format not known";
    if (p.endian > 5) return "a resolve's endian swap not known";
    if (p.raw) {
        if (resolve_source_bits(p.source) != f.size()) return "a raw resolve into texels of another size";
        // (Which bits it exchanges is clear where the target's own components are the destination's.)
        if (p.swap_rb && !(p.source <= 1 && f.bits == std::array<u8, 4>{8, 8, 8, 8})) return "a raw resolve swapping red and blue of other than 8:8:8:8";
        return nullptr;
    }
    if (f.floats != (p.number == 7)) return "a resolve's number type, for its format";
    if (!f.floats && p.number > 3) return "a resolve's number type";
    return nullptr;
}


[[nodiscard]] inline u32 resolve_half(float f) {
    const u32 b = std::bit_cast<u32>(f), sign = (b >> 16) & 0x8000;
    const i32 e = static_cast<i32>((b >> 23) & 0xff) - 112;
    u32 m = b & 0x7fffff;
    if (((b >> 23) & 0xff) == 0xff) return sign | 0x7c00 | (m ? 0x200 : 0);
    if (e >= 31) return sign | 0x7c00;
    if (e < -10) return sign;
    u32 shift = 13, h = 0;
    if (e <= 0) m |= 0x800000, shift = static_cast<u32>(14 - e);
    else h = static_cast<u32>(e) << 10;
    h += m >> shift;
    const u32 rest = m & ((1u << shift) - 1), middle = 1u << (shift - 1);
    return sign | (h + (rest > middle || (rest == middle && (h & 1)) ? 1 : 0));
}

// A value into a field of so many bits by the number type: 0 unsigned and 1 signed normalised, 2 unsigned and 3 signed integers; each
// rounded to the nearest (even) and clamped, not a number as 0.
[[nodiscard]] inline u32 resolve_field(float v, u32 bits, u32 number) {
    if (!bits) return 0;
    const u32 mask = bits == 32 ? ~0u : (1u << bits) - 1;
    const float c = std::isnan(v) ? 0.0f : v, most = static_cast<float>(mask), half = static_cast<float>(mask >> 1);
    if (number == 0) return static_cast<u32>(std::nearbyint(std::clamp(c, 0.0f, 1.0f) * most));
    if (number == 2) return static_cast<u32>(std::nearbyint(std::clamp(c, 0.0f, most)));
    return static_cast<u32>(static_cast<i32>(std::nearbyint(number == 1 ? std::clamp(c, -1.0f, 1.0f) * half : std::clamp(c, -half - 1.0f, half)))) & mask;
}

// The texel's words (little-endian, one below 32 bits in the first) from the pixel's four values.
[[nodiscard]] inline std::array<u32, 4> resolve_texel(const resolve_pair &p, std::array<float, 4> v) {
    const resolve_fields f = resolve_fields_of(p.dest);
    const float scale = std::ldexp(1.0f, p.bias);
    for (float &x : v) x *= scale;
    if (p.swap_rb) std::swap(v[0], v[2]);
    std::array<u32, 4> words{};
    u32 at = 0;
    for (u32 i = 0; i < 4; ++i) {
        const u32 bits = f.bits[i];
        if (!bits) continue;
        words[at >> 5] |= (!f.floats ? resolve_field(v[i], bits, p.number) : bits == 16 ? resolve_half(v[i]) : std::bit_cast<u32>(v[i])) << (at & 31);
        at += bits;
    }
    return words;
}

// The words EDRAM holds for a target's pixel, from its four values: a raw resolve's texel.
[[nodiscard]] inline std::array<u32, 4> resolve_raw(const resolve_pair &p, std::array<float, 4> v) {
    if (p.swap_rb) std::swap(v[0], v[2]);
    const auto float10 = [](float f) -> u32 { // 7e3: a 3-bit exponent biased by 3, a 7-bit mantissa
        const float c = std::isnan(f) ? 0.0f : std::clamp(f, 0.0f, 31.875f);
        if (c < 0.25f) return static_cast<u32>(std::nearbyint(c * 512.0f));
        const u32 b = std::bit_cast<u32>(c), m = b & 0x7fffff;
        return std::min((((b >> 23) - 124) << 7) + ((m + 0x7fff + ((m >> 16) & 1)) >> 16), 0x3ffu);
    };
    // 16 bits fixed point: -32 to 32, a 32nd of it signed normalised.
    const auto fixed16 = [](float f) { return resolve_field(f / 32.0f, 16, 1); };
    const auto pair = [](u32 lo, u32 hi) { return lo | hi << 16; };
    const u32 alpha2 = resolve_field(v[3], 2, 0) << 30;
    switch (p.source) {
        case 0: case 1: return {resolve_field(v[0], 8, 0) | resolve_field(v[1], 8, 0) << 8 | resolve_field(v[2], 8, 0) << 16 | resolve_field(v[3], 8, 0) << 24};
        case 2: return {resolve_field(v[0], 10, 0) | resolve_field(v[1], 10, 0) << 10 | resolve_field(v[2], 10, 0) << 20 | alpha2};
        case 3: case 0xc: return {float10(v[0]) | float10(v[1]) << 10 | float10(v[2]) << 20 | alpha2};
        case 4: return {pair(fixed16(v[0]), fixed16(v[1]))};
        case 5: return {pair(fixed16(v[0]), fixed16(v[1])), pair(fixed16(v[2]), fixed16(v[3]))};
        case 6: return {pair(resolve_half(v[0]), resolve_half(v[1]))};
        case 7: return {pair(resolve_half(v[0]), resolve_half(v[1])), pair(resolve_half(v[2]), resolve_half(v[3]))};
        case 0xe: return {std::bit_cast<u32>(v[0])};
        case 0xf: return {std::bit_cast<u32>(v[0]), std::bit_cast<u32>(v[1])};
        default: return {};
    }
}

// Where byte `at` of memory goes: the bytes of each 16, 32, 64 or 128 bits reversed (1, 2, 4, 5), or its 16-bit halves (3).
[[nodiscard]] constexpr u32 resolve_endian_mask(u32 endian) { return std::array<u32, 8>{0, 1, 3, 2, 7, 15, 0, 0}[endian & 7]; }

} // namespace XBOX360::XENOS
