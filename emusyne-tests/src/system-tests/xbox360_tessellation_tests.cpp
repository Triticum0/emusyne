// The Xbox 360's tessellated draws (xenos_tessellation.h): each patch is covered once, with no gap or overlap, for whatever factors its
// edges have; neighbours that share an edge's factor share its points; and a vertex shader given the points' fetches keeps its own.
#include <cstdio>
#include <map>
#include <random>

#include "system/xbox360/gpu/xenos_tessellation.h"

using namespace XBOX360::XENOS;

namespace {
int failed = 0;
void check(bool right, const char *what) {
    if (!right) ++failed, std::printf("FAILED: %s\n", what);
}

// The mesh covers its patch: its triangles all turn the same way, their areas add up to the patch's, and every side of one is the next
// one's or lies on the patch's edge. `quad`: a square, else a triangle whose V and W are the plane's axes.
bool covers(const patch_mesh &m, bool quad) {
    std::map<std::pair<u32, u32>, int> sides;
    double area = 0;
    const auto at = [&](u32 k) { return quad ? std::pair<double, double>{m.points[k][0], m.points[k][1]} : std::pair<double, double>{m.points[k][1], m.points[k][2]}; };
    for (size_t t = 0; t + 2 < m.triangles.size(); t += 3) {
        const u32 c[3] = {m.triangles[t], m.triangles[t + 1], m.triangles[t + 2]};
        for (u32 k = 0; k < 3; ++k) {
            if (c[k] >= m.points.size()) return false;
            ++sides[{c[k], c[(k + 1) % 3]}];
        }
        const auto [ax, ay] = at(c[0]);
        const auto [bx, by] = at(c[1]);
        const auto [cx, cy] = at(c[2]);
        const double twice = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
        if (twice < -1e-6) return false;
        area += twice / 2;
    }
    for (const auto &[side, times] : sides) {
        if (times != 1) return false;
        if (sides.contains({side.second, side.first})) continue;
        const auto &p = m.points[side.first], &q = m.points[side.second];
        bool edge = false;
        for (u32 k = 0; k < (quad ? 2u : 3u); ++k) edge |= (p[k] < 1e-6f && q[k] < 1e-6f) || (quad && p[k] > 1 - 1e-6f && q[k] > 1 - 1e-6f);
        if (!edge) return false;
    }
    return std::fabs(area - (quad ? 1.0 : 0.5)) < 1e-4;
}
} // namespace

int main() {
    check(divided(1.0f, true) == std::vector<float>{0, 1} && divided(3.2f, true) == std::vector<float>{0, 0.25f, 0.5f, 0.75f, 1}, "whole divisions round up");
    check(divided(4.0f, false) == std::vector<float>{0, 0.25f, 0.5f, 0.75f, 1} && divided(1.0f, false) == std::vector<float>{0, 0.5f, 1}, "fractional ones: an even number of parts");
    {
        const auto a = divided(4.0001f, false);
        check(a.size() == 7 && a[3] == 0.5f && a[3] - a[2] < 1e-4f && std::fabs(a[1] - 0.25f) < 1e-4f, "just above 4: two more parts, of no length yet");
    }
    check(tessellated_triangle({1, 1, 1}, 1, true).triangles.size() == 3 && tessellated_quad({1, 1, 1, 1}, {1, 1}, true).triangles.size() == 6, "a factor of 1: the patch itself");
    check(tessellated_triangle({4, 4, 4}, 4, true).triangles.size() == 3 * 24 && tessellated_quad({4, 4, 4, 4}, {4, 4}, true).triangles.size() == 3 * 32, "factors of 4");

    // A draw's lists, filled patch by patch with divisions kept from earlier ones, hold what each patch divided by itself gives.
    {
        std::mt19937 some(11);
        patch_meshes kept;
        bool same = true;
        for (u32 draw = 0; draw < 200 && same; ++draw) {
            std::vector<float> points, expected;
            std::vector<u16> corners, expected_corners;
            constexpr patch_kind kinds[4] = {patch_kind::TRIANGLE_CORNERS, patch_kind::QUAD_CORNERS, patch_kind::TRIANGLE, patch_kind::QUAD};
            const patch_kind kind = kinds[some() % 4];
            const bool triangle = kind == patch_kind::TRIANGLE_CORNERS || kind == patch_kind::TRIANGLE, whole = some() & 1;
            for (u32 p = 0; p < 12; ++p) {
                std::array<float, 4> f{};
                for (float &e : f) e = 1.0f + static_cast<float>(some() % 24) / 4.0f; // (few enough to meet again)
                const std::array<u32, 4> names{static_cast<u32>(some() & 0xffff), static_cast<u32>(some() & 0xffff), static_cast<u32>(some() & 0xffff), static_cast<u32>(some() & 0xffff)};
                append_patch(kind, kept.of(triangle, f, whole), names, points, corners);
                const patch_mesh alone = divided_patch(triangle, f, whole);
                const size_t first = expected.size() / 6;
                for (const auto &at : alone.points)
                    for (const float v : patch_vertex(kind, at, names)) expected.push_back(v);
                for (const u32 c : alone.triangles) expected_corners.push_back(static_cast<u16>(first + c));
            }
            same = points == expected && corners == expected_corners;
        }
        check(same, "a draw's lists, by divisions kept from earlier patches");
    }

    std::mt19937 random(7);
    const auto any = [&] { return std::uniform_real_distribution<float>(0.5f, random() & 1 ? 4.0f : 20.0f)(random); };
    bool triangles = true, quads = true;
    for (u32 n = 0; n < 4000; ++n) {
        const bool whole = n & 1;
        triangles &= covers(tessellated_triangle({any(), any(), any()}, any(), whole), false);
        quads &= covers(tessellated_quad({any(), any(), any(), any()}, {any(), any()}, whole), true);
    }
    check(triangles, "4,000 triangles by random factors: covered once, no gaps");
    check(quads, "4,000 quads by random factors: covered once, no gaps");
    {
        // The edge U = 0 by a factor of its own, whatever the others': the same points.
        const auto on_edge = [](const patch_mesh &m) {
            std::vector<float> v;
            for (const auto &p : m.points)
                if (p[0] == 0.0f) v.push_back(p[1]);
            std::ranges::sort(v);
            return v;
        };
        check(on_edge(tessellated_triangle({5.3f, 2, 9}, 3, false)) == on_edge(tessellated_triangle({5.3f, 7, 3}, 8, false)) &&
                  on_edge(tessellated_triangle({5.3f, 2, 9}, 3, false)).size() == 7, "an edge's points depend on its own factor alone");
    }

    // A program of one exec_end (two instructions) after a loop: its places move by one and two.
    std::vector<u32> words(3 * 5);
    const auto pair = [&](u32 p, u64 a, u64 b) {
        words[3 * p] = static_cast<u32>(a), words[3 * p + 1] = static_cast<u32>(a >> 32) | static_cast<u32>(b & 0xffff) << 16, words[3 * p + 2] = static_cast<u32>(b >> 16);
    };
    pair(0, u64{7} << 44 | 2u, u64{8} << 44 | 1u); // a loop_start to 2, its loop_end to 1
    pair(1, u64{2} << 44 | 2u << 12 | 2u, 0);      // an exec_end of the two instructions at 2
    for (u32 k = 6; k < 15; ++k) words[k] = 0xabc00000u + k;
    const auto made = with_patch_points(words, 77);
    const auto cf = [&](u32 n) { return n & 1 ? made[3 * (n / 2) + 1] >> 16 | u64{made[3 * (n / 2) + 2]} << 16 : made[3 * (n / 2)] | u64{made[3 * (n / 2) + 1] & 0xffff} << 32; };
    check(made.size() == 3 * 8, "one instruction's place more for the control flow, and two fetches");
    if (made.size() == 3 * 8) {
        check(cf(0) == (u64{1} << 44 | 5u << 16 | 2u << 12 | 6u) && cf(1) == 0, "it begins with the two fetches");
        check((cf(2) & 0x1fff) == 4 && (cf(3) & 0x1fff) == 3 && (cf(4) & 0xfff) == 3 && ((cf(4) >> 12) & 7) == 2, "the loop's ends and the exec's place moved");
        check(std::equal(words.begin() + 6, words.end(), made.begin() + 9), "its own instructions as they were");
        check((made[18] >> 20 & 31) * 3 + (made[18] >> 25 & 3) == 77 && (made[18] >> 12 & 63) == 1 && (made[21] >> 12 & 63) == 0 && made[20] >> 8 == 3 && made[23] >> 8 == 0, "r1 first, from the stream's slot");
    }
    const auto indexed = with_own_indices(words, 75);
    check(indexed.size() == 3 * 7 && indexed[0] == (1u << 16 | 1u << 12 | 6u) && indexed[18] == (1u << 19 | 25u << 20) && indexed[19] == (7u << 3 | 7u << 6 | 7u << 9 | 36u << 16) && indexed[20] == 1,
          "one fetch into r0.x alone for a draw with its own indices");
    std::printf("xbox360-tessellation-tests: %s\n", failed ? "FAILED" : "passed");
    return failed != 0;
}
