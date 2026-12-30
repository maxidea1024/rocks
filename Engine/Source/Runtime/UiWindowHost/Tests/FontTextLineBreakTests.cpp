#include "../../TextLayoutBackend/Tests/TextLibrariesTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <TextLayout/CompositeFont.h>
#include <TextLayout/FontFaceData.h>
#include <TextLayout/TextLayoutModel.h>
#include <TextLayoutBackend/TextLayoutBackend.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWindowHost/Text/FontText.h>

// FontText 줄바꿈 위치 장면이다(Docs/Design/UiToolkit 49.3절 UO2a — UV5). 실제 ICU·조합 글꼴(기본
// Roboto, 보조 NanumGothic 한글·가나, NotoNaskhArabic 아랍)로 셰이핑하고 레이블 자동 줄바꿈의 줄
// 시작 byte를 본다. 폭은 같은 글꼴로 잰 앞부분 폭 + 1 px이라 글리프 폭이 바뀌어도 장면 뜻이 같다.
// 기대값은 ICU 79 줄 규칙(UAX #14)에 근거한다.

namespace rocks::ui {

namespace font_text_line_break_file {

constexpr const char* RobotoPath = "Engine/Source/ThirdParty/TestFontRoboto/"
                                   "roboto-3-classic-v3.016/hinted/static/Roboto-Regular.ttf";
constexpr const char* NanumPath =
    "Engine/Source/ThirdParty/TestFontNanumGothic/"
    "google-fonts-06bfe0d62a98/ofl/nanumgothic/NanumGothic-Regular.ttf";
constexpr const char* NaskhPath =
    "Engine/Source/ThirdParty/TestFontNotoNaskhArabic/google-fonts-06bfe0d62a98/ofl/"
    "notonaskharabic/NotoNaskhArabic-wght.ttf";
// 24 pt는 96 DPI 32 px다.
constexpr float LabelSize = 24.0f;
// 앞부분 폭에 더하는 여유다(경계 너머 글자의 커닝 차이를 덮는다 — 한 글자보다 훨씬 좁다).
constexpr float WidthSlack = 1.0f;
// 앞부분 폭을 잴 때 줄을 나누지 않을 만큼 넓은 폭이다.
constexpr float MeasureWidth = 100000.0f;

// 한글 음절·가나 구간(NanumGothic — KS X 1001에 가나가 있다)과 아랍 구간(NotoNaskhArabic)이다.
constexpr text::CodePointRange CjkRanges[] = {
    {0x1100, 0x11FF}, {0x3040, 0x30FF}, {0x3130, 0x318F}, {0xAC00, 0xD7A3}};
constexpr text::CodePointRange ArabicRanges[] = {{0x0600, 0x06FF}};

struct Fixture {
    SystemAllocator allocator;
    NullUiRenderer renderer{allocator};
    FontText font{allocator, renderer};

    static bool ReadFace(Allocator& allocator, const char* path,
                         SharedPtr<const text::FontFaceData>& out) noexcept {
        Array<uint8> bytes(allocator);
        if (!textlayouttest::ReadTestFile(path, bytes)) {
            return false;
        }

        auto data =
            text::FontFaceData::TryCreate(allocator, Span<const uint8>(bytes.Data(), bytes.Size()));
        if (!data) {
            return false;
        }

        out = Move(data.Value());
        return true;
    }

    bool Initialize() noexcept {
        if (!textlayouttest::EnsureTextLibraries()) {
            return false;
        }

        auto backend = text::CreateTextBackend({.allocator = &allocator});
        SharedPtr<const text::FontFaceData> roboto;
        SharedPtr<const text::FontFaceData> nanum;
        SharedPtr<const text::FontFaceData> naskh;
        if (!backend || !ReadFace(allocator, RobotoPath, roboto) ||
            !ReadFace(allocator, NanumPath, nanum) || !ReadFace(allocator, NaskhPath, naskh)) {
            return false;
        }

        const text::CompositeTypefaceEntry regular[] = {
            {.name = "Regular", .face = {.data = Move(roboto)}}};
        const text::CompositeTypefaceEntry cjk[] = {
            {.name = "Regular", .face = {.data = Move(nanum)}}};
        const text::CompositeTypefaceEntry arabic[] = {
            {.name = "Regular", .face = {.data = Move(naskh)}}};
        const text::CompositeSubTypeface subTypefaces[] = {
            {.typeface = cjk, .ranges = CjkRanges}, {.typeface = arabic, .ranges = ArabicRanges}};
        return static_cast<bool>(font.Initialize(
            Move(backend.Value()), {.defaultTypeface = regular, .subTypefaces = subTypefaces}));
    }

    // value를 한 줄로 셰이핑한 폭이다(실패하면 음수).
    float Measure(StringView value) noexcept {
        TextLabel label(allocator);
        if (!font.SetText(label, value, FontStyle{.size = LabelSize}) ||
            !label.SetLayoutOptions(0, text::TextAlignment::Left, false) ||
            !label.ArrangeForWidth(MeasureWidth) || label.Layout().Lines().Size() != 1) {
            return -1.0f;
        }

        return label.Layout().Lines()[0].width;
    }

    // value를 width에서 자동 줄바꿈한다.
    bool Wrap(TextLabel& label, StringView value, float width,
              text::TextWrapPolicy policy = text::TextWrapPolicy::WordOrCluster) noexcept {
        return font.SetText(label, value, FontStyle{.size = LabelSize}) &&
               label.SetLayoutOptions(0, text::TextAlignment::Left, true, policy) &&
               label.ArrangeForWidth(width);
    }
};

// 줄 시작 byte가 expected와 같은지다.
bool LineStartsAre(const TextLabel& label, Span<const usize> expected) noexcept {
    const Span<const text::TextLine> lines = label.Layout().Lines();
    if (lines.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < lines.Size(); ++index) {
        if (lines[index].byteBegin != expected[index]) {
            return false;
        }
    }

    return true;
}

// 한국어: 기본은 단어 단위라 공백 뒤에서만 나누고(UE 기본), 음절 단위로 바꾸면 음절 사이에서도
// 나눈다(UAX #14 LB31). 방식을 바꾸면 셰이핑 세대가 오르고 같은 값은 그대로다. "한국어 " 10 byte,
// "줄바꿈 " 10 byte, "한국어 줄바" 16 byte다.
TEST(UiWindowHost_LineBreakKoreanFollowsTheHangulWrapping) {
    Fixture fixture;
    REQUIRE(fixture.Initialize());
    constexpr StringView Text = "한국어 줄바꿈 시험";
    const float word = fixture.Measure("한국어");
    const float prefix = fixture.Measure("한국어 줄바");
    REQUIRE(word > 0 && prefix > word);

    TextLabel label(fixture.allocator);
    REQUIRE(fixture.Wrap(label, Text, word + WidthSlack));
    constexpr usize ByWord[] = {0, 10, 20};
    CHECK(LineStartsAre(label, ByWord));

    constexpr StringView TwoWords = "한국어 줄바꿈";
    REQUIRE(fixture.Wrap(label, TwoWords, prefix + WidthSlack));
    constexpr usize SecondWord[] = {0, 10};
    CHECK(LineStartsAre(label, SecondWord));

    const uint64 generation = fixture.font.ShapingGeneration();
    fixture.font.SetHangulWrapping(text::HangulWrapping::Word);
    CHECK(fixture.font.ShapingGeneration() == generation);
    fixture.font.SetHangulWrapping(text::HangulWrapping::Syllable);
    CHECK(fixture.font.ShapingGeneration() == generation + 1);
    REQUIRE(fixture.Wrap(label, TwoWords, prefix + WidthSlack));
    constexpr usize BySyllable[] = {0, 16};
    CHECK(LineStartsAre(label, BySyllable));
}

// 폭보다 긴 한글 단어: Word 정책은 한 줄로 넘치고, WordOrCluster는 자소 단위로 나눈다(세 음절씩).
TEST(UiWindowHost_LineBreakLongHangulWordFollowsTheWrapPolicy) {
    Fixture fixture;
    REQUIRE(fixture.Initialize());
    constexpr StringView Text = "가나다라마바사";
    const float prefix = fixture.Measure("가나다");
    REQUIRE(prefix > 0);

    TextLabel label(fixture.allocator);
    REQUIRE(fixture.Wrap(label, Text, prefix + WidthSlack, text::TextWrapPolicy::Word));
    constexpr usize Overflow[] = {0};
    CHECK(LineStartsAre(label, Overflow));

    REQUIRE(fixture.Wrap(label, Text, prefix + WidthSlack));
    constexpr usize ByCluster[] = {0, 9, 18};
    CHECK(LineStartsAre(label, ByCluster));
}

// 영문: 공백 뒤에서만 나눈다("The quick " 10 byte).
TEST(UiWindowHost_LineBreakEnglishBreaksAfterSpaces) {
    Fixture fixture;
    REQUIRE(fixture.Initialize());
    const float prefix = fixture.Measure("The quick");
    REQUIRE(prefix > 0);

    TextLabel label(fixture.allocator);
    REQUIRE(fixture.Wrap(label, "The quick fox", prefix + WidthSlack));
    constexpr usize Expected[] = {0, 10};
    CHECK(LineStartsAre(label, Expected));
}

// 한국어·영문 혼합: 한글 단어와 영문 단어 모두 가운데서 나누지 않고 앞 공백 뒤로 넘긴다("Rocks "
// 6 byte, "엔진 " 7 byte). 음절 단위면 한글은 음절 사이에서 나눈다("Rocks 엔진" 12 byte).
TEST(UiWindowHost_LineBreakMixedKoreanEnglish) {
    Fixture fixture;
    REQUIRE(fixture.Initialize());
    const float hangulPrefix = fixture.Measure("Rocks 엔진");
    const float latinPrefix = fixture.Measure("엔진 Ro");
    REQUIRE(hangulPrefix > 0 && latinPrefix > 0);

    TextLabel label(fixture.allocator);
    REQUIRE(fixture.Wrap(label, "Rocks 엔진은", hangulPrefix + WidthSlack));
    constexpr usize BeforeHangul[] = {0, 6};
    CHECK(LineStartsAre(label, BeforeHangul));

    REQUIRE(fixture.Wrap(label, "엔진 Rocks", latinPrefix + WidthSlack));
    constexpr usize BeforeLatin[] = {0, 7};
    CHECK(LineStartsAre(label, BeforeLatin));

    fixture.font.SetHangulWrapping(text::HangulWrapping::Syllable);
    REQUIRE(fixture.Wrap(label, "Rocks 엔진은", hangulPrefix + WidthSlack));
    constexpr usize InsideHangul[] = {0, 12};
    CHECK(LineStartsAre(label, InsideHangul));
}

// 영문·아랍어 혼합: 줄 시작은 논리 순서("hello مرحبا " 17 byte)이고, 첫 줄의 아랍 클러스터 다섯은
// 오른쪽에서 왼쪽 run이라 시각 순서에서 논리 번호가 거꾸로 간다.
TEST(UiWindowHost_LineBreakEnglishArabicKeepsLogicalLinesAndVisualRuns) {
    Fixture fixture;
    REQUIRE(fixture.Initialize());
    const float prefix = fixture.Measure("hello مرحبا");
    REQUIRE(prefix > 0);

    TextLabel label(fixture.allocator);
    REQUIRE(fixture.Wrap(label, "hello مرحبا world", prefix + WidthSlack));
    constexpr usize Expected[] = {0, 17};
    REQUIRE(LineStartsAre(label, Expected));

    constexpr usize ArabicClusters = 5;
    const text::TextLine& first = label.Layout().Lines()[0];
    const Span<const text::VisualCluster> visuals = label.Layout().VisualClusters();
    usize rightToLeft = 0;
    usize previousLogical = 0;
    float previousX = 0;
    bool descending = true;
    for (usize index = first.firstVisual; index < first.firstVisual + first.visualCount; ++index) {
        const text::VisualCluster& visual = visuals[index];
        if (!visual.rightToLeft) {
            continue;
        }

        if (rightToLeft != 0) {
            descending =
                descending && visual.logicalIndex < previousLogical && visual.x > previousX;
        }

        previousLogical = visual.logicalIndex;
        previousX = visual.x;
        ++rightToLeft;
    }

    CHECK(rightToLeft == ArabicClusters);
    CHECK(descending);
}

// 공백 없는 긴 단어: WordOrCluster는 클러스터에서 강제로 나누고("Supercali" 9 byte) 모든 줄이 폭
// 안이다. Word는 나눌 경계가 없어 한 줄로 넘친다.
TEST(UiWindowHost_LineBreakLongWordBreaksAtClustersOnlyWhenAllowed) {
    Fixture fixture;
    REQUIRE(fixture.Initialize());
    constexpr StringView Text = "Supercalifragilistic";
    const float prefix = fixture.Measure("Supercali");
    REQUIRE(prefix > 0);
    const float width = prefix + WidthSlack;

    TextLabel label(fixture.allocator);
    REQUIRE(fixture.Wrap(label, Text, width));
    const Span<const text::TextLine> lines = label.Layout().Lines();
    REQUIRE(lines.Size() >= 2);
    CHECK(lines[1].byteBegin == 9);
    bool fits = true;
    for (const text::TextLine& line : lines) {
        fits = fits && line.width <= width;
    }

    CHECK(fits);

    REQUIRE(fixture.Wrap(label, Text, width, text::TextWrapPolicy::Word));
    constexpr usize Overflow[] = {0};
    CHECK(LineStartsAre(label, Overflow));
}

// culture: ICU 79 root 줄 규칙(빈 culture)은 작은 가나(CJ)를 NS로 다뤄 그 앞에서 나누지 않고, ko·ja
// (line_normal)는 ID로 다뤄 나눈다. "アアァ"를 두 글자 폭에 두면 빈 culture는 "ア|アァ", ko·ja는
// "アア|ァ"다. culture를 바꾸면 셰이핑 세대가 오르고, 다시 셰이핑한 같은 레이블의 줄이 바뀐다.
TEST(UiWindowHost_LineBreakFollowsTheFontCulture) {
    Fixture fixture;
    REQUIRE(fixture.Initialize());
    constexpr StringView Text = "アアァ";
    const float prefix = fixture.Measure("アア");
    REQUIRE(prefix > 0);
    const float width = prefix + WidthSlack;
    constexpr usize Strict[] = {0, 3};
    constexpr usize Normal[] = {0, 6};

    TextLabel label(fixture.allocator);
    REQUIRE(fixture.Wrap(label, Text, width));
    CHECK(LineStartsAre(label, Strict));

    const uint64 generation = fixture.font.ShapingGeneration();
    REQUIRE(fixture.font.SetCulture("ko"));
    CHECK(fixture.font.ShapingGeneration() != generation);
    REQUIRE(fixture.Wrap(label, Text, width));
    CHECK(LineStartsAre(label, Normal));

    REQUIRE(fixture.font.SetCulture("ja"));
    REQUIRE(fixture.Wrap(label, Text, width));
    CHECK(LineStartsAre(label, Normal));

    REQUIRE(fixture.font.SetCulture(""));
    REQUIRE(fixture.Wrap(label, Text, width));
    CHECK(LineStartsAre(label, Strict));
}

} // namespace font_text_line_break_file

} // namespace rocks::ui
