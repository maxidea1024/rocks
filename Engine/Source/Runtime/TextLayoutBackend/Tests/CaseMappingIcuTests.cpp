#include "TextLibrariesTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/CaseMapping.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/Test.h>
#include <stdio.h>
#include <unicode/ustring.h>

using namespace rocks;
namespace case_mapping_icu_tests_file {

// Core의 언어별 대소문자 바꾸기(Core/Text/CaseMapping.h)가 vendored ICU와 같은지 본다: UE
// FText::ToUpper·ToLower가 쓰는 u_strToUpper·u_strToLower가 기준이다(Docs/Design/Localization
// 5.10절). ICU를 가진 모듈이 여기라 시험도 여기 있고, ICU를 직접 부르므로 Monolithic 시험 실행
// 파일에서만 돈다(FoundationTests.Build.cs GlobalStateDirectSources — BuildTargets 3.8절).
namespace {

struct IcuCaseRule {
    CaseMappingLanguage language;
    const char* locale;
};

constexpr IcuCaseRule Rules[] = {{CaseMappingLanguage::Root, ""},
                                 {CaseMappingLanguage::Turkic, "tr"},
                                 {CaseMappingLanguage::Lithuanian, "lt"},
                                 {CaseMappingLanguage::Greek, "el"},
                                 {CaseMappingLanguage::Armenian, "hy"}};

constexpr uint32 CodePointLimit = 0x110000;
constexpr uint32 FirstSurrogate = 0xD800;
constexpr uint32 LastSurrogate = 0xDFFF;
constexpr usize MaxPoints = 12;
// 글자 하나가 가장 길게 늘어도(코드 포인트 셋과 부호) 넘지 않는 크기다.
constexpr int32 Utf16Capacity = 128;
constexpr int32 Utf8Capacity = 384;

// points를 rule로 바꾼 두 구현의 결과가 같은지다. 다르면 입력을 출력한다.
bool SameAsIcu(Allocator& allocator, Span<const char32_t> points, const IcuCaseRule& rule,
               bool upper) noexcept {
    StringBuilder<Utf8Capacity> input(allocator);
    UChar source[Utf16Capacity];
    int32 sourceLength = 0;
    for (const char32_t point : points) {
        if (!input.TryAppendCodePoint(point)) {
            return false;
        }

        U16_APPEND_UNSAFE(source, sourceLength, static_cast<UChar32>(point));
    }

    UChar mapped[Utf16Capacity];
    UErrorCode status = U_ZERO_ERROR;
    const int32 mappedLength =
        upper ? u_strToUpper(mapped, Utf16Capacity, source, sourceLength, rule.locale, &status)
              : u_strToLower(mapped, Utf16Capacity, source, sourceLength, rule.locale, &status);
    char expected[Utf8Capacity];
    int32_t expectedLength = 0;
    u_strToUTF8(expected, Utf8Capacity, &expectedLength, mapped, mappedLength, &status);

    StringBuilder<Utf8Capacity> actual(allocator);
    const auto made = upper ? TryToUpper(input.View(), rule.language, actual)
                            : TryToLower(input.View(), rule.language, actual);
    const bool same = U_SUCCESS(status) && made &&
                      actual.View() == StringView(expected, static_cast<usize>(expectedLength));
    if (!same) {
        printf("case mapping differs from ICU (%s, %s):", rule.locale, upper ? "upper" : "lower");
        for (const char32_t point : points) {
            printf(" U+%04X", static_cast<unsigned>(point));
        }

        printf("\n");
    }

    return same;
}

// 고정 seed의 xorshift64다(실행마다 같은 문자열).
class CaseSampler {
public:
    uint32 Next(uint32 bound) noexcept {
        state_ ^= state_ << 13;
        state_ ^= state_ >> 7;
        state_ ^= state_ << 17;
        return static_cast<uint32>(state_ % bound);
    }

private:
    uint64 state_ = 0x4C5A3132ull;
};

// 조건을 건드리는 글자들이다: i 무리, 시그마, 그리스 모음과 부호, 이음 글자, 여러 결합 등급의
// 부호, Case_Ignorable, 경계.
constexpr char32_t SamplePoints[] = {
    U'a',   U'A',   U'i',   U'I',   U'j',   U'J',   0x00CC, 0x00CD, 0x0128, 0x012E,  0x012F,
    0x0130, 0x0131, 0x00DF, 0x1E9E, 0x0149, 0x01F0, 0x0268, 0xFB01, 0x0587, 0x0535,  0x03A3,
    0x03C3, 0x03C2, 0x0391, 0x03B1, 0x03AC, 0x0386, 0x03AD, 0x03B7, 0x03AE, 0x0389,  0x03B9,
    0x03AF, 0x03CA, 0x0390, 0x03C5, 0x03CD, 0x03CB, 0x03B0, 0x03BF, 0x03CC, 0x03C9,  0x03CE,
    0x03C1, 0x1FB3, 0x1FB4, 0x1F74, 0x1FC3, 0x1F21, 0x1F80, 0x1FE5, 0x2126, 0x0374,  0x037A,
    0x03E3, 0x0300, 0x0301, 0x0302, 0x0303, 0x0304, 0x0306, 0x0307, 0x0308, 0x0311,  0x0313,
    0x0314, 0x0342, 0x0343, 0x0344, 0x0345, 0x0323, 0x0327, 0x0335, 0x035C, 0x00AD,  U'\'',
    0x2019, 0x00B7, U'.',   U' ',   U'1',   0xAC00, 0xAB70, 0x13A0, 0x24D0, 0x10400, 0x1D400};

constexpr uint32 SamplePointCount = sizeof(SamplePoints) / sizeof(SamplePoints[0]);
constexpr usize SampleCount = 20000;

} // namespace

TEST(CaseMappingIcu_EveryCodePointMatches) {
    REQUIRE(textlayouttest::EnsureTextLibraries());
    SystemAllocator allocator;
    usize mismatches = 0;
    constexpr usize MaxReported = 20;
    for (const IcuCaseRule& rule : Rules) {
        for (uint32 value = 0; value < CodePointLimit && mismatches < MaxReported; ++value) {
            if (value >= FirstSurrogate && value <= LastSurrogate) {
                continue;
            }

            const char32_t point = value;
            const Span<const char32_t> points(&point, 1);
            mismatches += SameAsIcu(allocator, points, rule, true) ? 0u : 1u;
            mismatches += SameAsIcu(allocator, points, rule, false) ? 0u : 1u;
        }
    }

    CHECK(mismatches == 0);
}

TEST(CaseMappingIcu_MixedStringsMatch) {
    REQUIRE(textlayouttest::EnsureTextLibraries());
    SystemAllocator allocator;
    CaseSampler sampler;
    usize mismatches = 0;
    constexpr usize MaxReported = 20;
    for (usize index = 0; index < SampleCount && mismatches < MaxReported; ++index) {
        char32_t points[MaxPoints];
        const usize count = 1 + sampler.Next(MaxPoints);
        for (usize position = 0; position < count; ++position) {
            points[position] = SamplePoints[sampler.Next(SamplePointCount)];
        }

        for (const IcuCaseRule& rule : Rules) {
            const Span<const char32_t> input(points, count);
            mismatches += SameAsIcu(allocator, input, rule, true) ? 0u : 1u;
            mismatches += SameAsIcu(allocator, input, rule, false) ? 0u : 1u;
        }
    }

    CHECK(mismatches == 0);
}

} // namespace case_mapping_icu_tests_file
