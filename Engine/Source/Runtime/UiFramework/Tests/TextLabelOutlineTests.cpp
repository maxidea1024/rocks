#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/TextLabel.h>

// 글자 외곽선 시험이다(Docs/Design/UiToolkit 45.2절 TX-OL). 글리프는 폭 10, 높이 8 상자이고 펜은
// 글리프 아래 끝이다. 가짜 resolver는 외곽선 글리프를 두께만큼 사방으로 키워 돌려주고, resource
// 번호로 채움(FillResource + 클러스터)과 외곽선(OutlineResource + 클러스터)을 가린다.

namespace rocks::ui {

namespace {

constexpr float OutlineGlyphWidth = 10;
constexpr float OutlineGlyphHeight = 8;
constexpr float OutlineLineHeight = 12;
constexpr uint32 FillResource = 20;
constexpr uint32 OutlineResource = 60;
// 외곽선을 지원하지 않는 글리프(비트맵 strike처럼)의 글리프 번호다.
constexpr uint32 UnsupportedGlyphIndex = 99;

class OutlineGlyphs final : public GlyphResolver {
public:
    Result<ResolvedGlyph> Resolve(const PaintGlyphSource& source, float scale,
                                  const PaintGlyphOutline& outline) noexcept override {
        ++calls;
        lastOutline = outline;
        lastScale = scale;
        if (outline.size > 0 && source.glyphIndex == UnsupportedGlyphIndex) {
            return Result<ResolvedGlyph>::Success({});
        }

        const float edge = outline.size;
        ResolvedGlyph resolved;
        resolved.resource =
            SlotHandle{(outline.size > 0 ? OutlineResource : FillResource) + source.glyphIndex, 1};
        resolved.offset = {-edge * scale, -(OutlineGlyphHeight + edge) * scale};
        resolved.size = {(OutlineGlyphWidth + 2 * edge) * scale,
                         (OutlineGlyphHeight + 2 * edge) * scale};
        return Result<ResolvedGlyph>::Success(resolved);
    }

    int32 calls = 0;
    float lastScale = 0;
    PaintGlyphOutline lastOutline{};
};

LabelGlyph OutlineGlyph(OutlineGlyphs& resolver, usize cluster, uint32 glyphIndex = 0) noexcept {
    PaintGlyph glyph{{},
                     {OutlineGlyphWidth, OutlineGlyphHeight},
                     {static_cast<uint32>(FillResource + cluster), 1},
                     {{}, {1, 1}}};
    glyph.source = {.resolver = &resolver,
                    .glyphIndex = glyphIndex != 0 ? glyphIndex : static_cast<uint32>(cluster),
                    .size = 9,
                    .penOffset = {0, OutlineGlyphHeight}};
    return {cluster, glyph};
}

bool IsOutlineBox(const PaintBox& box) noexcept {
    return box.resource.index >= OutlineResource && box.resource.index < UnsupportedGlyphIndex;
}

bool IsFillBox(const PaintBox& box) noexcept {
    return box.resource.index >= FillResource && box.resource.index < OutlineResource;
}

bool OutlineNear(float a, float b) noexcept {
    return math::Abs(a - b) <= 0.001f;
}

// 글자 둘("ab")을 한 줄에 셰이핑한 레이블이다.
void ShapeTwo(TextLabel& label, OutlineGlyphs& resolver) noexcept {
    const text::TextCluster clusters[] = {{.byteEnd = 1, .advance = OutlineGlyphWidth},
                                          {.byteEnd = 2, .advance = OutlineGlyphWidth}};
    const LabelGlyph glyphs[] = {OutlineGlyph(resolver, 0), OutlineGlyph(resolver, 1)};
    REQUIRE(label.SetShapedText("ab", clusters, glyphs, OutlineLineHeight, false));
}

} // namespace

// 외곽선은 네 변에 ceil(두께 × 모서리 배수)만큼 여백을 둔다(각진 모서리는 2배 — miter 한계).
// 그림자와는 변마다 큰 쪽이고, 그림자에 외곽선을 쓰면 그만큼 더 나간다.
TEST(UiFramework_TextLabelOutlineReservesInkMargin) {
    SystemAllocator allocator;
    OutlineGlyphs resolver;
    TextLabel label(allocator);
    ShapeTwo(label, resolver);
    const Vec2 plain = label.Layout().DesiredSize();

    REQUIRE(label.SetOutline({.size = 2}));
    Vec2 size = label.Layout().DesiredSize();
    CHECK(OutlineNear(size.x - plain.x, 4) && OutlineNear(size.y - plain.y, 4));

    // 소수 두께는 올린다(1.5 → 2), 각진 모서리는 두께의 2배(1.5 × 2 = 3).
    REQUIRE(label.SetOutline({.size = 1.5f}));
    size = label.Layout().DesiredSize();
    CHECK(OutlineNear(size.x - plain.x, 4));
    REQUIRE(label.SetOutline({.size = 1.5f, .mitered = true}));
    size = label.Layout().DesiredSize();
    CHECK(OutlineNear(size.x - plain.x, 6));

    // 그림자 (3, 1)과 외곽선 2: 오른쪽 = max(2, 0 + 3) = 3, 아래 = max(2, 1) = 2.
    REQUIRE(label.SetOutline({.size = 2}));
    REQUIRE(label.SetParagraphStyle({}, {3, 1}, {0, 0, 0, 1}));
    size = label.Layout().DesiredSize();
    CHECK(OutlineNear(size.x - plain.x, 2 + 3) && OutlineNear(size.y - plain.y, 2 + 2));
    // 그림자에도 외곽선: 오른쪽 = 2 + 3 = 5, 아래 = 2 + 1 = 3.
    REQUIRE(label.SetOutline({.size = 2, .applyToDropShadows = true}));
    size = label.Layout().DesiredSize();
    CHECK(OutlineNear(size.x - plain.x, 2 + 5) && OutlineNear(size.y - plain.y, 2 + 3));

    // 재기(MeasureText)도 같은 여백이다.
    const Vec2 measured = label.MeasureText(200);
    CHECK(OutlineNear(measured.x, size.x) && OutlineNear(measured.y, size.y));

    // 두께 범위 밖·비유한·무효 색은 InvalidArgument이고 값은 그대로다.
    CHECK(label.SetOutline({.size = -1}).Error() == ErrorCode::InvalidArgument);
    CHECK(label.SetOutline({.size = MaxFontOutlineSize + 1}).Error() == ErrorCode::InvalidArgument);
    CHECK(label.SetOutline({.size = platform::PlatformMath::Infinity<float>()}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(label.GetOutline().size == 2 && label.GetOutline().applyToDropShadows);
}

// 그리는 순서는 그림자 → 외곽선 → 채움이다. 외곽선 색은 글자색 알파를 곱하지 않고(채움만
// 반투명하게 — UE와 같다), 외곽선 글리프는 펜 위치에 외곽선 bearing을 더한 자리다.
TEST(UiFramework_TextLabelPaintsShadowThenOutlineThenFill) {
    SystemAllocator allocator;
    OutlineGlyphs resolver;
    TextLabel label(allocator);
    ShapeTwo(label, resolver);
    REQUIRE(label.SetOutline({.size = 2, .color = ColorRef::Specified({1, 0, 0, 0.5f})}));
    REQUIRE(label.SetParagraphStyle({}, {1, 1}, {0, 0, 0, 1}));
    label.SetColor(LinearColor{1, 1, 1, 0.5f});
    REQUIRE(label.Arrange(Geometry::Root({100, 40}, {})));
    PaintList paint(allocator);
    REQUIRE(label.OnPaint(paint, 0));

    const auto boxes = paint.Boxes();
    REQUIRE(boxes.Size() == 6);
    // 그림자는 채움 글리프다(외곽선을 그림자에 쓰지 않음).
    CHECK(IsFillBox(boxes[0]) && IsFillBox(boxes[1]));
    CHECK(OutlineNear(boxes[0].color.a, 0.5f));
    CHECK(IsOutlineBox(boxes[2]) && IsOutlineBox(boxes[3]));
    CHECK(OutlineNear(boxes[2].color.r, 1) && OutlineNear(boxes[2].color.a, 0.5f));
    CHECK(IsFillBox(boxes[4]) && IsFillBox(boxes[5]));
    CHECK((resolver.lastOutline == PaintGlyphOutline{2, false, false}));
    CHECK(OutlineNear(resolver.lastScale, 1));

    // 외곽선 글리프는 채움보다 두께만큼 왼쪽 위에서 시작하고 두께 × 2만큼 크다.
    const Vec2 outlineAt = boxes[2].geometry.layout.Apply({});
    const Vec2 fillAt = boxes[4].geometry.layout.Apply({});
    CHECK(OutlineNear(outlineAt.x, fillAt.x - 2) && OutlineNear(outlineAt.y, fillAt.y - 2));
    CHECK(OutlineNear(boxes[2].geometry.size.x, OutlineGlyphWidth + 4));
}

// 그림자에 외곽선을 쓰면 그림자는 외곽선 글리프(그림자 색)이고 채움 글리프는 채움 분리일 때만
// 더 그린다. 외곽선을 지원하지 않는 글리프는 그림자가 빠지지 않게 채움 실루엣으로 그린다.
TEST(UiFramework_TextLabelOutlinedShadowUsesOutlineGlyphs) {
    SystemAllocator allocator;
    OutlineGlyphs resolver;
    TextLabel label(allocator);
    const text::TextCluster clusters[] = {{.byteEnd = 1, .advance = OutlineGlyphWidth},
                                          {.byteEnd = 2, .advance = OutlineGlyphWidth}};
    const LabelGlyph glyphs[] = {OutlineGlyph(resolver, 0),
                                 OutlineGlyph(resolver, 1, UnsupportedGlyphIndex)};
    REQUIRE(label.SetShapedText("ab", clusters, glyphs, OutlineLineHeight, false));
    REQUIRE(label.SetOutline({.size = 1, .applyToDropShadows = true}));
    const LinearColor shadow{0, 0, 1, 1};
    REQUIRE(label.SetParagraphStyle({}, {2, 2}, shadow));
    REQUIRE(label.Arrange(Geometry::Root({100, 40}, {})));
    PaintList paint(allocator);
    REQUIRE(label.OnPaint(paint, 0));

    // 그림자: 외곽선 글리프(0) + 미지원 글리프의 채움 실루엣(1) → 외곽선(0만) → 채움 둘.
    auto boxes = paint.Boxes();
    REQUIRE(boxes.Size() == 5);
    CHECK(IsOutlineBox(boxes[0]) && boxes[0].color == shadow);
    CHECK(IsFillBox(boxes[1]) && boxes[1].resource.index == FillResource + 1 &&
          boxes[1].color == shadow);
    CHECK(IsOutlineBox(boxes[2]) && boxes[2].color == LinearColor(0, 0, 0, 1));
    CHECK(IsFillBox(boxes[3]) && IsFillBox(boxes[4]));

    // 채움 분리면 그림자 채움을 따로 그리고 실루엣은 그리지 않는다.
    REQUIRE(label.SetOutline({.size = 1, .separateFillAlpha = true, .applyToDropShadows = true}));
    PaintList separate(allocator);
    REQUIRE(label.OnPaint(separate, 0));
    boxes = separate.Boxes();
    REQUIRE(boxes.Size() == 6);
    CHECK(IsOutlineBox(boxes[0]) && IsFillBox(boxes[1]) && IsFillBox(boxes[2]));
    CHECK(boxes[1].color == shadow && boxes[2].color == shadow);
}

// 구간별로 그리는 길(바탕 강조가 있음)도 모든 줄의 외곽선을 채움보다 먼저 그린다 — 다음 줄
// 외곽선이 윗줄 채움을 덮지 않게(45.2절 7항).
TEST(UiFramework_TextLabelOutlinePhasesSpanAllLines) {
    SystemAllocator allocator;
    OutlineGlyphs resolver;
    TextLabel label(allocator);
    const text::TextCluster clusters[] = {{.byteEnd = 1, .advance = OutlineGlyphWidth},
                                          {.byteEnd = 2, .breakAfter = true, .hardBreak = true},
                                          {.byteEnd = 3, .advance = OutlineGlyphWidth}};
    const LabelGlyph glyphs[] = {OutlineGlyph(resolver, 0), OutlineGlyph(resolver, 2)};
    REQUIRE(label.SetShapedText("a\nb", clusters, glyphs, OutlineLineHeight, false));
    REQUIRE(label.SetOutline({.size = 2}));
    const TextByteRange found[] = {{0, 3}};
    REQUIRE(label.SetHighlightRanges(found, ColorRef::Specified({0, 1, 0, 1})));
    REQUIRE(label.Layout().Lines().Size() == 2);
    REQUIRE(label.Arrange(Geometry::Root({100, 60}, {})));
    PaintList paint(allocator);
    REQUIRE(label.OnPaint(paint, 0));

    usize lastOutline = 0;
    usize firstFill = paint.Boxes().Size();
    usize outlines = 0;
    for (usize i = 0; i < paint.Boxes().Size(); ++i) {
        const PaintBox& box = paint.Boxes()[i];
        if (IsOutlineBox(box)) {
            lastOutline = i;
            ++outlines;
        } else if (IsFillBox(box) && i < firstFill) {
            firstFill = i;
        }
    }

    CHECK(outlines == 2);
    CHECK(lastOutline < firstFill);
}

// 외곽선 여백이 그림자를 덮으면 그림자 offset을 바꿔도 크기는 같다. 그래도 그림자 자리가
// 바뀌었으니 다시 그린다(창 cache가 옛 그림자를 쓰지 않게).
TEST(UiFramework_TextLabelOutlineShadowOffsetRepaints) {
    SystemAllocator allocator;
    OutlineGlyphs resolver;
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(label);
    ShapeTwo(*label.Value(), resolver);
    REQUIRE(label.Value()->SetOutline({.size = 4}));
    REQUIRE(label.Value()->SetParagraphStyle({}, {1, 1}, {0, 0, 0, 1}));
    Application app(allocator);
    app.SetRoot(label.Value());
    const Geometry viewport = Geometry::Root({100, 40}, {});
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    auto cache = app.UpdatePaintCache(viewport, 1);
    REQUIRE(cache);
    CHECK(cache.Value()->LastUpdate().paintCalls == 0);

    const Vec2 before = label.Value()->Layout().DesiredSize();
    REQUIRE(label.Value()->SetParagraphStyle({}, {2, 2}, {0, 0, 0, 1}));
    CHECK((label.Value()->Layout().DesiredSize() == before));
    cache = app.UpdatePaintCache(viewport, 1);
    REQUIRE(cache);
    CHECK(cache.Value()->LastUpdate().paintCalls > 0);
}

// 말줄임도 외곽선 여백 안에서 자르고(배치와 같은 여백), 표지도 외곽선 단계에서 채움보다 먼저
// 외곽선을 그린다(45.2절 4·7항).
TEST(UiFramework_TextLabelOutlineElisionKeepsMarginAndPhases) {
    constexpr usize Letters = 10;
    constexpr uint32 MarkerFillResource = 55;
    constexpr uint32 MarkerGlyphIndex = 30;
    SystemAllocator allocator;
    OutlineGlyphs resolver;
    auto marker = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(marker);
    const text::TextCluster dot[] = {{.byteEnd = 3, .advance = OutlineGlyphWidth}};
    LabelGlyph dots[] = {OutlineGlyph(resolver, 0, MarkerGlyphIndex)};
    dots[0].glyph.resource = {MarkerFillResource, 1};
    REQUIRE(marker.Value()->SetShapedText("\xE2\x80\xA6", dot, dots, OutlineLineHeight, false));

    TextLabel label(allocator);
    text::TextCluster clusters[Letters];
    LabelGlyph glyphs[Letters];
    for (usize i = 0; i < Letters; ++i) {
        clusters[i] = {.byteEnd = i + 1, .advance = OutlineGlyphWidth};
        glyphs[i] = OutlineGlyph(resolver, i);
    }

    label.SetEllipsisMarker(marker.Value());
    label.SetOverflow(TextOverflow::End);
    REQUIRE(label.SetShapedText("abcdefghij", clusters, glyphs, OutlineLineHeight, false));
    REQUIRE(label.SetOutline({.size = 2}));
    // 폭 50에서 여백 2를 양쪽에서 빼면 46이다: 표지(10)를 두고 글자 셋(30)만 남는다(여백을
    // 모르면 넷).
    REQUIRE(label.Arrange(Geometry::Root({50, 40}, {})));
    PaintList paint(allocator);
    REQUIRE(label.OnPaint(paint, 0));

    usize letterFills = 0;
    usize markerOutline = paint.Boxes().Size();
    usize firstFill = paint.Boxes().Size();
    for (usize i = 0; i < paint.Boxes().Size(); ++i) {
        const PaintBox& box = paint.Boxes()[i];
        if (box.resource.index == OutlineResource + MarkerGlyphIndex) {
            markerOutline = i;
        } else if (IsFillBox(box)) {
            if (i < firstFill) {
                firstFill = i;
            }

            if (box.resource.index != MarkerFillResource) {
                ++letterFills;
            }
        }
    }

    CHECK(letterFills == 3);
    CHECK(markerOutline < firstFill);
}

// 드러난 글자만 그림자·외곽선·채움을 그린다(53.9.4절 2항).
TEST(UiFramework_TextLabelOutlineFollowsReveal) {
    SystemAllocator allocator;
    OutlineGlyphs resolver;
    TextLabel label(allocator);
    ShapeTwo(label, resolver);
    REQUIRE(label.SetOutline({.size = 2}));
    REQUIRE(label.SetParagraphStyle({}, {1, 1}, {0, 0, 0, 1}));
    REQUIRE(label.Arrange(Geometry::Root({100, 40}, {})));
    label.SetRevealedClusters(1);
    PaintList paint(allocator);
    REQUIRE(label.OnPaint(paint, 0));
    const auto boxes = paint.Boxes();
    REQUIRE(boxes.Size() == 3);
    CHECK(IsFillBox(boxes[0]) && IsOutlineBox(boxes[1]) && IsFillBox(boxes[2]));
    CHECK(boxes[1].resource.index == OutlineResource && boxes[2].resource.index == FillResource);
}

} // namespace rocks::ui
