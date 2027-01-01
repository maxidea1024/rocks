#include "TextLibrariesTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <TextLayout/TextParagraphShaper.h>
#include <TextLayout/TextShaper.h>
#include <TextLayoutBackend/TextLayoutBackend.h>

namespace rocks::test {

namespace text_paragraph_shaping_tests_file {

// 글꼴이 섞인 문단 셰이핑 시험이다(Docs/Design/UiToolkit 27.6절 UW4r2): run별 글꼴 metrics,
// grapheme 안 run 경계 맞춤, 객체 클러스터·줄바꿈 기회, 글꼴 경계 양쪽의 HarfBuzz 문맥, 잘못된 run.

namespace {

constexpr const char* ParagraphRobotoPath =
    "Engine/Source/ThirdParty/TestFontRoboto/"
    "roboto-3-classic-v3.016/hinted/static/Roboto-Regular.ttf";
constexpr const char* ParagraphNanumPath =
    "Engine/Source/ThirdParty/TestFontNanumGothic/google-fonts-06bfe0d62a98/ofl/nanumgothic/"
    "NanumGothic-Regular.ttf";
constexpr const char* ParagraphNaskhPath =
    "Engine/Source/ThirdParty/TestFontNotoNaskhArabic/google-fonts-06bfe0d62a98/ofl/"
    "notonaskharabic/NotoNaskhArabic-wght.ttf";
// "سلام"(8 byte — 글자마다 2 byte)이다.
constexpr const char* ParagraphSalam = "\xD8\xB3\xD9\x84\xD8\xA7\xD9\x85";

struct ParagraphFixture {
    SystemAllocator allocator;
    UniquePtr<text::FontFaceCache> faces;
    // faces가 소유한다.
    text::TextBackend* backend = nullptr;
    UniquePtr<text::ResolvedCompositeFont> font;

    bool Create(const char* path) noexcept {
        if (!textlayouttest::EnsureTextLibraries()) {
            return false;
        }

        auto created = text::CreateTextBackend({.allocator = &allocator});
        if (!created) {
            return false;
        }

        auto cache = text::FontFaceCache::TryCreate(allocator, Move(created.Value()));
        if (!cache) {
            return false;
        }

        faces = Move(cache.Value());
        backend = &faces->Backend();
        return AddFont(path, font);
    }

    // 같은 cache에 조합 글꼴을 하나 더 만든다.
    bool AddFont(const char* path, UniquePtr<text::ResolvedCompositeFont>& out) noexcept {
        Array<uint8> bytes(allocator);
        if (!textlayouttest::ReadTestFile(path, bytes)) {
            return false;
        }

        auto data =
            text::FontFaceData::TryCreate(allocator, Span<const uint8>(bytes.Data(), bytes.Size()));
        if (!data) {
            return false;
        }

        const text::CompositeTypefaceEntry entry[] = {
            {.name = "Regular", .face = {.data = Move(data.Value())}}};
        auto made =
            text::ResolvedCompositeFont::TryCreate(allocator, *faces, {.defaultTypeface = entry});
        if (!made) {
            return false;
        }

        out = Move(made.Value());
        return true;
    }

    Result<void> Shape(StringView utf8, Span<const text::ParagraphRun> runs,
                       text::ShapedParagraph& out) noexcept {
        return text::ShapeParagraphRuns(*backend, *font, utf8, runs,
                                        {.defaultTypeface = "Regular", .defaultSize = 10}, out);
    }
};

float ParagraphAdvance(const text::ShapedParagraph& shaped) noexcept {
    float total = 0;
    for (const text::TextCluster& cluster : shaped.clusters) {
        total += cluster.advance;
    }

    return total;
}

} // namespace

// run마다 그 글꼴 metrics를 클러스터에 싣는다(ascent = ascender, descent = lineHeight − ascender).
// 같은 글꼴 한 run이면 문단 값과 같다.
TEST(TextLayoutBackend_ParagraphRunsCarryRunFontMetrics) {
    ParagraphFixture fixture;
    REQUIRE(fixture.Create(ParagraphRobotoPath));
    const text::ParagraphRun runs[] = {{.byteEnd = 5, .typeface = "Regular", .size = 10},
                                       {.byteEnd = 11, .typeface = "Regular", .size = 20}};
    text::ShapedParagraph shaped(fixture.allocator);
    REQUIRE(fixture.Shape("Hello world", runs, shaped));
    REQUIRE(shaped.clusters.Size() == 11 && shaped.clusterRuns.Size() == 11);
    REQUIRE(shaped.runMetrics.Size() == 2);
    const text::FontMetrics& small = shaped.runMetrics[0];
    const text::FontMetrics& large = shaped.runMetrics[1];
    CHECK(large.ascender > small.ascender && large.lineHeight > small.lineHeight);
    CHECK(shaped.clusterRuns[4] == 0 && shaped.clusterRuns[5] == 1);
    CHECK(shaped.clusters[0].hasMetrics && shaped.clusters[0].ascent == small.ascender);
    CHECK(shaped.clusters[0].descent == small.lineHeight - small.ascender);
    CHECK(shaped.clusters[10].ascent == large.ascender);
    // 문단 값은 기본 글꼴(Regular 10)이다.
    CHECK(shaped.paragraph.ascender == small.ascender);
    // 큰 글꼴 글자가 더 넓다.
    CHECK(shaped.clusters[6].advance > shaped.clusters[1].advance);
    // 글리프는 클러스터 순이고 run 번호를 안다.
    for (usize i = 1; i < shaped.glyphs.Size(); ++i) {
        CHECK(shaped.glyphs[i - 1].cluster <= shaped.glyphs[i].cluster);
    }

    CHECK(shaped.glyphs[shaped.glyphs.Size() - 1].run == 1);
}

// run 경계가 grapheme 안("e" + U+0301)이면 그 grapheme 시작으로 옮긴다 — 결합 글자를 나누지 않는다.
TEST(TextLayoutBackend_ParagraphRunBoundaryInsideGraphemeMovesToItsStart) {
    ParagraphFixture fixture;
    REQUIRE(fixture.Create(ParagraphRobotoPath));
    const text::ParagraphRun runs[] = {{.byteEnd = 1, .typeface = "Regular", .size = 10},
                                       {.byteEnd = 4, .typeface = "Regular", .size = 20}};
    text::ShapedParagraph shaped(fixture.allocator);
    REQUIRE(fixture.Shape("e\xCC\x81x", runs, shaped));
    REQUIRE(shaped.clusters.Size() == 2);
    CHECK(shaped.clusters[0].byteEnd == 3 && shaped.clusterRuns[0] == 0);
    CHECK(shaped.clusterRuns[1] == 1);
}

// 객체는 U+FFFC 한 클러스터(글리프 없음, run 값)이고 앞뒤가 줄바꿈 기회다. 뒤따르는 결합 문자는
// 독립 클러스터다.
TEST(TextLayoutBackend_ParagraphObjectRunIsOneBreakableCluster) {
    ParagraphFixture fixture;
    REQUIRE(fixture.Create(ParagraphRobotoPath));
    // "a" + U+FFFC + U+0301 + "b".
    const text::ParagraphRun runs[] = {
        {.byteEnd = 1, .typeface = "Regular", .size = 10},
        {.byteEnd = 4, .object = true, .objectAdvance = 12, .objectAscent = 10, .objectDescent = 2},
        {.byteEnd = 7, .typeface = "Regular", .size = 10}};
    text::ShapedParagraph shaped(fixture.allocator);
    REQUIRE(fixture.Shape("a\xEF\xBF\xBC\xCC\x81"
                          "b",
                          runs, shaped));
    REQUIRE(shaped.clusters.Size() == 4);
    const text::TextCluster& object = shaped.clusters[1];
    CHECK(object.byteEnd == 4 && object.advance == 12 && object.ascent == 10 &&
          object.descent == 2);
    CHECK(shaped.clusters[0].breakAfter && object.breakAfter);
    CHECK(shaped.clusters[2].byteEnd == 6 && shaped.clusterRuns[2] == 2);
    for (const text::ParagraphGlyph& glyph : shaped.glyphs) {
        CHECK(glyph.cluster != 1);
    }
}

// 글꼴 경계 양쪽은 문단 문맥으로 셰이핑한다 — 같은 글꼴 두 run으로 나눠도 아랍어 연결형(글리프)이
// 한 run과 같다.
TEST(TextLayoutBackend_ParagraphRunsShapeWithParagraphContext) {
    ParagraphFixture fixture;
    REQUIRE(fixture.Create(ParagraphNaskhPath));
    const text::ParagraphRun whole[] = {{.byteEnd = 8, .typeface = "Regular", .size = 20}};
    // س 뒤(2 byte)에서 나눈다 — 문맥이 없으면 س가 홀로형이 된다. (ل·ا 사이는 lam-alef 합자라 한
    // run 안에서만 된다 — 문맥은 연결형만 돕는다, UE도 같다.)
    const text::ParagraphRun split[] = {{.byteEnd = 2, .typeface = "Regular", .size = 20},
                                        {.byteEnd = 8, .typeface = "Regular", .size = 20}};
    text::ShapedParagraph one(fixture.allocator);
    text::ShapedParagraph two(fixture.allocator);
    REQUIRE(fixture.Shape(ParagraphSalam, whole, one));
    REQUIRE(fixture.Shape(ParagraphSalam, split, two));
    REQUIRE(one.glyphs.Size() == two.glyphs.Size());
    for (usize i = 0; i < one.glyphs.Size(); ++i) {
        CHECK(one.glyphs[i].glyph.glyphIndex == two.glyphs[i].glyph.glyphIndex);
    }

    CHECK(math::Abs(ParagraphAdvance(one) - ParagraphAdvance(two)) < 0.01f);
    CHECK(one.clusters[0].bidiLevel == 1);
}

// run마다 다른 조합 글꼴을 쓴다(Docs/Design/UiToolkit 53.21.5절 18항). 글리프와 줄 metric이 그
// 글꼴의 것이고, 글꼴을 정하지 않은 run은 문단의 글꼴이다.
TEST(TextLayoutBackend_ParagraphRunsUseTheirOwnCompositeFont) {
    ParagraphFixture fixture;
    REQUIRE(fixture.Create(ParagraphRobotoPath));
    UniquePtr<text::ResolvedCompositeFont> nanum;
    REQUIRE(fixture.AddFont(ParagraphNanumPath, nanum));
    const text::ParagraphRun runs[] = {
        {.byteEnd = 1, .typeface = "Regular", .size = 200},
        {.byteEnd = 2, .typeface = "Regular", .size = 200, .font = nanum.Get()}};
    text::ShapedParagraph shaped(fixture.allocator);
    REQUIRE(fixture.Shape("AA", runs, shaped));
    REQUIRE(shaped.glyphs.Size() == 2 && shaped.runMetrics.Size() == 2);
    const auto roboto = fixture.font->Select('A', "Regular", text::FontFallback::None);
    const auto korean = nanum->Select('A', "Regular", text::FontFallback::None);
    CHECK(roboto.face != korean.face);
    CHECK(shaped.glyphs[0].glyph.face == roboto.face);
    CHECK(shaped.glyphs[0].glyph.glyphIndex == roboto.glyphIndex);
    CHECK(shaped.glyphs[1].glyph.face == korean.face);
    CHECK(shaped.glyphs[1].glyph.glyphIndex == korean.glyphIndex);
    auto metrics = nanum->LineMetrics("Regular", 200, 1);
    REQUIRE(metrics);
    CHECK(shaped.runMetrics[1].ascender == metrics.Value().ascender);
    CHECK(shaped.clusters[1].ascent == metrics.Value().ascender);
    CHECK(shaped.runMetrics[0].ascender != shaped.runMetrics[1].ascender);
}

// 다른 cache의 글꼴은 받지 않는다. 객체 run은 글꼴을 보지 않는다.
TEST(TextLayoutBackend_ParagraphRunsRejectFontsOfAnotherCache) {
    ParagraphFixture fixture;
    ParagraphFixture other;
    REQUIRE(fixture.Create(ParagraphRobotoPath));
    REQUIRE(other.Create(ParagraphRobotoPath));
    text::ShapedParagraph shaped(fixture.allocator);
    const text::ParagraphRun foreign[] = {
        {.byteEnd = 1, .typeface = "Regular", .size = 20, .font = other.font.Get()}};
    CHECK(fixture.Shape("A", foreign, shaped).Error() == ErrorCode::InvalidArgument);
    const text::ParagraphRun object[] = {
        {.byteEnd = 3, .object = true, .objectAdvance = 4, .font = other.font.Get()}};
    CHECK(static_cast<bool>(fixture.Shape("\xEF\xBF\xBC", object, shaped)));
}

// 잘못된 run: 원문을 덮지 않음, 크기 0, U+FFFC가 아닌 객체.
TEST(TextLayoutBackend_ParagraphRunsRejectBadRuns) {
    ParagraphFixture fixture;
    REQUIRE(fixture.Create(ParagraphRobotoPath));
    text::ShapedParagraph shaped(fixture.allocator);
    const text::ParagraphRun shortRuns[] = {{.byteEnd = 2, .typeface = "Regular", .size = 10}};
    CHECK(fixture.Shape("abc", shortRuns, shaped).Error() == ErrorCode::InvalidArgument);
    const text::ParagraphRun zero[] = {{.byteEnd = 3, .typeface = "Regular", .size = 0}};
    CHECK(fixture.Shape("abc", zero, shaped).Error() == ErrorCode::InvalidArgument);
    const text::ParagraphRun pulled[] = {
        {.byteEnd = 3, .typeface = "Regular", .size = 10, .spaceBefore = -1}};
    CHECK(fixture.Shape("abc", pulled, shaped).Error() == ErrorCode::InvalidArgument);
    const text::ParagraphRun notObject[] = {{.byteEnd = 3, .object = true, .objectAdvance = 4}};
    CHECK(fixture.Shape("abc", notObject, shaped).Error() == ErrorCode::InvalidArgument);
    // 빈 문단은 클러스터 없이 문단 값만이다.
    REQUIRE(fixture.Shape("", {}, shaped));
    CHECK(shaped.clusters.IsEmpty() && shaped.paragraph.lineHeight > 0);
}

// run의 앞뒤에 비운 폭은 양 끝 클러스터에 든다. 앞의 것은 글리프를 민다. RTL 글자는 앞이
// 오른쪽이다.
TEST(TextLayoutBackend_ParagraphRunsKeepTheirSpace) {
    ParagraphFixture fixture;
    REQUIRE(fixture.Create(ParagraphRobotoPath));
    const text::ParagraphRun plain[] = {{.byteEnd = 1, .typeface = "Regular", .size = 10},
                                        {.byteEnd = 3, .typeface = "Regular", .size = 10},
                                        {.byteEnd = 4, .typeface = "Regular", .size = 10}};
    text::ParagraphRun spaced[] = {plain[0], plain[1], plain[2]};
    spaced[1].spaceBefore = 3;
    spaced[1].spaceAfter = 5;
    text::ShapedParagraph before(fixture.allocator);
    text::ShapedParagraph after(fixture.allocator);
    REQUIRE(fixture.Shape("abcd", plain, before) && fixture.Shape("abcd", spaced, after));
    REQUIRE(after.clusters.Size() == 4 && after.glyphs.Size() == 4);
    CHECK(after.clusters[0].advance == before.clusters[0].advance);
    CHECK(math::Abs(after.clusters[1].advance - before.clusters[1].advance - 3) < 0.01f);
    CHECK(after.clusters[1].spaceLeft == 3 && after.clusters[1].spaceRight == 0);
    CHECK(after.glyphs[1].penX == before.glyphs[1].penX + 3);
    CHECK(math::Abs(after.clusters[2].advance - before.clusters[2].advance - 5) < 0.01f);
    CHECK(after.clusters[2].spaceRight == 5 && after.glyphs[2].penX == before.glyphs[2].penX);
    CHECK(after.clusters[3].advance == before.clusters[3].advance);

    ParagraphFixture arabic;
    REQUIRE(arabic.Create(ParagraphNaskhPath));
    const text::ParagraphRun word[] = {
        {.byteEnd = 8, .typeface = "Regular", .size = 10, .spaceBefore = 3, .spaceAfter = 5}};
    REQUIRE(arabic.Shape(ParagraphSalam, word, after));
    REQUIRE(after.clusters.Size() == 4);
    CHECK(after.clusters[0].spaceRight == 3 && after.clusters[0].spaceLeft == 0);
    CHECK(after.clusters[3].spaceLeft == 5 && after.clusters[3].spaceRight == 0);
}

// RTL 문단(Auto — 첫 강한 문자가 아랍 문자) 안의 LTR 굵은 run: 문단 방향은 RTL이고, 배치하면 첫
// 아랍 단어가 오른쪽, LTR run이 그 왼쪽이다(27.6절). 라틴으로 시작하면 LTR, 옵션 RTL은 RTL이다.
TEST(TextLayoutBackend_ParagraphRunsReportParagraphDirection) {
    ParagraphFixture fixture;
    REQUIRE(fixture.Create(ParagraphNaskhPath));
    // "سلام ab سلام" — 아랍 8 byte + 공백 + "ab"(굵게 크게) + 공백 + 아랍 8 byte.
    String text(fixture.allocator);
    REQUIRE(text.TryAppend(ParagraphSalam));
    REQUIRE(text.TryAppend(" ab "));
    REQUIRE(text.TryAppend(ParagraphSalam));
    const text::ParagraphRun runs[] = {{.byteEnd = 9, .typeface = "Regular", .size = 10},
                                       {.byteEnd = 11, .typeface = "Regular", .size = 20},
                                       {.byteEnd = 20, .typeface = "Regular", .size = 10}};
    text::ShapedParagraph shaped(fixture.allocator);
    REQUIRE(fixture.Shape(text.View(), runs, shaped));
    CHECK(shaped.rightToLeft);
    REQUIRE(!shaped.clusters.IsEmpty());
    usize latin = MaxSize;
    usize start = 0;
    for (usize i = 0; i < shaped.clusters.Size(); ++i) {
        if (start == 9) {
            latin = i;
        }

        start = shaped.clusters[i].byteEnd;
    }

    REQUIRE(latin != MaxSize);
    // RTL 문단 안의 LTR run은 수준 2다(UAX #9).
    CHECK(shaped.clusters[0].bidiLevel == 1 && shaped.clusters[latin].bidiLevel == 2);
    text::TextLayoutModel layout(fixture.allocator);
    REQUIRE(layout.Layout(shaped.clusters.View(), 0, shaped.paragraph.lineHeight,
                          text::TextAlignment::Left, shaped.rightToLeft));
    float firstX = -1;
    float latinX = -1;
    for (const text::VisualCluster& visual : layout.VisualClusters()) {
        if (visual.logicalIndex == 0) {
            firstX = visual.x;
        }

        if (visual.logicalIndex == latin) {
            latinX = visual.x;
        }
    }

    CHECK(firstX > latinX && latinX >= 0);

    const text::ParagraphRun latinRuns[] = {{.byteEnd = 2, .typeface = "Regular", .size = 10}};
    REQUIRE(fixture.Shape("ab", latinRuns, shaped));
    CHECK(!shaped.rightToLeft);
    REQUIRE(text::ShapeParagraphRuns(*fixture.backend, *fixture.font, "ab", latinRuns,
                                     {.direction = text::TextBaseDirection::RightToLeft,
                                      .defaultTypeface = "Regular",
                                      .defaultSize = 10},
                                     shaped));
    CHECK(shaped.rightToLeft);
}

// CRLF는 한 클러스터이고 강제 줄바꿈이다(Rocks 텍스트 규칙 — 27.1절).
TEST(TextLayoutBackend_ParagraphRunsKeepCrLfTogether) {
    ParagraphFixture fixture;
    REQUIRE(fixture.Create(ParagraphRobotoPath));
    const text::ParagraphRun runs[] = {{.byteEnd = 4, .typeface = "Regular", .size = 10}};
    text::ShapedParagraph shaped(fixture.allocator);
    REQUIRE(fixture.Shape("a\r\nb", runs, shaped));
    REQUIRE(shaped.clusters.Size() == 3);
    CHECK(shaped.clusters[1].byteEnd == 3 && shaped.clusters[1].hardBreak);
}

// 문단 셰이퍼도 한글 줄바꿈 방식을 따른다(UiToolkit 20장): 기본은 단어 단위라 공백 뒤 클러스터만
// 나눌 수 있고, 음절 단위면 한글 클러스터마다 나눌 수 있다. run 경계는 관계없다.
TEST(TextLayoutBackend_ParagraphRunsFollowTheHangulWrapping) {
    ParagraphFixture fixture;
    REQUIRE(fixture.Create(ParagraphRobotoPath));
    // 클러스터: 한·국·공백·바·꿈이다. 둘째 단어 가운데서 run이 바뀐다.
    constexpr StringView Text = "한국 바꿈";
    const text::ParagraphRun runs[] = {{.byteEnd = 10, .typeface = "Regular", .size = 10},
                                       {.byteEnd = 13, .typeface = "Regular", .size = 20}};
    text::ShapedParagraph shaped(fixture.allocator);
    REQUIRE(fixture.Shape(Text, runs, shaped));
    REQUIRE(shaped.clusters.Size() == 5);
    CHECK(!shaped.clusters[0].breakAfter && !shaped.clusters[1].breakAfter);
    CHECK(shaped.clusters[2].breakAfter && !shaped.clusters[3].breakAfter);

    REQUIRE(text::ShapeParagraphRuns(*fixture.backend, *fixture.font, Text, runs,
                                     {.defaultTypeface = "Regular",
                                      .defaultSize = 10,
                                      .hangulWrapping = text::HangulWrapping::Syllable},
                                     shaped));
    REQUIRE(shaped.clusters.Size() == 5);
    CHECK(shaped.clusters[0].breakAfter && !shaped.clusters[1].breakAfter);
    CHECK(shaped.clusters[2].breakAfter && shaped.clusters[3].breakAfter);
}

} // namespace text_paragraph_shaping_tests_file
} // namespace rocks::test
