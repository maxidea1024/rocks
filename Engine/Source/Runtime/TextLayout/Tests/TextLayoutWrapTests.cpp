#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <TextLayout/TextLayoutModel.h>
#include <TextLayout/Whitespace.h>

// 줄 끝 공백 시험이다(Docs/Design/UiToolkit 49.3절 UO2a). 공백 집합은 ICU u_isWhitespace(UE
// FText::IsWhitespace)와 같고, 줄 끝에 이어진 공백은 맞춤 판정에서 빠져 폭 밖으로 걸친다(UE
// FBreakCandidate::TrimmedWidth — TextLayout.cpp 623행). 줄 폭은 공백까지 모두 든 그리기 폭, 정렬
// 폭은 soft line만 끝 공백을 뺀 폭(UE JustificationWidth — 766–773행), 원하는 크기는 줄바꿈 폭보다
// 넓을 때 "끝 공백을 뺀 폭 + 첫 끝 공백"이다(UE WrappedWidth). 걸친 공백은 BiDi 수준을 문단
// 수준으로 되돌린다(UAX #9 L1).

namespace rocks::text {

namespace text_layout_wrap_file {

constexpr float Advance = 10.0f;
constexpr float LineHeight = 12.0f;
// 두 글자 폭이다.
constexpr float TwoClusters = 2 * Advance;
constexpr uint8 RightToLeftLevel = 1;
// 세 글자 반 폭이다(정렬 — 보이는 "AB" 20이 남기는 자리 15).
constexpr float AlignWrap = 3.5f * Advance;
// 다섯 글자 폭이다(마지막 줄 "AB  " 40이 남기는 자리 10).
constexpr float LastLineWrap = 5 * Advance;

// text의 byte마다 클러스터 하나(폭 Advance)를 만든다. 공백은 whitespace이고 그 뒤가 줄바꿈 기회다.
// markWhitespace가 거짓이면 공백 표시를 빼서 걸치지 않는 옛 동작과 비교한다.
bool BuildClusters(StringView value, bool markWhitespace, Array<TextCluster>& out) noexcept {
    out.Clear();
    for (usize index = 0; index < value.ByteCount(); ++index) {
        const bool space = value.Data()[index] == ' ';
        const bool nextIsLetter = index + 1 < value.ByteCount() && value.Data()[index + 1] != ' ';
        TextCluster cluster;
        cluster.byteEnd = index + 1;
        cluster.advance = Advance;
        cluster.breakAfter = space && nextIsLetter;
        cluster.whitespace = space && markWhitespace;
        if (!out.TryPushBack(cluster)) {
            return false;
        }
    }

    return true;
}

TEST(TextLayout_WhitespaceMatchesIcuIsWhitespace) {
    constexpr char32_t Spaces[] = {0x0009, 0x000A, 0x000D, 0x001C, 0x001F, 0x0020, 0x1680, 0x2000,
                                   0x2006, 0x2008, 0x200A, 0x2028, 0x2029, 0x205F, 0x3000};
    // 줄을 묶는 공백(U+00A0·U+2007·U+202F), 폭 없는 공백(U+200B — Cf), 다음 줄(U+0085)은 아니다.
    constexpr char32_t NotSpaces[] = {0x0008, 0x000E, 0x0041, 0x0085, 0x00A0,
                                      0x2007, 0x200B, 0x202F, 0xFEFF};
    bool spaces = true;
    for (const char32_t codePoint : Spaces) {
        spaces = spaces && IsWhitespace(codePoint);
    }

    bool others = true;
    for (const char32_t codePoint : NotSpaces) {
        others = others && !IsWhitespace(codePoint);
    }

    CHECK(spaces);
    CHECK(others);
    // 클러스터는 모두 공백이어야 한다(결합 문자가 붙은 공백·빈 범위는 아니다).
    constexpr StringView Ideographic = "\xE3\x80\x80";
    constexpr StringView SpaceWithAccent = " \xCC\x81";
    CHECK(IsWhitespaceCluster(Ideographic, 0, Ideographic.ByteCount()));
    CHECK(!IsWhitespaceCluster(SpaceWithAccent, 0, SpaceWithAccent.ByteCount()));
    CHECK(!IsWhitespaceCluster(" ", 0, 0));
    CHECK(!IsWhitespaceCluster(" ", 0, 2));
}

// 줄 끝 공백은 폭을 넘어도 걸치고 그 뒤에서 나눈다. soft line의 그리기 폭은 공백까지, 정렬 폭은
// 공백을 뺀 폭이고 걸친 공백 수를 남긴다. 원하는 크기는 내용 + 첫 공백, 그리기 폭은 공백 모두다.
// 공백 표시가 없으면 공백이 맞춤에 들어가 단어 안에서 강제로 나뉜다.
TEST(TextLayout_TrailingWhitespaceHangsPastTheWrapWidth) {
    SystemAllocator allocator;
    Array<TextCluster> clusters(allocator);
    TextLayoutModel layout(allocator);

    REQUIRE(BuildClusters("AB   CD", true, clusters));
    REQUIRE(layout.Layout(clusters.View(), TwoClusters, LineHeight, TextAlignment::Left, false));
    Span<const TextLine> lines = layout.Lines();
    REQUIRE(lines.Size() == 2);
    CHECK(lines[0].byteBegin == 0 && lines[1].byteBegin == 5);
    CHECK(lines[0].width == 5 * Advance && lines[0].justifyWidth == TwoClusters);
    CHECK(lines[0].hangingCount == 3);
    CHECK(lines[1].width == TwoClusters && lines[1].justifyWidth == TwoClusters);
    CHECK(lines[1].hangingCount == 0);
    CHECK(layout.DesiredSize().x == TwoClusters + Advance);
    CHECK(layout.DrawWidth() == 5 * Advance);

    REQUIRE(BuildClusters("AB   CD", false, clusters));
    REQUIRE(layout.Layout(clusters.View(), TwoClusters, LineHeight, TextAlignment::Left, false));
    lines = layout.Lines();
    REQUIRE(lines.Size() > 2);
    CHECK(lines[1].byteBegin == 2);
}

// 오른쪽·가운데 정렬은 보이는 부분(정렬 폭)으로 하고 걸친 공백은 오른쪽 밖에 둔다(UE LTR
// JustificationWidth). 마지막 줄의 끝 공백은 명시한 글자라 정렬 폭에 든다.
TEST(TextLayout_AlignmentIgnoresWhitespaceHangingOffSoftLines) {
    SystemAllocator allocator;
    Array<TextCluster> clusters(allocator);
    TextLayoutModel layout(allocator);
    REQUIRE(BuildClusters("AB   CD", true, clusters));

    REQUIRE(layout.Layout(clusters.View(), AlignWrap, LineHeight, TextAlignment::Right, false));
    REQUIRE(layout.Lines().Size() == 2);
    CHECK(layout.Lines()[0].x == AlignWrap - TwoClusters);
    CHECK(layout.Lines()[1].x == AlignWrap - TwoClusters);

    REQUIRE(layout.Layout(clusters.View(), AlignWrap, LineHeight, TextAlignment::Center, false));
    CHECK(layout.Lines()[0].x == (AlignWrap - TwoClusters) * 0.5f);

    REQUIRE(BuildClusters("AB  ", true, clusters));
    REQUIRE(layout.Layout(clusters.View(), LastLineWrap, LineHeight, TextAlignment::Right, false));
    REQUIRE(layout.Lines().Size() == 1);
    CHECK(layout.Lines()[0].justifyWidth == 4 * Advance);
    CHECK(layout.Lines()[0].x == LastLineWrap - 4 * Advance);
}

// RTL 문단의 soft line은 걸친 공백이 시각 왼쪽이라 그만큼 밖으로 민다: 왼쪽·오른쪽 정렬 모두 글자가
// 0–20에 놓이고 공백은 0 왼쪽이다(UE는 RTL 오른쪽 정렬에 전체 폭, 왼쪽 정렬에 공백 보정).
TEST(TextLayout_RightToLeftSoftLinePushesHangingWhitespaceOut) {
    SystemAllocator allocator;
    Array<TextCluster> clusters(allocator);
    TextLayoutModel layout(allocator);
    REQUIRE(BuildClusters("ab  cd", true, clusters));
    for (TextCluster& cluster : clusters) {
        cluster.bidiLevel = RightToLeftLevel;
    }

    constexpr TextAlignment Alignments[] = {TextAlignment::Left, TextAlignment::Right};
    for (const TextAlignment alignment : Alignments) {
        REQUIRE(layout.Layout(clusters.View(), TwoClusters, LineHeight, alignment, true));
        const Span<const TextLine> lines = layout.Lines();
        REQUIRE(lines.Size() == 2);
        CHECK(lines[0].hangingCount == 2);
        const Span<const VisualCluster> visuals = layout.VisualClusters();
        // 시각 순서: 공백 둘, b, a.
        REQUIRE(lines[0].visualCount == 4);
        CHECK(visuals[2].logicalIndex == 1 && visuals[2].x == 0);
        CHECK(visuals[3].logicalIndex == 0 && visuals[3].x == Advance);
        CHECK(visuals[0].x < 0 && visuals[1].x < 0);
    }

    // 가운데 정렬은 보이는 글자를 정확히 가운데에 둔다: 폭 35에 정렬 폭 20이면 b가 7.5, a가
    // 17.5다(UE는 시각 앞의 걸친 공백만큼 오른쪽으로 치우친다 — 20.12절 의도한 차이).
    REQUIRE(layout.Layout(clusters.View(), AlignWrap, LineHeight, TextAlignment::Center, true));
    REQUIRE(layout.Lines().Size() == 2 && layout.Lines()[0].visualCount == 4);
    CHECK(layout.Lines()[0].justifyWidth == 2 * Advance);
    const Span<const VisualCluster> centered = layout.VisualClusters();
    CHECK(centered[2].logicalIndex == 1 && centered[2].x == (AlignWrap - 2 * Advance) * 0.5f);
    CHECK(centered[3].logicalIndex == 0 && centered[3].x == centered[2].x + Advance);
}

// 줄바꿈 폭이 없으면 걸침이 없다: 줄 폭·정렬 폭·원하는 크기 모두 공백까지다.
TEST(TextLayout_UnwrappedLineKeepsTrailingWhitespaceWidth) {
    SystemAllocator allocator;
    Array<TextCluster> clusters(allocator);
    TextLayoutModel layout(allocator);
    REQUIRE(BuildClusters("AB  ", true, clusters));
    REQUIRE(layout.Layout(clusters.View(), 0, LineHeight, TextAlignment::Left, false));
    REQUIRE(layout.Lines().Size() == 1);
    CHECK(layout.Lines()[0].width == 4 * Advance);
    CHECK(layout.Lines()[0].justifyWidth == 4 * Advance);
    CHECK(layout.Lines()[0].hangingCount == 0);
    CHECK(layout.DesiredSize().x == 4 * Advance && layout.DrawWidth() == 4 * Advance);
}

// 줄 높이 배율의 남는 공간: 기본은 기준선 아래, centersLines면 위아래에 반씩이다. 줄 높이와 문단
// 크기는 같고 caret도 줄 위에서 잰다.
TEST(TextLayout_CentersLinesSplitsTheExtraLineSpace) {
    SystemAllocator allocator;
    const TextCluster clusters[] = {{.byteEnd = 1, .advance = 10},
                                    {.byteEnd = 2, .hardBreak = true},
                                    {.byteEnd = 3, .advance = 10}};
    TextLayoutModel plain(allocator);
    TextLayoutModel centered(allocator);
    REQUIRE(plain.Layout(clusters, 0, 10, TextAlignment::Left, false, 0,
                         TextWrapPolicy::WordOrCluster, {.lineHeightScale = 1.5f}, 8));
    REQUIRE(centered.Layout(clusters, 0, 10, TextAlignment::Left, false, 0,
                            TextWrapPolicy::WordOrCluster,
                            {.lineHeightScale = 1.5f, .centersLines = true}, 8));
    REQUIRE(plain.Lines().Size() == 2 && centered.Lines().Size() == 2);
    CHECK(plain.Lines()[1].baseline == 8.0f);
    for (const TextLine& line : centered.Lines()) {
        CHECK(line.height == 15.0f);
        CHECK(line.baseline == 10.5f);
    }

    CHECK(centered.Lines()[1].y == 15.0f);
    CHECK(centered.DesiredSize() == plain.DesiredSize());
    // 배율이 1보다 작으면 위아래에서 똑같이 줄고, 마지막 줄을 늘리지 않으면 그 줄은 그대로다.
    REQUIRE(centered.Layout(
        clusters, 0, 10, TextAlignment::Left, false, 0, TextWrapPolicy::WordOrCluster,
        {.lineHeightScale = 0.5f, .scaleLastLine = false, .centersLines = true}, 8));
    CHECK(centered.Lines()[0].baseline == 5.5f);
    CHECK(centered.Lines()[1].baseline == 8.0f);
}

// 인라인 객체(칩·아이콘)는 늘어난 줄 안에 제 높이로 놓인다. 객체가 있는 줄도 객체만 있는 줄도 글만
// 있는 줄과 높이와 기준선이 같고, 줄보다 높은 객체만 줄을 넓힌다.
TEST(TextLayout_CentersLinesKeepsLinesWithObjectsEven) {
    SystemAllocator allocator;
    const auto place = [&](float half, TextLayoutModel& layout) noexcept {
        // 글자 가운데(기준선 위 3)에 맞춘 높이 half * 2의 객체다.
        const TextCluster object{.byteEnd = 0,
                                 .advance = 10,
                                 .hasMetrics = true,
                                 .ascent = 3 + half,
                                 .descent = half - 3};
        TextCluster clusters[] = {
            {.byteEnd = 1, .advance = 10},     {.byteEnd = 2, .hardBreak = true},
            {.byteEnd = 3, .advance = 10},     object,
            {.byteEnd = 5, .hardBreak = true}, object};
        clusters[3].byteEnd = 4;
        clusters[5].byteEnd = 6;
        return layout
            .Layout(clusters, 0, 10, TextAlignment::Left, false, 0, TextWrapPolicy::WordOrCluster,
                    {.lineHeightScale = 1.5f, .centersLines = true}, 8)
            .IsOk();
    };
    TextLayoutModel layout(allocator);
    REQUIRE(place(6, layout) && layout.Lines().Size() == 3);
    for (const TextLine& line : layout.Lines()) {
        CHECK(line.height == 15.0f);
        CHECK(line.baseline == 10.5f);
    }

    REQUIRE(place(20, layout) && layout.Lines().Size() == 3);
    CHECK(layout.Lines()[0].height == 15.0f);
    CHECK(layout.Lines()[1].height == 40.0f && layout.Lines()[2].height == 40.0f);
    CHECK(layout.Lines()[1].baseline == 23.0f);
}

// 줄 끝 공백은 문단 수준으로 돌아간다(UAX #9 L1): LTR 문단의 RTL 글자 둘과 RTL 수준 공백이면 글자만
// 뒤집히고 공백은 오른쪽 끝 LTR이다.
TEST(TextLayout_TrailingWhitespaceResetsToTheParagraphLevel) {
    SystemAllocator allocator;
    Array<TextCluster> clusters(allocator);
    TextLayoutModel layout(allocator);
    REQUIRE(BuildClusters("ab ", true, clusters));
    for (TextCluster& cluster : clusters) {
        cluster.bidiLevel = RightToLeftLevel;
    }

    REQUIRE(layout.Layout(clusters.View(), 0, LineHeight, TextAlignment::Left, false));
    const Span<const VisualCluster> visuals = layout.VisualClusters();
    REQUIRE(visuals.Size() == 3);
    CHECK(visuals[0].logicalIndex == 1 && visuals[1].logicalIndex == 0);
    CHECK(visuals[2].logicalIndex == 2 && !visuals[2].rightToLeft);
}

} // namespace text_layout_wrap_file

} // namespace rocks::text
