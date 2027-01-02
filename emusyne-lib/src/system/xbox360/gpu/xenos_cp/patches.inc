// A vertex stream neither loaded shader reads: among those of texture constants 25 and 26, which Direct3D gives to neither, or any.
bool core::unused_stream(u32 &slot) const {
    std::array<bool, 96> taken{};
    for (const auto &s : loaded)
        if (s && s->parsed) {
            for (const auto &f : s->vertex_reads) taken[std::min(f.slot, 95u)] = true;
            for (const auto &st : s->program.steps)
                if (st.what == UCODE::step::kind::texture_fetch)
                    for (u32 k = 0; k < 3; ++k) taken[std::min(3 * st.tfetch.slot + k, 95u)] = true;
        }
    const auto high = std::find(taken.begin() + 75, taken.end(), false), any = high != taken.end() ? high : std::find(taken.begin(), taken.end(), false);
    slot = static_cast<u32>(any - taken.begin());
    return any != taken.end();
}

// A rectangle list whose indices are in no order. A rectangle's corners are found by its number (xenos.vert), so they are numbered in order
// here, and the vertex shader gets each one's own index from a stream before it begins (xenos_tessellation.h).
bool core::draw_rectangles(u32 initiator, u32 dma_base, u32 dma_size, char *why, size_t why_size) {
    const u32 count = initiator >> 16, endian = dma_size >> 30, at = dma_base & ~((initiator >> 11) & 1 ? 3u : 1u);
    const bool wide = (initiator >> 11) & 1;
    patches_draw part;
    if (!unused_stream(part.slot)) {
        std::snprintf(why, why_size, "Xenos CP: a rectangle list with indices in no order: no fetch constant free for them (%08x)", initiator);
        return false;
    }
    report_unmodelled("xenos CP", "an indexed rectangle list, its indices in no order: each corner's fetched from a stream made of them");
    const auto vs = loaded[0];
    const auto with_indices = load_shader(false, with_own_indices(vs->words, part.slot));
    if (!with_indices->parsed) {
        std::snprintf(why, why_size, "%s", with_indices->refused);
        return false;
    }
    part.as = 8, part.point_words = 1;
    for (u32 i = 0; i < count - count % 3; ++i)
        part.points.push_back(static_cast<float>((index_at({port.ram + at, count * (wide ? 4u : 2u)}, i, wide, endian) + file[CTX::VGT_INDX_OFFSET]) & 0xffffff));
    loaded[0] = with_indices;
    draw_as_patches(&part);
    const bool ran = draw_packet(static_cast<u32>(part.points.size()) << 16 | 2u << 6 | 12, 0, 0, why, why_size);
    draw_as_patches(nullptr);
    loaded[0] = vs;
    return ran;
}

// A tessellated draw (xenos_tessellation.h): each patch divided here, and the whole drawn as triangles, at most 65,535 corners at a time.
bool core::draw_patches(u32 initiator, u32 dma_base, u32 dma_size, char *why, size_t why_size) {
    constexpr u32 VGT_HOS_CNTL = 0x2285, VGT_HOS_MAX_TESS_LEVEL = 0x2286, VGT_HOS_MIN_TESS_LEVEL = 0x2287, LINES = 0x10;
    constexpr u32 MODE_COLOR_DEPTH = 4, MODE_DEPTH = 5, SOURCE_DMA = 0, SOURCE_AUTO_INDEX = 2;
    const u32 prim = initiator & 0x3f, count = initiator >> 16, source = (initiator >> 6) & 3, path = file[CTX::VGT_OUTPUT_PATH_CNTL];
    const u32 mode = file[CTX::RB_MODECONTROL] & 7, division = file[VGT_HOS_CNTL] & 3;
    const auto fail = [&](const char *what, u32 value) {
        std::snprintf(why, why_size, "Xenos CP: a tessellated draw: %s (%08x)", what, value);
        return false;
    };
    // The register as it was, and the shader, whatever comes of the draw.
    const auto vs = loaded[0];
    const auto plain = [&](u32 i, u32 base, u32 size) {
        file[CTX::VGT_OUTPUT_PATH_CNTL] = path & ~3u;
        const bool ran = draw_packet(i, base, size, why, why_size);
        file[CTX::VGT_OUTPUT_PATH_CNTL] = path;
        return ran;
    };
    const auto kind = static_cast<patch_kind>(prim);
    const bool by_corners = kind == patch_kind::TRIANGLE_CORNERS || kind == patch_kind::QUAD_CORNERS;
    const bool triangles = kind == patch_kind::TRIANGLE_CORNERS || kind == patch_kind::TRIANGLE;
    if ((mode != MODE_COLOR_DEPTH && mode != MODE_DEPTH) || (!by_corners && prim != LINES && kind != patch_kind::TRIANGLE && kind != patch_kind::QUAD))
        return plain(initiator, dma_base, dma_size); // (a resolve, or a shape the tessellator does not take)
    if (prim == LINES) {
        report_unmodelled("xenos CP", "tessellated line patches: not drawn (what the vertex shader gets of them is not known)", initiator);
        return true;
    }
    if (!vs || !vs->parsed) return fail("no vertex shader that can be run", initiator);
    if (division == 3) return fail("its kind of division", file[VGT_HOS_CNTL]);
    const bool adaptive = division == 2, whole = division == 0;
    if (adaptive && by_corners) return fail("factors of its own by indexed corners", initiator);
    report_unmodelled("xenos CP", "a tessellated draw: its patches divided by the CPU and drawn as triangles; where the points of a fractional "
                                  "division lie, and what r0 and r1 hold, as Xenia's documentation has them (by initiator)", initiator & 0xffff);

    // Its stream: corners' or patches' indices, or (adaptive) each edge's factor.
    const bool wide = (initiator >> 11) & 1;
    const u32 endian = dma_size >> 30, per_patch = triangles ? 3 : 4;
    std::span<const u8> stream;
    if (source == SOURCE_DMA) {
        const u32 at = (dma_base & ~(wide ? 3u : 1u)) & 0x1fffffff, bytes = count * (wide ? 4u : 2u);
        if (u64{at} + bytes > port.ram_size) return fail("its indices or factors outside RAM", at);
        if (bytes && !here_for_cpu(at, bytes, "a tessellated draw's indices or factors", why, why_size)) return false;
        stream = {port.ram + at, bytes};
    } else if (source != SOURCE_AUTO_INDEX) return fail("its indices' source", initiator);
    if (adaptive && (stream.empty() || !wide)) {
        if (!count) return true;
        return fail("factors that are not 32-bit ones in memory", initiator);
    }
    const u32 base = file[CTX::VGT_INDX_OFFSET];
    const auto index = [&](u32 n) { return ((stream.empty() || adaptive ? n : index_at(stream, n, wide, endian)) + base) & 0xffffff; };
    const auto level = [&](u32 reg) { return std::bit_cast<float>(file[reg]) + 1.0f; };
    const float most = level(VGT_HOS_MAX_TESS_LEVEL), least = std::min(level(VGT_HOS_MIN_TESS_LEVEL), most);
    const auto factor = [&](u32 n) {
        u32 word;
        std::memcpy(&word, stream.data() + 4 * size_t{n}, 4);
        const float f = std::bit_cast<float>(gpu_swap(word, endian)) + 1.0f;
        return std::isnan(f) ? least : std::clamp(f, least, most);
    };

    patches_draw part;
    if (!unused_stream(part.slot)) return fail("no fetch constant free for its points", initiator);
    const auto with_points = load_shader(false, with_patch_points(vs->words, part.slot));
    if (!with_points->parsed) return fail(with_points->refused, initiator);

    const auto flush = [&] {
        if (part.corners.empty()) return true;
        loaded[0] = with_points;
        draw_as_patches(&part);
        const bool ran = plain(static_cast<u32>(part.corners.size()) << 16 | SOURCE_AUTO_INDEX << 6 | 12, 0, 0);
        draw_as_patches(nullptr);
        loaded[0] = vs;
        part.points.clear(), part.corners.clear();
        return ran;
    };
    // XBOX360_PATCH_LOG=1 (a debugging aid): each tessellated draw, the first 4,000.
    static const bool log_patches = test_env("XBOX360_PATCH_LOG") != nullptr;
    static u32 patches_logged = 0;
    if (log_patches && patches_logged < 4000) {
        ++patches_logged;
        std::fprintf(stderr, "[xenos patches] draw %llu: initiator %08x, division %u, levels %g to %g, vs %016llx (as %016llx), ps %016llx, depth %08x, factors",
                     static_cast<unsigned long long>(draws_done.load(std::memory_order_relaxed)), initiator, division, static_cast<double>(least), static_cast<double>(most),
                     static_cast<unsigned long long>(vs->hash), static_cast<unsigned long long>(with_points->hash), static_cast<unsigned long long>(loaded[1] ? loaded[1]->hash : 0),
                     file[CTX::RB_DEPTHCONTROL]);
        for (u32 n = 0; adaptive && n < std::min(count, 128u); ++n) std::fprintf(stderr, "%c%g", n % per_patch ? ',' : ' ', static_cast<double>(factor(n)));
        std::fprintf(stderr, "\n");
    }
    patch_mesh mesh;
    // The factors of the edges, in the order of the stream (Fable II's ground: to the patch before in the column, after in the row, after in
    // the column, before in the row); the inside by the least of the edges on either side of it.
    const auto divide = [&](const std::array<float, 4> &f) {
        mesh = triangles ? tessellated_triangle({f[1], f[2], f[0]}, std::min({f[0], f[1], f[2]}), whole)
                         : tessellated_quad({f[3], f[0], f[1], f[2]}, {std::min(f[0], f[2]), std::min(f[3], f[1])}, whole);
    };
    if (!adaptive) divide({most, most, most, most});
    const u32 patches = adaptive || by_corners ? count / per_patch : count;
    for (u32 p = 0; p < patches; ++p) {
        if (adaptive) {
            std::array<float, 4> f{};
            for (u32 k = 0; k < per_patch; ++k) f[k] = factor(p * per_patch + k);
            if (static bool told = false; !told && std::any_of(f.begin() + 1, f.begin() + per_patch, [&](float e) { return e != f[0]; })) {
                told = true;
                report_unmodelled("xenos CP", "a patch whose edges have different factors: its inside by the least of them (of a quad, of the two on either "
                                              "side), as Xenia's documentation; no picture seen that shows it", initiator & 0xffff);
            }
            divide(f);
        }
        std::array<u32, 4> names{index(p)};
        if (by_corners)
            for (u32 k = 0; k < per_patch; ++k) names[k] = index(p * per_patch + k);
        if (part.corners.size() + mesh.triangles.size() > 65535 && !flush()) return false;
        const u32 first = static_cast<u32>(part.points.size() / part.point_words);
        for (const auto &at : mesh.points) std::ranges::copy(patch_vertex(kind, at, names), std::back_inserter(part.points));
        for (const u32 c : mesh.triangles) part.corners.push_back(first + c);
    }
    return flush();
}
