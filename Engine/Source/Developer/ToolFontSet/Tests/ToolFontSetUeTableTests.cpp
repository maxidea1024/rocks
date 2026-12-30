#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <TextLayout/CompositeFont.h>
#include <ToolFontSet/ToolFontSet.h>

// UV8 글꼴 구성 대조(UI 툴킷 49.3절 UO2c): ToolFontSet의 typeface 이름·파일·hinting·보조 구간을
// UE 5.8 기본 조합 글꼴(FLegacySlateFontInfoCache::GetDefaultFont —
// SlateCore/Private/Fonts/LegacySlateFontInfoCache.cpp 109–238행)에서 옮긴 표와 대조한다. 게임
// 스타일 typeface 이름 대조는 UiCore 시험(UiCore_TypefaceNamesMatchTheUeDefaultFont)이다.
//
// UE에 있고 ToolFontSet에 없는 보조(의도한 차이·후속 — 33.14절, 49.6절):
// - 일본어 `ja`(GenEiGothicPro, 에디터 전용): 엔진 기본 글꼴 에셋(FT3)에서 정한다. 가나·한자는 대체
//   typeface(DroidSansFallback)가 그린다.
// - 간체 중국어 `zh-Hans`(DroidSansFallback, 에디터 전용): 대체 typeface가 같은 파일이라 결과가
// 같다.
// - Devanagari·Gurmukhi·Math·Emoji(Noto, 에디터 전용): FT3에서 정한다. 이모지는 마지막 수단 face다.
// 한글 보조는 UE `ko` culture 대신 culture 없이 늘 쓴다(33.14절 — 도구는 문화권과 관계없이 한글을
// 나눔고딕으로 그린다). UE는 우선 culture가 아닌 culture 보조를 빼므로(FontCacheCompositeFont.cpp
// 256행) 영어 UE 에디터는 한글을 대체 typeface(DroidSansFallback)로 그린다 — 의도한 차이다.

namespace rocks::ui {

namespace tool_font_set_ue_table_file {

// UE 표의 face 하나다(이름, UE 파일 이름, hinting).
struct UeFace {
    StringView typeface;
    StringView file;
    text::FontHinting hinting = text::FontHinting::Default;
};

// UE 기본 typeface(111–122행 순서).
constexpr UeFace UeDefaultFaces[] = {{"Regular", "Roboto-Regular.ttf"},
                                     {"Italic", "Roboto-Italic.ttf"},
                                     {"Bold", "Roboto-Bold.ttf"},
                                     {"BoldItalic", "Roboto-BoldItalic.ttf"},
                                     {"BoldCondensed", "Roboto-BoldCondensed.ttf"},
                                     {"BoldCondensedItalic", "Roboto-BoldCondensedItalic.ttf"},
                                     {"Black", "Roboto-Black.ttf"},
                                     {"BlackItalic", "Roboto-BlackItalic.ttf"},
                                     {"Medium", "Roboto-Medium.ttf"},
                                     {"Light", "Roboto-Light.ttf"},
                                     {"VeryLight", "Roboto-Light.ttf", text::FontHinting::Auto},
                                     {"Mono", "DroidSansMono.ttf"}};
// UE 대체 typeface(125–128행).
constexpr UeFace UeFallbackFaces[] = {{"Regular", "DroidSansFallback.ttf"}};
// UE "Roboto에 없는 글리프" 명시 대체 보조(130–137행).
constexpr UeFace UeExplicitFallbackFaces[] = {{"Regular", "DroidSansFallback.ttf"}};
// UE 아랍 보조(139–149행).
constexpr UeFace UeArabicFaces[] = {{"Regular", "NotoNaskhArabicUI-Regular.ttf"}};
// UE 에디터 한국어 보조(218–238행).
constexpr UeFace UeHangulFaces[] = {{"Regular", "NanumGothic.ttf"},
                                    {"Italic", "NanumGothic.ttf"},
                                    {"Bold", "NanumGothicBold.ttf"},
                                    {"BoldItalic", "NanumGothicBold.ttf"},
                                    {"BoldCondensed", "NanumGothicBold.ttf"},
                                    {"BoldCondensedItalic", "NanumGothicBold.ttf"},
                                    {"Black", "NanumGothicExtraBold.ttf"},
                                    {"BlackItalic", "NanumGothicExtraBold.ttf"},
                                    {"Light", "NanumGothic.ttf"},
                                    {"VeryLight", "NanumGothic.ttf"}};

// UE 보조 구간(APPEND_RANGE 순서, 값은 SlateCore/Public/Fonts/UnicodeBlockRange.inl).
// BoxDrawing(88행), BlockElements(89행), HalfwidthAndFullwidthForms(166행).
constexpr text::CodePointRange UeExplicitFallbackRanges[] = {
    {0x2500, 0x257F}, {0x2580, 0x259F}, {0xFF00, 0xFFEF}};
// Arabic(19행), ArabicExtendedA(26행), ArabicMathematicalAlphabeticSymbols(259행),
// ArabicPresentationFormsA(159행), ArabicPresentationFormsB(165행), ArabicSupplement(21행).
constexpr text::CodePointRange UeArabicRanges[] = {{0x0600, 0x06FF},   {0x08A0, 0x08FF},
                                                   {0x1EE00, 0x1EEFF}, {0xFB50, 0xFDFF},
                                                   {0xFE70, 0xFEFF},   {0x0750, 0x077F}};
// HangulJamo(42행), HangulJamoExtendedA(140행), HangulJamoExtendedB(152행),
// HangulCompatibilityJamo(115행), HangulSyllables(151행).
constexpr text::CodePointRange UeHangulRanges[] = {
    {0x1100, 0x11FF}, {0xA960, 0xA97F}, {0xD7B0, 0xD7FF}, {0x3130, 0x318F}, {0xAC00, 0xD7AF}};

// UE 파일 이름 → 저장소 파일 이름이다. 다른 이름은 출처의 이름 차이뿐이다: Roboto 3은 Condensed를
// 따로 이름 붙이고(RobotoCondensed-Bold), google/fonts의 나눔고딕은 굵기를 `-` 뒤에 붙인다. 아랍은
// UE의 UI 변형(NotoNaskhArabicUI — 줄 높이를 줄인 변형) 대신 google/fonts의 Noto Naskh Arabic
// 가변 글꼴이다(UI 변형은 google/fonts에 없다 — 33.14절과 같은 시험 글꼴).
struct FileName {
    StringView ue;
    StringView rocks;
};

constexpr FileName FileNames[] = {
    {"Roboto-Regular.ttf", "Roboto-Regular.ttf"},
    {"Roboto-Italic.ttf", "Roboto-Italic.ttf"},
    {"Roboto-Bold.ttf", "Roboto-Bold.ttf"},
    {"Roboto-BoldItalic.ttf", "Roboto-BoldItalic.ttf"},
    {"Roboto-BoldCondensed.ttf", "RobotoCondensed-Bold.ttf"},
    {"Roboto-BoldCondensedItalic.ttf", "RobotoCondensed-BoldItalic.ttf"},
    {"Roboto-Black.ttf", "Roboto-Black.ttf"},
    {"Roboto-BlackItalic.ttf", "Roboto-BlackItalic.ttf"},
    {"Roboto-Medium.ttf", "Roboto-Medium.ttf"},
    {"Roboto-Light.ttf", "Roboto-Light.ttf"},
    {"DroidSansMono.ttf", "DroidSansMono.ttf"},
    {"DroidSansFallback.ttf", "DroidSansFallback.ttf"},
    {"NotoNaskhArabicUI-Regular.ttf", "NotoNaskhArabic-wght.ttf"},
    {"NanumGothic.ttf", "NanumGothic-Regular.ttf"},
    {"NanumGothicBold.ttf", "NanumGothic-Bold.ttf"},
    {"NanumGothicExtraBold.ttf", "NanumGothic-ExtraBold.ttf"}};

StringView RocksFileFor(StringView ue) noexcept {
    for (const FileName& name : FileNames) {
        if (name.ue == ue) {
            return name.rocks;
        }
    }

    return {};
}

// 경로의 마지막 이름이다.
StringView BaseName(StringView path) noexcept {
    usize start = 0;
    for (usize index = 0; index < path.ByteCount(); ++index) {
        if (path.Data()[index] == '/') {
            start = index + 1;
        }
    }

    return path.SliceBytes(start, path.ByteCount() - start);
}

bool SameFaces(Span<const ToolFontFace> rocks, Span<const UeFace> ue) noexcept {
    if (rocks.Size() != ue.Size()) {
        return false;
    }

    for (usize index = 0; index < ue.Size(); ++index) {
        const StringView expected = RocksFileFor(ue[index].file);
        if (expected.ByteCount() == 0 || rocks[index].typeface != ue[index].typeface ||
            BaseName(rocks[index].path) != expected || rocks[index].hinting != ue[index].hinting) {
            return false;
        }
    }

    return true;
}

bool SameRanges(Span<const text::CodePointRange> rocks,
                Span<const text::CodePointRange> ue) noexcept {
    if (rocks.Size() != ue.Size()) {
        return false;
    }

    for (usize index = 0; index < ue.Size(); ++index) {
        if (rocks[index].first != ue[index].first || rocks[index].last != ue[index].last) {
            return false;
        }
    }

    return true;
}

} // namespace tool_font_set_ue_table_file

TEST(ToolFontSet_LayoutMatchesTheUeDefaultCompositeFont) {
    namespace file = tool_font_set_ue_table_file;
    const ToolFontLayout& layout = ToolFontSet::Layout();
    CHECK(file::SameFaces(layout.defaultTypeface, file::UeDefaultFaces));
    CHECK(file::SameFaces(layout.fallbackTypeface, file::UeFallbackFaces));
    REQUIRE(layout.subTypefaces.Size() == ToolFontSet::SubTypefaceCount);
    CHECK(file::SameFaces(layout.subTypefaces[0].faces, file::UeExplicitFallbackFaces));
    CHECK(file::SameRanges(layout.subTypefaces[0].ranges, file::UeExplicitFallbackRanges));
    CHECK(file::SameFaces(layout.subTypefaces[1].faces, file::UeArabicFaces));
    CHECK(file::SameRanges(layout.subTypefaces[1].ranges, file::UeArabicRanges));
    CHECK(file::SameFaces(layout.subTypefaces[2].faces, file::UeHangulFaces));
    CHECK(file::SameRanges(layout.subTypefaces[2].ranges, file::UeHangulRanges));
}

TEST(ToolFontSet_LoadBuildsTheSpecFromTheLayout) {
    SystemAllocator allocator;
    ToolFontSet fonts(allocator);
    REQUIRE(fonts.Load());
    CHECK(fonts.IcuData().Size() > 0);
    const ToolFontLayout& layout = ToolFontSet::Layout();
    const text::CompositeFontSpec& spec = fonts.Spec();
    const auto sameEntries = [](Span<const text::CompositeTypefaceEntry> entries,
                                Span<const ToolFontFace> faces) noexcept {
        if (entries.Size() != faces.Size()) {
            return false;
        }

        for (usize index = 0; index < faces.Size(); ++index) {
            if (entries[index].name != faces[index].typeface ||
                entries[index].face.hinting != faces[index].hinting ||
                entries[index].face.data.Get() == nullptr) {
                return false;
            }
        }

        return true;
    };

    CHECK(sameEntries(spec.defaultTypeface, layout.defaultTypeface));
    CHECK(sameEntries(spec.fallbackTypeface, layout.fallbackTypeface));
    REQUIRE(spec.subTypefaces.Size() == layout.subTypefaces.Size());
    for (usize index = 0; index < layout.subTypefaces.Size(); ++index) {
        CHECK(sameEntries(spec.subTypefaces[index].typeface, layout.subTypefaces[index].faces));
        CHECK(spec.subTypefaces[index].ranges.Data() == layout.subTypefaces[index].ranges.Data());
        CHECK(spec.subTypefaces[index].cultures.Size() == 0);
    }

    // 같은 파일의 face는 한 번 읽어 함께 쓴다(Light·VeryLight, 한글 Regular·Italic, 대체와 명시
    // 대체).
    CHECK(spec.defaultTypeface[9].face.data.Get() == spec.defaultTypeface[10].face.data.Get());
    CHECK(spec.subTypefaces[2].typeface[0].face.data.Get() ==
          spec.subTypefaces[2].typeface[1].face.data.Get());
    CHECK(spec.subTypefaces[2].typeface[0].face.data.Get() !=
          spec.subTypefaces[2].typeface[2].face.data.Get());
    CHECK(spec.fallbackTypeface[0].face.data.Get() ==
          spec.subTypefaces[0].typeface[0].face.data.Get());
    CHECK(spec.lastResort.data.Get() != nullptr);
    CHECK(fonts.Load().Error() == ErrorCode::Busy);
}

} // namespace rocks::ui
