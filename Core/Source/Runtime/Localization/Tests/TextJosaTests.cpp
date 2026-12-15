#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/CodeTextId.h>
#include <Localization/CultureTag.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// josa 받침 판정 시험이다(Docs/Design/Localization 5.4절 "LZ4c 구현 규칙", 10장 josa 행): 쌍 10개의
// 형태, Text 끝 글자(한글 음절·조합형·숫자 묶음)와 건너뛰는 글자, 숫자 값의 한국어 읽기, 정할 수
// 없는 값의 두 형태, 판정용 풀이가 진단에 세지 않는 것.
namespace rocks {

namespace {

constexpr TextLiteral TextJosaTestAll =
    Loc("JosaTest.All",
        "{Name, josa, \xEC\x9D\x84}/{Name, josa, \xEC\x9D\xB4}/{Name, josa, \xEC\x9D\x80}/{Name, "
        "josa, \xEA\xB3\xBC}/"
        "{Name, josa, \xEC\x9C\xBC\xEB\xA1\x9C}/{Name, josa, \xEC\x95\x84}/{Name, josa, "
        "\xEC\x9D\xB4\xEB\x9E\x91}/{Name, josa, \xEC\x9D\xB4\xEB\x82\x98}/"
        "{Name, josa, \xEC\x9D\xB4\xEB\xA9\xB0}/{Name, josa, \xEC\x9D\xB4\xEC\x97\xAC}");
// 뒤 형태로 적어도 같은 쌍이다.
constexpr TextLiteral TextJosaTestTwo =
    Loc("JosaTest.Two", "{N, josa, \xEB\xA5\xBC} {N, josa, \xEB\xA1\x9C}");
constexpr TextLiteral TextJosaTestOpen =
    Loc("JosaTest.Open",
        "{Name}{Name, josa, \xEC\x9D\x84} {Name}{Name, josa, \xEC\x9C\xBC\xEB\xA1\x9C}");
constexpr TextLiteral TextJosaTestFile = Loc("JosaTest.File", "File");
constexpr TextLiteral TextJosaTestBook = Loc("JosaTest.Book", "Book");
constexpr TextLiteral TextJosaTestAlone = Loc("JosaTest.Alone", "{Name, josa, \xEC\x9D\xB4} open");
constexpr TextLiteral TextJosaTestBare = Loc("JosaTest.Bare", "{Name}{Name, josa, \xEC\x9D\x84}");
constexpr TextLiteral TextJosaTestLevel = Loc("JosaTest.Level", "Level {N}");
// josa가 {Name}보다 앞이라 판정용으로 한 번 더 푸는 pattern이다.
constexpr TextLiteral TextJosaTestBefore =
    Loc("JosaTest.Before", "{Name, josa, \xEC\x9D\x84} {Name}");
constexpr TextLiteral TextJosaTestObject =
    Loc("JosaTest.Object", "{Name}{Name, josa, \xEC\x9D\x84}");
constexpr TextLiteral TextJosaTestSelect = Loc(
    "JosaTest.Select",
    "{Kind, select, file {{Name}{Name, josa, \xEC\x9D\x84}} other {{Name, josa, \xEC\x9D\xB4}}}");
constexpr TextLiteral TextJosaTestStale = Loc("JosaTest.Stale", "Stale");
constexpr TextLiteral TextJosaTestDraft = Loc("JosaTest.Draft", "Draft");
constexpr TextLiteral TextJosaTestBroken = Loc("JosaTest.Broken", "Broken");
constexpr TextLiteral TextJosaTestHole = Loc("JosaTest.Hole", "{X}");
constexpr TextLiteral TextJosaTestPseudoBook = Loc("JosaTest.PseudoBook", "\xEC\xB1\x85");

constexpr StringView TextJosaTestConsonantForms =
    "\xEC\x9D\x84/\xEC\x9D\xB4/\xEC\x9D\x80/\xEA\xB3\xBC/\xEC\x9C\xBC\xEB\xA1\x9C/\xEC\x95\x84/"
    "\xEC\x9D\xB4\xEB\x9E\x91/\xEC\x9D\xB4\xEB\x82\x98/\xEC\x9D\xB4\xEB\xA9\xB0/"
    "\xEC\x9D\xB4\xEC\x97\xAC";
constexpr StringView TextJosaTestVowelForms =
    "\xEB\xA5\xBC/\xEA\xB0\x80/\xEB\x8A\x94/\xEC\x99\x80/\xEB\xA1\x9C/\xEC\x95\xBC/\xEB\x9E\x91/"
    "\xEB\x82\x98/\xEB\xA9\xB0/\xEC\x97\xAC";
constexpr StringView TextJosaTestRieulForms =
    "\xEC\x9D\x84/\xEC\x9D\xB4/\xEC\x9D\x80/\xEA\xB3\xBC/\xEB\xA1\x9C/\xEC\x95\x84/"
    "\xEC\x9D\xB4\xEB\x9E\x91/\xEC\x9D\xB4\xEB\x82\x98/\xEC\x9D\xB4\xEB\xA9\xB0/"
    "\xEC\x9D\xB4\xEC\x97\xAC";
constexpr StringView TextJosaTestBothForms =
    "\xEC\x9D\x84(\xEB\xA5\xBC)/\xEC\x9D\xB4(\xEA\xB0\x80)/\xEC\x9D\x80(\xEB\x8A\x94)/"
    "\xEA\xB3\xBC(\xEC\x99\x80)/(\xEC\x9C\xBC)\xEB\xA1\x9C/\xEC\x95\x84(\xEC\x95\xBC)/"
    "(\xEC\x9D\xB4)\xEB\x9E\x91/(\xEC\x9D\xB4)\xEB\x82\x98/(\xEC\x9D\xB4)\xEB\xA9\xB0/"
    "(\xEC\x9D\xB4)\xEC\x97\xAC";

constexpr StringView TextJosaTestConsonant = "\xEC\x9D\x84 \xEC\x9C\xBC\xEB\xA1\x9C";
constexpr StringView TextJosaTestRieul = "\xEC\x9D\x84 \xEB\xA1\x9C";
constexpr StringView TextJosaTestVowel = "\xEB\xA5\xBC \xEB\xA1\x9C";
constexpr StringView TextJosaTestBoth = "\xEC\x9D\x84(\xEB\xA5\xBC) (\xEC\x9C\xBC)\xEB\xA1\x9C";

// 한국어 빈 사슬 문맥이다(만들 수 없으면 시험 실패와 무효 문맥).
TextContextSnapshot TextJosaTestKorean() {
    auto made = TextContextSnapshot::Create(CultureTag::Parse("ko").Value(), {});
    CHECK(made);
    return made ? Move(made.Value()) : TextContextSnapshot();
}

// text를 한국어 문맥으로 푼 글자가 expected인지다.
bool TextJosaTestShows(const Text& text, StringView expected) {
    auto resolved = ResolveText(text, TextJosaTestKorean());
    CHECK(resolved);
    if (!resolved) {
        return false;
    }

    return resolved.Value().value.View() == expected;
}

// 값 하나를 {N, josa, 를} {N, josa, 로}로 푼 글자가 expected인지다.
bool TextJosaTestTwoShows(const Text& value, StringView expected) {
    return TextJosaTestShows(TextJosaTestTwo.Format({{"N", value}}), expected);
}

bool TextJosaTestNameShows(StringView name, StringView expected) {
    return TextJosaTestTwoShows(Text::FromValue(name), expected);
}

// 못 찾은 번역 알림을 센다.
class TextJosaTestObserver final : public TextTranslationObserver {
public:
    void OnTranslationMissing(const TextTranslationMiss&) noexcept override {
        ++count;
    }

    usize count = 0;
};

} // namespace

TEST(TextJosa_EveryPairFollowsTheFinalSound) {
    CHECK(TextJosaTestShows(TextJosaTestAll.Format({{"Name", Text::FromValue("\xEC\xB1\x85")}}),
                            TextJosaTestConsonantForms));
    CHECK(TextJosaTestShows(
        TextJosaTestAll.Format({{"Name", Text::FromValue("\xEC\x82\xAC\xEA\xB3\xBC")}}),
        TextJosaTestVowelForms));
    CHECK(TextJosaTestShows(
        TextJosaTestAll.Format({{"Name", Text::FromValue("\xEC\x84\x9C\xEC\x9A\xB8")}}),
        TextJosaTestRieulForms));
    CHECK(TextJosaTestShows(TextJosaTestAll.Format({{"Name", Text::FromValue("Rocks")}}),
                            TextJosaTestBothForms));
    // 받침 판정은 언어와 무관하다(원문 언어 문맥도 같다).
    auto source =
        ResolveText(TextJosaTestAll.Format({{"Name", Text::FromValue("\xEC\x82\xAC\xEA\xB3\xBC")}}),
                    TextContextSnapshot::Source());
    REQUIRE(source);
    CHECK(source.Value().value.View() == TextJosaTestVowelForms);
    // 뒤 형태로 적은 자리도 같은 쌍이다.
    CHECK(TextJosaTestNameShows("\xEC\xB1\x85", TextJosaTestConsonant));
    CHECK(TextJosaTestNameShows("\xEB\xAC\xBC", TextJosaTestRieul));
    CHECK(TextJosaTestNameShows("\xEB\x82\x98\xEB\xAC\xB4", TextJosaTestVowel));
    // ㄹ로 시작하는 겹받침(ㄺ·ㄼ)은 ㄹ이 아니라 받침 있음이다(닭으로, 여덟으로).
    CHECK(TextJosaTestNameShows("\xEB\x8B\xAD", TextJosaTestConsonant));
    CHECK(TextJosaTestNameShows("\xEC\x97\xAC\xEB\x8D\x9F", TextJosaTestConsonant));
}

TEST(TextJosa_TextDigitsAreReadAsKoreanNumbers) {
    // 영·일·이·삼·사·오·육·칠·팔·구.
    const StringView expected[] = {
        TextJosaTestConsonant, TextJosaTestRieul, TextJosaTestVowel,     TextJosaTestConsonant,
        TextJosaTestVowel,     TextJosaTestVowel, TextJosaTestConsonant, TextJosaTestRieul,
        TextJosaTestRieul,     TextJosaTestVowel,
    };
    constexpr StringView Digits = "0123456789";
    for (usize digit = 0; digit < Digits.ByteCount(); ++digit) {
        CHECK(TextJosaTestNameShows(Digits.SliceBytes(digit, 1), expected[digit]));
    }

    // 끝에서 이어진 숫자 묶음을 정수로 읽는다: 십·만·조·극, 0만 있으면 영.
    CHECK(TextJosaTestNameShows("10", TextJosaTestConsonant));
    CHECK(TextJosaTestNameShows("v2", TextJosaTestVowel));
    CHECK(TextJosaTestNameShows("0000", TextJosaTestConsonant));
    CHECK(TextJosaTestNameShows("1000000000000", TextJosaTestVowel));
    CHECK(TextJosaTestNameShows("1000000000000000000000000000000000000000000000000",
                                TextJosaTestConsonant));
    // 극(10^48) 위 단위는 정하지 않는다.
    CHECK(TextJosaTestNameShows("10000000000000000000000000000000000000000000000000000",
                                TextJosaTestBoth));
    // 같은 묶음 기호로 나눈 세 자리 묶음은 넘어 읽는다(조·만).
    CHECK(TextJosaTestNameShows("1,000,000,000,000", TextJosaTestVowel));
    CHECK(TextJosaTestNameShows("1.000.000.000.000", TextJosaTestVowel));
    CHECK(TextJosaTestNameShows("1\xE2\x80\xAF"
                                "000\xE2\x80\xAF"
                                "000\xE2\x80\xAF"
                                "000\xE2\x80\xAF"
                                "000",
                                TextJosaTestVowel));
    CHECK(TextJosaTestNameShows("10,00,000", TextJosaTestConsonant));
    CHECK(TextJosaTestNameShows("123,456,000", TextJosaTestConsonant));
    // 맨 오른쪽 묶음이 세 자리가 아니거나 기호가 바뀌거나 왼쪽 묶음이 길면 소수점이다(끝 숫자
    // 하나 — 영).
    CHECK(TextJosaTestNameShows("12,50", TextJosaTestConsonant));
    CHECK(TextJosaTestNameShows("3.10000000000000", TextJosaTestConsonant));
    CHECK(TextJosaTestNameShows("1,000,000,000.000", TextJosaTestConsonant));
    CHECK(TextJosaTestNameShows("1000000000000.000", TextJosaTestConsonant));
    CHECK(TextJosaTestNameShows("1.5", TextJosaTestVowel));
    CHECK(TextJosaTestNameShows("3.0", TextJosaTestConsonant));
    // 숫자 사이가 아닌 기호는 묶음을 끊는다.
    CHECK(TextJosaTestNameShows("Item, 000", TextJosaTestConsonant));
    CHECK(TextJosaTestNameShows(",000000000000", TextJosaTestConsonant));
    // 전각 숫자도 숫자다.
    CHECK(TextJosaTestNameShows("\xEF\xBC\x93", TextJosaTestConsonant));
    CHECK(TextJosaTestNameShows(
        "\xEF\xBC\x91\xEF\xBC\x90\xEF\xBC\x90\xEF\xBC\x90\xEF\xBC\x90\xEF\xBC\x90",
        TextJosaTestConsonant));
    // Integer와 다른 Format의 결과도 푼 글자로 본다.
    CHECK(TextJosaTestTwoShows(Text::Integer(1000000000000), TextJosaTestVowel));
    CHECK(TextJosaTestTwoShows(TextJosaTestLevel.Format({{"N", 7}}), TextJosaTestRieul));
}

TEST(TextJosa_NumberValuesAreReadAsKoreanNumbers) {
    const auto shows = [](const TextArgumentValue& value, StringView expected) {
        return TextJosaTestShows(TextJosaTestTwo.Format({{"N", value}}), expected);
    };

    CHECK(shows(0, TextJosaTestConsonant));
    CHECK(shows(2, TextJosaTestVowel));
    CHECK(shows(10, TextJosaTestConsonant));
    CHECK(shows(100, TextJosaTestConsonant));
    CHECK(shows(1000, TextJosaTestConsonant));
    CHECK(shows(10000, TextJosaTestConsonant));
    CHECK(shows(100000, TextJosaTestConsonant));
    CHECK(shows(100000000, TextJosaTestConsonant));
    // 1조·10조는 조(받침 없음), 1경은 경이다.
    CHECK(shows(int64{1000000000000}, TextJosaTestVowel));
    CHECK(shows(int64{10000000000000}, TextJosaTestVowel));
    CHECK(shows(int64{10000000000000000}, TextJosaTestConsonant));
    CHECK(shows(uint64{18446744073709551615ULL}, TextJosaTestVowel));
    // 부호는 보지 않는다(마이너스 삼).
    CHECK(shows(-3, TextJosaTestConsonant));
    CHECK(shows(int64{-1000000000000}, TextJosaTestVowel));
    // 소수는 마지막 소수 숫자 하나다(1.5 오, 0.001 일). 2.0은 "2"로 보인다.
    CHECK(shows(1.5, TextJosaTestVowel));
    CHECK(shows(0.001, TextJosaTestRieul));
    CHECK(shows(2.0, TextJosaTestVowel));
    // 보이는 값으로 읽는다(0.0004는 "0", -0.0004는 "-0" — 영).
    CHECK(shows(0.0004, TextJosaTestConsonant));
    CHECK(shows(-0.0004, TextJosaTestConsonant));
    // 10^20·10^22는 해(받침 없음)다.
    CHECK(shows(1e20, TextJosaTestVowel));
    CHECK(shows(1e22, TextJosaTestVowel));
    // NaN·무한대는 정하지 않는다.
    CHECK(shows(platform::PlatformMath::QuietNaN<double>(), TextJosaTestBoth));
    CHECK(shows(platform::PlatformMath::Infinity<double>(), TextJosaTestBoth));
    CHECK(shows(-platform::PlatformMath::Infinity<double>(), TextJosaTestBoth));
}

TEST(TextJosa_ClosingMarksSpacesAndInvisiblesAreSkipped) {
    CHECK(TextJosaTestNameShows("\xEC\xB1\x85)", TextJosaTestConsonant));
    CHECK(TextJosaTestNameShows("\xEC\x82\xAC\xEA\xB3\xBC\xE3\x80\x8D", TextJosaTestVowel));
    CHECK(TextJosaTestNameShows("\xEC\x84\x9C\xEC\x9A\xB8\xE2\x80\x9D", TextJosaTestRieul));
    CHECK(TextJosaTestNameShows("\xEC\xB1\x85\"", TextJosaTestConsonant));
    CHECK(TextJosaTestNameShows("\xEC\x82\xAC\xEA\xB3\xBC \t\n", TextJosaTestVowel));
    CHECK(TextJosaTestNameShows("\xEC\xB1\x85\xEF\xBC\x89", TextJosaTestConsonant));
    CHECK(TextJosaTestNameShows("\xEC\x82\xAC\xEA\xB3\xBC\xE2\x80\x8F", TextJosaTestVowel));
    CHECK(TextJosaTestNameShows(
        "\xEC\x84\x9C\xEC\x9A\xB8 ) \" ' \xE3\x80\x8D\xE3\x80\x8F\xE2\x80\x99\xE3\x80\x80",
        TextJosaTestRieul));
    CHECK(TextJosaTestNameShows("12]", TextJosaTestVowel));
    // 여는 괄호는 건너뛰지 않는다. 건너뛸 글자만 있으면 정하지 않는다.
    CHECK(TextJosaTestNameShows("\xEC\xB1\x85(", TextJosaTestBoth));
    CHECK(TextJosaTestNameShows(") \" ", TextJosaTestBoth));
}

TEST(TextJosa_DecomposedHangulIsRead) {
    // NFD 각(U+1100 U+1161 U+11A8)·가(U+1100 U+1161)·갈(U+1100 U+1161 U+11AF)이다.
    CHECK(TextJosaTestNameShows("\xE1\x84\x80\xE1\x85\xA1\xE1\x86\xA8", TextJosaTestConsonant));
    CHECK(TextJosaTestNameShows("\xE1\x84\x80\xE1\x85\xA1", TextJosaTestVowel));
    CHECK(TextJosaTestNameShows("\xE1\x84\x80\xE1\x85\xA1\xE1\x86\xAF", TextJosaTestRieul));
    // 첫소리만 있는 글자는 정하지 않는다.
    CHECK(TextJosaTestNameShows("\xE1\x84\x80", TextJosaTestBoth));
}

TEST(TextJosa_UndecidableValuesWriteBothForms) {
    CHECK(TextJosaTestNameShows("Rocks", TextJosaTestBoth));
    CHECK(TextJosaTestNameShows("\xE6\xBC\xA2", TextJosaTestBoth));
    CHECK(TextJosaTestNameShows("%", TextJosaTestBoth));
    CHECK(TextJosaTestNameShows("\xE3\x84\xB1", TextJosaTestBoth));
    CHECK(TextJosaTestNameShows("", TextJosaTestBoth));
}

TEST(TextJosa_TranslatedArgumentsAreJudgedOnceForDiagnostics) {
    const CatalogEntry entries[] = {{CodeKeyTextId("JosaTest.File"),
                                     CodeTextSourceRevision(TextJosaTestFile.Source()),
                                     "\xED\x8C\x8C\xEC\x9D\xBC"}};
    auto catalog = CatalogSnapshot::Create("ko", 1, Span<const CatalogEntry>(entries));
    REQUIRE(catalog);
    SystemAllocator allocator;
    auto observer = SharedPtr<TextJosaTestObserver>::TryMake(allocator);
    REQUIRE(observer);
    auto korean = TextContextSnapshot::Create(CultureTag::Parse("ko").Value(),
                                              Span<const CatalogSnapshot>(&catalog.Value(), 1),
                                              observer.Value());
    REQUIRE(korean);

    // 번역된 인자는 번역의 끝 글자로 고른다(파일 — ㄹ). 원문 언어는 File이라 두 형태다.
    auto file = ResolveText(TextJosaTestOpen.Format({{"Name", TextJosaTestFile}}), korean.Value());
    REQUIRE(file);
    CHECK(file.Value().value.View() ==
          StringView("\xED\x8C\x8C\xEC\x9D\xBC\xEC\x9D\x84 \xED\x8C\x8C\xEC\x9D\xBC\xEB\xA1\x9C"));
    // 패턴(번역 없음)만 센다 — 판정용 풀이는 세지 않는다.
    CHECK(file.Value().diagnostics.missingTranslations == 1);
    CHECK(observer.Value()->count == 1);

    auto source = ResolveText(TextJosaTestOpen.Format({{"Name", TextJosaTestFile}}),
                              TextContextSnapshot::Source());
    REQUIRE(source);
    CHECK(source.Value().value.View() ==
          StringView("File\xEC\x9D\x84(\xEB\xA5\xBC) File(\xEC\x9C\xBC)\xEB\xA1\x9C"));

    // 번역이 없는 인자는 넣은 두 자리만 센다(패턴 1 + 인자 2).
    auto book = ResolveText(TextJosaTestOpen.Format({{"Name", TextJosaTestBook}}), korean.Value());
    REQUIRE(book);
    CHECK(book.Value().value.View() ==
          StringView("Book\xEC\x9D\x84(\xEB\xA5\xBC) Book(\xEC\x9C\xBC)\xEB\xA1\x9C"));
    CHECK(book.Value().diagnostics.missingTranslations == 3);
    CHECK(observer.Value()->count == 4);
}

TEST(TextJosa_AloneAndMissingArguments) {
    // josa 자리만 따로 써도 인자 값으로 고른다.
    CHECK(TextJosaTestShows(
        TextJosaTestAlone.Format({{"Name", Text::FromValue("\xED\x8C\x8C\xEC\x9D\xBC")}}),
        StringView("\xEC\x9D\xB4 open")));
    CHECK(TextJosaTestShows(
        TextJosaTestAlone.Format({{"Name", Text::FromValue("\xEB\xA9\x94\xEB\x89\xB4")}}),
        StringView("\xEA\xB0\x80 open")));

    // 값이 없는 자리는 원문 그대로이고 센다.
    auto bare = ResolveText(TextJosaTestBare, TextJosaTestKorean());
    REQUIRE(bare);
    CHECK(bare.Value().value.View() == StringView("{Name}{Name, josa, \xEC\x9D\x84}"));
    CHECK(bare.Value().diagnostics.missingArguments == 2);

    // 번역이 없는 인자를 josa 자리에만 쓰면 그 인자는 세지 않는다(보이지 않는다 — 패턴만 센다).
    SystemAllocator allocator;
    auto observer = SharedPtr<TextJosaTestObserver>::TryMake(allocator);
    REQUIRE(observer);
    const CatalogEntry entries[] = {{CodeKeyTextId("JosaTest.File"),
                                     CodeTextSourceRevision(TextJosaTestFile.Source()),
                                     "\xED\x8C\x8C\xEC\x9D\xBC"}};
    auto catalog = CatalogSnapshot::Create("ko", 1, Span<const CatalogEntry>(entries));
    REQUIRE(catalog);
    auto korean = TextContextSnapshot::Create(CultureTag::Parse("ko").Value(),
                                              Span<const CatalogSnapshot>(&catalog.Value(), 1),
                                              observer.Value());
    REQUIRE(korean);
    auto alone =
        ResolveText(TextJosaTestAlone.Format({{"Name", TextJosaTestBook}}), korean.Value());
    REQUIRE(alone);
    CHECK(alone.Value().value.View() == StringView("\xEC\x9D\xB4(\xEA\xB0\x80) open"));
    CHECK(alone.Value().diagnostics.missingTranslations == 1);
    CHECK(observer.Value()->count == 1);
}

TEST(TextJosa_JudgingDoesNotCountAnyDiagnostic) {
    const CatalogEntry entries[] = {
        {CodeKeyTextId("JosaTest.Stale"), CodeTextSourceRevision(TextJosaTestStale.Source()) + 1,
         "\xEB\x82\xA1\xEC\x9D\x8C"},
        {CodeKeyTextId("JosaTest.Draft"), CodeTextSourceRevision(TextJosaTestDraft.Source()),
         "\xEC\xB4\x88\xEC\x95\x88", true},
        {CodeKeyTextId("JosaTest.Broken"), CodeTextSourceRevision(TextJosaTestBroken.Source()),
         "{"},
    };
    auto catalog = CatalogSnapshot::Create("ko", 1, Span<const CatalogEntry>(entries));
    REQUIRE(catalog);
    SystemAllocator allocator;
    auto observer = SharedPtr<TextJosaTestObserver>::TryMake(allocator);
    REQUIRE(observer);
    auto korean = TextContextSnapshot::Create(CultureTag::Parse("ko").Value(),
                                              Span<const CatalogSnapshot>(&catalog.Value(), 1),
                                              observer.Value());
    REQUIRE(korean);

    // 낡은 번역: 원문 Stale이 보이고 낡음 1(넣은 자리만), 관찰자는 패턴 누락과 낡음 둘.
    auto stale =
        ResolveText(TextJosaTestBefore.Format({{"Name", TextJosaTestStale}}), korean.Value());
    REQUIRE(stale);
    CHECK(stale.Value().value.View() == StringView("\xEC\x9D\x84(\xEB\xA5\xBC) Stale"));
    CHECK(stale.Value().diagnostics.staleTranslations == 1);
    CHECK(stale.Value().diagnostics.missingTranslations == 1);
    CHECK(observer.Value()->count == 2);

    // 확정 전 번역: 쓰고(초안 — ㄴ 받침) 한 번 센다.
    auto draft =
        ResolveText(TextJosaTestBefore.Format({{"Name", TextJosaTestDraft}}), korean.Value());
    REQUIRE(draft);
    CHECK(draft.Value().value.View() == StringView("\xEC\x9D\x84 \xEC\xB4\x88\xEC\x95\x88"));
    CHECK(draft.Value().diagnostics.unacceptedTranslations == 1);
    CHECK(observer.Value()->count == 3);

    // 문법이 틀린 번역: 원문으로 대신하고 한 번 센다.
    auto broken =
        ResolveText(TextJosaTestBefore.Format({{"Name", TextJosaTestBroken}}), korean.Value());
    REQUIRE(broken);
    CHECK(broken.Value().value.View() == StringView("\xEC\x9D\x84(\xEB\xA5\xBC) Broken"));
    CHECK(broken.Value().diagnostics.invalidTranslations == 1);
    CHECK(observer.Value()->count == 4);

    // 인자 안의 빠진 인자: 넣은 자리만 센다. 인자의 번역 누락도 한 번이다.
    auto hole =
        ResolveText(TextJosaTestBefore.Format({{"Name", TextJosaTestHole}}), korean.Value());
    REQUIRE(hole);
    CHECK(hole.Value().value.View() == StringView("\xEC\x9D\x84(\xEB\xA5\xBC) {X}"));
    CHECK(hole.Value().diagnostics.missingArguments == 1);
    CHECK(hole.Value().diagnostics.missingTranslations == 2);
    CHECK(observer.Value()->count == 6);
}

TEST(TextJosa_SelectCasesAndDepthLimits) {
    const Text book = Text::FromValue("\xEC\xB1\x85");
    CHECK(
        TextJosaTestShows(TextJosaTestSelect.Format({{"Kind", Invariant("file")}, {"Name", book}}),
                          StringView("\xEC\xB1\x85\xEC\x9D\x84")));
    CHECK(TextJosaTestShows(TextJosaTestSelect.Format({{"Kind", Invariant("x")}, {"Name", book}}),
                            StringView("\xEC\x9D\xB4")));

    // josa 자리만 있는 pattern은 판정용 풀이가 인자를 푼다 — 그 깊이도 한도 안이어야 한다.
    const Text level = TextJosaTestAlone.Format({{"Name", TextJosaTestLevel.Format({{"N", 7}})}});
    TextResolveLimits shallow;
    shallow.maxDepth = 2;
    auto failed = ResolveText(level, TextJosaTestKorean(), shallow);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::CapacityExceeded);
    TextResolveLimits enough;
    enough.maxDepth = 3;
    auto resolved = ResolveText(level, TextJosaTestKorean(), enough);
    REQUIRE(resolved);
    CHECK(resolved.Value().value.View() == StringView("\xEC\x9D\xB4 open"));
}

TEST(TextJosa_PseudoArgumentsAreJudgedAsShown) {
    if (IsReleaseBuild) {
        return;
    }

    auto pseudo = TextContextSnapshot::Create(CultureTag::Parse("pseudo").Value(), {});
    REQUIRE(pseudo);
    // Localized 인자는 [책!]로 보여 끝이 !라 두 형태다. Invariant 한글 인자는 그대로라 고른다.
    auto localized =
        ResolveText(TextJosaTestObject.Format({{"Name", TextJosaTestPseudoBook}}), pseudo.Value());
    REQUIRE(localized);
    CHECK(localized.Value().value.View().Find("[\xEC\xB1\x85!]\xEC\x9D\x84(\xEB\xA5\xBC)",
                                              StringComparison::CaseSensitive) != IndexNone);
    auto invariant = ResolveText(
        TextJosaTestBefore.Format({{"Name", Text::FromValue("\xEC\xB1\x85")}}), pseudo.Value());
    REQUIRE(invariant);
    CHECK(invariant.Value().value.View().Find("\xEC\x9D\x84 \xEC\xB1\x85",
                                              StringComparison::CaseSensitive) != IndexNone);
}

} // namespace rocks
