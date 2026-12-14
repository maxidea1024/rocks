#include <UiWindowHost/Text/FontText.h>

#include <Core/Math/MathUtility.h>
#include <TextLayout/TextParagraphShaper.h>
#include <TextLayout/TextShaper.h>

namespace rocks::ui {

namespace {

// 짝·홀 두 수준만 쓰는 BiDi 수준이다(RTL 글자, RTL 문단 안의 LTR 글자 —
// Docs/Design/UiToolkit 27.6절).
constexpr uint8 RightToLeftLevel = 1;
constexpr uint8 LeftToRightInRightToLeftLevel = 2;

// 줄바꿈 code point다(강제 줄바꿈 클러스터).
constexpr char LineFeed = '\n';

// 기준 글자(줄 metric을 읽을 face를 고른다)다.
constexpr uint32 MetricsCodePoint = 'A';

// 정렬된 경계 목록에서 byte 위치가 경계인지 본다.
bool IsBoundary(Span<const usize> boundaries, usize offset) noexcept {
    usize low = 0;
    usize high = boundaries.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (boundaries[middle] < offset) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < boundaries.Size() && boundaries[low] == offset;
}

// byte 위치가 속한 클러스터 번호다(ends는 클러스터 끝 byte, 오름차순).
usize ClusterOf(Span<const usize> ends, usize offset) noexcept {
    usize low = 0;
    usize high = ends.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (ends[middle] <= offset) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < ends.Size() ? low : ends.Size() - 1;
}

} // namespace

FontText::FontText(Allocator& allocator, UiRenderer& renderer) noexcept
    : allocator_(allocator), textures_(allocator, renderer), culture_(allocator) {
}

FontText::~FontText() noexcept {
    // 텍스처를 먼저 놓고 cache·글꼴·backend 순으로 파괴한다(cache가 face를 가리킨다).
    textures_.Reset();
    cache_ = UniquePtr<text::GlyphCache>();
    font_ = UniquePtr<text::ResolvedCompositeFont>();
}

Result<void> FontText::Initialize(UniquePtr<text::TextBackend> backend,
                                  const text::CompositeFontSpec& spec) noexcept {
    if (backend_.Get() != nullptr) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (backend.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto font = text::ResolvedCompositeFont::TryCreate(allocator_, *backend, spec);
    if (!font) {
        return Result<void>::Failure(font.Error());
    }

    // 먼저 정한 글꼴 언어를 넣는다(SetCulture는 Initialize 전에도 부를 수 있다).
    if (!culture_.IsEmpty()) {
        if (auto cultured = font.Value()->SetCulture(culture_.View()); !cultured) {
            return cultured;
        }
    }

    auto cache = text::GlyphCache::TryCreate(allocator_, {}, backend.Get());
    if (!cache) {
        return Result<void>::Failure(cache.Error());
    }

    backend_ = Move(backend);
    font_ = Move(font.Value());
    cache_ = Move(cache.Value());
    return Result<void>::Success();
}

Result<void> FontText::SetCulture(StringView culture) noexcept {
    if (culture == culture_.View()) {
        return Result<void>::Success();
    }

    // 실패하면 이전 언어가 남게 복사를 먼저 만든다.
    String copy(allocator_);
    if (auto assigned = copy.TryAssign(culture); !assigned) {
        return assigned;
    }

    if (font_.Get() != nullptr) {
        if (auto cultured = font_->SetCulture(culture); !cultured) {
            return cultured;
        }
    }

    culture_ = Move(copy);
    ++generation_;
    return Result<void>::Success();
}

Result<void> FontText::SetText(TextLabel& label, StringView value, int32 pixelHeight) noexcept {
    if (pixelHeight <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 픽셀 높이 → 96 DPI 포인트 크기다.
    const float size = static_cast<float>(pixelHeight) *
                       static_cast<float>(text::FontPointsPerInch) /
                       static_cast<float>(text::FontRenderDpi);
    return Shape(label, value, size, "Regular", 0);
}

Result<void> FontText::SetText(TextLabel& label, StringView value, const FontStyle& font) noexcept {
    if (!(font.size > 0)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Shape(label, value, font.size, TypefaceName(font.typeface), font.letterSpacing);
}

Result<void> FontText::FindWordBoundaries(StringView utf8, Array<usize>& out) noexcept {
    out.Clear();
    if (backend_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return backend_->FindBoundaries(text::TextBoundaryKind::Word, utf8, "", out);
}

Result<void> FontText::Shape(TextLabel& label, StringView value, float size, StringView typeface,
                             int32 letterSpacing) noexcept {
    if (font_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Array<text::ShapedGlyph> shaped(allocator_);
    if (auto made = text::ShapeText(
            *backend_, *font_, value,
            {.size = size, .typeface = typeface, .letterSpacing = letterSpacing}, shaped);
        !made) {
        return made;
    }

    // 클러스터는 grapheme 단위(논리 순서)이고, 줄 경계·BiDi 수준을 붙인다.
    Array<usize> graphemes(allocator_);
    Array<usize> lineBreaks(allocator_);
    Array<text::BidiRun> runs(allocator_);
    if (auto found =
            backend_->FindBoundaries(text::TextBoundaryKind::Grapheme, value, "", graphemes);
        !found) {
        return found;
    }

    if (auto found = backend_->FindBoundaries(text::TextBoundaryKind::Line, value, "", lineBreaks);
        !found) {
        return found;
    }

    bool rightToLeft = false;
    if (auto resolved =
            backend_->ResolveBidi(value, text::TextBaseDirection::Auto, runs, rightToLeft);
        !resolved) {
        return resolved;
    }

    const text::FontSelection metricsFace =
        font_->Select(MetricsCodePoint, typeface, {}, text::FontFallback::None);
    auto metrics = metricsFace.face != nullptr
                       ? metricsFace.face->Metrics(size, 1.0f)
                       : Result<text::FontMetrics>::Failure(ErrorCode::NotFound);
    if (!metrics) {
        return Result<void>::Failure(metrics.Error());
    }

    Array<text::TextCluster> clusters(allocator_);
    if (auto reserved = clusters.TryReserve(graphemes.Size()); !reserved) {
        return reserved;
    }

    // LTR 글자의 수준이다(RTL 문단 안이면 2 — UAX #9).
    const uint8 baseLevel = rightToLeft ? LeftToRightInRightToLeftLevel : 0;
    usize start = 0;
    for (const usize end : graphemes) {
        uint8 level = baseLevel;
        for (const text::BidiRun& run : runs) {
            if (start >= run.start && start < run.start + run.length) {
                // RTL 문단 안의 LTR 글자는 수준 2다(UAX #9 — 문단 수준보다 낮을 수 없다).
                level = run.rightToLeft ? RightToLeftLevel : baseLevel;
            }
        }

        const bool hardBreak = end > 0 && value.Data()[end - 1] == LineFeed;
        const bool breakAfter = end < value.ByteCount() && IsBoundary(lineBreaks.View(), end);
        (void)clusters.TryPushBack({end, 0.0f, level, breakAfter || hardBreak, hardBreak});
        start = end;
    }

    // 글리프(시각 순서)를 클러스터에 나눈다. 클러스터 안 위치는 그 클러스터에서 앞선 글리프의
    // advance 합이다.
    Array<PendingGlyph> pending(allocator_);
    Array<float> pens(allocator_);
    if (auto sized = pens.TryResize(clusters.Size()); !sized) {
        return sized;
    }

    for (float& pen : pens) {
        pen = 0.0f;
    }

    for (const text::ShapedGlyph& glyph : shaped) {
        if (clusters.Size() == 0) {
            break;
        }

        const usize cluster = ClusterOf(graphemes.View(), glyph.cluster);
        // 강제 줄바꿈 클러스터는 그리지 않고 폭도 없다(UE FTextLayout은 줄을 먼저 나누고
        // shaping한다 — TextLabel은 줄바꿈 클러스터의 글리프를 받지 않는다).
        if (clusters[cluster].hardBreak) {
            continue;
        }

        PendingGlyph made;
        auto visible =
            RasterGlyph(glyph, size, pens[cluster], metrics.Value().ascender, cluster, made);
        if (!visible) {
            return Result<void>::Failure(visible.Error());
        }

        if (visible.Value()) {
            if (auto added = pending.TryPushBack(made); !added) {
                return added;
            }
        }

        pens[cluster] += glyph.advance;
        clusters[cluster].advance += glyph.advance;
    }

    Array<LabelGlyph> glyphs(allocator_);
    if (auto published = PublishGlyphs(pending.View(), glyphs); !published) {
        return published;
    }

    // 문단 기본 방향은 첫 강한 문자다(Auto — 아랍·히브리 문단은 오른쪽부터 흐른다).
    return label.SetShapedText(value, clusters.View(), glyphs.View(), metrics.Value().lineHeight,
                               rightToLeft);
}

Result<bool> FontText::RasterGlyph(const text::ShapedGlyph& glyph, float size, float penX,
                                   float top, usize cluster, PendingGlyph& out) noexcept {
    auto cached = cache_->FindOrAdd(
        {.face = glyph.face, .glyphIndex = glyph.glyphIndex, .size = size, .scale = 1.0f});
    if (!cached) {
        return Result<bool>::Failure(cached.Error());
    }

    const text::CachedGlyph& entry = cached.Value();
    if (!entry.valid || entry.rect.width == 0 || entry.rect.height == 0) {
        return Result<bool>::Success(false);
    }

    auto info = cache_->Texture(entry.texture);
    if (!info) {
        return Result<bool>::Failure(info.Error());
    }

    const float width = static_cast<float>(info.Value().width);
    const float height = static_cast<float>(info.Value().height);
    const Vec2 extent(static_cast<float>(entry.rect.width), static_cast<float>(entry.rect.height));
    const Vec2 low(static_cast<float>(entry.rect.x) / width,
                   static_cast<float>(entry.rect.y) / height);
    PaintGlyph paint;
    paint.position = Vec2(penX + glyph.offsetX + static_cast<float>(entry.bearingX),
                          top - static_cast<float>(entry.bearingY) - glyph.offsetY);
    paint.size = extent;
    paint.uv = {low, low + Vec2(extent.x / width, extent.y / height)};
    paint.source = {
        .resolver = this,
        .face = glyph.face,
        .glyphIndex = glyph.glyphIndex,
        .size = size,
        .penOffset = Vec2(-static_cast<float>(entry.bearingX), static_cast<float>(entry.bearingY))};
    out = {{cluster, paint}, entry.texture};
    return Result<bool>::Success(true);
}

Result<void> FontText::Upload() noexcept {
    if (cache_.Get() == nullptr) {
        return Result<void>::Success();
    }

    return textures_.Upload(*cache_);
}

Result<ResolvedGlyph> FontText::Resolve(const PaintGlyphSource& source, float scale,
                                        const PaintGlyphOutline& outline) noexcept {
    if (cache_.Get() == nullptr) {
        return Result<ResolvedGlyph>::Failure(ErrorCode::NotReady);
    }

    if (!(scale > 0) || !math::IsFinite(scale) || source.face == nullptr || !(outline.size >= 0) ||
        !math::IsFinite(outline.size)) {
        return Result<ResolvedGlyph>::Failure(ErrorCode::InvalidArgument);
    }

    // face는 RasterGlyph가 넣은 이 글꼴의 backend face다.
    auto* const face = static_cast<text::BackendFace*>(const_cast<void*>(source.face));
    if (outline.size > 0) {
        // 외곽선을 지원하지 않는 글리프(비트맵 strike·색 글리프)는 외곽선 pass가 건너뛴다(UE
        // SupportsOutline 거짓 — 채움 글리프가 그대로 나온다). 지원 여부는 셰이핑 때 cache에 든
        // 배율 1 채움 칸에서 먼저 본다 — 외곽선 키로 래스터해 atlas 칸을 쓰고 버리지 않게.
        auto fill = cache_->FindOrAdd(
            {.face = face, .glyphIndex = source.glyphIndex, .size = source.size, .scale = 1.0f});
        if (!fill) {
            return Result<ResolvedGlyph>::Failure(fill.Error());
        }

        if (!fill.Value().valid || !fill.Value().supportsOutline) {
            return Result<ResolvedGlyph>::Success({});
        }
    }

    // 외곽선은 cache 키의 일부다(UE FFontOutlineSettings::IsIdenticalToForCaching — 색은 빠진다).
    auto cached = cache_->FindOrAdd({.face = face,
                                     .glyphIndex = source.glyphIndex,
                                     .size = source.size,
                                     .scale = scale,
                                     .outline = {.size = outline.size,
                                                 .mitered = outline.mitered,
                                                 .separateFillAlpha = outline.separateFillAlpha}});
    if (!cached) {
        return Result<ResolvedGlyph>::Failure(cached.Error());
    }

    const text::CachedGlyph& entry = cached.Value();
    if (!entry.valid || entry.rect.width == 0 || entry.rect.height == 0) {
        return Result<ResolvedGlyph>::Success({});
    }

    auto info = cache_->Texture(entry.texture);
    if (!info) {
        return Result<ResolvedGlyph>::Failure(info.Error());
    }

    // 새 cache 텍스처는 지금 만들어 id를 받는다(화소는 Upload가 그 프레임 그리기 전에 맞춘다).
    if (textures_.Resource(entry.texture).IsNull()) {
        if (auto synced = textures_.Upload(*cache_); !synced) {
            return Result<ResolvedGlyph>::Failure(synced.Error());
        }
    }

    const float width = static_cast<float>(info.Value().width);
    const float height = static_cast<float>(info.Value().height);
    const Vec2 extent(static_cast<float>(entry.rect.width), static_cast<float>(entry.rect.height));
    const Vec2 low(static_cast<float>(entry.rect.x) / width,
                   static_cast<float>(entry.rect.y) / height);
    ResolvedGlyph resolved;
    resolved.resource = textures_.Resource(entry.texture);
    resolved.uv = {low, low + Vec2(extent.x / width, extent.y / height)};
    resolved.offset = Vec2(static_cast<float>(entry.bearingX), -static_cast<float>(entry.bearingY));
    resolved.size = extent;
    return Result<ResolvedGlyph>::Success(resolved);
}

Result<void> FontText::PublishGlyphs(Span<PendingGlyph> pending, Array<LabelGlyph>& out) noexcept {
    // 새 글리프가 든 cache 텍스처를 GPU에 맞춘 뒤 브러시 handle을 채운다.
    if (auto synced = textures_.Upload(*cache_); !synced) {
        return synced;
    }

    out.Clear();
    if (auto reserved = out.TryReserve(pending.Size()); !reserved) {
        return reserved;
    }

    for (PendingGlyph& item : pending) {
        item.glyph.glyph.resource = textures_.Resource(item.texture);
        if (auto added = out.TryPushBack(item.glyph); !added) {
            return added;
        }
    }

    // TextLabel은 글리프를 논리 클러스터 순서로 받는다(셰이핑은 시각 순서다). 같은 클러스터 안의
    // 순서는 유지한다(안정 삽입 정렬 — 레이블 글리프 수는 작다).
    for (usize index = 1; index < out.Size(); ++index) {
        const LabelGlyph moving = out[index];
        usize slot = index;
        while (slot > 0 && out[slot - 1].clusterIndex > moving.clusterIndex) {
            out[slot] = out[slot - 1];
            --slot;
        }

        out[slot] = moving;
    }

    return Result<void>::Success();
}

Result<void> FontText::ShapeRuns(TextLabel& label, StringView plain, Span<const TextShapeRun> runs,
                                 const ParagraphShapeOptions& options) noexcept {
    if (font_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // run마다 다른 외곽선은 아직 없다(Docs/Design/UiToolkit 45.2절 12항 — 레이블 전체 외곽선은
    // TextLabel::SetOutline). 실린 외곽선을 조용히 버리지 않고 거부한다.
    if (options.defaultFont.outline.IsVisible()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    for (const TextShapeRun& run : runs) {
        if (run.font.outline.IsVisible()) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    Array<text::ParagraphRun> paragraphRuns(allocator_);
    if (auto reserved = paragraphRuns.TryReserve(runs.Size()); !reserved) {
        return reserved;
    }

    for (const TextShapeRun& run : runs) {
        auto added = paragraphRuns.TryPushBack({.byteEnd = run.byteEnd,
                                                .object = run.object,
                                                .typeface = TypefaceName(run.font.typeface),
                                                .size = run.font.size,
                                                .letterSpacing = run.font.letterSpacing,
                                                .objectAdvance = run.objectAdvance,
                                                .objectAscent = run.objectAscent,
                                                .objectDescent = run.objectDescent});
        if (!added) {
            return added;
        }
    }

    text::ShapedParagraph shaped(allocator_);
    if (auto made =
            text::ShapeParagraphRuns(*backend_, *font_, plain, paragraphRuns.View(),
                                     {.culture = options.culture,
                                      .direction = options.direction,
                                      .defaultTypeface = TypefaceName(options.defaultFont.typeface),
                                      .defaultSize = options.defaultFont.size},
                                     shaped);
        !made) {
        return made;
    }

    Array<PendingGlyph> pending(allocator_);
    for (const text::ParagraphGlyph& item : shaped.glyphs) {
        PendingGlyph made;
        auto visible = RasterGlyph(item.glyph, paragraphRuns[item.run].size, item.penX,
                                   shaped.clusters[item.cluster].ascent, item.cluster, made);
        if (!visible) {
            return Result<void>::Failure(visible.Error());
        }

        if (visible.Value()) {
            if (auto added = pending.TryPushBack(made); !added) {
                return added;
            }
        }
    }

    Array<LabelGlyph> glyphs(allocator_);
    if (auto published = PublishGlyphs(pending.View(), glyphs); !published) {
        return published;
    }

    // 클러스터 글꼴의 밑줄 자리(선 위 끝 — FreeType 밑줄 위치는 선 가운데, 아래가 음수)·두께다.
    Array<LabelDecoration> decorations(allocator_);
    if (auto sized = decorations.TryResize(shaped.clusters.Size()); !sized) {
        return sized;
    }

    for (usize i = 0; i < shaped.clusters.Size(); ++i) {
        const text::FontMetrics& metrics = shaped.runMetrics[shaped.clusterRuns[i]];
        if (metrics.underlineThickness > 0) {
            decorations[i].lineThickness = metrics.underlineThickness;
            decorations[i].underlineOffset =
                -metrics.underlinePosition - metrics.underlineThickness * 0.5f;
        }
    }

    const text::FontMetrics& paragraph = shaped.paragraph;
    return label.SetShapedText(plain, shaped.clusters.View(), glyphs.View(), paragraph.lineHeight,
                               shaped.rightToLeft, decorations.View(),
                               math::Min(paragraph.ascender, paragraph.lineHeight));
}

} // namespace rocks::ui
