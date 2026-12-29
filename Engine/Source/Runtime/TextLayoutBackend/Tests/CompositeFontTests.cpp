#include "TextLibrariesTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <TextLayout/CompositeFont.h>
#include <TextLayoutBackend/TextLayoutBackend.h>

using namespace rocks;
namespace composite_font_tests_file {

// 조합 글꼴 탐색 시험이다(Docs/Design/Font 6.3·6.8절, FT2b). 시험 글꼴의 문자 보유(fontTools로
// 확인): Roboto는 'A'·U+FFFD가 있고 한글·아랍어·이모지가 없다. NanumGothic은 'A'·'한'이 있고
// U+FFFD가 없다. Noto Naskh Arabic은 'A'·'س'가 있다. 컬러 이모지 부분집합은 U+1F600만 있다.

namespace {

constexpr uint32 LetterA = 0x41;
constexpr uint32 HangulHan = 0xD55C;
constexpr uint32 ArabicSeen = 0x633;
constexpr uint32 GrinningFace = 0x1F600;
constexpr uint32 Replacement = 0xFFFD;

// 한글 음절 구간(U+AC00–U+D7A3)과 BMP 전체 구간이다.
constexpr text::CodePointRange HangulSyllables{0xAC00, 0xD7A3};
constexpr text::CodePointRange BasicPlane{0x0000, 0xFFFF};

constexpr const char* RobotoPath = "Engine/Source/ThirdParty/TestFontRoboto/"
                                   "roboto-3-classic-v3.016/hinted/static/Roboto-Regular.ttf";
constexpr const char* NanumPath =
    "Engine/Source/ThirdParty/TestFontNanumGothic/google-fonts-06bfe0d62a98/ofl/nanumgothic/"
    "NanumGothic-Regular.ttf";
constexpr const char* NaskhPath =
    "Engine/Source/ThirdParty/TestFontNotoNaskhArabic/google-fonts-06bfe0d62a98/ofl/"
    "notonaskharabic/NotoNaskhArabic-wght.ttf";
constexpr const char* EmojiPath =
    "Engine/Source/ThirdParty/TestFontGenerated/generated-2026-11-24/NotoColorEmoji-U1F600.ttf";

struct Fixture {
    SystemAllocator allocator;
    UniquePtr<text::FontFaceCache> faces;
    // faces가 소유한다.
    text::TextBackend* backend = nullptr;
    SharedPtr<const text::FontFaceData> roboto;
    SharedPtr<const text::FontFaceData> nanum;
    SharedPtr<const text::FontFaceData> naskh;
    SharedPtr<const text::FontFaceData> emoji;

    bool Create() noexcept {
        if (!textlayouttest::EnsureTextLibraries()) {
            return false;
        }

        auto created = text::CreateTextBackend({.allocator = &allocator});
        if (!created) {
            return false;
        }

        auto made = text::FontFaceCache::TryCreate(allocator, Move(created.Value()));
        if (!made) {
            return false;
        }

        faces = Move(made.Value());
        backend = &faces->Backend();
        roboto = Load(RobotoPath);
        nanum = Load(NanumPath);
        naskh = Load(NaskhPath);
        emoji = Load(EmojiPath);
        return roboto.Get() != nullptr && nanum.Get() != nullptr && naskh.Get() != nullptr &&
               emoji.Get() != nullptr;
    }

    SharedPtr<const text::FontFaceData> Load(const char* path) noexcept {
        Array<uint8> bytes(allocator);
        if (!textlayouttest::ReadTestFile(path, bytes)) {
            return SharedPtr<const text::FontFaceData>();
        }

        auto data =
            text::FontFaceData::TryCreate(allocator, Span<const uint8>(bytes.Data(), bytes.Size()));
        return data ? Move(data.Value()) : SharedPtr<const text::FontFaceData>();
    }

    UniquePtr<text::ResolvedCompositeFont> Resolve(const text::CompositeFontSpec& spec) noexcept {
        auto font = text::ResolvedCompositeFont::TryCreate(allocator, *faces, spec);
        return font ? Move(font.Value()) : UniquePtr<text::ResolvedCompositeFont>();
    }
};

// face의 family 이름이 name이면 true다.
bool IsFamily(Fixture& fixture, text::FontFaceId face, StringView name) noexcept {
    auto opened = fixture.faces->Open(face);
    text::FontFaceInfo info(fixture.allocator);
    return opened && opened.Value()->Info(info) && info.family.View() == name;
}

} // namespace

TEST(TextLayout_CompositeDefaultTypefaceAndReplacement) {
    Fixture fixture;
    CHECK(fixture.Create());
    if (fixture.backend == nullptr) {
        return;
    }

    const text::CompositeTypefaceEntry regular[] = {
        {.name = "Regular", .face = {.data = fixture.roboto}}};
    auto font = fixture.Resolve({.defaultTypeface = regular});
    CHECK(font.Get() != nullptr);
    if (font.Get() == nullptr) {
        return;
    }

    const text::FontSelection latin = font->Select(LetterA, "Regular", text::FontFallback::None);
    CHECK(IsFamily(fixture, latin.face, "Roboto") && latin.glyphIndex != 0 &&
          latin.codePoint == LetterA);
    // 어디에도 없는 글자는 U+FFFD로 다시 고른다(Roboto에 U+FFFD가 있다).
    const text::FontSelection missing =
        font->Select(HangulHan, "Regular", text::FontFallback::None);
    CHECK(missing.codePoint == Replacement && missing.glyphIndex != 0);
}

TEST(TextLayout_CompositeSubTypefaceRangesSmallerWins) {
    Fixture fixture;
    CHECK(fixture.Create());
    if (fixture.backend == nullptr) {
        return;
    }

    const text::CompositeTypefaceEntry latin[] = {
        {.name = "Regular", .face = {.data = fixture.roboto}}};
    const text::CompositeTypefaceEntry korean[] = {
        {.name = "Regular", .face = {.data = fixture.nanum}}};
    const text::CompositeTypefaceEntry arabic[] = {
        {.name = "Regular", .face = {.data = fixture.naskh}}};
    const text::CodePointRange plane[] = {BasicPlane};
    const text::CodePointRange hangul[] = {HangulSyllables};
    // 넓은 구간(Naskh, BMP 전체)을 먼저 선언해도 작은 구간(Nanum, 한글)이 이긴다.
    const text::CompositeSubTypeface subs[] = {
        {.typeface = arabic, .ranges = plane},
        {.typeface = korean, .scalingFactor = 1.25f, .ranges = hangul}};
    auto font = fixture.Resolve({.defaultTypeface = latin, .subTypefaces = subs});
    CHECK(font.Get() != nullptr);
    if (font.Get() == nullptr) {
        return;
    }

    const text::FontSelection han = font->Select(HangulHan, {}, text::FontFallback::None);
    CHECK(IsFamily(fixture, han.face, "NanumGothic") && han.scalingFactor == 1.25f &&
          han.glyphIndex != 0);
    const text::FontSelection seen = font->Select(ArabicSeen, {}, text::FontFallback::None);
    CHECK(IsFamily(fixture, seen.face, "Noto Naskh Arabic") && seen.glyphIndex != 0);
    const text::FontSelection a = font->Select(LetterA, {}, text::FontFallback::None);
    CHECK(IsFamily(fixture, a.face, "Noto Naskh Arabic"));
    // 고른 보조 typeface에 글리프가 없으면 기본 typeface로 간다(이모지는 BMP 밖이라 구간 밖 → 기본
    // → U+FFFD).
    const text::FontSelection face = font->Select(GrinningFace, {}, text::FontFallback::None);
    CHECK(IsFamily(fixture, face.face, "Roboto") && face.codePoint == Replacement);
}

TEST(TextLayout_CompositeCulturePriority) {
    Fixture fixture;
    CHECK(fixture.Create());
    if (fixture.backend == nullptr) {
        return;
    }

    const text::CompositeTypefaceEntry latin[] = {
        {.name = "Regular", .face = {.data = fixture.roboto}}};
    const text::CompositeTypefaceEntry korean[] = {
        {.name = "Regular", .face = {.data = fixture.nanum}}};
    const text::CodePointRange hangul[] = {HangulSyllables};
    const StringView koreanCultures[] = {"ko"};
    const text::CompositeSubTypeface subs[] = {
        {.typeface = korean, .ranges = hangul, .cultures = koreanCultures}};
    auto font = fixture.Resolve({.defaultTypeface = latin, .subTypefaces = subs});
    CHECK(font.Get() != nullptr);
    if (font.Get() == nullptr) {
        return;
    }

    // culture 지정 보조 typeface는 그 culture가 아니면 무시한다.
    CHECK(IsFamily(fixture, font->Select(HangulHan, {}, text::FontFallback::None).face, "Roboto"));
    CHECK(static_cast<bool>(font->SetCulture("ko-KR")));
    CHECK(IsFamily(fixture, font->Select(HangulHan, {}, text::FontFallback::None).face,
                   "NanumGothic"));
    CHECK(static_cast<bool>(font->SetCulture("ko")));
    CHECK(IsFamily(fixture, font->Select(HangulHan, {}, text::FontFallback::None).face,
                   "NanumGothic"));
    // 언어 태그는 대소문자를 가리지 않는다.
    CHECK(static_cast<bool>(font->SetCulture("KO-kr")));
    CHECK(IsFamily(fixture, font->Select(HangulHan, {}, text::FontFallback::None).face,
                   "NanumGothic"));
    // "kor"는 "ko"의 자식이 아니다(구분자 뒤만 부모로 본다).
    CHECK(static_cast<bool>(font->SetCulture("kor")));
    CHECK(IsFamily(fixture, font->Select(HangulHan, {}, text::FontFallback::None).face, "Roboto"));
    CHECK(static_cast<bool>(font->SetCulture("ja")));
    CHECK(IsFamily(fixture, font->Select(HangulHan, {}, text::FontFallback::None).face, "Roboto"));
}

TEST(TextLayout_CompositeFallbackTypefaceAndLastResort) {
    Fixture fixture;
    CHECK(fixture.Create());
    if (fixture.backend == nullptr) {
        return;
    }

    const text::CompositeTypefaceEntry latin[] = {
        {.name = "Regular", .face = {.data = fixture.roboto}}};
    const text::CompositeTypefaceEntry korean[] = {
        {.name = "Regular", .face = {.data = fixture.nanum}}};
    // fallback typeface: 기본에 없는 글자를 받는다(배율 적용).
    auto withFallback = fixture.Resolve(
        {.defaultTypeface = latin, .fallbackTypeface = korean, .fallbackScalingFactor = 0.9f});
    CHECK(withFallback.Get() != nullptr);
    if (withFallback.Get() != nullptr) {
        const text::FontSelection han =
            withFallback->Select(HangulHan, {}, text::FontFallback::None);
        CHECK(IsFamily(fixture, han.face, "NanumGothic") && han.scalingFactor == 0.9f);
    }

    // 마지막 fallback: FontFallback이 LastResort 이상일 때만 쓴다.
    auto withLastResort =
        fixture.Resolve({.defaultTypeface = latin, .lastResort = {.data = fixture.emoji}});
    CHECK(withLastResort.Get() != nullptr);
    if (withLastResort.Get() != nullptr) {
        const text::FontSelection none =
            withLastResort->Select(GrinningFace, {}, text::FontFallback::None);
        CHECK(none.codePoint == Replacement);
        const text::FontSelection last =
            withLastResort->Select(GrinningFace, {}, text::FontFallback::LastResort);
        CHECK(last.codePoint == GrinningFace && last.glyphIndex != 0);
        CHECK(withLastResort->Select(GrinningFace, {}, text::FontFallback::All).glyphIndex != 0);
    }

    // fallback typeface에도 없는 글자는 마지막 fallback으로 간다(6.3절 5항 — UE SlateFontRenderer
    // 390–403행). FontFallback::None이면 fallback typeface 선택(글리프 0)이 U+FFFD로 다시 고른다.
    auto both = fixture.Resolve({.defaultTypeface = latin,
                                 .fallbackTypeface = korean,
                                 .lastResort = {.data = fixture.emoji}});
    CHECK(both.Get() != nullptr);
    if (both.Get() != nullptr) {
        const text::FontSelection emoji =
            both->Select(GrinningFace, {}, text::FontFallback::LastResort);
        CHECK(emoji.codePoint == GrinningFace && emoji.glyphIndex != 0 &&
              !IsFamily(fixture, emoji.face, "NanumGothic"));
        CHECK(both->Select(GrinningFace, {}, text::FontFallback::None).codePoint == Replacement);
        // fallback typeface에 있는 글자는 그대로 fallback typeface다.
        CHECK(IsFamily(fixture, both->Select(HangulHan, {}, text::FontFallback::LastResort).face,
                       "NanumGothic"));
    }
}

// 언어 바꾸기는 표를 만드는 걸음(실패할 수 있음)과 바꾸는 걸음(실패하지 않음)으로 나뉜다. 글꼴
// 여럿의 언어를 함께 바꾸는 호스트가 쓴다(Docs/Design/UiToolkit 53.21.5절 11항).
TEST(TextLayout_CompositeCultureBuildsBeforeItApplies) {
    Fixture fixture;
    REQUIRE(fixture.Create());
    const text::CompositeTypefaceEntry latin[] = {
        {.name = "Regular", .face = {.data = fixture.roboto}}};
    const text::CompositeTypefaceEntry korean[] = {
        {.name = "Regular", .face = {.data = fixture.nanum}}};
    const text::CodePointRange hangul[] = {HangulSyllables};
    const StringView koreanCultures[] = {"ko"};
    const text::CompositeSubTypeface subs[] = {
        {.typeface = korean, .ranges = hangul, .cultures = koreanCultures}};
    test::NFailAllocator allocator(fixture.allocator);
    auto made = text::ResolvedCompositeFont::TryCreate(
        allocator, *fixture.faces, {.defaultTypeface = latin, .subTypefaces = subs});
    REQUIRE(made);
    text::ResolvedCompositeFont& font = *made.Value();

    // 할당이 어디에서 실패해도 지금 언어는 그대로다.
    uint64 attempt = 1;
    for (;; ++attempt) {
        allocator.FailOnAttempt(attempt);
        if (font.SetCulture("ko-Kore-KR-x-a-culture-name-longer-than-a-small-string")) {
            break;
        }

        CHECK(font.Culture().ByteCount() == 0);
        CHECK(
            IsFamily(fixture, font.Select(HangulHan, {}, text::FontFallback::None).face, "Roboto"));
    }

    allocator.DisableFailure();
    CHECK(attempt > 1);
    CHECK(static_cast<bool>(font.SetCulture({})));

    auto built = font.BuildCulture("ko");
    REQUIRE(built);
    CHECK(font.Culture().ByteCount() == 0);
    CHECK(IsFamily(fixture, font.Select(HangulHan, {}, text::FontFallback::None).face, "Roboto"));
    font.ApplyCulture(Move(built.Value()));
    CHECK(font.Culture() == "ko");
    CHECK(IsFamily(fixture, font.Select(HangulHan, {}, text::FontFallback::None).face,
                   "NanumGothic"));
}

// 이름을 정하지 않으면(None) 첫 entry를 쓴다. 이름이 빈 entry가 뒤에 있어도 그것을 고르지 않는다.
TEST(TextLayout_CompositeNoneTypefaceUsesTheFirstEntry) {
    Fixture fixture;
    REQUIRE(fixture.Create());
    const text::CompositeTypefaceEntry entries[] = {
        {.name = "Latin", .face = {.data = fixture.roboto}},
        {.name = "", .face = {.data = fixture.nanum}}};
    auto font = fixture.Resolve({.defaultTypeface = entries});
    REQUIRE(font.Get() != nullptr);
    CHECK(IsFamily(fixture, font->Select(LetterA, "", text::FontFallback::None).face, "Roboto"));
    CHECK(
        IsFamily(fixture, font->Select(LetterA, "None", text::FontFallback::None).face, "Roboto"));
    // 첫 entry에 글리프가 없으면 다른 이름과 똑같이 대체 문자로 간다.
    CHECK(font->Select(HangulHan, "", text::FontFallback::None).codePoint == Replacement);
}

// 이름이 맞는 face 하나만 연다. 보조 typeface의 이름은 찾지 않는다.
TEST(TextLayout_CompositeOpensOneTypeface) {
    Fixture fixture;
    REQUIRE(fixture.Create());
    const text::CompositeTypefaceEntry entries[] = {
        {.name = "Latin", .face = {.data = fixture.roboto}},
        {.name = "Korean", .face = {.data = fixture.nanum}}};
    const text::CompositeTypefaceEntry arabic[] = {
        {.name = "Arabic", .face = {.data = fixture.naskh}}};
    auto font = fixture.Resolve({.defaultTypeface = entries, .fallbackTypeface = arabic});
    REQUIRE(font);
    for (const StringView missing : {StringView("Arabic"), StringView("None"), StringView()}) {
        CHECK(font->OpenTypeface(missing).Error() == ErrorCode::NotFound);
    }

    CHECK(fixture.faces->OpenFaceCount() == 0);
    REQUIRE(font->OpenTypeface("korean"));
    CHECK(fixture.faces->OpenFaceCount() == 1);
    REQUIRE(font->OpenTypeface("Korean"));
    CHECK(fixture.faces->OpenFaceCount() == 1);
}

TEST(TextLayout_CompositeTypefaceNameAndInvalidSpecs) {
    Fixture fixture;
    CHECK(fixture.Create());
    if (fixture.backend == nullptr) {
        return;
    }

    const text::CompositeTypefaceEntry entries[] = {
        {.name = "Latin", .face = {.data = fixture.roboto}},
        {.name = "Korean", .face = {.data = fixture.nanum}}};
    auto font = fixture.Resolve({.defaultTypeface = entries});
    CHECK(font.Get() != nullptr);
    if (font.Get() != nullptr) {
        CHECK(IsFamily(fixture, font->Select(LetterA, "Korean", text::FontFallback::None).face,
                       "NanumGothic"));
        // 이름은 에셋의 Name처럼 대소문자를 가리지 않는다.
        CHECK(IsFamily(fixture, font->Select(LetterA, "KOREAN", text::FontFallback::None).face,
                       "NanumGothic"));
        // 기본 typeface에 없는 이름은 먼저 선언한 entry다.
        CHECK(IsFamily(fixture, font->Select(LetterA, "Missing", text::FontFallback::None).face,
                       "Roboto"));
    }

    // 빈 기본 typeface, 역전·범위 밖 구간, 0 배율은 InvalidArgument다.
    auto empty = text::ResolvedCompositeFont::TryCreate(fixture.allocator, *fixture.faces, {});
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
    const text::CodePointRange reversed[] = {{0x200, 0x100}};
    const text::CompositeSubTypeface badRange[] = {{.typeface = entries, .ranges = reversed}};
    auto badRangeFont = text::ResolvedCompositeFont::TryCreate(
        fixture.allocator, *fixture.faces, {.defaultTypeface = entries, .subTypefaces = badRange});
    CHECK(!badRangeFont && badRangeFont.Error() == ErrorCode::InvalidArgument);
    const text::CodePointRange beyond[] = {{0x10FFF0, 0x110000}};
    const text::CompositeSubTypeface beyondRange[] = {{.typeface = entries, .ranges = beyond}};
    auto beyondFont = text::ResolvedCompositeFont::TryCreate(
        fixture.allocator, *fixture.faces,
        {.defaultTypeface = entries, .subTypefaces = beyondRange});
    CHECK(!beyondFont && beyondFont.Error() == ErrorCode::InvalidArgument);
    const text::CompositeSubTypeface zeroScale[] = {{.typeface = entries, .scalingFactor = 0.0f}};
    auto zeroFont = text::ResolvedCompositeFont::TryCreate(
        fixture.allocator, *fixture.faces, {.defaultTypeface = entries, .subTypefaces = zeroScale});
    CHECK(!zeroFont && zeroFont.Error() == ErrorCode::InvalidArgument);
}

// face마다 FontFaceDesc의 거리장 설정을 들고, 셰이핑 결과의 face로 찾는다(Docs/Design/UiToolkit
// 49.2절 UO1b1). 잘못된 설정은 조합 글꼴을 만들 때 거절한다.
TEST(TextLayout_CompositeDistanceFieldSettingsPerFace) {
    constexpr uint32 LatinMediumPpem = 40;
    constexpr uint32 TooSmallPpem = text::MinFontDistanceFieldPpem - 1;
    constexpr uint8 UnknownRasterMode = 0xFF;

    Fixture fixture;
    CHECK(fixture.Create());
    if (fixture.backend == nullptr) {
        return;
    }

    text::FontDistanceFieldSettings latinField;
    latinField.enabled = true;
    latinField.sdfPpem.medium = LatinMediumPpem;
    text::FontDistanceFieldSettings emojiField;
    emojiField.enabled = true;
    emojiField.overrideModes = true;
    emojiField.modeOverride.msdf = text::FontRasterMode::Bitmap;
    const text::CompositeTypefaceEntry latin[] = {
        {.name = "Regular", .face = {.data = fixture.roboto, .distanceField = latinField}}};
    const text::CompositeTypefaceEntry korean[] = {
        {.name = "Regular", .face = {.data = fixture.nanum}}};
    auto font =
        fixture.Resolve({.defaultTypeface = latin,
                         .fallbackTypeface = korean,
                         .lastResort = {.data = fixture.emoji, .distanceField = emojiField}});
    CHECK(font.Get() != nullptr);
    if (font.Get() != nullptr) {
        const text::FontSelection a = font->Select(LetterA, {}, text::FontFallback::None);
        const text::FontDistanceFieldSettings aField = fixture.faces->DistanceFieldSettings(a.face);
        CHECK(aField == latinField);
        const text::FontSelection han = font->Select(HangulHan, {}, text::FontFallback::None);
        const text::FontDistanceFieldSettings hanField =
            fixture.faces->DistanceFieldSettings(han.face);
        CHECK(!hanField.enabled);
        const text::FontSelection emoji =
            font->Select(GrinningFace, {}, text::FontFallback::LastResort);
        const text::FontDistanceFieldSettings emojiFound =
            fixture.faces->DistanceFieldSettings(emoji.face);
        CHECK(emojiFound == emojiField);
        // 모르는 번호면 꺼진 기본값이다.
        CHECK(!fixture.faces->DistanceFieldSettings({}).enabled);
    }

    // ppem이 8–256 밖이거나 재정의 표에 모르는 모드가 있으면 꺼진 설정도 거절한다.
    text::FontDistanceFieldSettings smallPpem;
    smallPpem.sdfPpem.low = TooSmallPpem;
    const text::CompositeTypefaceEntry badPpem[] = {
        {.name = "Regular", .face = {.data = fixture.roboto, .distanceField = smallPpem}}};
    auto badPpemFont = text::ResolvedCompositeFont::TryCreate(fixture.allocator, *fixture.faces,
                                                              {.defaultTypeface = badPpem});
    CHECK(!badPpemFont && badPpemFont.Error() == ErrorCode::InvalidArgument);
    text::FontDistanceFieldSettings unknownMode;
    unknownMode.modeOverride.sdf = static_cast<text::FontRasterMode>(UnknownRasterMode);
    auto badLastResort = text::ResolvedCompositeFont::TryCreate(
        fixture.allocator, *fixture.faces,
        {.defaultTypeface = latin,
         .lastResort = {.data = fixture.emoji, .distanceField = unknownMode}});
    CHECK(!badLastResort && badLastResort.Error() == ErrorCode::InvalidArgument);
}

// 같은 FontFaceDesc의 entry는 typeface가 달라도 한 face를 함께 쓴다(UE는 FFontData 같음으로
// face·글리프 cache를 묶는다 — SlateCore CompositeFont.cpp 309–335행). hinting이나 거리장 설정이
// 다르면 다른 face다(Docs/Design/UiToolkit 49.4절 UO2c 리뷰 반영).
TEST(TextLayout_CompositeEqualDescsShareOneFace) {
    constexpr uint32 LetterSmallA = 0x61;
    constexpr text::CodePointRange UpperLatin{0x41, 0x5A};

    Fixture fixture;
    CHECK(fixture.Create());
    if (fixture.backend == nullptr) {
        return;
    }

    text::FontDistanceFieldSettings field;
    field.enabled = true;
    const text::CompositeTypefaceEntry base[] = {
        {.name = "Regular", .face = {.data = fixture.roboto}},
        {.name = "Bold", .face = {.data = fixture.roboto}},
        {.name = "Light", .face = {.data = fixture.roboto, .hinting = text::FontHinting::Auto}},
        {.name = "Field", .face = {.data = fixture.roboto, .distanceField = field}}};
    const text::CompositeTypefaceEntry upper[] = {
        {.name = "Regular", .face = {.data = fixture.roboto}}};
    const text::CodePointRange upperRanges[] = {UpperLatin};
    const text::CompositeSubTypeface subs[] = {{.typeface = upper, .ranges = upperRanges}};
    auto font = fixture.Resolve({.defaultTypeface = base, .subTypefaces = subs});
    CHECK(font.Get() != nullptr);
    if (font.Get() == nullptr) {
        return;
    }

    const text::FontFaceId regular =
        font->Select(LetterSmallA, "Regular", text::FontFallback::None).face;
    const text::FontFaceId bold = font->Select(LetterSmallA, "Bold", text::FontFallback::None).face;
    const text::FontFaceId light =
        font->Select(LetterSmallA, "Light", text::FontFallback::None).face;
    const text::FontFaceId withField =
        font->Select(LetterSmallA, "Field", text::FontFallback::None).face;
    // 대문자는 보조 typeface가 고른다 — 같은 기술이라 기본 typeface의 face와 같다.
    const text::FontFaceId fromSub =
        font->Select(LetterA, "Regular", text::FontFallback::None).face;
    CHECK(!regular.IsNull() && regular == bold && regular == fromSub);
    CHECK(!light.IsNull() && light != regular);
    CHECK(!withField.IsNull() && withField != regular && withField != light);
    const text::FontDistanceFieldSettings fieldFound =
        fixture.faces->DistanceFieldSettings(withField);
    CHECK(fieldFound == field);
    const text::FontDistanceFieldSettings regularField =
        fixture.faces->DistanceFieldSettings(regular);
    CHECK(!regularField.enabled);
}

} // namespace composite_font_tests_file
