#include <TestSupport/Test.h>
#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/CultureTag.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>

// pseudo 언어(Docs/Design/Localization 8.5절 "LZ3g 구현 규칙"): 태그 판정, 문맥, 해석 때 변환
// golden. 출시 빌드는 pseudo 문맥이 Unsupported이므로 그 분기만 본다(런타임 IsReleaseBuild).
using namespace rocks;

namespace pseudo_text_tests_file {

namespace {

constexpr TextId DataId{0x5053454544415441ULL, 1};
constexpr uint64 DataRevision = 7;

// pseudo 문맥을 만든다. 출시 빌드면 Unsupported인지 보고 거짓이다(그 시험은 거기서 끝난다).
bool MakePseudo(TextContextSnapshot& out, StringView tag = "pseudo") {
    auto made = TextContextSnapshot::Create(CultureTag::Parse(tag).Value(), {});
    if (IsReleaseBuild) {
        CHECK(!made);
        CHECK(made.Error() == ErrorCode::Unsupported);
        return false;
    }

    CHECK(made);
    if (!made) {
        return false;
    }

    out = Move(made.Value());
    return true;
}

void CheckPseudo(const Text& text, StringView expected) {
    TextContextSnapshot pseudo;
    if (!MakePseudo(pseudo)) {
        return;
    }

    auto resolved = ResolveText(text, pseudo);
    REQUIRE(resolved);
    CHECK(resolved.Value().value.View() == expected);
}

// 에셋 문구(서식 문법으로 읽는 데이터 Localized)다. 만들 수 없으면 빈 Text라 해석이 실패한다.
Text Data(StringView source) {
    auto made = Text::Localized(DataId, DataRevision, source);
    CHECK(made);
    return made ? Move(made.Value()) : Text();
}

// 못 찾은 번역 알림을 센다(pseudo 문맥은 사슬이 비어 부르지 않아야 한다).
class CountingObserver final : public TextTranslationObserver {
public:
    void OnTranslationMissing(const TextTranslationMiss&) noexcept override {
        ++count;
    }

    usize count = 0;
};

} // namespace

TEST(PseudoText_CultureTagsArePseudoAndEnXaOnly) {
    CHECK(IsPseudoCulture(CultureTag::Parse("pseudo").Value()));
    CHECK(IsPseudoCulture(CultureTag::Parse("PSEUDO").Value()));
    CHECK(IsPseudoCulture(CultureTag::Parse("en-XA").Value()));
    CHECK(IsPseudoCulture(CultureTag::Parse("en_xa").Value()));
    CHECK(!IsPseudoCulture(CultureTag::Parse("en").Value()));
    CHECK(!IsPseudoCulture(CultureTag::Parse("en-US").Value()));
    CHECK(!IsPseudoCulture(CultureTag::Parse("ps").Value()));
    CHECK(!IsPseudoCulture(CultureTag::Parse("en-Latn-XA").Value()));
    CHECK(!IsPseudoCulture(CultureTag()));
}

TEST(PseudoText_ContextIsPseudoWithAnEmptyChainOutsideRelease) {
    CHECK(!TextContextSnapshot::Source().IsPseudo());
    CHECK(!TextContextSnapshot().IsPseudo());
    auto korean = TextContextSnapshot::Create(CultureTag::Parse("ko").Value(), {});
    REQUIRE(korean);
    CHECK(!korean.Value().IsPseudo());

    TextContextSnapshot pseudo;
    if (!MakePseudo(pseudo, "en_xa")) {
        return;
    }

    CHECK(pseudo.IsPseudo());
    CHECK(pseudo.Culture() == StringView("en-XA"));
    CHECK(pseudo.Chain().IsEmpty());
    CHECK(pseudo.Revision() > SourceTextContextRevision);

    // pseudo는 catalog를 읽지 않는다.
    const CatalogEntry entries[] = {{DataId, DataRevision, "Hallo"}};
    auto catalog = CatalogSnapshot::Create("en", 1, Span<const CatalogEntry>(entries));
    REQUIRE(catalog);
    auto chained = TextContextSnapshot::Create(CultureTag::Parse("pseudo").Value(),
                                               Span<const CatalogSnapshot>(&catalog.Value(), 1));
    CHECK(!chained);
    CHECK(chained.Error() == ErrorCode::InvalidArgument);
}

TEST(PseudoText_ObserverIsNotCalled) {
    if (IsReleaseBuild) {
        return;
    }

    SystemAllocator allocator;
    auto observer = SharedPtr<CountingObserver>::TryMake(allocator);
    REQUIRE(observer);
    auto pseudo =
        TextContextSnapshot::Create(CultureTag::Parse("pseudo").Value(), {}, observer.Value());
    REQUIRE(pseudo);
    auto resolved = ResolveText(Loc("PseudoTest.Observed", "Save"), pseudo.Value());
    REQUIRE(resolved);
    CHECK(observer.Value()->count == 0);
    CHECK(resolved.Value().diagnostics.missingTranslations == 0);
}

TEST(PseudoText_LettersAreReplacedAndPaddedByThirtyPercent) {
    CheckPseudo(Loc("PseudoTest.Save", "Save"), "[S\xC3\xA0"
                                                "v\xC3\xA9"
                                                "!!]");
    CheckPseudo(Loc("PseudoTest.Letters", "AaCcEeIiNnOoUuYy bdfg"), "[\xC3\x80"
                                                                    "\xC3\xA0"
                                                                    "\xC3\x87"
                                                                    "\xC3\xA7"
                                                                    "\xC3\x89"
                                                                    "\xC3\xA9"
                                                                    "\xC3\x8F"
                                                                    "\xC3\xAF"
                                                                    "\xC3\x91"
                                                                    "\xC3\xB1"
                                                                    "\xC3\x96"
                                                                    "\xC3\xB6"
                                                                    "\xC3\x9C"
                                                                    "\xC3\xBC"
                                                                    "\xC3\x9D"
                                                                    "\xC3\xBD"
                                                                    " bdfg!!!!!!!]");
    // 비ASCII 글자는 그대로다.
    CheckPseudo(Loc("PseudoTest.Korean", "\xEC\xA0\x80"
                                         "\xEC\x9E\xA5"
                                         " Save"),
                "[\xEC\xA0\x80"
                "\xEC\x9E\xA5"
                " S\xC3\xA0"
                "v\xC3\xA9"
                "!!!]");
    // 빈 원문은 빈 결과다.
    CheckPseudo(Data(""), "");
}

TEST(PseudoText_ArgumentsNumbersAndJosaStay) {
    CheckPseudo(Text::Format(Loc("PseudoTest.Saved", "Saved {Name}"),
                             {{"Name", Text::FromValue("note.txt")}}),
                "[S\xC3\xA0"
                "v\xC3\xA9"
                "d note.txt!!!!]");

    const Text items = Loc("PseudoTest.Items", "{Count, plural, one {# item} other {# items}}");
    CheckPseudo(Text::Format(items, {{"Count", 1}}), "[1 \xC3\xAF"
                                                     "t\xC3\xA9"
                                                     "m!!!!!!!!!!!!!!]");
    CheckPseudo(Text::Format(items, {{"Count", 1234}}), "[1,234 \xC3\xAF"
                                                        "t\xC3\xA9"
                                                        "ms!!!!!!!!!!!!!!]");

    CheckPseudo(Text::Format(Loc("PseudoTest.Josa", "{Name}{Name, josa, \xEC\x9D\x84} open"),
                             {{"Name", Text::FromValue("Rocks")}}),
                "[Rocks\xEC\x9D\x84"
                "(\xEB\xA5\xBC"
                ") \xC3\xB6"
                "p\xC3\xA9"
                "\xC3\xB1"
                "!!!!!!!!]");

    // 값이 없는 인자 자리는 원문 그대로다.
    CheckPseudo(Data("Hi {Name}"), "[H\xC3\xAF"
                                   " {Name}!!!]");
}

TEST(PseudoText_InvariantValuesAndIntegersStay) {
    CheckPseudo(Invariant("Plain"), "Plain");
    CheckPseudo(Text::FromValue("Value"), "Value");
    CheckPseudo(Text::Integer(42), "42");

    // Invariant pattern은 바꾸지 않고 인자로 들어간 Localized만 감싼다.
    CheckPseudo(Text::Format(Invariant("{A} - {B}"), {{"A", Loc("PseudoTest.Cancel", "Cancel")},
                                                      {"B", Text::FromValue("x")}}),
                "[\xC3\x87"
                "\xC3\xA0"
                "\xC3\xB1"
                "\xC3\xA7"
                "\xC3\xA9"
                "l!!] - x");
}

TEST(PseudoText_NestedLocalizedArgumentsAreBracketedAgain) {
    CheckPseudo(Text::Format(Loc("PseudoTest.Open", "Open {File}"),
                             {{"File", Loc("PseudoTest.Readme", "Readme")}}),
                "[\xC3\x96"
                "p\xC3\xA9"
                "\xC3\xB1"
                " [R\xC3\xA9"
                "\xC3\xA0"
                "dm\xC3\xA9"
                "!!]!!!!]");
}

TEST(PseudoText_SelectChoosesTheCaseFromTheUntransformedSelector) {
    CheckPseudo(Text::Format(Loc("PseudoTest.Left", "{Who, select, male {He} other {They}} left"),
                             {{"Who", Loc("PseudoTest.Male", "male")}}),
                "[H\xC3\xA9"
                " l\xC3\xA9"
                "ft!!!!!!!!!!!!!]");
}

TEST(PseudoText_BrokenDataPatternIsTransformedAsIs) {
    CheckPseudo(Data("Broken {"), "[Br\xC3\xB6"
                                  "k\xC3\xA9"
                                  "\xC3\xB1"
                                  " {!!!]");
}

TEST(PseudoText_RichTextTagsAndEntitiesStay) {
    CheckPseudo(Loc("PseudoTest.Rich", "Press <b>Save</> or <icon src=\"Common/Save\"/>"),
                "[Pr\xC3\xA9"
                "ss <b>S\xC3\xA0"
                "v\xC3\xA9"
                "</> \xC3\xB6"
                "r <icon src=\"Common/Save\"/>!!!!!!!!!!!!!!]");
    CheckPseudo(Loc("PseudoTest.Entities", "Tom &amp; Jerry &lt;3 &#x41;"),
                "[T\xC3\xB6"
                "m &amp; J\xC3\xA9"
                "rr\xC3\xBD"
                " &lt;3 &#x41;!!!!!!!!!]");

    // 인자 자리가 태그 속성 안에 있어도 태그가 이어진다.
    CheckPseudo(Text::Format(Loc("PseudoTest.Link", "<a href=\"{Url}\">Open</>"),
                             {{"Url", Text::FromValue("https://x.io/a")}}),
                "[<a href=\"https://x.io/a\">\xC3\x96"
                "p\xC3\xA9"
                "\xC3\xB1"
                "</>!!!!!!!]");
}

TEST(PseudoText_LinkAddressesAndUrlsStay) {
    CheckPseudo(Loc("PseudoTest.Urls",
                    "See [docs](https://rocks.dev/guide) or www.rocks.dev and <https://x.io>"),
                "[S\xC3\xA9"
                "\xC3\xA9"
                " [d\xC3\xB6"
                "\xC3\xA7"
                "s](https://rocks.dev/guide) \xC3\xB6"
                "r www.rocks.dev \xC3\xA0"
                "\xC3\xB1"
                "d <https://x.io>!!!!!!!!!!!!!!!!!!!!!!]");
}

TEST(PseudoText_BracketsKeepMarkdownBlocks) {
    CheckPseudo(Loc("PseudoTest.Heading", "## Notes\n\n- one\n- two"), "## [\xC3\x91"
                                                                       "\xC3\xB6"
                                                                       "t\xC3\xA9"
                                                                       "s\n\n- \xC3\xB6"
                                                                       "\xC3\xB1"
                                                                       "\xC3\xA9"
                                                                       "\n- tw\xC3\xB6"
                                                                       "!!!!!!!]");
    CheckPseudo(Loc("PseudoTest.Quote", "> Tip"), "> [T\xC3\xAF"
                                                  "p!!]");
    CheckPseudo(Loc("PseudoTest.Ordered", "1. First"), "1. [F\xC3\xAF"
                                                       "rst!!!]");
    CheckPseudo(Loc("PseudoTest.Task", "- [ ] Todo"), "- [ ] [T\xC3\xB6"
                                                      "d\xC3\xB6"
                                                      "!!!]");
    CheckPseudo(Loc("PseudoTest.Table", "| A | B |\n|---|---|\n| x | y |"),
                "|[ \xC3\x80"
                " | B |\n|---|---|\n| x | \xC3\xBD"
                " |\n\n!!!!!!!!!]");
    // 끝 코드 펜스 뒤에는 빈 줄 뒤 새 문단으로 넣고, 끝 줄바꿈은 뒤에 둔다.
    CheckPseudo(Loc("PseudoTest.Fence", "Run:\n```\nmake\n```\n"), "[R\xC3\xBC"
                                                                   "\xC3\xB1"
                                                                   ":\n```\nm\xC3\xA0"
                                                                   "k\xC3\xA9"
                                                                   "\n```\n\n!!!!!!]\n");

    // 첫 줄이 코드 펜스·구분선이면 [ 를 빈 줄 앞 문단으로 둔다. 끝 줄이 setext 밑줄·끝이 | 인 표
    // 행이면 빈 줄 뒤에 둔다.
    CheckPseudo(Loc("PseudoTest.LeadingFence", "```\ncode\n```"), "[\n\n```\n\xC3\xA7"
                                                                  "\xC3\xB6"
                                                                  "d\xC3\xA9"
                                                                  "\n```\n\n!!!!]");
    CheckPseudo(Loc("PseudoTest.Rule", "---\nNote"), "[\n\n---\n\xC3\x91"
                                                     "\xC3\xB6"
                                                     "t\xC3\xA9"
                                                     "!!!]");
    CheckPseudo(Loc("PseudoTest.Setext", "Title\n==="), "[T\xC3\xAF"
                                                        "tl\xC3\xA9"
                                                        "\n===\n\n!!!]");
    CheckPseudo(Loc("PseudoTest.TrailingPipe", "A | B\n--|--\nx | y |"), "[\xC3\x80"
                                                                         " | B\n--|--\nx | \xC3\xBD"
                                                                         " |\n\n!!!!!!]");

    // 한 줄 문구는 줄을 나누지 않는다(레이블 레이아웃이 바뀌지 않게).
    CheckPseudo(Loc("PseudoTest.PipeLabel", "| Pause"), "|[ P\xC3\xA0"
                                                        "\xC3\xBC"
                                                        "s\xC3\xA9"
                                                        "!!!]");
    // 줄 머리 펜스 줄은 줄 끝까지 그대로라 한 줄 레이블 "~~~ Wave"의 글자도 바뀌지 않는다(보수적).
    CheckPseudo(Loc("PseudoTest.TildeLabel", "~~~ Wave"), "[~~~ Wave!!!]");

    // 펜스 줄의 언어 이름은 문법이라 그대로다.
    CheckPseudo(Loc("PseudoTest.FenceInfo", "Run:\n```cpp\nmake\n```"), "[R\xC3\xBC"
                                                                        "\xC3\xB1"
                                                                        ":\n```cpp\nm\xC3\xA0"
                                                                        "k\xC3\xA9"
                                                                        "\n```\n\n!!!!!!]");

    // CRLF 끝 줄바꿈은 뒤에 두고, 끝 펜스 줄의 \r 은 펜스 판정에서 뗀다.
    CheckPseudo(Loc("PseudoTest.Crlf", "Line\r\n"), "[L\xC3\xAF"
                                                    "\xC3\xB1"
                                                    "\xC3\xA9"
                                                    "!!]\r\n");
    CheckPseudo(Loc("PseudoTest.CrlfFence", "Run:\r\n```\r\nmake\r\n```\r\n"),
                "[R\xC3\xBC"
                "\xC3\xB1"
                ":\r\n```\r\nm\xC3\xA0"
                "k\xC3\xA9"
                "\r\n```\n\n!!!!!!!]\r\n");
}

TEST(PseudoText_PieceBoundariesFollowArgumentValues) {
    // 조각 끝의 < 는 태그로 본다(다음이 인자 자리 — 태그 이름).
    CheckPseudo(Text::Format(Loc("PseudoTest.Style", "<{Style} color=\"red\">on</>"),
                             {{"Style", Text::FromValue("Bold")}}),
                "[<Bold color=\"red\">\xC3\xB6"
                "\xC3\xB1"
                "</>!!!!!!!!]");

    // 인자 값 뒤의 앞 글자는 그 값의 끝이다: "]" 뒤 값이 오면 "(" 는 링크 주소가 아니다.
    CheckPseudo(Text::Format(Loc("PseudoTest.After", "[{A}]{B}(note)"),
                             {{"A", Text::FromValue("x")}, {"B", Text::FromValue("y")}}),
                "[[x]y(\xC3\xB1"
                "\xC3\xB6"
                "t\xC3\xA9"
                ")!!!!!]");

    // URL 단어 경계도 값의 끝을 본다.
    const Text url = Loc("PseudoTest.UrlAfter", "a{Name}www.rocks.dev");
    CheckPseudo(Text::Format(url, {{"Name", Text::FromValue("b")}}), "[\xC3\xA0"
                                                                     "bwww.r\xC3\xB6"
                                                                     "\xC3\xA7"
                                                                     "ks.d\xC3\xA9"
                                                                     "v!!!!!!]");
    CheckPseudo(Text::Format(url, {{"Name", Text::FromValue(" ")}}), "[\xC3\xA0"
                                                                     " www.rocks.dev!!!!!!]");

    // "<-" 같은 화살표는 태그가 아니다.
    CheckPseudo(Loc("PseudoTest.Arrow", "<- Back"), "[<- B\xC3\xA0"
                                                    "\xC3\xA7"
                                                    "k!!!]");
}

TEST(PseudoText_LongPiecesKeepUtf8Intact) {
    // 버퍼(256 byte)를 넘는 조각의 경계에 비ASCII 글자가 걸려도 UTF-8이 깨지지 않는다: a
    // 127개(바꾸면 254 byte) 뒤 — (U+2014, 3 byte).
    constexpr usize Letters = 127;
    constexpr StringView Dash = "\xE2\x80\x94";
    // 원문 128 코드포인트의 30% 올림이다.
    constexpr usize Padding = 39;
    char source[Letters + 4] = {};
    char expected[1 + Letters * 2 + 4 + Padding + 1] = {};
    usize sourceBytes = 0;
    usize expectedBytes = 0;
    expected[expectedBytes++] = '[';
    for (usize index = 0; index < Letters; ++index) {
        source[sourceBytes++] = 'a';
        expected[expectedBytes++] = '\xC3';
        expected[expectedBytes++] = '\xA0';
    }

    for (usize index = 0; index < Dash.ByteCount(); ++index) {
        source[sourceBytes++] = Dash.Data()[index];
        expected[expectedBytes++] = Dash.Data()[index];
    }

    const usize bodyBytes = expectedBytes;
    for (usize index = 0; index < Padding; ++index) {
        expected[expectedBytes++] = '!';
    }

    expected[expectedBytes++] = ']';
    CheckPseudo(Data(StringView(source, sourceBytes)), StringView(expected, expectedBytes));

    // 문법이 틀린 데이터 문구(원문 전체를 바꾸는 경로)도 같다. { 하나가 더 붙고 채움은 129자의 30%
    // 올림으로 같다.
    source[sourceBytes++] = '{';
    char broken[sizeof(expected) + 1] = {};
    usize brokenBytes = 0;
    for (usize index = 0; index < bodyBytes; ++index) {
        broken[brokenBytes++] = expected[index];
    }

    broken[brokenBytes++] = '{';
    for (usize index = 0; index < Padding; ++index) {
        broken[brokenBytes++] = '!';
    }

    broken[brokenBytes++] = ']';
    CheckPseudo(Data(StringView(source, sourceBytes)), StringView(broken, brokenBytes));
}

TEST(PseudoText_WorkCountsTheTransformedResult) {
    TextContextSnapshot pseudo;
    if (!MakePseudo(pseudo)) {
        return;
    }

    // 원문 언어로 풀리는 가장 작은 work 한도에서 pseudo는 한도를 넘는다(바꾼 결과·대괄호도 센다).
    const Text text = Loc("PseudoTest.Work", "Save the file");
    constexpr uint64 WorkSearchLimit = 4096;
    uint64 smallest = 0;
    for (uint64 work = 1; work <= WorkSearchLimit && smallest == 0; ++work) {
        TextResolveLimits limits;
        limits.maxWork = work;
        if (ResolveText(text, TextContextSnapshot::Source(), limits)) {
            smallest = work;
        }
    }

    REQUIRE(smallest != 0);
    TextResolveLimits limits;
    limits.maxWork = smallest;
    auto refused = ResolveText(text, pseudo, limits);
    CHECK(!refused);
    CHECK(refused.Error() == ErrorCode::CapacityExceeded);
    CHECK(ResolveText(text, pseudo));
}

TEST(PseudoText_LimitsCountTheTransformedResult) {
    TextContextSnapshot pseudo;
    if (!MakePseudo(pseudo)) {
        return;
    }

    const Text text = Loc("PseudoTest.Aaaa", "aaaa");
    // "[àààà!!]"는 12 byte다([ 1, à 2×4, ! 2, ] 1).
    constexpr usize TransformedBytes = 12;
    TextResolveLimits fits;
    fits.maxOutputBytes = TransformedBytes;
    auto resolved = ResolveText(text, pseudo, fits);
    REQUIRE(resolved);
    CHECK(resolved.Value().value.ByteCount() == TransformedBytes);

    TextResolveLimits tight;
    tight.maxOutputBytes = TransformedBytes - 1;
    auto refused = ResolveText(text, pseudo, tight);
    CHECK(!refused);
    CHECK(refused.Error() == ErrorCode::CapacityExceeded);

    // 원문 언어는 같은 한도로 풀린다.
    auto source = ResolveText(text, TextContextSnapshot::Source(), tight);
    REQUIRE(source);
    CHECK(source.Value().value.View() == StringView("aaaa"));
}

} // namespace pseudo_text_tests_file
