#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Text/TextLabel.h>

// 클러스터 기준선 배치·장식 시험이다(Docs/Design/UiToolkit 27.5·27.9절 UW4r1). 글리프는 폭 10, 높이
// 8 상자이고 resource 번호로 클러스터를 가린다. 글리프 위치(0,0)는 클러스터 위다 — 레이블이
// 줄 기준선 − 클러스터 ascent만큼 내려 그린다.

namespace rocks::ui {

namespace {

constexpr float BaselineAdvance = 10;
constexpr float BaselineLineHeight = 12;
constexpr uint32 BaselineFirstResource = 20;
constexpr uint32 BaselineDotResource = 99;

LabelGlyph BaselineGlyph(usize cluster) noexcept {
    return {cluster,
            {{},
             {BaselineAdvance, 8},
             {static_cast<uint32>(BaselineFirstResource + cluster), 1},
             {{}, {1, 1}}}};
}

// resource 번호의 글리프 상자 왼쪽 위다(없으면 (-1, -1)).
Vec2 BaselineGlyphAt(const PaintList& paint, uint32 resource) noexcept {
    for (const PaintBox& box : paint.Boxes()) {
        if (box.resource == SlotHandle{resource, 1}) {
            return box.geometry.layout.Apply({});
        }
    }

    return {-1, -1};
}

LinearColor BaselineGlyphColor(const PaintList& paint, uint32 resource) noexcept {
    for (const PaintBox& box : paint.Boxes()) {
        if (box.resource == SlotHandle{resource, 1}) {
            return box.color;
        }
    }

    return {};
}

bool BaselineNear(float a, float b) noexcept {
    return math::Abs(a - b) <= 0.001f;
}

} // namespace

// 크기가 다른 클러스터 한 줄: 줄 높이 = 최대 ascent + 최대 descent, 기준선 = 최대 ascent(UE
// MaxAboveBaseline·MaxBelowBaseline). 값 없는 클러스터는 문단 값(기준선 9, 줄 높이 12)이다.
TEST(UiFramework_TextLabelMixedMetricsShareTheLineBaseline) {
    SystemAllocator allocator;
    TextLabel label(allocator);
    const text::TextCluster clusters[] = {
        {.byteEnd = 1, .advance = BaselineAdvance},
        {.byteEnd = 2, .advance = BaselineAdvance, .hasMetrics = true, .ascent = 16, .descent = 5},
        {.byteEnd = 3, .advance = BaselineAdvance, .hasMetrics = true, .ascent = 6, .descent = 2}};
    const LabelGlyph glyphs[] = {BaselineGlyph(0), BaselineGlyph(1), BaselineGlyph(2)};
    REQUIRE(label.SetShapedText("abc", clusters, glyphs, BaselineLineHeight, false, {}, 9));
    const auto lines = label.Layout().Lines();
    REQUIRE(lines.Size() == 1);
    CHECK(BaselineNear(lines[0].baseline, 16) && BaselineNear(lines[0].height, 16 + 5));
    CHECK(BaselineNear(label.Layout().DesiredSize().y, 21) && BaselineNear(label.Baseline(), 9));
    PaintList paint(allocator);
    REQUIRE(label.Arrange(Geometry::Root({100, 40}, {})));
    REQUIRE(label.OnPaint(paint, 0));
    // 클러스터 위 = 기준선 16 − ascent(9·16·6).
    CHECK(BaselineNear(BaselineGlyphAt(paint, BaselineFirstResource).y, 7));
    CHECK(BaselineNear(BaselineGlyphAt(paint, BaselineFirstResource + 1).y, 0));
    CHECK(BaselineNear(BaselineGlyphAt(paint, BaselineFirstResource + 2).y, 10));
    // 값이 같은 문단(문단 값만)은 지금처럼 줄 높이 12·글리프 y 0이다.
    TextLabel plain(allocator);
    const text::TextCluster flat[] = {{.byteEnd = 1, .advance = BaselineAdvance}};
    const LabelGlyph flatGlyph[] = {BaselineGlyph(0)};
    REQUIRE(plain.SetShapedText("a", flat, flatGlyph, BaselineLineHeight, false));
    CHECK(BaselineNear(plain.Layout().Lines()[0].baseline, BaselineLineHeight));
    CHECK(BaselineNear(plain.Layout().DesiredSize().y, BaselineLineHeight));
    // 같은 값을 클러스터에 실어도 결과가 같다(한 글꼴 Shape와 ShapeRuns 경로 — 27.5절).
    TextLabel explicitMetrics(allocator);
    const text::TextCluster same[] = {{.byteEnd = 1,
                                       .advance = BaselineAdvance,
                                       .hasMetrics = true,
                                       .ascent = 9,
                                       .descent = BaselineLineHeight - 9}};
    REQUIRE(explicitMetrics.SetShapedText("a", same, flatGlyph, BaselineLineHeight, false, {}, 9));
    TextLabel paragraphMetrics(allocator);
    REQUIRE(paragraphMetrics.SetShapedText("a", flat, flatGlyph, BaselineLineHeight, false, {}, 9));
    CHECK(explicitMetrics.Layout().DesiredSize() == paragraphMetrics.Layout().DesiredSize());
    CHECK(BaselineNear(explicitMetrics.Layout().Lines()[0].baseline,
                       paragraphMetrics.Layout().Lines()[0].baseline));
}

// 줄마다 높이가 따로다: y 누적, HitTest는 줄 y로 찾는다. 빈 줄은 앞 강제 줄바꿈의 값이다.
TEST(UiFramework_TextLabelLinesStackWithTheirOwnHeights) {
    SystemAllocator allocator;
    TextLabel label(allocator);
    // "A\n\nb": A·첫 줄바꿈은 큰 글꼴(20+4), 둘째 줄바꿈·b는 작은 글꼴(8+2).
    const text::TextCluster clusters[] = {
        {.byteEnd = 1, .advance = BaselineAdvance, .hasMetrics = true, .ascent = 20, .descent = 4},
        {.byteEnd = 2,
         .breakAfter = true,
         .hardBreak = true,
         .hasMetrics = true,
         .ascent = 20,
         .descent = 4},
        {.byteEnd = 3,
         .breakAfter = true,
         .hardBreak = true,
         .hasMetrics = true,
         .ascent = 8,
         .descent = 2},
        {.byteEnd = 4, .advance = BaselineAdvance, .hasMetrics = true, .ascent = 8, .descent = 2}};
    const LabelGlyph glyphs[] = {BaselineGlyph(0), BaselineGlyph(3)};
    REQUIRE(label.SetShapedText("A\n\nb", clusters, glyphs, BaselineLineHeight, false));
    const auto lines = label.Layout().Lines();
    REQUIRE(lines.Size() == 3);
    CHECK(BaselineNear(lines[0].y, 0) && BaselineNear(lines[0].height, 24));
    // 빈 줄은 바로 앞(첫 줄바꿈 — 큰 글꼴)의 값이다.
    CHECK(BaselineNear(lines[1].y, 24) && BaselineNear(lines[1].height, 24));
    CHECK(BaselineNear(lines[2].y, 48) && BaselineNear(lines[2].height, 10) &&
          BaselineNear(lines[2].baseline, 8));
    CHECK(BaselineNear(label.Layout().DesiredSize().y, 58));
    // 높이가 다른 줄도 y로 찾는다.
    CHECK(label.HitText({1, 50}) == 3);
    CHECK(label.HitText({1, 5}) == 0);
    CHECK(label.HitText({1, 30}) == 2);
    // 줄 높이 배율은 마지막 줄을 빼고(scaleLastLine 끔) 곱한다. 남는 공간은 기준선 아래다.
    REQUIRE(label.SetParagraphStyle({.lineHeightScale = 1.5f, .scaleLastLine = false}, {},
                                    LinearColor{0, 0, 0, 0}));
    const auto scaled = label.Layout().Lines();
    CHECK(BaselineNear(scaled[0].height, 36) && BaselineNear(scaled[0].baseline, 20));
    CHECK(BaselineNear(scaled[2].y, 72) && BaselineNear(scaled[2].height, 10));
    // 잘못된 값: 기준선이 줄 높이보다 크거나, ascent + descent < 0.
    CHECK(label.SetShapedText("A\n\nb", clusters, glyphs, BaselineLineHeight, false, {}, 13)
              .Error() == ErrorCode::InvalidArgument);
    const text::TextCluster negative[] = {
        {.byteEnd = 1, .advance = BaselineAdvance, .hasMetrics = true, .ascent = 2, .descent = -3}};
    const LabelGlyph one[] = {BaselineGlyph(0)};
    CHECK(label.SetShapedText("A", negative, one, BaselineLineHeight, false).Error() ==
          ErrorCode::InvalidArgument);
}

// 클러스터 색·바탕·점선 밑줄. SetDecorations는 배치를 바꾸지 않는다. SetObjectMetrics는 다시
// 셰이핑하지 않고 줄을 다시 나눈다.
TEST(UiFramework_TextLabelClusterDecorationsAndObjectMetrics) {
    SystemAllocator allocator;
    TextLabel label(allocator);
    const text::TextCluster clusters[] = {{.byteEnd = 1, .advance = BaselineAdvance},
                                          {.byteEnd = 2, .advance = BaselineAdvance},
                                          {.byteEnd = 5,
                                           .advance = BaselineAdvance,
                                           .hasMetrics = true,
                                           .ascent = BaselineLineHeight,
                                           .descent = 0}};
    const LabelGlyph glyphs[] = {BaselineGlyph(0), BaselineGlyph(1)};
    REQUIRE(label.SetShapedText("ab\xEF\xBF\xBC", clusters, glyphs, BaselineLineHeight, false));
    PaintList paint(allocator);
    REQUIRE(label.Arrange(Geometry::Root({100, 40}, {})));
    const Vec2 before = label.Layout().DesiredSize();
    const LinearColor red{1, 0, 0, 1};
    const LinearColor blue{0, 0, 1, 1};
    const LabelDecoration decorations[] = {{},
                                           {.color = ColorRef::Specified(red),
                                            .highlight = ColorRef::Specified(blue),
                                            .underline = LabelUnderline::Dotted},
                                           {}};
    REQUIRE(label.SetDecorations(decorations));
    CHECK(label.Layout().DesiredSize() == before);
    REQUIRE(label.OnPaint(paint, 0));
    // 지정 색은 레이블 색 대신이다(곱하지 않는다).
    CHECK(BaselineGlyphColor(paint, BaselineFirstResource) == LinearColor(1, 1, 1, 1));
    CHECK(BaselineGlyphColor(paint, BaselineFirstResource + 1) == red);
    // 바탕은 글리프 앞에 그 줄 높이로, 점선은 1 px 칠·빔 — 폭 10이면 다섯 조각이다.
    usize highlights = 0;
    usize dashes = 0;
    for (const PaintBox& box : paint.Boxes()) {
        if (box.resource.IsNull() && box.color == blue) {
            ++highlights;
            CHECK(BaselineNear(box.geometry.size.y, BaselineLineHeight) &&
                  BaselineNear(box.geometry.size.x, 10));
        }

        if (box.resource.IsNull() && box.color == red && BaselineNear(box.geometry.size.x, 1)) {
            ++dashes;
        }
    }

    CHECK(highlights == 1 && dashes == 5);
    CHECK(paint.Boxes()[0].color == blue);
    // 객체 클러스터를 넓히면 그만큼 넓어진다(다시 셰이핑 없이).
    REQUIRE(label.SetObjectMetrics(2, 30, 20, 4));
    CHECK(BaselineNear(label.Layout().DesiredSize().x, 50) &&
          BaselineNear(label.Layout().DesiredSize().y, 24));
    CHECK(label.SetObjectMetrics(3, 1, 1, 1).Error() == ErrorCode::InvalidArgument);
    CHECK(label.SetDecorations({decorations, 2}).Error() == ErrorCode::InvalidArgument);
}

// 밑줄과 취소선은 화면 픽셀의 정수 두께다. 1보다 얇으면 놓인 자리에 따라 사라졌다.
TEST(UiFramework_TextLabelLinesAreWholePixels) {
    SystemAllocator allocator;
    TextLabel label(allocator);
    const text::TextCluster cluster[] = {
        {.byteEnd = 1, .advance = BaselineAdvance, .hasMetrics = true, .ascent = 8, .descent = 2}};
    const LabelGlyph glyph[] = {BaselineGlyph(0)};
    REQUIRE(label.SetShapedText("a", cluster, glyph, BaselineLineHeight, false));
    const auto pixels = [&](float thickness, float scale) noexcept {
        const LabelDecoration line[] = {{.underline = LabelUnderline::Solid,
                                         .strikeThrough = true,
                                         .underlineOffset = 1,
                                         .lineThickness = thickness}};
        PaintList paint(allocator);
        CHECK(label.SetDecorations(line));
        CHECK(label.Arrange(Geometry::Root({100, 40}, {scale, 0, 0, scale, 0, 0})));
        CHECK(label.OnPaint(paint, 0));
        float height = 0;
        usize lines = 0;
        for (const PaintBox& box : paint.Boxes()) {
            if (box.resource.IsNull()) {
                ++lines;
                height = box.geometry.size.y * scale;
            }
        }

        CHECK(lines == 2);
        return height;
    };
    CHECK(BaselineNear(pixels(0.68f, 1), 1) && BaselineNear(pixels(0.68f, 1.5f), 1));
    CHECK(BaselineNear(pixels(0.68f, 2.5f), 2) && BaselineNear(pixels(1.2f, 1), 1));
    CHECK(BaselineNear(pixels(1, 2), 2));
}

// 말줄임 표는 배치에서 만든다: 보이는 구간·이동량을 공개하고, 히트도 그 자리로 판정한다. 표지는
// 줄 기준선에 맞춘다.
TEST(UiFramework_TextLabelElisionPlanDrivesPaintAndHits) {
    SystemAllocator allocator;
    auto marker = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(marker);
    const text::TextCluster dot[] = {{.byteEnd = 3, .advance = BaselineAdvance}};
    const LabelGlyph dots[] = {
        {0, {{}, {BaselineAdvance, 8}, {BaselineDotResource, 1}, {{}, {1, 1}}}}};
    REQUIRE(marker.Value()->SetShapedText("\xE2\x80\xA6", dot, dots, BaselineLineHeight, false));
    TextLabel label(allocator);
    text::TextCluster clusters[10];
    LabelGlyph glyphs[10];
    for (usize i = 0; i < 10; ++i) {
        // 첫 글자는 큰 글꼴(ascent 20) — 줄 기준선이 20이다.
        clusters[i] = {.byteEnd = i + 1,
                       .advance = BaselineAdvance,
                       .hasMetrics = true,
                       .ascent = i == 0 ? 20.0f : BaselineLineHeight,
                       .descent = 0};
        glyphs[i] = BaselineGlyph(i);
    }

    label.SetEllipsisMarker(marker.Value());
    label.SetOverflow(TextOverflow::Start);
    REQUIRE(label.SetShapedText("ABCDEFGHIJ", clusters, glyphs, BaselineLineHeight, false));
    REQUIRE(label.Arrange(Geometry::Root({50, 20}, {})));
    REQUIRE(label.IsElided());
    // Start: 표지(0–10) 뒤에 끝 네 글자 G–J가 10–50에 온다.
    const auto runs = label.VisibleRuns();
    REQUIRE(runs.Size() == 1);
    CHECK(runs[0].first == 6 && runs[0].count == 4 && BaselineNear(runs[0].shift, 10 - 60));
    // 그린 자리 x 15(G)를 누르면 G 앞(바이트 6)이 아니라 그 안 — 앞 절반이면 6이다.
    CHECK(label.HitText({12, 5}) == 6);
    CHECK(label.HitText({48, 5}) == 10);
    PaintList paint(allocator);
    REQUIRE(label.OnPaint(paint, 0));
    // 표지는 줄 기준선(20) − 표지 기준선(12) = 8에 둔다.
    CHECK(BaselineNear(BaselineGlyphAt(paint, BaselineDotResource).y, 8));
    CHECK(BaselineNear(BaselineGlyphAt(paint, BaselineFirstResource + 6).x, 10));
    // 넓혀서 다 들어가면 표가 비고 제자리다.
    REQUIRE(label.Arrange(Geometry::Root({200, 20}, {})));
    CHECK(!label.IsElided() && label.VisibleRuns().IsEmpty());
}

// 강조 범위(검색어 강조 — 35.4절): 범위에 걸친 클러스터만 바탕을 얻고 다른 장식은 남는다. 빈 범위는
// 바탕만 지우고, 원문 밖 범위는 InvalidArgument다.
TEST(UiFramework_TextLabelHighlightRangesMarkOverlappingClusters) {
    SystemAllocator allocator;
    TextLabel label(allocator);
    const text::TextCluster clusters[] = {{.byteEnd = 1, .advance = BaselineAdvance},
                                          {.byteEnd = 2, .advance = BaselineAdvance},
                                          {.byteEnd = 3, .advance = BaselineAdvance},
                                          {.byteEnd = 4, .advance = BaselineAdvance}};
    REQUIRE(label.SetShapedText("abcd", clusters, {}, BaselineLineHeight, false));
    const LinearColor yellow{1, 1, 0, 1};
    const LabelDecoration underlined[] = {{}, {}, {}, {.underline = LabelUnderline::Solid}};
    REQUIRE(label.SetDecorations(underlined));
    const TextByteRange found[] = {{1, 3}};
    REQUIRE(label.SetHighlightRanges(found, ColorRef::Specified(yellow)));
    Span<const LabelDecoration> marks = label.Decorations();
    REQUIRE(marks.Size() == 4);
    CHECK(!marks[0].highlight && marks[1].highlight && marks[2].highlight && !marks[3].highlight);
    CHECK(marks[3].underline == LabelUnderline::Solid);

    REQUIRE(label.SetHighlightRanges({}, ColorRef::Specified(yellow)));
    marks = label.Decorations();
    REQUIRE(marks.Size() == 4);
    CHECK(!marks[1].highlight && marks[3].underline == LabelUnderline::Solid);

    const TextByteRange outside[] = {{2, 5}};
    CHECK(label.SetHighlightRanges(outside, ColorRef::Specified(yellow)).Error() ==
          ErrorCode::InvalidArgument);
}

} // namespace rocks::ui
