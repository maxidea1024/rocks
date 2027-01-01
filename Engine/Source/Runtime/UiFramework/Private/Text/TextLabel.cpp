#include "RoundHighlight.h"
#include "TextLabelReveal.h"

#include <UiFramework/Text/TextLabel.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/CultureRules.h>
#include <Platform/Fatal.h>
#include <TextLayout/FontFaceData.h>
#include <TextLayout/IdentifierBreaks.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Text/DottedLine.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogTextLabel{"UiFramework.TextLabel"};

// 밑줄·취소선 굵기는 줄 높이의 1/16(최소 1 px)이다.
constexpr float DecorationThicknessDivisor = 16.0f;
// 글꼴 값이 있는 클러스터의 취소선 가운데는 기준선에서 ascent의 이 비율만큼 위다(Docs/Design/
// UiToolkit 27.5절).
constexpr float StrikeAscentFraction = 0.3f;

// 밑줄과 취소선의 두께를 화면 픽셀의 정수로 맞춘다. 적어도 1이다(UE ISlateTextLineHighlighter).
// 1보다 얇은 선은 놓인 자리에 따라 위아래가 같은 픽셀에 맞춰져 사라지고, 정수가 아닌 선은
// 스크롤할 때마다 두께가 바뀐다.
float WholePixels(float thickness, const AffineTransform2D& render) noexcept {
    const float scale = math::Sqrt(render.m01 * render.m01 + render.m11 * render.m11);
    return scale > 0 ? math::Max(1.0f, math::Floor(thickness * scale + 0.5f)) / scale : thickness;
}

float WrapLimit(float requested, bool automatic, float allotted) noexcept {
    if (!automatic || allotted == 0) {
        return requested;
    }

    return requested == 0 ? allotted : math::Min(requested, allotted);
}

// 각진 외곽선이 뾰족한 꼭짓점에서 나가는 두께 배수다(FreeType miter 한계 — TextLayoutBackend
// FontRaster DefaultMiterLimit와 같다).
constexpr float MiteredOutlineExtent = 2.0f;

// 그림자·외곽선이 글리프 밖으로 차지하는 문단 여백(왼쪽·위·오른쪽·아래)이다(Docs/Design/UiToolkit
// 45.2절 4항). 외곽선은 네 변 모두 ceil(두께 × 모서리 배수)만큼 차지한다(소수 두께는 화소로
// 반올림되어 래스터된다). 보이는 그림자(알파 > 0)는 음수 offset이면 앞쪽을, 양수면 뒤쪽을
// 차지하고, 그림자에도 외곽선을 쓰면 그 외곽선만큼 더 차지한다. 변마다 큰 쪽이다.
Vec4 InkMargin(Vec2 shadowOffset, LinearColor shadowColor, const FontOutline& outline) noexcept {
    const float edge = math::Ceil(outline.size * (outline.mitered ? MiteredOutlineExtent : 1.0f));
    if (!(shadowColor.a > 0)) {
        return {edge, edge, edge, edge};
    }

    const float shadowEdge = outline.applyToDropShadows ? edge : 0.0f;
    return {
        math::Max(edge, shadowEdge - shadowOffset.x), math::Max(edge, shadowEdge - shadowOffset.y),
        math::Max(edge, shadowEdge + shadowOffset.x), math::Max(edge, shadowEdge + shadowOffset.y)};
}

bool IsValidDecoration(const LabelDecoration& decor) noexcept {
    return (!decor.color || decor.color->IsValid()) &&
           (!decor.highlight || decor.highlight->IsValid()) &&
           math::IsFinite(decor.highlightRadius) && decor.highlightRadius >= 0 &&
           math::IsFinite(decor.underlineOffset) && math::IsFinite(decor.lineThickness) &&
           decor.lineThickness >= 0 &&
           (decor.underline == LabelUnderline::None || decor.underline == LabelUnderline::Solid ||
            decor.underline == LabelUnderline::Dotted);
}

// 식별자의 단어 경계에서 끝나는 클러스터에 줄바꿈 기회를 더한다.
void AddIdentifierBreaks(StringView source, Array<text::TextCluster>& clusters) noexcept {
    for (text::TextCluster& cluster : clusters) {
        cluster.breakAfter = cluster.breakAfter || text::IsIdentifierBreak(source, cluster.byteEnd);
    }
}

} // namespace

TextLabel::TextLabel(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), source_(allocator), clusters_(allocator),
      glyphs_(allocator), layout_(allocator), positioned_(allocator), visualGlyphStarts_(allocator),
      decorations_(allocator), visibleRuns_(allocator), markers_(allocator), fontUses_(allocator) {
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

    if (identifierBreaks_) {
        AddIdentifierBreaks(source, newClusters);
    }

    auto arranged =
        Reflow(newClusters.View(), glyphs, WrapLimit(wrapWidth_, autoWrap_, allottedWidth_),
               lineHeight, alignment_, rightToLeft, allottedWidth_, policy_, metrics_,
               InkMargin(shadowOffset_, shadowColor_, outline_), baseline);
    if (!arranged) {
        return arranged;
    }

    source_ = Move(string);
    ForgetTextOrigin();
    textPending_ = false;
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

void TextLabel::ForgetTextOrigin() noexcept {
    fontUses_.Clear();
    // ShapeValue 기억은 그 호출이 셰이핑을 마친 뒤 다시 적는다(다른 경로의 글자는 기억하지 않는다).
    valueShaper_ = nullptr;
    // 묶인 문구 밖에서 글자를 바꾸면(성공했을 때만) 묶음을 푼다(다음 언어 전환에 옛 Text로
    // 되돌아가지 않게).
    if (!shapingBound_ && boundText_.IsValid()) {
        boundText_.Reset();
        boundShaper_.Reset();
        provisional_ = false;
    }
}

Result<void> TextLabel::SetPendingText(StringView source) noexcept {
    if (auto valid = source.ValidateUtf8(); !valid) {
        return valid;
    }

    String string(allocator_);
    if (auto stored = string.TryAssign(source); !stored) {
        return stored;
    }

    source_ = Move(string);
    ForgetTextOrigin();
    textPending_ = true;
    clusters_.Clear();
    glyphs_.Clear();
    layout_ = text::TextLayoutModel(allocator_);
    positioned_.Clear();
    visualGlyphStarts_.Clear();
    decorations_.Clear();
    visibleRuns_.Clear();
    markers_.Clear();
    elided_ = false;
    selectionBegin_ = 0;
    selectionEnd_ = 0;
    lineHeight_ = 0;
    baseline_ = 0;
    rightToLeft_ = false;
    InvalidateLayout();
    return Result<void>::Success();
}

void TextLabel::HoldFontUses(Array<SharedPtr<FontUse>>&& uses) noexcept {
    fontUses_ = Move(uses);
}

Array<SharedPtr<FontUse>> TextLabel::TakeFontUses() noexcept {
    return Move(fontUses_);
}

void TextLabel::RetryPendingText(TextShaper& shaper, ErrorCode error) const noexcept {
    if (textPending_ && text::IsRetryableFontError(error)) {
        shaper.RequestReshape();
    }
}

bool TextLabel::IsTextPending() const noexcept {
    return textPending_;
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
                  InkMargin(shadowOffset_, shadowColor_, outline_), baseline_);
}

Result<void> TextLabel::Reflow(Span<const text::TextCluster> clusters,
                               Span<const LabelGlyph> glyphs, float width, float height,
                               text::TextAlignment alignment, bool rtl, float alignmentWidth,
                               text::TextWrapPolicy policy, const text::ParagraphMetrics& metrics,
                               Vec4 inkMargin, float baseline) noexcept {
    auto paragraph = metrics;
    if (!glyphs.IsEmpty()) {
        paragraph.margin = paragraph.margin + inkMargin;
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
                   InkMargin(shadowOffset_, shadowColor_, outline_), baseline_);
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

text::TextWrapPolicy TextLabel::GetWrapPolicy() const noexcept {
    return policy_;
}

Result<void> TextLabel::EnableIdentifierBreaks() noexcept {
    if (identifierBreaks_) {
        return Result<void>::Success();
    }

    Array<text::TextCluster> clusters(allocator_);
    if (auto copied = clusters.TryAppend(clusters_.View()); !copied) {
        return copied;
    }

    AddIdentifierBreaks(source_.View(), clusters);
    if (lineHeight_ > 0) {
        auto arranged = Reflow(clusters.View(), glyphs_.View(),
                               WrapLimit(wrapWidth_, autoWrap_, allottedWidth_), lineHeight_,
                               alignment_, rightToLeft_, allottedWidth_, policy_, metrics_,
                               InkMargin(shadowOffset_, shadowColor_, outline_), baseline_);
        if (!arranged) {
            return arranged;
        }
    }

    clusters_ = Move(clusters);
    identifierBreaks_ = true;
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
        auto arranged = Reflow(clusters_.View(), glyphs_.View(), limit, lineHeight_, alignment_,
                               rightToLeft_, width, policy_, metrics_,
                               InkMargin(shadowOffset_, shadowColor_, outline_), baseline_);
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

    const Vec4 extent = InkMargin(offset, color, outline_);
    const bool layoutChanged =
        metrics_ != metrics || InkMargin(shadowOffset_, shadowColor_, outline_) != extent;
    if (layoutChanged && lineHeight_ > 0) {
        auto arranged =
            Reflow(clusters_.View(), glyphs_.View(),
                   WrapLimit(wrapWidth_, autoWrap_, allottedWidth_), lineHeight_, alignment_,
                   rightToLeft_, allottedWidth_, policy_, metrics, extent, baseline_);
        if (!arranged) {
            return arranged;
        }
    }

    // 외곽선 여백이 그림자를 덮으면 offset이 바뀌어도 여백은 같다 — 그래도 그림자 자리는
    // 바뀌므로 다시 그린다.
    if (layoutChanged) {
        InvalidateLayout();
    } else if (shadowColor_ != color || shadowOffset_ != offset) {
        InvalidatePaint();
    }

    metrics_ = metrics;
    shadowOffset_ = offset;
    shadowColor_ = color;
    return Result<void>::Success();
}

Result<void> TextLabel::SetOutline(const FontOutline& outline) noexcept {
    if (!outline.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (outline == outline_) {
        return Result<void>::Success();
    }

    // 여백이 바뀌면(두께·그림자 적용) 다시 배치하고, 색·모서리·채움 분리만 바뀌면 다시 그린다.
    const Vec4 margin = InkMargin(shadowOffset_, shadowColor_, outline);
    const bool layoutChanged = InkMargin(shadowOffset_, shadowColor_, outline_) != margin;
    if (layoutChanged && lineHeight_ > 0) {
        auto arranged =
            Reflow(clusters_.View(), glyphs_.View(),
                   WrapLimit(wrapWidth_, autoWrap_, allottedWidth_), lineHeight_, alignment_,
                   rightToLeft_, allottedWidth_, policy_, metrics_, margin, baseline_);
        if (!arranged) {
            return arranged;
        }
    }

    outline_ = outline;
    // 묶인 레이블은 쥔 양식도 바꾼다(언어 전환으로 다시 셰이핑해도 이 값이 남게 — 45.2절 3항).
    if (boundText_.IsValid()) {
        boundStyle_.outline = outline;
    }

    if (layoutChanged) {
        InvalidateLayout();
    } else {
        InvalidatePaint();
    }

    return Result<void>::Success();
}

const FontOutline& TextLabel::GetOutline() const noexcept {
    return outline_;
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

    if (copied) {
        copied = target.SetOutline(outline_);
    }

    if (copied && identifierBreaks_) {
        copied = target.EnableIdentifierBreaks();
    }

    return copied;
}

void TextLabel::SetEllipsisMarker(SharedPtr<TextLabel> marker) noexcept {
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

Text TextLabel::DefaultAccessibleText() const noexcept {
    // 묶였으면 묶인 문구를 준다(질의 때 그 창의 언어로 풀린다 — 첫 측정 전의 잠정 글자가 아니다).
    return boundText_.IsValid() ? boundText_.Clone() : Text::FromValue(GetText());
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
    const float before = allottedWidth_;
    (void)ArrangeForWidth(math::Max(0.0f, width));
    // 크기가 그대로여도 줄의 자리는 이 폭으로 옮겨졌다. 재기만 한 부모가 뒤이어 놓을 때 기하가
    // 같다고 건너뛰지 않게 한다.
    if (allottedWidth_ != before && (autoWrap_ || alignment_ != text::TextAlignment::Left)) {
        InvalidateArrangement();
    }

    return ComputeDesiredSize(1);
}

Vec2 TextLabel::MeasureText(float width, Optional<text::TextWrapPolicy> policy) const noexcept {
    if (lineHeight_ <= 0 || !math::IsFinite(width) || width < 0) {
        return ComputeDesiredSize(1);
    }

    auto paragraph = metrics_;
    if (!glyphs_.IsEmpty()) {
        paragraph.margin = paragraph.margin + InkMargin(shadowOffset_, shadowColor_, outline_);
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
    // 잠정 글자(원문 문맥으로 푼 글자)는 화면에 나오면 안 된다(9.2a절 — 트리 밖 owner가
    // RefreshText를 빠뜨린 계약 위반이다).
    if (provisional_) {
        platform::Fatal("A bound text label was painted before it was resolved against its "
                        "text context; call RefreshText before painting an off-tree label");
    }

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
        Result<void> shadow = Result<void>::Success();
        if (!IsPartlyRevealed()) {
            shadow = PaintShadowGlyphs(list, geometry, positioned_.View(), shadowColor, layer);
        } else {
            for (const auto& line : layout_.Lines()) {
                shadow =
                    PaintShadowSpan(list, geometry, line, 0, line.visualCount, shadowColor, layer);
                if (!shadow) {
                    break;
                }
            }
        }

        if (!shadow) {
            return shadow;
        }
    }

    // 클러스터별 색·바탕·선택이 없고 모두 드러났으면 글리프를 한 번에 그린다(지금까지의 빠른 길).
    // 선택 바탕은 글리프 아래라 줄마다 그리는 길로 간다(27.8절). 외곽선은 채움 바로 앞이다(45.2절
    // 7항).
    if (!HasClusterPaint() && selectionBegin_ == selectionEnd_ && !IsPartlyRevealed()) {
        auto painted = PaintOutlineGlyphs(list, area, positioned_.View(), 1, layer);
        if (painted) {
            painted = list.TryAddGlyphRun(area, positioned_.View(), color, layer);
        }

        if (!painted || (!underline_ && !strikeThrough_ && decorations_.IsEmpty())) {
            return painted;
        }

        for (const auto& line : layout_.Lines()) {
            auto drawn = PaintDecorations(list, area, layer, line, 0, line.visualCount, 1);
            if (!drawn) {
                return drawn;
            }
        }

        return Result<void>::Success();
    }

    // 단계마다 모든 줄을 그린다(45.2절 7항).
    const SpanPhase phases[] = {SpanPhase::Background, SpanPhase::Outline, SpanPhase::Content};
    for (const SpanPhase phase : phases) {
        for (const auto& line : layout_.Lines()) {
            auto drawn = PaintSpan(list, area, layer, line, 0, line.visualCount, color, 1, phase);
            if (!drawn) {
                return drawn;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> TextLabel::PaintSpan(PaintList& list, const Geometry& area, int32 layer,
                                  const text::TextLine& line, usize first, usize count,
                                  LinearColor color, float opacity,
                                  SpanPhase phase) const noexcept {
    return VisitRevealed(line, first, count, [&](usize begin, usize size) noexcept {
        return PaintRevealedSpan(list, area, layer, line, begin, size, color, opacity, phase);
    });
}

Result<void> TextLabel::PaintRevealedSpan(PaintList& list, const Geometry& area, int32 layer,
                                          const text::TextLine& line, usize first, usize count,
                                          LinearColor color, float opacity,
                                          SpanPhase phase) const noexcept {
    if (phase == SpanPhase::Background) {
        auto painted = PaintHighlights(list, area, layer, line, first, count, opacity);
        if (painted) {
            painted = PaintSelection(list, area, layer, line, first, count, opacity);
        }

        return painted;
    }

    if (phase == SpanPhase::Outline) {
        if (!outline_.IsVisible() || visualGlyphStarts_.IsEmpty() || count == 0) {
            return Result<void>::Success();
        }

        const usize glyphBegin = visualGlyphStarts_[line.firstVisual + first];
        const usize glyphEnd = visualGlyphStarts_[line.firstVisual + first + count];
        return PaintOutlineGlyphs(
            list, area, {positioned_.Data() + glyphBegin, glyphEnd - glyphBegin}, opacity, layer);
    }

    auto painted = PaintGlyphSpans(list, area, layer, line, first, count, color, opacity);
    if (painted) {
        painted = PaintDecorations(list, area, layer, line, first, count, opacity);
    }

    return painted;
}

Result<void> TextLabel::PaintHighlights(PaintList& list, const Geometry& area, int32 layer,
                                        const text::TextLine& line, usize firstIndex, usize count,
                                        float opacity) const noexcept {
    if (decorations_.IsEmpty()) {
        return Result<void>::Success();
    }

    const auto visual = layout_.VisualClusters();
    for (usize begin = firstIndex; begin < firstIndex + count;) {
        const auto& first = visual[line.firstVisual + begin];
        const Optional<ColorRef> highlight = decorations_[first.logicalIndex].highlight;
        const float radius = decorations_[first.logicalIndex].highlightRadius;
        const auto continues = [&](usize index) noexcept {
            const LabelDecoration& next =
                decorations_[visual[line.firstVisual + index].logicalIndex];
            return next.highlight == highlight && next.highlightRadius == radius;
        };
        usize end = begin + 1;
        while (end < firstIndex + count && continues(end)) {
            ++end;
        }

        const auto& last = visual[line.firstVisual + end - 1];
        const float length = last.x + last.advance - first.x;
        if (highlight && length > 0 && radius > 0) {
            // 옆 글자와 떼려고 비운 폭은 칠하지 않는다.
            const float left = first.x + clusters_[first.logicalIndex].spaceLeft;
            const float right = last.x + last.advance - clusters_[last.logicalIndex].spaceRight;
            float ascent = 0;
            float descent = 0;
            for (usize index = begin; index < end; ++index) {
                const text::TextCluster& cluster =
                    clusters_[visual[line.firstVisual + index].logicalIndex];
                const float base = baseline_ > 0 ? baseline_ : lineHeight_;
                ascent = math::Max(ascent, cluster.hasMetrics ? cluster.ascent : base);
                descent =
                    math::Max(descent, cluster.hasMetrics ? cluster.descent : lineHeight_ - base);
            }

            const auto box = area.MakeChild(
                {right - left + 2 * RoundHighlightReach, ascent + descent},
                {1, 0, 0, 1, left - RoundHighlightReach, line.y + line.baseline - ascent}, {}, {});
            LinearColor fill = highlight->Resolve(list.Theme(), list.ColorContext());
            fill.a *= opacity;
            const Brush brush = StyleBrush::RoundedBox(fill, radius, {}, 0)
                                    .Resolve(list.Theme(), list.ColorContext());
            if (auto added = list.TryAddBrush(box, brush, {1, 1, 1, 1}, layer); !added) {
                return added;
            }
        } else if (highlight && length > 0) {
            const auto box =
                area.MakeChild({length, line.height}, {1, 0, 0, 1, first.x, line.y}, {}, {});
            LinearColor fill = highlight->Resolve(list.Theme(), list.ColorContext());
            fill.a *= opacity;
            auto added = list.TryAddBox({box, fill, layer});
            if (!added) {
                return added;
            }
        }

        begin = end;
    }

    return Result<void>::Success();
}

Result<void> TextLabel::PaintSelection(PaintList& list, const Geometry& area, int32 layer,
                                       const text::TextLine& line, usize firstIndex, usize count,
                                       float opacity) const noexcept {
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
    color.a *= selectionOpacity_ * opacity;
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
                                        LinearColor color, float opacity) const noexcept {
    if (visualGlyphStarts_.IsEmpty() || count == 0) {
        return Result<void>::Success();
    }

    const auto visual = layout_.VisualClusters();
    // 같은 색의 이웃 클러스터를 한 글리프 run으로 그린다(지정 색은 레이블 색 대신 — 27.3절).
    const auto colorAt = [&](usize index) noexcept -> LinearColor {
        LinearColor resolved = color;
        if (!decorations_.IsEmpty()) {
            const Optional<ColorRef>& own =
                decorations_[visual[line.firstVisual + index].logicalIndex].color;
            resolved = own ? own->Resolve(list.Theme(), list.ColorContext()) : color;
        }

        resolved.a *= opacity;
        return resolved;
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

Vec4 TextLabel::CurrentInkMargin() const noexcept {
    return InkMargin(shadowOffset_, shadowColor_, outline_);
}

PaintGlyphOutline TextLabel::RasterOutline() const noexcept {
    return {outline_.size, outline_.mitered, outline_.separateFillAlpha};
}

Result<void> TextLabel::PaintShadowGlyphs(PaintList& list, const Geometry& geometry,
                                          Span<const PaintGlyph> glyphs, LinearColor tint,
                                          int32 layer) const noexcept {
    if (!outline_.applyToDropShadows || !outline_.IsVisible()) {
        return list.TryAddGlyphRun(geometry, glyphs, tint, layer, false);
    }

    // 외곽선 글리프는 채움 영역을 덮는다. 채움 분리일 때만 채움을 더 그린다(둘 다 그리면 반투명
    // 그림자가 채움 영역에서만 진해진다). 채움을 따로 그리지 않으면 외곽선이 없는 글리프는 채움
    // 실루엣으로 그린다(그림자가 빠지지 않게).
    auto painted = list.TryAddGlyphOutlineRun(
        geometry, glyphs, RasterOutline(), tint, layer,
        outline_.separateFillAlpha ? GlyphOutlineMissing::Skip : GlyphOutlineMissing::Fill);
    if (painted && outline_.separateFillAlpha) {
        painted = list.TryAddGlyphRun(geometry, glyphs, tint, layer, false);
    }

    return painted;
}

Result<void> TextLabel::PaintOutlineGlyphs(PaintList& list, const Geometry& geometry,
                                           Span<const PaintGlyph> glyphs, float opacity,
                                           int32 layer) const noexcept {
    if (!outline_.IsVisible() || glyphs.IsEmpty()) {
        return Result<void>::Success();
    }

    // 글자색 알파는 곱하지 않는다(채움만 반투명하게 하는 separateFillAlpha — UE와 같다).
    LinearColor color = outline_.color.Resolve(list.Theme(), list.ColorContext());
    color.a *= opacity;
    return list.TryAddGlyphOutlineRun(geometry, glyphs, RasterOutline(), color, layer);
}

Result<void> TextLabel::PaintDecorations(PaintList& list, const Geometry& area, int32 layer,
                                         const text::TextLine& line, usize firstIndex, usize count,
                                         float opacity) const noexcept {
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
        LinearColor color =
            decor.color ? decor.color->Resolve(list.Theme(), list.ColorContext()) : labelColor;
        color.a *= opacity;
        const bool fontMetrics = decor.lineThickness > 0;
        const float thickness =
            WholePixels(fontMetrics ? decor.lineThickness : paragraphThickness, area.render);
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

Result<void> TextLabel::BindText(const Text& text, SharedPtr<TextShaper> shaper,
                                 const FontStyle& style) noexcept {
    if (!text.IsValid() || !shaper || !math::IsFinite(style.size) || style.size <= 0 ||
        !math::IsFinite(style.skew) || !style.outline.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 새 글자를 보이지 못하면 이전 묶음으로 되돌린다(레이블은 이전 글자를 그대로 가진다).
    Text previousText = Move(boundText_);
    SharedPtr<TextShaper> previousShaper = Move(boundShaper_);
    const FontStyle previousStyle = boundStyle_;
    // 같은 shaper·양식으로 다시 묶으면 푼 글자가 지금 글자와 같을 때 셰이핑을 건너뛴다(9.2b절 —
    // 값이 자주 바뀌는 레이블을 매번 묶어도 비용이 없게). 처음 묶거나 shaper·양식이 바뀌면 늘
    // 셰이핑한다. 외곽선만 바뀌면 다시 셰이핑하지 않는다(셰이핑 뒤 넣는 그리기 값이다).
    const bool reshape = !previousText.IsValid() || previousShaper.Get() != shaper.Get() ||
                         !previousStyle.SameShaping(style);
    boundText_ = text.Clone();
    boundShaper_ = Move(shaper);
    boundStyle_ = style;
    bool shown = false;
    auto shaped = ShapeBoundForHost(reshape, shown);
    if (!shown) {
        boundText_ = Move(previousText);
        boundShaper_ = Move(previousShaper);
        boundStyle_ = previousStyle;
    }

    return shaped;
}

Result<void> TextLabel::ShapeBoundForHost(bool force, bool& shown) noexcept {
    // 붙은 트리에 문맥이 있으면 그것으로 풀고 기록한다. 아니면 원문 문맥으로 잠정 셰이핑하고
    // 기록을 비워 첫 측정에서 호스트 문맥으로 다시 풀게 한다(잠정 글자는 그려지지 않는다).
    const UiHostServices* host = FindUiHostServices();
    const bool hostContext = host != nullptr && host->TextContext().IsValid();
    auto shaped =
        ShapeBound(hostContext ? host->TextContext() : TextContextSnapshot::Source(), force, shown);
    if (shown) {
        provisional_ = !hostContext;
        SetAppliedTextRevision(hostContext ? host->TextEpoch() : NotAppliedTextRevision);
    }

    return shaped;
}

Result<void> TextLabel::SetTransformPolicy(TextTransformPolicy policy) noexcept {
    if (policy == transformPolicy_) {
        return Result<void>::Success();
    }

    const TextTransformPolicy previous = transformPolicy_;
    transformPolicy_ = policy;
    if (!boundText_.IsValid()) {
        return Result<void>::Success();
    }

    // 바뀐 글자는 지금 글자와 비교해 셰이핑한다(같으면 — 대소문자가 없는 글자 — 건너뛴다).
    bool shown = false;
    auto shaped = ShapeBoundForHost(false, shown);
    if (!shown) {
        transformPolicy_ = previous;
    }

    return shaped;
}

TextTransformPolicy TextLabel::GetTransformPolicy() const noexcept {
    return transformPolicy_;
}

Result<void> TextLabel::RefreshText(const TextContextSnapshot& context) noexcept {
    if (!context.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!boundText_.IsValid()) {
        return Result<void>::Success();
    }

    // 문맥으로 푼 시도가 있었으므로 잠정이 아니다(실패는 ShapeBound가 Error로 남겼다).
    bool shown = false;
    auto refreshed = ShapeBound(context, false, shown);
    provisional_ = false;
    return refreshed;
}

Result<void> TextLabel::ShapeValue(TextShaper& shaper, StringView value, float fontSize) noexcept {
    const uint64 generation = shaper.ShapingGeneration();
    if (valueShaper_ == &shaper && valueSize_ == fontSize && shapedGeneration_ == generation &&
        source_.View() == value) {
        return Result<void>::Success();
    }

    Text text = Text::FromValue(value);
    if (!text.IsValid()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto shaped = shaper.Shape(*this, text, fontSize);
    if (!shaped) {
        return shaped;
    }

    valueShaper_ = &shaper;
    valueSize_ = fontSize;
    shapedGeneration_ = generation;
    return shaped;
}

bool TextLabel::IsTextBound() const noexcept {
    return boundText_.IsValid();
}

const Text& TextLabel::BoundText() const noexcept {
    return boundText_;
}

void TextLabel::ApplyTextContext(const UiHostServices& host) noexcept {
    // 말줄임 표지는 트리 밖 레이블이라 이 레이블이 다시 푼다(묶인 표지만 — 글꼴 언어가 바뀌면 같은
    // "…"도 새 글리프로, 9.3절 LZ3f4). 표지의 셰이퍼 세대가 그대로면 풀지 않는다 — 여러 레이블이
    // 공유한 표지는 첫 레이블이 한 번 셰이핑하고 나머지는 해석 없이 건너뛴다. 실패는 표지의
    // ShapeBound가 Error로 남기고 표지는 이전 글자를 둔다(세대가 그대로라 공유한 레이블마다 다시
    // 시도한다 — 같은 실패를 숨기지 않는다).
    if (ellipsisMarker_ && ellipsisMarker_->IsTextBound() &&
        ellipsisMarker_->boundShaper_->ShapingGeneration() != ellipsisMarker_->shapedGeneration_) {
        (void)ellipsisMarker_->RefreshText(
            host.TextContext().IsValid() ? host.TextContext() : TextContextSnapshot::Source());
    }

    // 공유한 표지는 다른 레이블이 먼저 풀었을 수도 있으므로 표지가 바뀐 때가 아니라 준비됐는지를
    // 본다.
    if (elisionWaitsForMarker_ && ellipsisMarker_ && !ellipsisMarker_->textPending_) {
        InvalidateArrangement();
    }

    if (!boundText_.IsValid()) {
        return;
    }

    if (!host.TextContext().IsValid()) {
        platform::Fatal("A bound text label was laid out under a UI host without a text context "
                        "provider");
    }

    // 실패는 ShapeBound가 Error로 남긴다(레이블은 원문 패턴이나 이전 글자를 보인다).
    bool shown = false;
    (void)ShapeBound(host.TextContext(), false, shown);
    provisional_ = false;
}

Result<void> TextLabel::ShapeBound(const TextContextSnapshot& context, bool force,
                                   bool& shown) noexcept {
    shown = false;
    // 셰이퍼가 이 레이블을 다시 묶어도 푼 글자·패턴이 호출 끝까지 살게 문구와 shaper를 붙잡는다.
    const Text held = boundText_.Clone();
    const SharedPtr<TextShaper> shaper = boundShaper_;
    // 해석 실패(한도 초과)는 숨기지 않는다: Error를 남기고 원문 패턴을 보인다(9.2a절 —
    // `{Count}`가 보이는 상태). 패턴이 없으면(숫자 이력) 이전 글자를 그대로 둔다.
    auto resolved = ResolveText(held, context);
    StringView text;
    if (resolved) {
        text = resolved.Value().value.View();
    } else {
        Log::Error(LogTextLabel, "A bound text label could not be resolved: {Error}",
                   ErrorCodeName(resolved.Error()));
        text = held.SourcePattern();
        if (text.IsEmpty()) {
            RetryPendingText(*shaper, resolved.Error());
            return Result<void>::Failure(resolved.Error());
        }
    }

    // 대소문자 변환은 푼 결과에 문맥 언어의 규칙으로 적용한다(언어가 바뀌어도 유지 —
    // TextTransformPolicy, Localization 5.10절).
    String transformed(allocator_);
    if (transformPolicy_ != TextTransformPolicy::None) {
        const CultureRules rules = context.Rules();
        auto mapped = transformPolicy_ == TextTransformPolicy::ToUpper
                          ? rules.TryToUpper(text, transformed)
                          : rules.TryToLower(text, transformed);
        if (!mapped) {
            Log::Error(LogTextLabel, "A bound text label could not be transformed: {Error}",
                       ErrorCodeName(mapped.Error()));
            RetryPendingText(*shaper, mapped.Error());
            return mapped;
        }

        text = transformed.View();
    }

    // 글꼴 언어가 바뀌었으면(셰이퍼 세대) 같은 글자도 다시 셰이핑한다(9.3절 LZ3f1 — UE 언어 변경 때
    // 글꼴 cache flush).
    const uint64 generation = shaper->ShapingGeneration();
    if (force || text != source_.View() || generation != shapedGeneration_) {
        // 셰이퍼 호출은 SetShapedText로 돌아온다(그 동안은 묶음을 풀지 않는다). 바깥 셰이핑
        // 중에 불렸을 수 있으므로 이전 값을 되돌린다.
        const bool wasShapingBound = shapingBound_;
        shapingBound_ = true;
        auto shaped = shaper->ShapeStyled(*this, text, boundStyle_);
        shapingBound_ = wasShapingBound;
        if (!shaped) {
            Log::Error(LogTextLabel, "A bound text label could not be shaped: {Error}",
                       ErrorCodeName(shaped.Error()));
            return shaped;
        }

        shapedGeneration_ = generation;
    }

    shown = true;
    // 외곽선은 글꼴 지정의 일부다(45.2절 3항 — 셰이핑과 무관해 같은 글자여도 넣는다).
    if (auto outlined = SetOutline(boundStyle_.outline); !outlined) {
        Log::Error(LogTextLabel, "A bound text label could not apply its font outline: {Error}",
                   ErrorCodeName(outlined.Error()));
        return outlined;
    }

    return resolved ? Result<void>::Success() : Result<void>::Failure(resolved.Error());
}

} // namespace rocks::ui
