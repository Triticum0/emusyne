// A resolve's pixel in its destination's format (xenos_resolve_texel.h): every format's fields and number types, bias, the red-blue
// swap, raw copies, the endian modes, and which pairs go which way.
#include <cstdio>
#include <cstring>
#include <limits>

#include "system/xbox360/gpu/xenos_resolve_texel.h"

using namespace XBOX360::XENOS;

namespace {
int failures;
void check(bool good, const char *what, u32 got = 0, u32 want = 0) {
    if (good) return;
    ++failures;
    std::printf("FAILED: %s (%08x, not %08x)\n", what, got, want);
}
void is(const char *what, u32 got, u32 want) { check(got == want, what, got, want); }
using values = std::array<float, 4>;
std::array<u32, 4> texel(u32 dest, u32 number, values v, i32 bias = 0, bool swap = false) { return resolve_texel({.source = 7, .dest = dest, .number = number, .bias = bias, .swap_rb = swap}, v); }
std::array<u32, 4> raw(u32 source, values v, bool swap = false) { return resolve_raw({.source = source, .swap_rb = swap, .raw = true}, v); }
constexpr u32 info(u32 dest, u32 number, i32 bias = 0, bool swap = false, u32 endian = 0) { return endian | dest << 7 | number << 13 | (static_cast<u32>(bias) & 0x3f) << 16 | (swap ? 1u << 24 : 0u); }
constexpr u32 CONVERT = 1u << 20, RAW = 0;
} // namespace

int main() {
    const values v{1.0f, 0.5f, 0.25f, 1.0f};
    // Each format's fields, unsigned normalised: x from bit 0 up.
    is("8", texel(2, 0, v)[0], 0xff);
    is("1:5:5:5", texel(3, 0, v)[0], 31u | 16u << 5 | 8u << 10 | 1u << 15);
    is("5:6:5", texel(4, 0, v)[0], 31u | 32u << 5 | 8u << 11);
    is("6:5:5", texel(5, 0, v)[0], 31u | 16u << 5 | 16u << 10);
    is("8:8:8:8", texel(6, 0, v)[0], 0xff4080ffu);
    is("2:10:10:10", texel(7, 0, v)[0], 1023u | 512u << 10 | 256u << 20 | 3u << 30);
    is("8:8", texel(10, 0, v)[0], 0x80ffu);
    is("4:4:4:4", texel(15, 0, v)[0], 0xf48fu);
    is("10:11:11", texel(16, 0, v)[0], 2047u | 1024u << 11 | 256u << 22);
    is("11:11:10", texel(17, 0, v)[0], 1023u | 1024u << 10 | 512u << 21);
    is("16", texel(24, 0, v)[0], 0xffffu);
    is("16:16", texel(25, 0, v)[0], 0x8000ffffu);
    is("16:16:16:16", texel(26, 0, v)[1], 0xffff4000u);
    // Signed normalised, and integers, clamped and rounded to the nearest even.
    is("8:8:8:8 signed", texel(6, 1, {-1.0f, 1.0f, -2.0f, 0.5f})[0], 0x40817f81u);
    is("16:16 signed", texel(25, 1, {-1.0f, 0.5f, 0, 0})[0], 0x40008001u);
    is("8:8:8:8 unsigned integers", texel(6, 2, {300.0f, 2.5f, 3.5f, -4.0f})[0], 0x000402ffu);
    is("8:8:8:8 signed integers", texel(6, 3, {-200.0f, 127.5f, -1.0f, 2.0f})[0], 0x02ff7f80u);
    is("not a number is 0", texel(6, 0, {std::numeric_limits<float>::quiet_NaN(), 1.0f, 0, 0})[0], 0x0000ff00u);
    // Floats.
    is("16 float", texel(30, 7, v)[0], 0x3c00u);
    is("16:16 float", texel(31, 7, v)[0], 0x38003c00u);
    is("16:16:16:16 float", texel(32, 7, v)[1], 0x3c003400u);
    is("32 float", texel(36, 7, {0.1f, 0, 0, 0})[0], std::bit_cast<u32>(0.1f));
    is("32:32 float", texel(37, 7, {0.1f, -3.0f, 0, 0})[1], std::bit_cast<u32>(-3.0f));
    is("32:32:32:32 float", texel(38, 7, {0, 0, 0, 7.0f})[3], std::bit_cast<u32>(7.0f));
    // The bias, and red and blue exchanged.
    is("times 2^-1", texel(6, 0, v, -1)[0], 0x80204080u);
    is("times 2^3", texel(36, 7, {0.5f, 0, 0, 0}, 3)[0], std::bit_cast<u32>(4.0f));
    is("red and blue exchanged", texel(6, 0, v, 0, true)[0], 0xffff8040u);
    // Halves: every one comes back from its own value, and what lies between two goes to the even one.
    bool halves = true;
    for (u32 h = 0; h < 0x7c00; ++h) {
        const u32 e = h >> 10, m = h & 0x3ff;
        const float f = e ? std::ldexp(1.0f + static_cast<float>(m) / 1024.0f, static_cast<int>(e) - 15) : std::ldexp(static_cast<float>(m), -24);
        halves &= resolve_half(f) == h && resolve_half(-f) == (h | 0x8000);
        if (h + 1 < 0x7c00) {
            const u32 e1 = (h + 1) >> 10, m1 = (h + 1) & 0x3ff;
            const float g = e1 ? std::ldexp(1.0f + static_cast<float>(m1) / 1024.0f, static_cast<int>(e1) - 15) : std::ldexp(static_cast<float>(m1), -24);
            halves &= resolve_half((f + g) / 2) == (h & 1 ? h + 1 : h);
        }
    }
    check(halves, "every half");
    is("past the largest half", resolve_half(65520.0f), 0x7c00u);
    // Raw: what EDRAM holds.
    is("raw 8:8:8:8", raw(0, v)[0], 0xff4080ffu);
    is("raw 8:8:8:8, red and blue exchanged", raw(0, v, true)[0], 0xffff8040u);
    is("raw 2:10:10:10", raw(2, v)[0], 1023u | 512u << 10 | 256u << 20 | 3u << 30);
    is("raw 2:10:10:10 float", raw(3, {1.0f, 31.875f, 0.25f, 1.0f})[0], 0x180u | 0x3ffu << 10 | 0x080u << 20 | 3u << 30);
    is("raw 2:10:10:10 float, denormal", raw(3, {1.0f / 512.0f, 0.125f, -1.0f, 0})[0], 1u | 64u << 10);
    is("raw 16:16", raw(4, {32.0f, -32.0f, 0, 0})[0], 0x80017fffu);
    is("raw 16:16:16:16", raw(5, {0, 0, 16.0f, -16.0f})[1], 0xc0004000u);
    is("raw 16:16 float", raw(6, v)[0], 0x38003c00u);
    is("raw 32:32 float", raw(0xf, {0, 2.0f, 0, 0})[1], std::bit_cast<u32>(2.0f));
    // The endian modes: a texel's bytes 0 to 15 by where they go.
    const auto placed = [](u32 endian) {
        std::array<u8, 16> out{};
        for (u32 i = 0; i < 16; ++i) out[i ^ resolve_endian_mask(endian)] = static_cast<u8>(i);
        return out;
    };
    check(placed(1)[0] == 1 && placed(1)[3] == 2, "8 in 16");
    check(placed(2)[0] == 3 && placed(2)[4] == 7, "8 in 32");
    check(placed(3)[0] == 2 && placed(3)[1] == 3, "16 in 32");
    check(placed(4)[0] == 7 && placed(4)[8] == 15, "8 in 64");
    check(placed(5)[0] == 15 && placed(5)[15] == 0, "8 in 128");
    // Which way a pair goes: as before where it has a path, by the general one, or not at all.
    const auto way = [](u32 source, u32 control, u32 i, bool depth = false) {
        const resolve_pair p = resolve_pair::of(source, depth, control, i);
        return resolve_has_own_path(p) ? 'o' : resolve_pair_unknown(p) ? 'u' : 'g';
    };
    struct { const char *what; u32 source, control, info; bool depth; char want; } const ways[] = {
        {"8:8:8:8 as it is", 0, CONVERT, info(6, 0), false, 'o'},
        {"the same, red and blue exchanged", 0, CONVERT, info(6, 0, 0, true), false, 'o'},
        {"8:8:8:8 raw", 0, RAW, info(6, 0), false, 'o'},
        {"8:8:8:8 raw, exchanged", 0, RAW, info(6, 0, 0, true), false, 'g'},
        {"8:8:8:8 with a bias", 0, CONVERT, info(6, 0, 2), false, 'g'},
        {"8:8:8:8 signed", 0, CONVERT, info(6, 1), false, 'g'},
        {"8:8:8:8 into 16:16:16:16", 0, CONVERT, info(26, 0), false, 'g'},
        {"8:8:8:8 into 16:16:16:16 float", 1, CONVERT, info(32, 7), false, 'g'},
        {"8:8:8:8 into 5:6:5", 0, CONVERT, info(4, 0), false, 'o'},
        {"8:8:8:8 raw into 2:10:10:10", 0, RAW, info(7, 0), false, 'g'},
        {"8:8:8:8 raw into 5:6:5", 0, RAW, info(4, 0), false, 'u'},
        {"2:10:10:10 float into its own", 3, CONVERT, info(7, 0), false, 'o'},
        {"2:10:10:10 float into 32:32:32:32 float", 3, CONVERT, info(38, 7), false, 'g'},
        {"16:16:16:16 float raw", 7, RAW, info(32, 7), false, 'o'},
        {"16:16:16:16 raw", 5, RAW, info(26, 1), false, 'g'},
        {"16:16 into 8:8:8:8", 4, CONVERT, info(6, 0), false, 'g'},
        {"16:16 float exchanged", 6, CONVERT, info(31, 7, 0, true), false, 'g'},
        {"32 float into 8", 0xe, CONVERT, info(2, 0), false, 'g'},
        {"32 float with a bias", 0xe, CONVERT, info(36, 7, 1), false, 'g'},
        {"32:32 float into 8:8:8:8", 0xf, CONVERT, info(6, 0), false, 'g'},
        {"64-bit endian", 7, CONVERT, info(32, 7, 0, false, 4), false, 'g'},
        {"128-bit endian", 7, CONVERT, info(38, 7, 0, false, 5), false, 'g'},
        {"an endian mode past them", 7, CONVERT, info(32, 7, 0, false, 6), false, 'u'},
        {"a float format's whole numbers", 7, CONVERT, info(32, 0), false, 'u'},
        {"a whole number format's floats", 7, CONVERT, info(26, 7), false, 'u'},
        {"a number type not known", 7, CONVERT, info(26, 5), false, 'u'},
        {"a format not known", 0, CONVERT, info(20, 0), false, 'u'},
        {"a target's format not known", 9, CONVERT, info(6, 0), false, 'u'},
        {"depth", 0, CONVERT, info(6, 0), true, 'o'},
        {"depth into another format", 0, CONVERT, info(36, 7), true, 'u'},
    };
    for (const auto &w : ways) {
        const char got = way(w.source, w.control, w.info, w.depth);
        check(got == w.want, w.what, static_cast<u32>(got), static_cast<u32>(w.want));
    }
    if (!failures) std::puts("xbox360-resolve-texel-tests: passed");
    return failures != 0;
}
