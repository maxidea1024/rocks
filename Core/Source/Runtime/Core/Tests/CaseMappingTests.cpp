#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/CaseMapping.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <stdio.h>
#include "UcdTestSupport.h"

using namespace rocks;
namespace case_mapping_tests_file {

using namespace rocks::test::ucd;

// 언어별 대소문자 바꾸기를 UCD 18.0.0 원본과 언어 규칙의 문장으로 확인한다. vendored ICU와의 전수
// 대조는 TextLayoutBackend의 CaseMappingIcuTests가 한다.
namespace {

constexpr CaseMappingLanguage AllLanguages[] = {
    CaseMappingLanguage::Root, CaseMappingLanguage::Turkic, CaseMappingLanguage::Lithuanian,
    CaseMappingLanguage::Greek, CaseMappingLanguage::Armenian};

bool ShowsUpper(StringView input, CaseMappingLanguage language, StringView expected) noexcept {
    SystemAllocator allocator;
    StringBuilder<256> out(allocator);
    return TryToUpper(input, language, out) && out.View() == expected;
}

bool ShowsLower(StringView input, CaseMappingLanguage language, StringView expected) noexcept {
    SystemAllocator allocator;
    StringBuilder<256> out(allocator);
    return TryToLower(input, language, out) && out.View() == expected;
}

// SpecialCasing.txt 한 줄의 조건 field에서 언어 규칙을 읽는다("tr"·"az"·"lt"만 있다).
CaseMappingLanguage LineLanguage(StringView condition) noexcept {
    return condition == "lt" ? CaseMappingLanguage::Lithuanian : CaseMappingLanguage::Turkic;
}

} // namespace

TEST(CaseMapping_MatchesEverySpecialCasingLine) {
    SystemAllocator allocator;
    Array<char> text(allocator);
    REQUIRE(ReadUcd("SpecialCasing.txt", text));
    usize unconditional = 0;
    usize conditional = 0;
    bool same = true;
    ForEachLine(text, [&](StringView line, StringView) noexcept {
        const StringView condition = Field(line, 4);
        // 앞뒤 글자를 보는 조건은 아래 문장 시험이 확인한다. 언어만 있는 줄은 여기서 본다.
        if (!condition.IsEmpty()) {
            ++conditional;
            if (condition.ByteCount() != 2) {
                return;
            }
        } else {
            ++unconditional;
        }

        const CaseMappingLanguage language =
            condition.IsEmpty() ? CaseMappingLanguage::Root : LineLanguage(condition);
        StringBuilder<64> input(allocator);
        StringBuilder<64> lower(allocator);
        StringBuilder<64> upper(allocator);
        const bool matches = AppendSequence(Field(line, 0), input) &&
                             AppendSequence(Field(line, 1), lower) &&
                             AppendSequence(Field(line, 3), upper) &&
                             ShowsLower(input.View(), language, lower.View()) &&
                             ShowsUpper(input.View(), language, upper.View());
        if (!matches) {
            printf("SpecialCasing mismatch: %.*s\n", static_cast<int>(line.ByteCount()),
                   line.Data());
            same = false;
        }
    });
    CHECK(same);
    // 줄 수가 바뀌면 새 규칙이 들어온 것이다(조건 줄은 표 생성기도 지킨다).
    CHECK(unconditional == 104);
    CHECK(conditional == 16);
}

TEST(CaseMapping_MatchesEverySimpleMapping) {
    SystemAllocator allocator;
    Array<char> special(allocator);
    Array<char> data(allocator);
    REQUIRE(ReadUcd("SpecialCasing.txt", special));
    REQUIRE(ReadUcd("UnicodeData.txt", data));
    Array<uint32> upper(allocator);
    Array<uint32> lower(allocator);
    REQUIRE(upper.TryResize(CodePointLimit));
    REQUIRE(lower.TryResize(CodePointLimit));
    for (uint32 point = 0; point < CodePointLimit; ++point) {
        upper[point] = point;
        lower[point] = point;
    }

    ForEachLine(data, [&](StringView line, StringView) noexcept {
        usize position = 0;
        const uint32 point = ParseHex(Field(line, 0), position);
        const StringView upperField = Field(line, 12);
        const StringView lowerField = Field(line, 13);
        position = 0;
        upper[point] = upperField.IsEmpty() ? point : ParseHex(upperField, position);
        position = 0;
        lower[point] = lowerField.IsEmpty() ? point : ParseHex(lowerField, position);
    });
    // 조건 없는 전체 대응이 있는 글자는 위 시험이 본다(0은 건너뛰는 표시다).
    ForEachLine(special, [&](StringView line, StringView) noexcept {
        if (Field(line, 4).IsEmpty()) {
            usize position = 0;
            const uint32 point = ParseHex(Field(line, 0), position);
            upper[point] = 0;
            lower[point] = 0;
        }
    });

    usize mismatches = 0;
    for (uint32 point = 1; point < CodePointLimit; ++point) {
        if (!IsUnicodeScalar(point) || upper[point] == 0) {
            continue;
        }

        StringBuilder<16> input(allocator);
        StringBuilder<16> expectedUpper(allocator);
        StringBuilder<16> expectedLower(allocator);
        REQUIRE(input.TryAppendCodePoint(point) && expectedUpper.TryAppendCodePoint(upper[point]) &&
                expectedLower.TryAppendCodePoint(lower[point]));
        if (!ShowsUpper(input.View(), CaseMappingLanguage::Root, expectedUpper.View()) ||
            !ShowsLower(input.View(), CaseMappingLanguage::Root, expectedLower.View())) {
            if (mismatches == 0) {
                printf("first simple mapping mismatch: U+%04X\n", point);
            }

            ++mismatches;
        }
    }

    CHECK(mismatches == 0);
}

TEST(CaseMapping_RootRulesHandleLengthAndFinalSigma) {
    constexpr CaseMappingLanguage Root = CaseMappingLanguage::Root;
    CHECK(ShowsUpper("", Root, ""));
    CHECK(ShowsUpper("Hello, World 42!", Root, "HELLO, WORLD 42!"));
    CHECK(ShowsLower("Hello, World 42!", Root, "hello, world 42!"));
    CHECK(ShowsUpper("Stra\u00DFe \u0149 \uFB01", Root, "STRASSE \u02BCN FI"));
    CHECK(ShowsLower("STRASSE", Root, "strasse"));
    CHECK(ShowsLower("\u0130", Root, "i\u0307"));
    CHECK(ShowsUpper("\uD55C\uAE00 kana \u30AB", Root, "\uD55C\uAE00 KANA \u30AB"));

    // 낱말 끝의 Σ만 ς다. 사이의 Case_Ignorable(작은따옴표·결합 부호)은 건너뛴다.
    CHECK(ShowsLower("\u039F\u0394\u039F\u03A3 \u039F\u0394\u039F\u03A3.", Root,
                     "\u03BF\u03B4\u03BF\u03C2 \u03BF\u03B4\u03BF\u03C2."));
    CHECK(ShowsLower("\u03A3", Root, "\u03C3"));
    CHECK(ShowsLower("\u0391\u03A3'\u0391", Root, "\u03B1\u03C3'\u03B1"));
    CHECK(ShowsLower("\u0391\u03A3' \u0391", Root, "\u03B1\u03C2' \u03B1"));
    CHECK(ShowsLower("\u0391\u0301\u03A3", Root, "\u03B1\u0301\u03C2"));
    CHECK(ShowsLower("1\u03A3", Root, "1\u03C3"));
    // 그리스어 강세는 그리스어 규칙에서만 뺀다.
    CHECK(ShowsUpper("\u0386\u03BB\u03C6\u03B1", Root, "\u0386\u039B\u03A6\u0391"));
}

TEST(CaseMapping_TurkicPairsDottedAndDotlessI) {
    constexpr CaseMappingLanguage Turkic = CaseMappingLanguage::Turkic;
    CHECK(ShowsUpper("diz \u0131l\u0131k", Turkic, "D\u0130Z ILIK"));
    CHECK(ShowsLower("D\u0130Z ILIK", Turkic, "diz \u0131l\u0131k"));
    // I 뒤의 윗점은 i와 합쳐진다. 사이에 아래 부호가 있어도 같다.
    CHECK(ShowsLower("I\u0307", Turkic, "i"));
    CHECK(ShowsLower("I\u0323\u0307", Turkic, "i\u0323"));
    // 다른 위쪽 부호가 막으면 그대로다.
    CHECK(ShowsLower("I\u0301\u0307", Turkic, "\u0131\u0301\u0307"));
    CHECK(ShowsLower("A\u0307", Turkic, "a\u0307"));
    CHECK(ShowsUpper("\u00DF", Turkic, "SS"));
}

TEST(CaseMapping_LithuanianKeepsTheDotUnderAccents) {
    constexpr CaseMappingLanguage Lithuanian = CaseMappingLanguage::Lithuanian;
    CHECK(ShowsLower("I J \u012E", Lithuanian, "i j \u012F"));
    CHECK(ShowsLower("I\u0300 J\u0301 \u012E\u0303", Lithuanian,
                     "i\u0307\u0300 j\u0307\u0301 \u012F\u0307\u0303"));
    CHECK(ShowsLower("I\u0323\u0301", Lithuanian, "i\u0307\u0323\u0301"));
    CHECK(ShowsLower("\u00CC\u00CD\u0128", Lithuanian, "i\u0307\u0300i\u0307\u0301i\u0307\u0303"));
    CHECK(ShowsUpper("i\u0307\u0300 j\u0307 \u012F\u0307\u0303", Lithuanian,
                     "I\u0300 J \u012E\u0303"));
    CHECK(ShowsUpper("a\u0307", Lithuanian, "A\u0307"));
    // 점을 빼는 것은 리투아니아어뿐이다.
    CHECK(ShowsUpper("i\u0307", CaseMappingLanguage::Root, "I\u0307"));
}

TEST(CaseMapping_GreekUppercaseDropsAccents) {
    constexpr CaseMappingLanguage Greek = CaseMappingLanguage::Greek;
    CHECK(ShowsUpper("\u03AC\u03B4\u03B9\u03BA\u03BF\u03C2, "
                     "\u03BA\u03B5\u03AF\u03BC\u03B5\u03BD\u03BF, \u03AF\u03C1\u03B9\u03B4\u03B1",
                     Greek,
                     "\u0391\u0394\u0399\u039A\u039F\u03A3, "
                     "\u039A\u0395\u0399\u039C\u0395\u039D\u039F, \u0399\u03A1\u0399\u0394\u0391"));
    CHECK(ShowsUpper("\u03A0\u03B1\u03C4\u03AC\u03C4\u03B1, \u0391\u03AD\u03C1\u03B1\u03C2, "
                     "\u039C\u03C5\u03C3\u03C4\u03AE\u03C1\u03B9\u03BF",
                     Greek,
                     "\u03A0\u0391\u03A4\u0391\u03A4\u0391, \u0391\u0395\u03A1\u0391\u03A3, "
                     "\u039C\u03A5\u03A3\u03A4\u0397\u03A1\u0399\u039F"));
    // 갈림표는 남고, 앞 모음에서 강세를 뺐으면 뒤의 ι·υ에 갈림표가 생긴다.
    CHECK(ShowsUpper("\u039C\u03B1\u0390\u03BF\u03C5, \u03A0\u03CC\u03C1\u03BF\u03C2, "
                     "\u03A1\u03CD\u03B8\u03BC\u03B9\u03C3\u03B7",
                     Greek,
                     "\u039C\u0391\u03AA\u039F\u03A5, \u03A0\u039F\u03A1\u039F\u03A3, "
                     "\u03A1\u03A5\u0398\u039C\u0399\u03A3\u0397"));
    CHECK(ShowsUpper("\u03B0, \u03A4\u03B7\u03C1\u03CE, \u039C\u03AC\u03B9\u03BF\u03C2, "
                     "\u03AC\u03C5\u03BB\u03BF\u03C2",
                     Greek,
                     "\u03AB, \u03A4\u0397\u03A1\u03A9, \u039C\u0391\u03AA\u039F\u03A3, "
                     "\u0391\u03AB\u039B\u039F\u03A3"));
    CHECK(ShowsUpper("\u0391\u03AB\u039B\u039F\u03A3", Greek, "\u0391\u03AB\u039B\u039F\u03A3"));
    // 홀로 선 ή만 강세를 남긴다.
    CHECK(ShowsUpper(
        "\u0386\u03BA\u03BB\u03B9\u03C4\u03B1 \u03C1\u03AE\u03BC\u03B1\u03C4\u03B1 \u03AE "
        "\u03AC\u03BA\u03BB\u03B9\u03C4\u03B5\u03C2 \u03BC\u03B5\u03C4\u03BF\u03C7\u03AD\u03C2",
        Greek,
        "\u0391\u039A\u039B\u0399\u03A4\u0391 \u03A1\u0397\u039C\u0391\u03A4\u0391 \u0389 "
        "\u0391\u039A\u039B\u0399\u03A4\u0395\u03A3 \u039C\u0395\u03A4\u039F\u03A7\u0395\u03A3"));
    CHECK(ShowsUpper("\u03B7\u0301", Greek, "\u0397\u0301"));
    CHECK(ShowsUpper("\u03AE\u03C4\u03B1", Greek, "\u0397\u03A4\u0391"));
    // 숨표를 빼고 아래 이오타는 Ι가 된다.
    CHECK(ShowsUpper("\u1F18\u03C0\u03B5\u03B9\u03B4\u1F74 \u1F21 "
                     "\u1F00\u03BD\u03B1\u03B3\u03BD\u03CE\u03C1\u03B9\u03C3\u03B7",
                     Greek,
                     "\u0395\u03A0\u0395\u0399\u0394\u0397 \u0397 "
                     "\u0391\u039D\u0391\u0393\u039D\u03A9\u03A1\u0399\u03A3\u0397"));
    CHECK(ShowsUpper("\u1FB3 \u1FF3", Greek, "\u0391\u0399 \u03A9\u0399"));
    // 풀어 쓴 글자도 같고, 그리스어가 아닌 글자는 root 규칙이다.
    CHECK(ShowsUpper("\u03B1\u0301\u03BB\u03C6\u03B1", Greek, "\u0391\u039B\u03A6\u0391"));
    CHECK(ShowsUpper("\u00E9 \u00DF", Greek, "\u00C9 SS"));
    CHECK(ShowsLower("\u0386\u039B\u03A6\u0391\u03A3", Greek, "\u03AC\u03BB\u03C6\u03B1\u03C2"));
}

TEST(CaseMapping_ArmenianLigatureFollowsTheLanguage) {
    CHECK(ShowsUpper("\u0587", CaseMappingLanguage::Armenian, "\u0535\u054E"));
    CHECK(ShowsUpper("\u0587", CaseMappingLanguage::Root, "\u0535\u0552"));
    CHECK(ShowsUpper("\u0562\u0561\u0580\u0587", CaseMappingLanguage::Armenian,
                     "\u0532\u0531\u0550\u0535\u054E"));
}

TEST(CaseMapping_FailuresLeaveTheOutputAlone) {
    SystemAllocator backing;
    for (const CaseMappingLanguage language : AllLanguages) {
        StringBuilder<64> out(backing);
        REQUIRE(out.TryAppend("kept "));
        const StringView broken[] = {StringView("a\xC0\xAF", 3), StringView("\xED\xA0\x80", 3),
                                     StringView("abc\xE2\x82", 5), StringView("\xFF", 1)};
        for (const StringView input : broken) {
            auto upper = TryToUpper(input, language, out);
            auto lower = TryToLower(input, language, out);
            CHECK(!upper && upper.Error() == ErrorCode::InvalidArgument);
            CHECK(!lower && lower.Error() == ErrorCode::InvalidArgument);
        }

        CHECK(out.View() == StringView("kept "));
        // 결과는 out 뒤에 붙는다.
        REQUIRE(TryToUpper("x1", language, out));
        CHECK(out.View() == StringView("kept X1"));
    }

    // 64 MiB를 넘는 입력은 내용을 읽기 전에 거부한다(뷰의 길이만 크다).
    StringBuilder<64> out(backing);
    REQUIRE(out.TryAppend("kept "));
    const char byte = 'a';
    const StringView huge(&byte, (usize{64} << 20) + 1);
    auto tooLong = TryToUpper(huge, CaseMappingLanguage::Root, out);
    CHECK(!tooLong && tooLong.Error() == ErrorCode::Overflow);

    // 고정 크기 builder는 Unicode.h의 함수처럼 잘라 담고 성공한다.
    char storage[8];
    FixedStringBuilder fixed{Span<char>(storage)};
    REQUIRE(fixed.TryAppend("ab"));
    REQUIRE(TryToUpper("xxxxxxxxxxxx", CaseMappingLanguage::Root, fixed));
    CHECK(fixed.Truncated());
    CHECK(fixed.View().StartsWith("abXXXX"));

    // 임시 저장소(256)와 out(64)을 모두 넘는 결과다.
    char input[400];
    for (char& letter : input) {
        letter = 'a';
    }

    test::NFailAllocator failing(backing);
    bool succeeded = false;
    constexpr uint64 MaxAttempts = 16;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !succeeded; ++attempt) {
        StringBuilder<64> target(failing);
        REQUIRE(target.TryAppend("kept "));
        failing.FailOnAttempt(attempt);
        auto mapped =
            TryToUpper(StringView(input, sizeof(input)), CaseMappingLanguage::Root, target);
        failing.DisableFailure();
        succeeded = static_cast<bool>(mapped);
        if (succeeded) {
            CHECK(target.View().ByteCount() == sizeof(input) + 5);
        } else {
            CHECK(mapped.Error() == ErrorCode::OutOfMemory);
            CHECK(target.View() == StringView("kept "));
        }
    }

    CHECK(succeeded);
}

} // namespace case_mapping_tests_file
