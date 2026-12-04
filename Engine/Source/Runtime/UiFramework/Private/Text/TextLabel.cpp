#include "DottedLine.h"

#include <UiFramework/Text/TextLabel.h>

#include <Core/Diagnostics/Log.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogTextLabel{"UiFramework.TextLabel"};

// 밑줄·취소선 굵기는 줄 높이의 1/16(최소 1 px)이다.
constexpr float DecorationThicknessDivisor = 16.0f;
// 글꼴 값이 있는 클러스터의 취소선 가운데는 기준선에서 ascent의 이 비율만큼 위다(Docs/Design/
// UiToolkit 27.5절).
constexpr float StrikeAscentFraction = 0.3f;

float WrapLimit(float requested, bool automatic, float allotted) noexcept {
    if (!automatic || allotted == 0) {
        return requested;
    }

    return requested == 0 ? allotted : math::Min(requested, allotted);
}

Vec2 ShadowExtent(Vec2 offset, LinearColor color) noexcept {
    return color.a > 0 ? offset : Vec2{};
}

bool IsValidDecoration(const LabelDecoration& decor) noexcept {
    return (!decor.color || decor.color->IsValid()) &&
           (!decor.highlight || decor.highlight->IsValid()) &&
           math::IsFinite(decor.underlineOffset) && math::IsFinite(decor.lineThickness) &&
           decor.lineThickness >= 0 &&
           (decor.underline == LabelUnderline::None || decor.underline == LabelUnderline::Solid ||
            decor.underline == LabelUnderline::Dotted);
}

} // namespace

TextLabel::TextLabel(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), source_(allocator), clusters_(allocator),
      glyphs_(allocator), layout_(allocator), positioned_(allocator), visualGlyphStarts_(allocator),
      decorations_(allocator), visibleRuns_(allocator), markers_(allocator) {
    SetVisibility(Visibility::SelfHitTestInvisible);
}

Result<void> TextLabel::SetShapedText(StringView source, Span<const text::TextCluster> clusters,
                                      Span<const LabelGlyph> glyphs, float lineHeight,
                                      bool rightToLeft, Span<const LabelDecoration> decorations,
                                      float baseline) noexcept {
    if (!decorations.IsEmpty() && decorations.Size() != clusters.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const auto& decor : decorations) {
        if (!IsValidDecoration(decor)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (!math::IsFinite(baseline) || baseline < 0 || baseline > lineHeight) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto valid = source.ValidateUtf8();
    if (!valid) {
        return valid;
    }

    if ((clusters.IsEmpty() ? 0 : clusters[clusters.Size() - 1].byteEnd) != source.ByteCount()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const auto& cluster : clusters) {
        if (cluster.byteEnd > source.ByteCount() ||
            (cluster.byteEnd < source.ByteCount() &&
             (static_cast<uint8>(source.Data()[cluster.byteEnd]) & 0xc0) == 0x80)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (usize i = 0; i < glyphs.Size(); ++i) {
        const auto& glyph = glyphs[i];
        if (glyph.clusterIndex >= clusters.Size() || clusters[glyph.clusterIndex].hardBreak ||
            (i && glyphs[i - 1].clusterIndex > glyph.clusterIndex) ||
            !glyph.glyph.tint.IsFinite() || !glyph.glyph.position.IsFinite() ||
            !glyph.glyph.size.IsFinite() || glyph.glyph.size.x < 0 || glyph.glyph.size.y < 0 ||
            !glyph.glyph.uv.IsValid() ||
            (glyph.glyph.size.x > 0 && glyph.glyph.size.y > 0 && glyph.glyph.resource.IsNull())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    String string(allocator_);
    Array<text::TextCluster> newClusters(allocator_);
    Array<LabelGlyph> newGlyphs(allocator_);
    auto stored = string.TryAssign(source);
    if (!stored) {
        return stored;
    }

    stored = newClusters.TryAppend(clusters);
    if (!stored) {
        return stored;
    }

    stored = newGlyphs.TryAppend(glyphs);
    if (!stored) {
        return stored;
    }

    Array<LabelDecoration> newDecorations(allocator_);
    stored = newDecorations.TryAppend(decorations);
    if (!stored) {
        return stored;
    }

    auto arranged = Reflow(clusters, glyphs, WrapLimit(wrapWidth_, autoWrap_, allottedWidth_),
                           lineHeight, alignment_, rightToLeft, allottedWidth_, policy_, metrics_,
                           ShadowExtent(shadowOffset_, shadowColor_), baseline);
    if (!arranged) {
        return arranged;
    }

    source_ = Move(string);
    clusters_ = Move(newClusters);
    selectionBegin_ = 0;
    selectionEnd_ = 0;
    glyphs_ = Move(newGlyphs);
    decorations_ = Move(newDecorations);
    lineHeight_ = lineHeight;
    baseline_ = baseline;
    rightToLeft_ = rightToLeft;
    InvalidateLayout();
    return Result<void>::Success();
}

Result<void> TextLabel::SetSelectionRange(usize begin, usize end, ColorRef color,
                                          float opacity) noexcept {
    if (begin > end || end > source_.View().ByteCount() || !math::IsFinite(opacity) ||
        opacity < 0 || opacity > 1 || !color.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (begin == selectionBegin_ && end == selectionEnd_ && color == selectionColor_ &&
        opacity == selectionOpacity_) {
        return Result<void>::Success();
    }

    selectionBegin_ = begin;
    selectionEnd_ = end;
    selectionColor_ = color;
    selectionOpacity_ = opacity;
    InvalidatePaint();
    return Result<void>::Success();
}

Result<void> TextLabel::SetDecorations(Span<const LabelDecoration> decorations) noexcept {
    if (!decorations.IsEmpty() && decorations.Size() != clusters_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const auto& decor : decorations) {
        if (!IsValidDecoration(decor)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Array<LabelDecoration> copy(allocator_);
    auto stored = copy.TryAppend(decorations);
    if (!stored) {
        return stored;
    }

    decorations_ = Move(copy);
    InvalidatePaint();
    return Result<void>::Success();
}

Span<const LabelDecoration> TextLabel::Decorations() const noexcept {
    return decorations_.View();
}

Result<void> TextLabel::SetHighlightRanges(Span<const TextByteRange> ranges,
                                           ColorRef color) noexcept {
    const usize length = GetText().ByteCount();
    for (const TextByteRange& range : ranges) {
        if (range.begin > range.end || range.end > length) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (ranges.IsEmpty() && decorations_.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<LabelDecoration> next(allocator_);
    if (auto sized = next.TryResize(clusters_.Size()); !sized) {
        return sized;
    }

    usize start = 0;
    bool any = false;
    for (usize i = 0; i < clusters_.Size(); ++i) {
        LabelDecoration decor = decorations_.IsEmpty() ? LabelDecoration{} : decorations_[i];
        const usize end = clusters_[i].byteEnd;
        bool hit = false;
        for (const TextByteRange& range : ranges) {
            hit |= range.begin < end && start < range.end;
        }

        decor.highlight = hit ? Optional<ColorRef>(color) : Optional<ColorRef>{};
        any |= decor != LabelDecoration{};
        next[i] = decor;
        start = end;
    }

    if (!any) {
        next.Clear();
    }

    return SetDecorations(next.View());
}

Result<void> TextLabel::SetObjectMetrics(usize clusterIndex, float advance, float ascent,
                                         float descent) noexcept {
    if (clusterIndex >= clusters_.Size() || !math::IsFinite(advance) || advance < 0 ||
        !math::IsFinite(ascent) || !math::IsFinite(descent) || ascent + descent < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    text::TextCluster& cluster = clusters_[clusterIndex];
    const text::TextCluster previous = cluster;
    cluster.advance = advance;
    cluster.ascent = ascent;
    cluster.descent = descent;
    cluster.hasMetrics = true;
    const Vec2 size = layout_.DesiredSize();
    auto arranged = ReflowCurrent();
    if (!arranged) {
        cluster = previous;
        return arranged;
    }

    if (size != layout_.DesiredSize()) {
        InvalidateLayout();
    } else {
        InvalidateArrangement();
    }

    return Result<void>::Success();
}

Result<void> TextLabel::ReflowCurrent() noexcept {
    if (lineHeight_ <= 0) {
        return Result<void>::Success();
    }

    return Reflow(clusters_.View(), glyphs_.View(),
                  WrapLimit(wrapWidth_, autoWrap_, allottedWidth_), lineHeight_, alignment_,
                  rightToLeft_, allottedWidth_, policy_, metrics_,
                  ShadowExtent(shadowOffset_, shadowColor_), baseline_);
}

Result<void> TextLabel::Reflow(Span<const text::TextCluster> clusters,
                               Span<const LabelGlyph> glyphs, float width, float height,
                               text::TextAlignment alignment, bool rtl, float alignmentWidth,
                               text::TextWrapPolicy policy, const text::ParagraphMetrics& metrics,
                               Vec2 shadowExtent, float baseline) noexcept {
    auto paragraph = metrics;
    if (!glyphs.IsEmpty()) {
        // 음수 그림자는 앞쪽 여백을, 양수 그림자는 뒤쪽 여백을 차지한다.
        paragraph.margin = paragraph.margin +
                           Vec4(math::Max(0.0f, -shadowExtent.x), math::Max(0.0f, -shadowExtent.y),
                                math::Max(0.0f, shadowExtent.x), math::Max(0.0f, shadowExtent.y));
    }

    text::TextLayoutModel layout(allocator_);
    auto shaped = layout.Layout(clusters, width, height, alignment, rtl, alignmentWidth, policy,
                                paragraph, baseline);
    if (!shaped) {
        return shaped;
    }

    Array<usize> starts(allocator_);
    if (clusters.Size() == MaxSize) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    auto sized = starts.TryResize(clusters.Size() + 1);
    if (!sized) {
        return sized;
    }

    usize next = 0;
    for (usize i = 0; i < clusters.Size(); ++i) {
        starts[i] = next;
        while (next < glyphs.Size() && glyphs[next].clusterIndex == i) {
            ++next;
        }
    }

    starts[clusters.Size()] = next;

    Array<PaintGlyph> positioned(allocator_);
    auto reserved = positioned.TryReserve(glyphs.Size());
    if (!reserved) {
        return reserved;
    }

    const auto visual = layout.VisualClusters();
    Array<usize> visualStarts(allocator_);
    if (!glyphs.IsEmpty()) {
        sized = visualStarts.TryResize(visual.Size() + 1);
        if (!sized) {
            return sized;
        }

        visualStarts[visual.Size()] = glyphs.Size();
    }

    // 글리프 위치는 클러스터 위 기준이다 — 클러스터 위 = 그 줄 기준선 − 클러스터 ascent(27.5절).
    const float paragraphAscent = baseline > 0 ? baseline : height;
    const auto lines = layout.Lines();
    for (usize row = 0; row < lines.Size(); ++row) {
        const auto& line = lines[row];
        for (usize i = 0; i < line.visualCount; ++i) {
            if (!visualStarts.IsEmpty()) {
                visualStarts[line.firstVisual + i] = positioned.Size();
            }

            const auto& cluster = visual[line.firstVisual + i];
            const text::TextCluster& logical = clusters[cluster.logicalIndex];
            const float ascent = logical.hasMetrics ? logical.ascent : paragraphAscent;
            const Vec2 origin(cluster.x, line.y + line.baseline - ascent);
            for (usize j = starts[cluster.logicalIndex]; j < starts[cluster.logicalIndex + 1];
                 ++j) {
                PaintGlyph glyph = glyphs[j].glyph;
                glyph.position += origin;
                if (!glyph.position.IsFinite()) {
                    return Result<void>::Failure(ErrorCode::Overflow);
                }

                auto added = positioned.TryPushBack(glyph);
                if (!added) {
                    return added;
                }
            }
        }
    }

    layout_ = Move(layout);
    positioned_ = Move(positioned);
    visualGlyphStarts_ = Move(visualStarts);
    return Result<void>::Success();
}

Result<void> TextLabel::SetWrapping(float width, text::TextAlignment alignment) noexcept {
    return SetLayoutOptions(width, alignment, false, policy_);
}

Result<void> TextLabel::SetLayoutOptions(float width, text::TextAlignment alignment, bool autoWrap,
                                         text::TextWrapPolicy policy) noexcept {
    if (!math::IsFinite(width) || width < 0 ||
        (policy != text::TextWrapPolicy::WordOrCluster && policy != text::TextWrapPolicy::Word) ||
        (alignment != text::TextAlignment::Left && alignment != text::TextAlignment::Right &&
         alignment != text::TextAlignment::Center)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (width == wrapWidth_ && alignment == alignment_ && autoWrap == autoWrap_ &&
        policy == policy_) {
        return Result<void>::Success();
    }

    if (lineHeight_ > 0) {
        auto arranged =
            Reflow(clusters_.View(), glyphs_.View(), WrapLimit(width, autoWrap, allottedWidth_),
                   lineHeight_, alignment, rightToLeft_, allottedWidth_, policy, metrics_,
                   ShadowExtent(shadowOffset_, shadowColor_), baseline_);
        if (!arranged) {
            return arranged;
        }
    }

    wrapWidth_ = width;
    alignment_ = alignment;
    autoWrap_ = autoWrap;
    policy_ = policy;
    InvalidateLayout();
    return Result<void>::Success();
}

Result<void> TextLabel::ArrangeForWidth(float width) noexcept {
    if (!math::IsFinite(width) || width < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto limit = WrapLimit(wrapWidth_, autoWrap_, width);
    const bool wrapChanged = limit != WrapLimit(wrapWidth_, autoWrap_, allottedWidth_);
    if (lineHeight_ > 0 && width != allottedWidth_ &&
        (wrapChanged || alignment_ != text::TextAlignment::Left)) {
        const Vec2 previous = layout_.DesiredSize();
        auto arranged =
            Reflow(clusters_.View(), glyphs_.View(), limit, lineHeight_, alignment_, rightToLeft_,
                   width, policy_, metrics_, ShadowExtent(shadowOffset_, shadowColor_), baseline_);
        if (!arranged) {
            return arranged;
        }

        if (previous != layout_.DesiredSize()) {
            InvalidateLayout();
        } else {
            InvalidatePaint();
        }
    }

    allottedWidth_ = width;
    return Result<void>::Success();
}

Result<void> TextLabel::Arrange(const Geometry& geometry) noexcept {
    auto arranged = ArrangeForWidth(geometry.size.x);
    if (arranged) {
        arranged = Element::Arrange(geometry);
    }

    // 말줄임 표는 배치 영역이 정해진 뒤 한 번 만든다 — 그리기·히트·자식 배치가 같이 쓴다.
    if (arranged) {
        arranged = PlanElision();
    }

    return arranged;
}

Result<void> TextLabel::SetParagraphStyle(const text::ParagraphMetrics& metrics, Vec2 offset,
                                          LinearColor color) noexcept {
    if (!metrics.IsValid() || !offset.IsFinite() || !color.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Vec2 extent = ShadowExtent(offset, color);
    const bool layoutChanged =
        metrics_ != metrics || ShadowExtent(shadowOffset_, shadowColor_) != extent;
    if (layoutChanged && lineHeight_ > 0) {
        auto arranged =
            Reflow(clusters_.View(), glyphs_.View(),
                   WrapLimit(wrapWidth_, autoWrap_, allottedWidth_), lineHeight_, alignment_,
                   rightToLeft_, allottedWidth_, policy_, metrics, extent, baseline_);
        if (!arranged) {
            return arranged;
        }
    }

    if (layoutChanged) {
        InvalidateLayout();
    } else if (shadowColor_ != color) {
        InvalidatePaint();
    }

    metrics_ = metrics;
    shadowOffset_ = offset;
    shadowColor_ = color;
    return Result<void>::Success();
}

void TextLabel::SetDecoration(bool underline, bool strikeThrough) noexcept {
    if (underline_ != underline || strikeThrough_ != strikeThrough) {
        underline_ = underline;
        strikeThrough_ = strikeThrough;
        InvalidatePaint();
    }
}

float TextLabel::LineStride() const noexcept {
    return lineHeight_ * metrics_.lineHeightScale;
}

Result<void> TextLabel::SetMinDesiredWidth(float width) noexcept {
    if (!math::IsFinite(width) || width < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (width != minDesiredWidth_) {
        minDesiredWidth_ = width;
        InvalidateLayout();
    }

    return Result<void>::Success();
}

Result<void> TextLabel::CopyParagraphTo(TextLabel& target) const noexcept {
    auto copied = target.SetLayoutOptions(wrapWidth_, alignment_, autoWrap_, policy_);
    if (copied) {
        copied = target.SetParagraphStyle(metrics_, shadowOffset_, shadowColor_);
    }

    return copied;
}

void TextLabel::SetEllipsisMarker(SharedPtr<const TextLabel> marker) noexcept {
    for (const TextLabel* ancestor = marker.Get(); ancestor;
         ancestor = ancestor->ellipsisMarker_.Get()) {
        if (ancestor == this) {
            return;
        }
    }

    if (marker.Get() != ellipsisMarker_.Get()) {
        ellipsisMarker_ = Move(marker);
        // 말줄임 표는 배치에서 만든다.
        InvalidateArrangement();
    }
}

void TextLabel::SetColor(LinearColor color) noexcept {
    SetColor(ColorRef::Specified(color));
}

void TextLabel::SetColor(ColorRef color) noexcept {
    if (color.IsValid() && color_ != color) {
        color_ = color;
        InvalidatePaint();
    }
}

ColorRef TextLabel::GetColor() const noexcept {
    return color_;
}

StringView TextLabel::DefaultAccessibleText() const noexcept {
    return GetText();
}

StringView TextLabel::GetText() const noexcept {
    return source_.View();
}

const text::TextLayoutModel& TextLabel::Layout() const noexcept {
    return layout_;
}

Span<const text::TextCluster> TextLabel::ShapedClusters() const noexcept {
    return clusters_.View();
}

Span<const LabelGlyph> TextLabel::ShapedGlyphs() const noexcept {
    return glyphs_.View();
}

float TextLabel::LineHeight() const noexcept {
    return lineHeight_;
}

float TextLabel::Baseline() const noexcept {
    return ParagraphBaseline();
}

float TextLabel::ParagraphBaseline() const noexcept {
    return baseline_ > 0 ? baseline_ : lineHeight_;
}

bool TextLabel::IsRightToLeft() const noexcept {
    return rightToLeft_;
}

usize TextLabel::HitText(Vec2 localPosition) const noexcept {
    if (!elided_ || visibleRuns_.IsEmpty() || !localPosition.IsFinite()) {
        return layout_.HitTest(localPosition);
    }

    // 말줄임 중이면 그 줄에서 그린 구간 중 가장 가까운 것으로 옮겨 판정한다.
    const auto lines = layout_.Lines();
    const auto visual = layout_.VisualClusters();
    const LabelVisibleRun* best = nullptr;
    float bestDistance = 0;
    float bestLeft = 0;
    float bestRight = 0;
    for (const LabelVisibleRun& run : visibleRuns_) {
        const auto& line = lines[run.line];
        if (run.count == 0 || localPosition.y < line.y ||
            (localPosition.y >= line.y + line.height && run.line + 1 < lines.Size())) {
            continue;
        }

        const auto& first = visual[line.firstVisual + run.first];
        const auto& last = visual[line.firstVisual + run.first + run.count - 1];
        const float left = first.x + run.shift;
        const float right = last.x + last.advance + run.shift;
        const float distance = localPosition.x < left    ? left - localPosition.x
                               : localPosition.x > right ? localPosition.x - right
                                                         : 0.0f;
        if (!best || distance < bestDistance) {
            best = &run;
            bestDistance = distance;
            bestLeft = left;
            bestRight = right;
        }
    }

    if (!best) {
        return layout_.HitTest(localPosition);
    }

    const float x = math::Clamp(localPosition.x, bestLeft, bestRight) - best->shift;
    return layout_.HitTest({x, localPosition.y});
}

Result<Vec2> TextLabel::CaretPosition(usize offset, bool trailing) const noexcept {
    return layout_.CaretPosition(offset, trailing);
}

Result<void> TextLabel::TryAddChild(const SharedPtr<Element>&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Vec2 TextLabel::MeasureForWidth(float width) noexcept {
    // 그 폭으로 줄을 다시 나눈 결과의 크기다. 실패하면(폭이 유한하지 않음 등) 지금 크기다.
    (void)ArrangeForWidth(math::Max(0.0f, width));
    return ComputeDesiredSize(1);
}

Vec2 TextLabel::MeasureText(float width, Optional<text::TextWrapPolicy> policy) const noexcept {
    if (lineHeight_ <= 0 || !math::IsFinite(width) || width < 0) {
        return ComputeDesiredSize(1);
    }

    auto paragraph = metrics_;
    const Vec2 shadow = ShadowExtent(shadowOffset_, shadowColor_);
    if (!glyphs_.IsEmpty()) {
        paragraph.margin =
            paragraph.margin + Vec4(math::Max(0.0f, -shadow.x), math::Max(0.0f, -shadow.y),
                                    math::Max(0.0f, shadow.x), math::Max(0.0f, shadow.y));
    }

    text::TextLayoutModel layout(allocator_);
    auto measured = layout.Layout(clusters_.View(), WrapLimit(wrapWidth_, autoWrap_, width),
                                  lineHeight_, alignment_, rightToLeft_, width,
                                  policy ? *policy : policy_, paragraph, baseline_);
    if (!measured) {
        Log::Warning(LogTextLabel, "A text label could not be measured at width {Width}: {Error}",
                     width, ErrorCodeName(measured.Error()));
        return ComputeDesiredSize(1);
    }

    const Vec2 desired = layout.DesiredSize();
    return {math::Max(minDesiredWidth_, desired.x), desired.y};
}

Vec2 TextLabel::ComputeDesiredSize(float) const noexcept {
    const Vec2 desired = layout_.DesiredSize();
    return {math::Max(minDesiredWidth_, desired.x), desired.y};
}

bool TextLabel::HasClusterPaint() const noexcept {
    for (const auto& decor : decorations_) {
        if (decor.color || decor.highlight) {
            return true;
        }
    }

    return false;
}

Result<void> TextLabel::OnPaint(PaintList& list, int32 layer) const noexcept {
    const auto& area = GetGeometry();
    const LinearColor color = color_.Resolve(list.Theme(), list.ColorContext());
    // 표지를 쓰는 넘침 정책이고 영역을 넘쳤을 때만 잘라 그린다(Clip은 그대로 — UE Clip).
    if (elided_) {
        return PaintOverflow(list, layer);
    }

    if (shadowColor_.a > 0 && shadowOffset_ != Vec2{}) {
        const auto geometry =
            area.MakeChild(area.size, {1, 0, 0, 1, shadowOffset_.x, shadowOffset_.y}, {}, {});
        const auto shadowColor =
            LinearColor(shadowColor_.r, shadowColor_.g, shadowColor_.b, shadowColor_.a * color.a);
        auto shadow = list.TryAddGlyphRun(geometry, positioned_.View(), shadowColor, layer, false);
        if (!shadow) {
            return shadow;
        }
    }

    // 클러스터별 색·바탕·선택이 없으면 글리프를 한 번에 그린다(지금까지의 빠른 길). 선택 바탕은
    // 글리프 아래라 줄마다 그리는 길로 간다(27.8절).
    if (!HasClusterPaint() && selectionBegin_ == selectionEnd_) {
        auto painted = list.TryAddGlyphRun(area, positioned_.View(), color, layer);
        if (!painted || (!underline_ && !strikeThrough_ && decorations_.IsEmpty())) {
            return painted;
        }

        for (const auto& line : layout_.Lines()) {
            auto drawn = PaintDecorations(list, area, layer, line, 0, line.visualCount);
            if (!drawn) {
                return drawn;
            }
        }

        return Result<void>::Success();
    }

    for (const auto& line : layout_.Lines()) {
        auto drawn = PaintSpan(list, area, layer, line, 0, line.visualCount, color);
        if (!drawn) {
            return drawn;
        }
    }

    return Result<void>::Success();
}

Result<void> TextLabel::PaintSpan(PaintList& list, const Geometry& area, int32 layer,
                                  const text::TextLine& line, usize first, usize count,
                                  LinearColor color) const noexcept {
    auto painted = PaintHighlights(list, area, layer, line, first, count);
    if (painted) {
        painted = PaintSelection(list, area, layer, line, first, count);
    }

    if (painted) {
        painted = PaintGlyphSpans(list, area, layer, line, first, count, color);
    }

    if (painted) {
        painted = PaintDecorations(list, area, layer, line, first, count);
    }

    return painted;
}

Result<void> TextLabel::PaintHighlights(PaintList& list, const Geometry& area, int32 layer,
                                        const text::TextLine& line, usize firstIndex,
                                        usize count) const noexcept {
    if (decorations_.IsEmpty()) {
        return Result<void>::Success();
    }

    const auto visual = layout_.VisualClusters();
    for (usize begin = firstIndex; begin < firstIndex + count;) {
        const auto& first = visual[line.firstVisual + begin];
        const Optional<ColorRef> highlight = decorations_[first.logicalIndex].highlight;
        usize end = begin + 1;
        while (end < firstIndex + count &&
               decorations_[visual[line.firstVisual + end].logicalIndex].highlight == highlight) {
            ++end;
        }

        const auto& last = visual[line.firstVisual + end - 1];
        const float length = last.x + last.advance - first.x;
        if (highlight && length > 0) {
            const auto box =
                area.MakeChild({length, line.height}, {1, 0, 0, 1, first.x, line.y}, {}, {});
            auto added =
                list.TryAddBox({box, highlight->Resolve(list.Theme(), list.ColorContext()), layer});
            if (!added) {
                return added;
            }
        }

        begin = end;
    }

    return Result<void>::Success();
}

Result<void> TextLabel::PaintSelection(PaintList& list, const Geometry& area, int32 layer,
                                       const text::TextLine& line, usize firstIndex,
                                       usize count) const noexcept {
    if (selectionBegin_ == selectionEnd_) {
        return Result<void>::Success();
    }

    const auto visual = layout_.VisualClusters();
    const auto selected = [&](usize index) noexcept {
        const usize logical = visual[line.firstVisual + index].logicalIndex;
        const usize start = logical == 0 ? 0 : clusters_[logical - 1].byteEnd;
        return start >= selectionBegin_ && clusters_[logical].byteEnd <= selectionEnd_;
    };
    LinearColor color = selectionColor_.Resolve(list.Theme(), list.ColorContext());
    color.a *= selectionOpacity_;
    // 이웃한 선택 클러스터를 한 상자로 그린다(시각 순서 — RTL 조각도 x로 이어진다).
    for (usize begin = firstIndex; begin < firstIndex + count;) {
        if (!selected(begin)) {
            ++begin;
            continue;
        }

        usize end = begin + 1;
        while (end < firstIndex + count && selected(end)) {
            ++end;
        }

        const auto& first = visual[line.firstVisual + begin];
        const auto& last = visual[line.firstVisual + end - 1];
        const float length = last.x + last.advance - first.x;
        if (length > 0) {
            const auto box =
                area.MakeChild({length, line.height}, {1, 0, 0, 1, first.x, line.y}, {}, {});
            if (auto added = list.TryAddBox({box, color, layer}); !added) {
                return added;
            }
        }

        begin = end;
    }

    return Result<void>::Success();
}

Result<void> TextLabel::PaintGlyphSpans(PaintList& list, const Geometry& area, int32 layer,
                                        const text::TextLine& line, usize firstIndex, usize count,
                                        LinearColor color) const noexcept {
    if (visualGlyphStarts_.IsEmpty() || count == 0) {
        return Result<void>::Success();
    }

    const auto visual = layout_.VisualClusters();
    // 같은 색의 이웃 클러스터를 한 글리프 run으로 그린다(지정 색은 레이블 색 대신 — 27.3절).
    const auto colorAt = [&](usize index) noexcept -> LinearColor {
        if (decorations_.IsEmpty()) {
            return color;
        }

        const Optional<ColorRef>& own =
            decorations_[visual[line.firstVisual + index].logicalIndex].color;
        return own ? own->Resolve(list.Theme(), list.ColorContext()) : color;
    };
    for (usize begin = firstIndex; begin < firstIndex + count;) {
        const LinearColor runColor = colorAt(begin);
        usize end = begin + 1;
        while (end < firstIndex + count && colorAt(end) == runColor) {
            ++end;
        }

        const usize glyphBegin = visualGlyphStarts_[line.firstVisual + begin];
        const usize glyphEnd = visualGlyphStarts_[line.firstVisual + end];
        if (glyphEnd > glyphBegin) {
            auto drawn = list.TryAddGlyphRun(
                area, {positioned_.Data() + glyphBegin, glyphEnd - glyphBegin}, runColor, layer);
            if (!drawn) {
                return drawn;
            }
        }

        begin = end;
    }

    return Result<void>::Success();
}

Result<void> TextLabel::PaintDecorations(PaintList& list, const Geometry& area, int32 layer,
                                         const text::TextLine& line, usize firstIndex,
                                         usize count) const noexcept {
    if (!underline_ && !strikeThrough_ && decorations_.IsEmpty()) {
        return Result<void>::Success();
    }

    const float paragraphThickness =
        math::Min(lineHeight_, math::Max(1.0f, lineHeight_ / DecorationThicknessDivisor));
    const float paragraphBaseline = ParagraphBaseline();
    // 문단 규칙의 선 자리(줄 위 기준)다: 밑줄은 문단 줄 아래 끝, 취소선은 문단 줄 가운데.
    const float paragraphTop = line.baseline - paragraphBaseline;
    const LinearColor labelColor = color_.Resolve(list.Theme(), list.ColorContext());
    const auto visual = layout_.VisualClusters();
    const auto ascentAt = [&](usize index) noexcept {
        const text::TextCluster& cluster = clusters_[visual[line.firstVisual + index].logicalIndex];
        return cluster.hasMetrics ? cluster.ascent : paragraphBaseline;
    };
    for (usize begin = firstIndex; begin < firstIndex + count;) {
        const auto& first = visual[line.firstVisual + begin];
        const LabelDecoration decor =
            decorations_.IsEmpty() ? LabelDecoration{} : decorations_[first.logicalIndex];
        const float ascent = ascentAt(begin);
        usize end = begin + 1;
        while (end < firstIndex + count && ascentAt(end) == ascent &&
               (decorations_.IsEmpty() ||
                decorations_[visual[line.firstVisual + end].logicalIndex] == decor)) {
            ++end;
        }

        const auto& last = visual[line.firstVisual + end - 1];
        const float length = last.x + last.advance - first.x;
        const LinearColor color =
            decor.color ? decor.color->Resolve(list.Theme(), list.ColorContext()) : labelColor;
        const bool fontMetrics = decor.lineThickness > 0;
        const float thickness = fontMetrics ? decor.lineThickness : paragraphThickness;
        const auto solid = [&](float y) noexcept {
            const auto box =
                area.MakeChild({length, thickness}, {1, 0, 0, 1, first.x, line.y + y}, {}, {});
            return list.TryAddBox({box, color, layer});
        };
        const LabelUnderline underline = decor.underline != LabelUnderline::None ? decor.underline
                                         : underline_ ? LabelUnderline::Solid
                                                      : LabelUnderline::None;
        if (length > 0 && underline != LabelUnderline::None) {
            const float y = fontMetrics ? line.baseline + decor.underlineOffset
                                        : paragraphTop + lineHeight_ - thickness;
            auto painted = underline == LabelUnderline::Dotted
                               ? PaintDottedLine(list, area, first.x, first.x + length, line.y + y,
                                                 thickness, 0, color, layer)
                               : solid(y);
            if (!painted) {
                return painted;
            }
        }

        if (length > 0 && (decor.strikeThrough || strikeThrough_)) {
            const float y = clusters_[first.logicalIndex].hasMetrics
                                ? line.baseline - ascent * StrikeAscentFraction - thickness * 0.5f
                                : paragraphTop + (lineHeight_ - thickness) * 0.5f;
            auto painted = solid(y);
            if (!painted) {
                return painted;
            }
        }

        begin = end;
    }

    return Result<void>::Success();
}

AccessibleRole TextLabel::GetAccessibleRole() const noexcept {
    return AccessibleRole::Text;
}

} // namespace rocks::ui
