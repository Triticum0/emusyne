#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

#include "helpers/int.h"

// Tessellated draws (VGT_OUTPUT_PATH_CNTL's path_select 1). The Xenos's tessellator divides each patch and runs the vertex shader for each
// point of it, with the point's place in the patch and the patch's number or its corners' indices in r0 and r1. Here the points are made by
// the CPU into a stream of their own, and the vertex shader gets two fetches from it before its own first instruction: an ordinary draw of
// triangles from then on. Registers, factors and what r0 and r1 hold by Xenia's documentation; where a point of a fractional division lies
// is inferred (Direct3D 11's rule leaves it to the chip too).
namespace XBOX360::XENOS {

// One patch's points, each its place: a triangle's (U, V, W), which add up to 1; a quad's (U, V, 0).
struct patch_mesh {
    std::vector<std::array<float, 3>> points;
    std::vector<u32> triangles; // three points each, in the order U, V, W (a quad's (0,0), (1,0), (1,1)) goes round
};

// An edge divided by a factor: into that many parts, rounded up, or into the even number of them above it, two of which (next to the middle)
// are the shorter the nearer the factor is to the even number below. Both halves alike.
[[nodiscard]] inline std::vector<float> divided(float factor, bool whole) {
    factor = std::isnan(factor) ? 1.0f : std::clamp(factor, whole ? 1.0f : 2.0f, 64.0f);
    std::vector<float> at{0.0f};
    if (whole) {
        const u32 n = static_cast<u32>(std::ceil(factor));
        for (u32 i = 1; i < n; ++i) at.push_back(static_cast<float>(i) / static_cast<float>(n));
    } else {
        const u32 half = static_cast<u32>(std::ceil(factor / 2.0f));
        for (u32 i = 1; i < half; ++i) at.push_back(static_cast<float>(i) / factor);
        at.push_back(0.5f);
        for (u32 i = half - 1; i; --i) at.push_back(1.0f - at[i]);
    }
    at.push_back(1.0f);
    return at;
}

namespace tessellation {
// A strip between two lines of points in the same direction, `rim` the outer one: triangles by whichever's next part's middle comes first.
inline void strip(patch_mesh &m, std::span<const u32> rim, std::span<const float> rim_at, std::span<const u32> hub, std::span<const float> hub_at) {
    size_t i = 0, j = 0;
    while (i + 1 < rim.size() || j + 1 < hub.size())
        if (j + 1 >= hub.size() || (i + 1 < rim.size() && rim_at[i] + rim_at[i + 1] <= hub_at[j] + hub_at[j + 1])) {
            m.triangles.insert(m.triangles.end(), {rim[i], rim[i + 1], hub[j]});
            ++i;
        } else {
            m.triangles.insert(m.triangles.end(), {rim[i], hub[j + 1], hub[j]});
            ++j;
        }
}
} // namespace tessellation

// A triangle patch. `edges`: the factors of the edges U = 0, V = 0 and W = 0.
[[nodiscard]] inline patch_mesh tessellated_triangle(const std::array<float, 3> &edges, float inside, bool whole) {
    patch_mesh m;
    // The sides in the order round: from U to V (W = 0), V to W (U = 0), W to U (V = 0).
    const std::array<std::vector<float>, 3> sides{divided(edges[2], whole), divided(edges[0], whole), divided(edges[1], whole)};
    std::vector<float> in = divided(inside, whole);
    if (in.size() == 2) {
        if (sides[0].size() == 2 && sides[1].size() == 2 && sides[2].size() == 2) {
            m.points = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, m.triangles = {0, 1, 2};
            return m;
        }
        in = {0.0f, 0.5f, 1.0f};
    }
    using line = std::pair<std::vector<u32>, std::vector<float>>; // a side's points and where each lies along the whole side
    const size_t parts = in.size() - 1;
    const auto ring = [&](size_t r) {
        std::array<line, 3> out;
        const float from = r ? in[r] : 0.0f, d = from * (2.0f / 3.0f);
        if (2 * r == parts) { // the middle
            m.points.push_back({1.0f / 3.0f, 1.0f / 3.0f, 1.0f / 3.0f});
            for (line &l : out) l = {{static_cast<u32>(m.points.size() - 1)}, {0.5f}};
            return out;
        }
        const u32 first = static_cast<u32>(m.points.size());
        for (u32 side = 0; side < 3; ++side) {
            const std::vector<float> &at = r ? in : sides[side];
            const size_t end = at.size() - 1 - r;
            for (size_t j = r; j <= end; ++j) {
                out[side].second.push_back(at[j]);
                if (j == end) break; // (the next side's first)
                const float s = (at[j] - from) / (1.0f - 2.0f * from);
                std::array<float, 3> p{d, d, d};
                p[side] += (1.0f - 3.0f * d) * (1.0f - s), p[(side + 1) % 3] += (1.0f - 3.0f * d) * s;
                out[side].first.push_back(static_cast<u32>(m.points.size()));
                m.points.push_back(p);
            }
        }
        for (u32 side = 0; side < 3; ++side) out[side].first.push_back(side == 2 ? first : out[side + 1].first[0]);
        return out;
    };
    auto outer = ring(0);
    for (size_t r = 1; 2 * r <= parts; ++r) {
        const auto inner = ring(r);
        for (u32 side = 0; side < 3; ++side) tessellation::strip(m, outer[side].first, outer[side].second, inner[side].first, inner[side].second);
        outer = inner;
    }
    if (parts & 1) m.triangles.insert(m.triangles.end(), {outer[0].first[0], outer[1].first[0], outer[2].first[0]});
    return m;
}

// A quad patch. `edges`: the factors of the edges U = 0, V = 0, U = 1 and V = 1; `inside`: along U and along V.
[[nodiscard]] inline patch_mesh tessellated_quad(const std::array<float, 4> &edges, const std::array<float, 2> &inside, bool whole) {
    patch_mesh m;
    // The sides in the order round: V = 0 (U up), U = 1 (V up), V = 1 (U down), U = 0 (V down).
    const std::array<std::vector<float>, 4> sides{divided(edges[1], whole), divided(edges[2], whole), divided(edges[3], whole), divided(edges[0], whole)};
    std::vector<float> u = divided(inside[0], whole), v = divided(inside[1], whole);
    if (u.size() == 2 && v.size() == 2 && std::ranges::all_of(sides, [](const auto &s) { return s.size() == 2; })) {
        m.points = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}}, m.triangles = {0, 1, 3, 1, 2, 3};
        return m;
    }
    for (auto *l : {&u, &v})
        if (l->size() == 2) *l = {0.0f, 0.5f, 1.0f};
    // The outer points, then the inner ones row by row.
    constexpr float corner[5][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}, {0, 0}};
    std::array<std::vector<u32>, 4> outer;
    for (u32 side = 0; side < 4; ++side)
        for (size_t i = 0; i + 1 < sides[side].size(); ++i) {
            const float s = sides[side][i];
            outer[side].push_back(static_cast<u32>(m.points.size()));
            m.points.push_back({corner[side][0] + (corner[side + 1][0] - corner[side][0]) * s, corner[side][1] + (corner[side + 1][1] - corner[side][1]) * s, 0.0f});
        }
    for (u32 side = 0; side < 4; ++side) outer[side].push_back(outer[(side + 1) % 4][0]);
    const u32 first = static_cast<u32>(m.points.size()), across = static_cast<u32>(u.size() - 2), down = static_cast<u32>(v.size() - 2);
    for (u32 j = 0; j < down; ++j)
        for (u32 i = 0; i < across; ++i) m.points.push_back({u[i + 1], v[j + 1], 0.0f});
    for (u32 j = 0; j + 1 < down; ++j)
        for (u32 i = 0; i + 1 < across; ++i) {
            const u32 a = first + j * across + i, b = a + 1, c = b + across, d = a + across;
            m.triangles.insert(m.triangles.end(), {a, b, d, b, c, d});
        }
    for (u32 side = 0; side < 4; ++side) {
        const bool along_u = !(side & 1), back = side >= 2;
        const u32 n = along_u ? across : down;
        std::vector<u32> line;
        std::vector<float> at;
        for (u32 k = 0; k < n; ++k) {
            const u32 i = back ? n - 1 - k : k;
            line.push_back(first + (side == 0 ? i : side == 1 ? i * across + across - 1 : side == 2 ? (down - 1) * across + i : i * across));
            const float s = (along_u ? u : v)[i + 1];
            at.push_back(back ? 1.0f - s : s);
        }
        tessellation::strip(m, outer[side], sides[side], line, at);
    }
    return m;
}

// A patch divided by its edges' factors, in the order of a draw's stream: Fable II's ground names, of a quad, the edge to the patch before
// it in the column, after it in the row, after it in the column and before it in the row; of a triangle, W = 0, U = 0 and V = 0. Its inside
// by the least of them, of a quad by the lesser of the two on either side.
[[nodiscard]] inline patch_mesh divided_patch(bool triangle, const std::array<float, 4> &f, bool whole) {
    return triangle ? tessellated_triangle({f[1], f[2], f[0]}, std::min({f[0], f[1], f[2]}), whole)
                    : tessellated_quad({f[3], f[0], f[1], f[2]}, {std::min(f[0], f[2]), std::min(f[3], f[1])}, whole);
}

// Such patches, each division made once. Fable II draws 30,000 patches a second and more, by 352 different ones in its first scene.
class patch_meshes {
public:
    // (Until the next call.)
    const patch_mesh &of(bool triangle, const std::array<float, 4> &factors, bool whole) {
        key k{};
        for (u32 i = 0; i < (triangle ? 3u : 4u); ++i) k[i] = std::bit_cast<u32>(factors[i]);
        k[4] = (triangle ? 1u : 0u) | (whole ? 2u : 0u);
        if (const auto it = made.find(k); it != made.end()) return it->second;
        if (held > MOST_HELD) made.clear(), held = 0;
        const patch_mesh &m = made.emplace(k, divided_patch(triangle, factors, whole)).first->second;
        held += m.triangles.size();
        return m;
    }

private:
    static constexpr size_t MOST_HELD = size_t{1} << 21; // corners: some 11 MB with their points
    using key = std::array<u32, 5>;
    struct key_hash {
        size_t operator()(const key &k) const {
            u64 h = 0;
            for (const u32 w : k) h = (h ^ w) * 0x9e3779b97f4a7c15ull, h ^= h >> 32;
            return static_cast<size_t>(h);
        }
    };
    std::unordered_map<key, patch_mesh, key_hash> made;
    size_t held{};
};

// The stream's vertex: what r0.xyz and then r1.xyz hold at a point. `patch`: the patch's number, or (by_corners) its corners' indices.
enum class patch_kind : u32 { TRIANGLE_CORNERS = 4, QUAD_CORNERS = 13, TRIANGLE = 0x11, QUAD = 0x12 };
[[nodiscard]] inline std::array<float, 6> patch_vertex(patch_kind kind, const std::array<float, 3> &p, const std::array<u32, 4> &patch) {
    const auto n = [&](u32 k) { return static_cast<float>(patch[k]); };
    switch (kind) {
        case patch_kind::TRIANGLE_CORNERS: return {p[2], p[1], p[0], n(0), n(1), n(2)};
        case patch_kind::TRIANGLE: return {p[2], p[1], p[0], n(0), 0.0f, 0.0f};
        case patch_kind::QUAD_CORNERS: return {p[0], p[1], n(0), n(1), n(2), n(3)};
        case patch_kind::QUAD: return {n(0), p[0], p[1], 0.0f, 0.0f, 0.0f};
    }
    return {};
}

// A patch's points and its triangles' corners behind those of the patches before it: at most 65,535 corners in all, so that each fits.
inline void append_patch(patch_kind kind, const patch_mesh &m, const std::array<u32, 4> &patch, std::vector<float> &points, std::vector<u16> &corners) {
    const size_t had = points.size(), corners_had = corners.size();
    const u32 first = static_cast<u32>(had / 6);
    points.resize(had + 6 * m.points.size());
    float *to = points.data() + had;
    for (const auto &at : m.points) to = std::ranges::copy(patch_vertex(kind, at, patch), to).out;
    corners.resize(corners_had + m.triangles.size());
    u16 *corner = corners.data() + corners_had;
    for (const u32 c : m.triangles) *corner++ = static_cast<u16>(first + c);
}

// A vertex shader's microcode with these fetches before its first instruction. One more pair of control flow instructions in front: what the
// others name moves with them. Empty: not a program.
[[nodiscard]] inline std::vector<u32> with_fetches_first(std::span<const u32> words, std::span<const std::array<u32, 3>> fetches) {
    const size_t have = words.size() / 3;
    std::vector<u32> out(3);
    size_t pairs = have;
    const auto shifted = [&](u64 cf) {
        const u32 op = static_cast<u32>(cf >> 44) & 15;
        if ((op >= 1 && op <= 6) || op == 13 || op == 14) { // an exec: its instructions' place
            pairs = std::min<size_t>(pairs, cf & 0xfff);
            return cf + 1;
        }
        return op == 7 || op == 8 || op == 9 || op == 11 ? cf + 2 : cf; // a loop's ends, a call, a jump: a control flow instruction's
    };
    for (size_t p = 0; p < pairs; ++p) {
        const u64 a = shifted(words[3 * p] | u64{words[3 * p + 1] & 0xffff} << 32), b = shifted(words[3 * p + 1] >> 16 | u64{words[3 * p + 2]} << 16);
        out.insert(out.end(), {static_cast<u32>(a), static_cast<u32>(a >> 32) | static_cast<u32>(b & 0xffff) << 16, static_cast<u32>(b >> 16)});
    }
    if (pairs >= have) return {};
    out.insert(out.end(), words.begin() + static_cast<std::ptrdiff_t>(3 * pairs), words.begin() + static_cast<std::ptrdiff_t>(3 * have));
    const u32 at = static_cast<u32>(out.size() / 3);
    constexpr u32 EXEC = 1;
    out[0] = at | static_cast<u32>(fetches.size()) << 12 | (0x555u & ((1u << 2 * fetches.size()) - 1)) << 16;
    out[1] = EXEC << 12, out[2] = 0;
    for (const auto &f : fetches) out.insert(out.end(), f.begin(), f.end());
    return out;
}
// A vertex fetch of floats by r0.x, as microcode: `to` its register, its components beyond `count` kept; `stride` and `offset` in words.
[[nodiscard]] constexpr std::array<u32, 3> fetch_of_floats(u32 to, u32 count, u32 slot, u32 stride, u32 offset) {
    u32 select = 0;
    for (u32 k = 0; k < 4; ++k) select |= (k < count ? k : 7u) << (3 * k);
    return {to << 12 | 1u << 19 | (slot / 3) << 20 | (slot % 3) << 25, select | (count == 3 ? 57u : 36u) << 16, stride | offset << 8};
}
// A tessellated draw's: r1.xyz, then r0.xyz, from its points' stream by the vertex index (r0.x as the draw begins it).
[[nodiscard]] inline std::vector<u32> with_patch_points(std::span<const u32> words, u32 slot) {
    const std::array<u32, 3> two[2] = {fetch_of_floats(1, 3, slot, 6, 3), fetch_of_floats(0, 3, slot, 6, 0)};
    return with_fetches_first(words, two);
}
// A draw's whose corners are numbered in order here and have their own indices in a stream: r0.x from there.
[[nodiscard]] inline std::vector<u32> with_own_indices(std::span<const u32> words, u32 slot) {
    const std::array<u32, 3> one[1] = {fetch_of_floats(0, 1, slot, 1, 0)};
    return with_fetches_first(words, one);
}

} // namespace XBOX360::XENOS
