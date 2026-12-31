#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/TextLabel.h>

// 글자 넘침 정책 시험이다(Docs/Design/UiToolkit 9.1절 UW4o). 글자마다 폭 10인 "ABCDEFGHIJ"(100)를
// 폭 50에 넣고, 정책마다 남는 클러스터와 표지(폭 10) 위치를 글리프 상자로 단언한다. 글리프
// resource 번호로 어느 클러스터인지 가린다.

namespace rocks::ui {

namespace {

constexpr usize LetterCount = 10;
constexpr float Advance = 10;
constexpr float LineHeight = 12;
constexpr uint32 MarkerResource = 99;
constexpr uint32 FirstLetterResource = 10;

struct OverflowBench {
    SystemAllocator allocator;
    TextLabel label{allocator};
    SharedPtr<TextLabel> marker;
    PaintList paint{allocator};

    bool MakeMarker() noexcept {
        auto made = SharedPtr<TextLabel>::TryMake(allocator, allocator);
        if (!made) {
            return false;
        }

        marker = Move(made.Value());
        const text::TextCluster dot[] = {{.byteEnd = 3, .advance = Advance}};
        const LabelGlyph dots[] = {{0, {{}, {Advance, 8}, {MarkerResource, 1}, {{}, {1, 1}}}}};
        return static_cast<bool>(
            marker->SetShapedText("\xE2\x80\xA6", dot, dots, LineHeight, false));
    }

    // text(LetterCount byte 이하)를 지정 폭 wrap에서 나눈다(배치 폭과 관계없이). 공백은 줄 끝에
    // 걸치는 클러스터(whitespace·뒤 줄바꿈 기회)다. rightToLeft면 모든 클러스터가 RTL(bidi 1)인
    // 단락이다.
    bool BuildSpaced(StringView text, float wrap, TextOverflow overflow,
                     bool rightToLeft) noexcept {
        if (text.ByteCount() > LetterCount || !MakeMarker()) {
            return false;
        }

        text::TextCluster clusters[LetterCount];
        LabelGlyph glyphs[LetterCount];
        const uint8 level = rightToLeft ? 1 : 0;
        for (usize i = 0; i < text.ByteCount(); ++i) {
            const bool space = text.Data()[i] == ' ';
            clusters[i] = {.byteEnd = i + 1,
                           .advance = Advance,
                           .bidiLevel = level,
                           .breakAfter = space,
                           .whitespace = space};
            glyphs[i] = {i,
                         {{},
                          {Advance, 8},
                          {static_cast<uint32>(FirstLetterResource + i), 1},
                          {{}, {1, 1}}}};
        }

        label.SetEllipsisMarker(marker);
        label.SetOverflow(overflow);
        const Span<const text::TextCluster> shaped(clusters, text.ByteCount());
        const Span<const LabelGlyph> drawn(glyphs, text.ByteCount());
        return label.SetShapedText(text, shaped, drawn, LineHeight, rightToLeft) &&
               label.SetLayoutOptions(wrap, text::TextAlignment::Left, false);
    }

    // rightToLeft면 모든 클러스터가 RTL(bidi 1)인 단락이다.
    bool Build(TextOverflow overflow, bool rightToLeft = false) noexcept {
        if (!MakeMarker()) {
            return false;
        }

        text::TextCluster clusters[LetterCount];
        LabelGlyph glyphs[LetterCount];
        const uint8 level = rightToLeft ? 1 : 0;
        for (usize i = 0; i < LetterCount; ++i) {
            clusters[i] = {.byteEnd = i + 1, .advance = Advance, .bidiLevel = level};
            glyphs[i] = {i,
                         {{},
                          {Advance, 8},
                          {static_cast<uint32>(FirstLetterResource + i), 1},
                          {{}, {1, 1}}}};
        }

        label.SetEllipsisMarker(marker);
        label.SetOverflow(overflow);
        return static_cast<bool>(
            label.SetShapedText("ABCDEFGHIJ", clusters, glyphs, LineHeight, rightToLeft));
    }

    bool Paint(Vec2 size) noexcept {
        paint.Clear();
        return label.Arrange(Geometry::Root(size, {})) && label.OnPaint(paint, 0);
    }

    // resource 번호의 글리프 x다(없으면 -1).
    float XOf(uint32 resource) const noexcept {
        for (const PaintBox& box : paint.Boxes()) {
            if (box.resource == SlotHandle{resource, 1}) {
                return box.geometry.layout.Apply({}).x;
            }
        }

        return -1;
    }

    float LetterX(usize index) const noexcept {
        return XOf(static_cast<uint32>(FirstLetterResource + index));
    }

    float MarkerX() const noexcept {
        return XOf(MarkerResource);
    }

    usize BoxCount() const noexcept {
        return paint.Boxes().Size();
    }

    // 글자의 불투명도다(없으면 0).
    float LetterOpacity(usize index) const noexcept {
        for (const PaintBox& box : paint.Boxes()) {
            if (box.resource == SlotHandle{static_cast<uint32>(FirstLetterResource + index), 1}) {
                return box.color.a;
            }
        }

        return 0;
    }
};

} // namespace

TEST(UiFramework_TextOverflowEndKeepsStart) {
    OverflowBench bench;
    REQUIRE(bench.Build(TextOverflow::End));
    REQUIRE(bench.Paint({50, LineHeight}));
    // 표지 자리(10)를 빼고 40에 들어가는 A–D, 그 뒤 표지다.
    REQUIRE(bench.BoxCount() == 5);
    CHECK(bench.LetterX(0) == 0 && bench.LetterX(3) == 30 && bench.LetterX(4) == -1);
    CHECK(bench.MarkerX() == 40);
    CHECK(bench.label.IsTruncated());
}

TEST(UiFramework_TextOverflowStartKeepsEnd) {
    OverflowBench bench;
    REQUIRE(bench.Build(TextOverflow::Start));
    REQUIRE(bench.Paint({50, LineHeight}));
    // 앞을 표지로 바꾸고 끝 G–J를 남긴다(경로).
    REQUIRE(bench.BoxCount() == 5);
    CHECK(bench.MarkerX() == 0);
    CHECK(bench.LetterX(6) == 10 && bench.LetterX(9) == 40 && bench.LetterX(5) == -1);
}

TEST(UiFramework_TextOverflowMiddleKeepsBothEnds) {
    OverflowBench bench;
    REQUIRE(bench.Build(TextOverflow::Middle));
    REQUIRE(bench.Paint({50, LineHeight}));
    // 남긴 폭이 작은 쪽부터 번갈아 더한다: A·J·B·I, 표지는 가운데다.
    REQUIRE(bench.BoxCount() == 5);
    CHECK(bench.LetterX(0) == 0 && bench.LetterX(1) == 10);
    CHECK(bench.MarkerX() == 20);
    CHECK(bench.LetterX(8) == 30 && bench.LetterX(9) == 40);
    CHECK(bench.LetterX(2) == -1 && bench.LetterX(7) == -1);
}

TEST(UiFramework_TextOverflowClipDrawsNoMarker) {
    OverflowBench bench;
    REQUIRE(bench.Build(TextOverflow::Clip));
    REQUIRE(bench.Paint({50, LineHeight}));
    // 표지 없이 모든 글리프를 그대로 둔다(경계 자르기는 요소 설정 — UE Clip).
    CHECK(bench.BoxCount() == LetterCount && bench.MarkerX() == -1);
    CHECK(bench.label.IsTruncated());
}

TEST(UiFramework_TextOverflowNotAppliedWhenTextFits) {
    OverflowBench bench;
    REQUIRE(bench.Build(TextOverflow::Middle));
    REQUIRE(bench.Paint({100, LineHeight}));
    CHECK(bench.BoxCount() == LetterCount && bench.MarkerX() == -1);
    CHECK(!bench.label.IsTruncated());
}

TEST(UiFramework_TextOverflowCentersKeptTextWithMarker) {
    OverflowBench bench;
    REQUIRE(bench.Build(TextOverflow::End));
    REQUIRE(bench.label.SetLayoutOptions(0, text::TextAlignment::Center, false));
    REQUIRE(bench.Paint({55, LineHeight}));
    // 남긴 40 + 표지 10 = 50, 남는 5의 절반(2.5)만큼 민다. 글리프는 픽셀에 맞춰져 3·43이다.
    CHECK(bench.LetterX(0) == 3.0f && bench.MarkerX() == 43.0f);
}

TEST(UiFramework_TextOverflowRightToLeftUsesVisualOrder) {
    // RTL 단락은 논리 시작(A)이 시각 오른쪽이다. End는 논리 끝(시각 왼쪽)을 자르고 표지를 왼쪽에
    // 둔다.
    OverflowBench end;
    REQUIRE(end.Build(TextOverflow::End, true));
    REQUIRE(end.Paint({50, LineHeight}));
    REQUIRE(end.BoxCount() == 5);
    CHECK(end.MarkerX() == 0);
    CHECK(end.LetterX(3) == 10 && end.LetterX(0) == 40 && end.LetterX(4) == -1);
    // Start는 논리 앞(시각 오른쪽)을 자른다: J–G가 왼쪽에 남고 표지는 오른쪽이다.
    OverflowBench start;
    REQUIRE(start.Build(TextOverflow::Start, true));
    REQUIRE(start.Paint({50, LineHeight}));
    REQUIRE(start.BoxCount() == 5);
    CHECK(start.LetterX(9) == 0 && start.LetterX(6) == 30 && start.MarkerX() == 40);
}

// soft line 끝에 걸친 공백만 폭을 넘으면 잘린 것이 아니다(UI 툴킷 49.3절 — 숨은 글자가 없어 표지·
// 전체 글자 툴팁을 두지 않는다).
TEST(UiFramework_TextOverflowHangingWhitespaceIsNotTruncation) {
    OverflowBench bench;
    // "ABCD  " | "EF": 첫 줄 그린 폭 60, 정렬 폭 40.
    REQUIRE(bench.BuildSpaced("ABCD  EF", 40, TextOverflow::End, false));
    REQUIRE(bench.Paint({40, LineHeight * 2}));
    CHECK(bench.label.Layout().DesiredSize().x > 40);
    CHECK(bench.label.Layout().VisibleWidth() == 40);
    CHECK(!bench.label.IsTruncated());
    CHECK(bench.MarkerX() == -1 && bench.BoxCount() == 8);
}

// 넓은 soft line을 자를 때 걸친 공백은 남기지 않는다(LTR은 시각 오른쪽 끝).
TEST(UiFramework_TextOverflowStartCutSkipsHangingWhitespace) {
    OverflowBench bench;
    // "ABCDEF  " | "GH"를 폭 40에: 첫 줄 정렬 폭 60이 넘친다. Start는 끝 D–F를 남긴다.
    REQUIRE(bench.BuildSpaced("ABCDEF  GH", 60, TextOverflow::Start, false));
    REQUIRE(bench.Paint({40, LineHeight * 2}));
    CHECK(bench.MarkerX() == 0);
    CHECK(bench.LetterX(3) == 10 && bench.LetterX(5) == 30 && bench.LetterX(2) == -1);
    CHECK(bench.LetterX(6) == -1 && bench.LetterX(7) == -1);
}

// RTL 문단의 걸친 공백은 시각 왼쪽 끝이다. 자르기는 그 공백을 건너뛴 클러스터에서 고른다.
TEST(UiFramework_TextOverflowRightToLeftCutSkipsHangingWhitespace) {
    // 시각 순서: 공백 둘, F E D C B A. Start는 논리 끝(시각 왼쪽) F–D를 남기고 표지는 오른쪽이다.
    OverflowBench start;
    REQUIRE(start.BuildSpaced("ABCDEF  GH", 60, TextOverflow::Start, true));
    REQUIRE(start.Paint({40, LineHeight * 2}));
    CHECK(start.LetterX(5) == 0 && start.LetterX(3) == 20 && start.MarkerX() == 30);
    CHECK(start.LetterX(2) == -1 && start.LetterX(6) == -1 && start.LetterX(7) == -1);
    // End는 논리 앞(시각 오른쪽) C–A를 남기고 표지는 왼쪽이다.
    OverflowBench end;
    REQUIRE(end.BuildSpaced("ABCDEF  GH", 60, TextOverflow::End, true));
    REQUIRE(end.Paint({40, LineHeight * 2}));
    CHECK(end.MarkerX() == 0);
    CHECK(end.LetterX(2) == 10 && end.LetterX(0) == 30 && end.LetterX(3) == -1);
    CHECK(end.LetterX(6) == -1 && end.LetterX(7) == -1);
    // 높이가 넘친 마지막 줄(RTL soft line)도 공백을 건너뛰고 논리 앞을 남긴다.
    OverflowBench hidden;
    REQUIRE(hidden.BuildSpaced("ABCD  EF", 40, TextOverflow::MultiLineEnd, true));
    REQUIRE(hidden.Paint({40, LineHeight}));
    CHECK(hidden.MarkerX() == 0);
    CHECK(hidden.LetterX(2) == 10 && hidden.LetterX(0) == 30 && hidden.LetterX(3) == -1);
    CHECK(hidden.LetterX(4) == -1 && hidden.LetterX(5) == -1);
}

// 걸친 공백뿐인 soft line이 높이로 잘리면 표지만 남는다.
TEST(UiFramework_TextOverflowHangingOnlyLineKeepsTheMarker) {
    OverflowBench bench;
    // "    " | "ABCDE": 첫 줄은 공백 넷이 모두 걸친다(정렬 폭 0).
    REQUIRE(bench.BuildSpaced("    ABCDE", 40, TextOverflow::MultiLineEnd, false));
    REQUIRE(bench.Paint({40, LineHeight}));
    REQUIRE(bench.label.Layout().Lines().Size() >= 2);
    CHECK(bench.label.Layout().Lines()[0].hangingCount == 4);
    CHECK(bench.label.IsTruncated());
    CHECK(bench.BoxCount() == 1 && bench.MarkerX() == 0);
}

TEST(UiFramework_TextOverflowSkipsLineWhenMarkerDoesNotFit) {
    OverflowBench bench;
    REQUIRE(bench.Build(TextOverflow::End));
    REQUIRE(bench.Paint({8, LineHeight}));
    // 표지(10)조차 들어가지 않는 폭이면 그 줄을 그리지 않는다(반쪽 글자를 남기지 않는다).
    CHECK(bench.BoxCount() == 0);
}

TEST(UiFramework_TextOverflowMultiLineEndMarksHiddenLines) {
    SystemAllocator allocator;
    const auto build = [&](TextLabel& label, SharedPtr<TextLabel>& marker,
                           TextOverflow overflow) noexcept {
        auto made = SharedPtr<TextLabel>::TryMake(allocator, allocator);
        if (!made) {
            return false;
        }

        marker = Move(made.Value());
        const text::TextCluster dot[] = {{.byteEnd = 3, .advance = Advance}};
        const LabelGlyph dots[] = {{0, {{}, {Advance, 8}, {MarkerResource, 1}, {{}, {1, 1}}}}};
        if (!marker->SetShapedText("\xE2\x80\xA6", dot, dots, LineHeight, false)) {
            return false;
        }

        // "AAA BBB": 공백 뒤에서 나뉘어 두 줄이다.
        constexpr StringView Text = "AAA BBB";
        text::TextCluster clusters[7];
        LabelGlyph glyphs[7];
        for (usize i = 0; i < Text.ByteCount(); ++i) {
            clusters[i] = {
                .byteEnd = i + 1, .advance = Advance, .breakAfter = Text.Data()[i] == ' '};
            glyphs[i] = {i, {{}, {Advance, 8}, {static_cast<uint32>(i + 1), 1}, {{}, {1, 1}}}};
        }

        label.SetEllipsisMarker(marker);
        label.SetOverflow(overflow);
        return label.SetShapedText(Text, clusters, glyphs, LineHeight, false) &&
               label.SetLayoutOptions(40, text::TextAlignment::Left, true);
    };
    const auto markerX = [](const PaintList& paint) noexcept {
        for (const PaintBox& box : paint.Boxes()) {
            if (box.resource == SlotHandle{MarkerResource, 1}) {
                return box.geometry.layout.Apply({}).x;
            }
        }

        return -1.0f;
    };

    // 한 줄 높이에 두 줄 글자: 여러 줄 끝은 첫 줄(들어가도) 끝에 표지를 둔다.
    TextLabel multi(allocator);
    SharedPtr<TextLabel> multiMarker;
    REQUIRE(build(multi, multiMarker, TextOverflow::MultiLineEnd));
    PaintList paint(allocator);
    REQUIRE(multi.Arrange(Geometry::Root({40, LineHeight}, {})));
    REQUIRE(multi.OnPaint(paint, 0));
    CHECK(markerX(paint) >= 0);
    // End(UE Ellipsis)는 높이 넘침에 표지를 두지 않는다.
    TextLabel end(allocator);
    SharedPtr<TextLabel> endMarker;
    REQUIRE(build(end, endMarker, TextOverflow::End));
    paint.Clear();
    REQUIRE(end.Arrange(Geometry::Root({40, LineHeight}, {})));
    REQUIRE(end.OnPaint(paint, 0));
    CHECK(markerX(paint) < 0);
    CHECK(end.IsTruncated());
}

// 식별자 줄바꿈을 켜면 긴 이름이 단어 경계에서 나뉜다. 뒤에 바꾼 글자와 사본에도 듣는다.
TEST(UiFramework_TextLabelIdentifierBreaks) {
    constexpr float Wrap = 6 * Advance;
    OverflowBench bench;
    REQUIRE(bench.BuildSpaced("RockFace", Wrap, TextOverflow::MultiLineEnd, false));
    REQUIRE(bench.label.Layout().Lines().Size() == 2);
    CHECK(bench.label.Layout().Lines()[0].byteEnd == 6);

    REQUIRE(bench.label.EnableIdentifierBreaks());
    REQUIRE(bench.label.Layout().Lines().Size() == 2);
    CHECK(bench.label.Layout().Lines()[0].byteEnd == 4);
    REQUIRE(bench.BuildSpaced("SmLavaFall", Wrap, TextOverflow::MultiLineEnd, false));
    REQUIRE(bench.label.Layout().Lines().Size() == 2);
    CHECK(bench.label.Layout().Lines()[0].byteEnd == 6);

    OverflowBench copy;
    REQUIRE(bench.label.CopyParagraphTo(copy.label));
    REQUIRE(copy.BuildSpaced("RockFace", Wrap, TextOverflow::MultiLineEnd, false));
    REQUIRE(copy.label.Layout().Lines().Size() == 2);
    CHECK(copy.label.Layout().Lines()[0].byteEnd == 4);
}

TEST(UiFramework_TextOverflowFullTextToolTipOnlyWhenTruncated) {
    OverflowBench bench;
    REQUIRE(bench.Build(TextOverflow::End));
    REQUIRE(bench.label.SetFullTextToolTip(true));
    CHECK(bench.label.HasToolTip());
    // 잘렸으면 전체 글자(복사한 레이블)를 담은 툴팁이다.
    REQUIRE(bench.Paint({50, LineHeight}));
    auto tip = bench.label.MakeToolTip();
    REQUIRE(tip);
    REQUIRE(tip.Value()->ChildCount() == 1);
    auto* copy = StaticElementCast<TextLabel>(tip.Value()->ChildAt(0));
    CHECK(copy != &bench.label && copy->GetText() == "ABCDEFGHIJ");
    // 다 들어가면 툴팁을 만들지 않는다.
    REQUIRE(bench.Paint({120, LineHeight}));
    auto none = bench.label.MakeToolTip();
    CHECK(!none && none.Error() == ErrorCode::NotFound);
    // 끄면 툴팁 factory가 없다.
    REQUIRE(bench.label.SetFullTextToolTip(false));
    CHECK(!bench.label.HasToolTip());
}

// 줄 높이 12의 1.25배인 15 안에 가운데가 든 글자가 끝에 가까울수록 흐리다.
TEST(UiFramework_TextOverflowFadeDimsTheEnd) {
    OverflowBench bench;
    REQUIRE(bench.Build(TextOverflow::Fade));
    bench.label.SetEllipsisMarker({});
    REQUIRE(bench.Paint({50, LineHeight}));
    REQUIRE(bench.BoxCount() == 5);
    CHECK(bench.LetterX(0) == 0 && bench.LetterX(4) == 40 && bench.LetterX(5) == -1);
    CHECK(bench.LetterOpacity(2) == 1);
    // D의 가운데는 끝에서 15, E는 5다.
    CHECK(bench.LetterOpacity(3) == 1);
    CHECK(bench.LetterOpacity(4) > 0.33f && bench.LetterOpacity(4) < 0.34f);
    CHECK(bench.label.IsTruncated() && bench.label.IsElided());
    CHECK(bench.label.VisibleRuns().Size() == 2);
    CHECK(bench.label.HitText({45, 5}) >= 4);

    // 두 글자만 들어가는 칸에서도 앞 글자는 또렷하다. 흐린 부분은 폭의 60%까지다.
    REQUIRE(bench.Paint({20, LineHeight}));
    CHECK(bench.BoxCount() == 2 && bench.LetterOpacity(0) == 1);
    CHECK(bench.LetterOpacity(1) > 0.41f && bench.LetterOpacity(1) < 0.42f);

    // 다 들어가면 흐리지 않다.
    REQUIRE(bench.Paint({100, LineHeight}));
    CHECK(bench.BoxCount() == LetterCount && bench.LetterOpacity(9) == 1);
    CHECK(!bench.label.IsElided());
}

// 오른쪽에서 왼쪽으로 쓰는 글은 왼쪽 끝이 흐리고, 바탕도 글자와 함께 흐리다.
TEST(UiFramework_TextOverflowFadeFollowsDirection) {
    OverflowBench bench;
    REQUIRE(bench.Build(TextOverflow::Fade, true));
    REQUIRE(bench.Paint({50, LineHeight}));
    CHECK(bench.LetterX(0) == 40 && bench.LetterOpacity(0) == 1);
    CHECK(bench.LetterX(4) == 0 && bench.LetterOpacity(4) < 0.34f);
    CHECK(bench.LetterX(5) == -1);
    CHECK(bench.MarkerX() == -1);

    LabelDecoration marks[LetterCount];
    for (LabelDecoration& mark : marks) {
        mark.highlight = ColorRef::Specified({1, 0, 0, 1});
    }

    REQUIRE(bench.label.SetDecorations(marks));
    REQUIRE(bench.Paint({50, LineHeight}));
    float faintest = 1;
    for (const PaintBox& box : bench.paint.Boxes()) {
        if (box.color.r == 1 && box.color.g == 0) {
            faintest = math::Min(faintest, box.color.a);
        }
    }

    CHECK(faintest > 0.33f && faintest < 0.34f);
}

} // namespace rocks::ui
