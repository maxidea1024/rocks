#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/TextLabel.h>

// 글자 드러내기 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md 53.9.4절
// UH4c). 글리프는 폭 10, 높이 8 상자이고 resource 번호가 RevealFirstResource + 논리 클러스터다.

namespace rocks::ui {

namespace {

constexpr float RevealAdvance = 10;
constexpr float RevealGlyphHeight = 8;
constexpr float RevealLineHeight = 12;
constexpr uint32 RevealFirstResource = 20;
constexpr uint32 RevealMarkerResource = 90;
constexpr usize RevealLetters = 10;

LabelGlyph RevealGlyph(usize cluster) noexcept {
    return {cluster,
            {{},
             {RevealAdvance, RevealGlyphHeight},
             {static_cast<uint32>(RevealFirstResource + cluster), 1},
             {{}, {1, 1}}}};
}

bool IsRevealLetter(const PaintBox& box) noexcept {
    return box.resource.index >= RevealFirstResource && box.resource.index < RevealMarkerResource;
}

// 한 번 그린 결과다: 채움 글리프(mask — 비트마다 논리 클러스터), 그림자 글리프 수, 표지, 글리프가
// 아닌 상자(밑줄·바탕)의 폭 합.
struct RevealPaint {
    uint32 letters = 0;
    usize shadows = 0;
    usize markers = 0;
    float solidWidth = 0;
    bool ok = false;
};

constexpr LinearColor RevealShadow{0, 0, 1, 1};

RevealPaint PaintRevealed(Allocator& allocator, const TextLabel& label) noexcept {
    RevealPaint result;
    PaintList list(allocator);
    result.ok = static_cast<bool>(label.OnPaint(list, 0));
    for (const PaintBox& box : list.Boxes()) {
        if (box.resource.index == RevealMarkerResource) {
            ++result.markers;
        } else if (!IsRevealLetter(box)) {
            result.solidWidth += box.geometry.size.x;
        } else if (box.color == RevealShadow) {
            ++result.shadows;
        } else {
            result.letters |= 1u << (box.resource.index - RevealFirstResource);
        }
    }

    return result;
}

// 글자 열 개("abcdefghij")를 한 줄에 셰이핑한다.
Result<void> ShapeRevealLetters(TextLabel& label) noexcept {
    text::TextCluster clusters[RevealLetters];
    LabelGlyph glyphs[RevealLetters];
    for (usize i = 0; i < RevealLetters; ++i) {
        clusters[i] = {.byteEnd = i + 1, .advance = RevealAdvance};
        glyphs[i] = RevealGlyph(i);
    }

    return label.SetShapedText("abcdefghij", clusters, glyphs, RevealLineHeight, false);
}

// 표지("…")와 넘침 정책을 단 레이블을 폭 50에 놓는다(글자 넷과 표지가 들어간다).
Result<void> ArrangeElided(Allocator& allocator, TextLabel& label, TextOverflow overflow) noexcept {
    auto marker = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    if (!marker) {
        return Result<void>::Failure(marker.Error());
    }

    const text::TextCluster dot[] = {{.byteEnd = 3, .advance = RevealAdvance}};
    LabelGlyph dots[] = {RevealGlyph(0)};
    dots[0].glyph.resource = {RevealMarkerResource, 1};
    auto ready = marker.Value()->SetShapedText("\xE2\x80\xA6", dot, dots, RevealLineHeight, false);
    if (!ready) {
        return ready;
    }

    label.SetEllipsisMarker(marker.Value());
    label.SetOverflow(overflow);
    if (ready = ShapeRevealLetters(label); !ready) {
        return ready;
    }

    return label.Arrange(Geometry::Root({50, 20}, {}));
}

} // namespace

// 단위는 셰이핑한 클러스터다: 한글 음절, 결합 문자, 이모지 묶음이 하나씩 나온다. 드러내는 동안
// 크기·줄·판정·접근성 글자는 전체 그대로이고, 그림자·밑줄은 드러난 만큼만 그린다.
TEST(UiFramework_TextLabelRevealPaintsWholeClustersOnly) {
    // "가" | e + U+0301 | 엄지 + 피부색 | 줄바꿈 | "z"
    const StringView source = "\xEA\xB0\x80"
                              "e\xCC\x81"
                              "\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD"
                              "\nz";
    const text::TextCluster clusters[] = {{.byteEnd = 3, .advance = RevealAdvance},
                                          {.byteEnd = 6, .advance = RevealAdvance},
                                          {.byteEnd = 14, .advance = RevealAdvance},
                                          {.byteEnd = 15, .breakAfter = true, .hardBreak = true},
                                          {.byteEnd = 16, .advance = RevealAdvance}};
    const LabelGlyph glyphs[] = {RevealGlyph(0), RevealGlyph(1), RevealGlyph(2), RevealGlyph(4)};
    SystemAllocator allocator;
    TextLabel label(allocator);
    REQUIRE(label.SetShapedText(source, clusters, glyphs, RevealLineHeight, false));
    REQUIRE(label.SetParagraphStyle({}, {1, 1}, RevealShadow));
    label.SetDecoration(true, false);
    REQUIRE(label.Arrange(Geometry::Root({100, 40}, {})));
    const Vec2 size = label.Layout().DesiredSize();
    REQUIRE(label.Layout().Lines().Size() == 2);
    const usize hit = label.HitText({25, 5});

    const struct {
        Optional<usize> count;
        uint32 letters;
        usize glyphs;
    } steps[] = {{usize{0}, 0, 0},        {usize{1}, 0b1, 1},   {usize{2}, 0b11, 2},
                 {usize{3}, 0b111, 3},    {usize{4}, 0b111, 3}, {usize{5}, 0b10111, 4},
                 {usize{99}, 0b10111, 4}, {{}, 0b10111, 4}};
    for (const auto& step : steps) {
        label.SetRevealedClusters(step.count);
        CHECK(label.RevealedClusters() == step.count);
        const RevealPaint painted = PaintRevealed(allocator, label);
        REQUIRE(painted.ok);
        CHECK(painted.letters == step.letters && painted.shadows == step.glyphs);
        CHECK(painted.solidWidth == static_cast<float>(step.glyphs) * RevealAdvance);
        CHECK((label.Layout().DesiredSize() == size) && label.Layout().Lines().Size() == 2);
        CHECK(label.HitText({25, 5}) == hit);
        CHECK(label.DefaultAccessibleText().SourcePattern() == source);
    }

    label.SetRevealedClusters(2);
    CHECK(label.IsPartlyRevealed() && label.IsClusterRevealed(1) && !label.IsClusterRevealed(2));
    // 글자를 바꿔도 수는 그대로다.
    REQUIRE(ShapeRevealLetters(label));
    REQUIRE(label.Arrange(Geometry::Root({200, 40}, {})));
    CHECK(label.RevealedClusters() == Optional<usize>(2));
    CHECK(PaintRevealed(allocator, label).letters == 0b11);
}

// 오른쪽에서 왼쪽 글은 읽는 순서로 나온다: 첫 글자는 줄의 오른쪽 끝이다. 구간별로 그리는 길(바탕
// 강조·선택)도 드러난 만큼만 칠한다.
TEST(UiFramework_TextLabelRevealFollowsReadingOrder) {
    SystemAllocator allocator;
    TextLabel label(allocator);
    const text::TextCluster clusters[] = {{.byteEnd = 1, .advance = RevealAdvance, .bidiLevel = 1},
                                          {.byteEnd = 2, .advance = RevealAdvance, .bidiLevel = 1},
                                          {.byteEnd = 3, .advance = RevealAdvance, .bidiLevel = 1}};
    const LabelGlyph glyphs[] = {RevealGlyph(0), RevealGlyph(1), RevealGlyph(2)};
    REQUIRE(label.SetShapedText("abc", clusters, glyphs, RevealLineHeight, true));
    REQUIRE(label.Arrange(Geometry::Root({30, 20}, {})));
    label.SetRevealedClusters(1);
    PaintList list(allocator);
    REQUIRE(label.OnPaint(list, 0));
    REQUIRE(list.Boxes().Size() == 1);
    CHECK(list.Boxes()[0].resource.index == RevealFirstResource);
    CHECK(list.Boxes()[0].geometry.layout.Apply({}).x == 2 * RevealAdvance);

    const TextByteRange found[] = {{0, 3}};
    REQUIRE(label.SetHighlightRanges(found, ColorRef::Specified({0, 1, 0, 1})));
    REQUIRE(label.SetSelectionRange(0, 3, ColorRef::Specified({1, 0, 0, 1})));
    label.SetRevealedClusters(2);
    const RevealPaint painted = PaintRevealed(allocator, label);
    CHECK(painted.ok && painted.letters == 0b11);
    // 바탕 20과 선택 20이다.
    CHECK(painted.solidWidth == 4 * RevealAdvance);
}

// 말줄임 표지는 그것이 대신하는 첫 글자의 차례에 나온다: End는 보이는 글자가 다 나온 다음, Start는
// 처음이다. 드러내는 동안에는 전체 글자 툴팁이 없다.
TEST(UiFramework_TextLabelRevealShowsEllipsisInTurn) {
    SystemAllocator allocator;
    TextLabel label(allocator);
    REQUIRE(ArrangeElided(allocator, label, TextOverflow::End));
    REQUIRE(label.IsElided());
    label.SetRevealedClusters(4);
    RevealPaint painted = PaintRevealed(allocator, label);
    CHECK(painted.ok && painted.letters == 0b1111 && painted.markers == 0);
    CHECK(label.MakeFullTextToolTip().Error() == ErrorCode::NotFound);
    label.SetRevealedClusters(5);
    painted = PaintRevealed(allocator, label);
    CHECK(painted.letters == 0b1111 && painted.markers == 1);
    label.SetRevealedClusters({});
    CHECK(PaintRevealed(allocator, label).markers == 1);
    CHECK(static_cast<bool>(label.MakeFullTextToolTip()));

    TextLabel tail(allocator);
    REQUIRE(ArrangeElided(allocator, tail, TextOverflow::Start));
    tail.SetRevealedClusters(0);
    CHECK(PaintRevealed(allocator, tail).markers == 0);
    tail.SetRevealedClusters(1);
    painted = PaintRevealed(allocator, tail);
    CHECK(painted.letters == 0 && painted.markers == 1);
    tail.SetRevealedClusters(7);
    CHECK(PaintRevealed(allocator, tail).letters == 0b1000000);
}

// 보이는 것이 바뀔 때만 다시 그린다. 전체를 넘는 수와 "모두"는 같은 화면이다.
TEST(UiFramework_TextLabelRevealRepaintsOnlyWhenVisible) {
    SystemAllocator allocator;
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(label);
    REQUIRE(ShapeRevealLetters(*label.Value()));
    Application app(allocator);
    app.SetRoot(label.Value());
    const Geometry viewport = Geometry::Root({200, 40}, {});
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    const auto painted = [&]() noexcept {
        auto cache = app.UpdatePaintCache(viewport, 1);
        return cache ? cache.Value()->LastUpdate().paintCalls : 0;
    };
    REQUIRE(painted() == 0);
    label.Value()->SetRevealedClusters(RevealLetters);
    CHECK(painted() == 0);
    label.Value()->SetRevealedClusters(3);
    CHECK(painted() > 0);
    label.Value()->SetRevealedClusters(3);
    CHECK(painted() == 0);
    label.Value()->SetRevealedClusters({});
    CHECK(painted() > 0);
}

} // namespace rocks::ui
