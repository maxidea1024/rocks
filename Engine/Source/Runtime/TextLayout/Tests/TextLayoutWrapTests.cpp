#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <TextLayout/TextLayoutModel.h>
#include <TextLayout/Whitespace.h>

// 줄 끝 공백 시험이다(Docs/Design/UiToolkit 49.3절 UO2a). 공백 집합은 ICU u_isWhitespace(UE
// FText::IsWhitespace)와 같고, 줄 끝에 이어진 공백은 맞춤 판정에서 빠져 폭 밖으로 걸치며(UE
// FBreakCandidate::TrimmedWidth — TextLayout.cpp 623행), 줄 폭은 내용 + 첫 줄 끝
// 공백이다(753–757행). 걸친 공백은 BiDi 수준을 문단 수준으로 되돌린다(UAX #9 L1).

namespace rocks::text {

namespace text_layout_wrap_file {

constexpr float Advance = 10.0f;
constexpr float LineHeight = 12.0f;
// 두 글자 폭이다.
constexpr float TwoClusters = 2 * Advance;
constexpr uint8 RightToLeftLevel = 1;
// 세 글자 반 폭이다(오른쪽 정렬 — "AB" + 첫 공백 30이 남는 자리 5를 남긴다).
constexpr float RightWrap = 3.5f * Advance;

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

// 줄 끝 공백은 폭을 넘어도 걸치고 그 뒤에서 나눈다. 줄 폭은 내용 + 첫 공백, contentWidth는
// 내용이다. 공백 표시가 없으면 공백이 맞춤에 들어가 단어 안에서 강제로 나뉜다.
TEST(TextLayout_TrailingWhitespaceHangsPastTheWrapWidth) {
    SystemAllocator allocator;
    Array<TextCluster> clusters(allocator);
    TextLayoutModel layout(allocator);

    REQUIRE(BuildClusters("AB   CD", true, clusters));
    REQUIRE(layout.Layout(clusters.View(), TwoClusters, LineHeight, TextAlignment::Left, false));
    Span<const TextLine> lines = layout.Lines();
    REQUIRE(lines.Size() == 2);
    CHECK(lines[0].byteBegin == 0 && lines[1].byteBegin == 5);
    CHECK(lines[0].width == TwoClusters + Advance);
    CHECK(lines[0].contentWidth == TwoClusters);
    CHECK(lines[1].width == TwoClusters && lines[1].contentWidth == TwoClusters);

    REQUIRE(BuildClusters("AB   CD", false, clusters));
    REQUIRE(layout.Layout(clusters.View(), TwoClusters, LineHeight, TextAlignment::Left, false));
    lines = layout.Lines();
    REQUIRE(lines.Size() > 2);
    CHECK(lines[1].byteBegin == 2);

    // 오른쪽 정렬은 걸친 공백 가운데 첫 공백만 줄 폭에 넣는다(UE와 같다).
    REQUIRE(BuildClusters("AB   CD", true, clusters));
    REQUIRE(layout.Layout(clusters.View(), RightWrap, LineHeight, TextAlignment::Right, false));
    CHECK(layout.Lines()[0].x == RightWrap - (TwoClusters + Advance));
}

// 줄바꿈 폭이 없으면 줄 폭은 공백까지 모두이고 contentWidth만 공백을 뺀다(넘침 판정용).
TEST(TextLayout_UnwrappedLineKeepsTrailingWhitespaceWidth) {
    SystemAllocator allocator;
    Array<TextCluster> clusters(allocator);
    TextLayoutModel layout(allocator);
    REQUIRE(BuildClusters("AB  ", true, clusters));
    REQUIRE(layout.Layout(clusters.View(), 0, LineHeight, TextAlignment::Left, false));
    REQUIRE(layout.Lines().Size() == 1);
    CHECK(layout.Lines()[0].width == 4 * Advance);
    CHECK(layout.Lines()[0].contentWidth == TwoClusters);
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
