#include <Core/Memory/SystemAllocator.h>
#include <Localization/TextAllocatorOverride.h>
#include <Platform/Fatal.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <TextCatalog/TranslatedTextCheck.h>

using namespace rocks;
namespace translated_text_check_tests_file {

// 번역문 항목 검사 시험이다(Docs/Design/Localization 7.9절 "실행 중 항목 검사", LZ3c2c).

CultureTag MakeCulture(StringView text) noexcept {
    auto tag = CultureTag::Parse(text);
    if (!tag) {
        platform::Fatal("The test culture tag is not valid");
    }

    return Move(tag.Value());
}

usize CountIssues(const TranslatedTextChecker& checker, TranslatedTextIssue issue) noexcept {
    usize count = 0;
    for (const TranslatedTextFinding& finding : checker.Findings()) {
        if (finding.issue == issue) {
            ++count;
        }
    }

    return count;
}

const TranslatedTextFinding* FindIssue(const TranslatedTextChecker& checker,
                                       TranslatedTextIssue issue) noexcept {
    for (const TranslatedTextFinding& finding : checker.Findings()) {
        if (finding.issue == issue) {
            return &finding;
        }
    }

    return nullptr;
}

bool MessageHas(const TranslatedTextChecker& checker, TranslatedTextIssue issue,
                StringView needle) noexcept {
    const TranslatedTextFinding* finding = FindIssue(checker, issue);
    return finding != nullptr &&
           finding->message.View().Contains(needle, StringComparison::CaseSensitive);
}

// 선언·한도 없는 원문으로 ko 번역문을 검사한다. 검사가 실패하면 Fatal이다.
void CheckKo(TranslatedTextChecker& checker, StringView source, StringView text,
             bool reviewed = false) noexcept {
    const TranslatedTextSource original{source, {}, 0};
    if (!checker.Check(original, text, MakeCulture("ko"), reviewed)) {
        platform::Fatal("The test check failed");
    }
}

TEST(TranslatedText_GoodTranslationHasNoFindings) {
    TranslatedTextChecker checker;
    CheckKo(checker, "Delete {Count, plural, one {# file} other {# files}}?",
            "파일 {Count}개를 삭제할까요?");
    CHECK(checker.Findings().IsEmpty());
    CHECK(checker.ErrorCount() == 0);

    CheckKo(checker, "Press <b>Save</> to keep {Name}.",
            "{Name, josa, 을} 지키려면 <b>저장</>을 누르세요.");
    CHECK(checker.Findings().IsEmpty());
}

TEST(TranslatedText_InvalidUtf8StopsTheCheck) {
    TranslatedTextChecker checker;
    CheckKo(checker, "Open {Name}", "열기 \xC3\x28");
    REQUIRE(checker.Findings().Size() == 1);
    CHECK(checker.Findings()[0].issue == TranslatedTextIssue::InvalidUtf8);
    CHECK(checker.Findings()[0].severity == TextCatalogSeverity::Error);
    CHECK(MessageHas(checker, TranslatedTextIssue::InvalidUtf8, "at byte 7"));
    CHECK(checker.ErrorCount() == 1);
}

TEST(TranslatedText_InvisibleCharactersAreRejected) {
    const StringView rejected[] = {
        "a\x01"
        "b",
        "a\rb",
        "a\x7F"
        "b",
        "a\xE2\x80\x8B"
        "b", // ZWSP U+200B
        "\xEF\xBB\xBF"
        "a", // BOM U+FEFF
        "a\xE3\x85\xA4"
        "b", // 한글 채움 문자 U+3164
        "a\xE2\x80\xAE"
        "b", // RLO U+202E
        "a\xE2\x81\xA6"
        "b", // LRI U+2066
        "a\xE2\x80\xA8"
        "b", // LINE SEPARATOR U+2028
        "a\xC2\xAD"
        "b", // SOFT HYPHEN U+00AD
    };
    TranslatedTextChecker checker;
    for (const StringView text : rejected) {
        CheckKo(checker, "ab", text);
        CHECK(CountIssues(checker, TranslatedTextIssue::InvisibleCharacter) == 1);
        CHECK(checker.ErrorCount() >= 1);
    }

    CheckKo(checker, "ab",
            "a\xE2\x80\x8B"
            "b");
    CHECK(MessageHas(checker, TranslatedTextIssue::InvisibleCharacter, "U+200B (at byte 1)"));
    // 처음 하나만 알린다.
    CheckKo(checker, "ab", "\x01\x02");
    CHECK(CountIssues(checker, TranslatedTextIssue::InvisibleCharacter) == 1);

    const StringView allowed[] = {
        "a\tb",
        "a\nb",
        "a\xE2\x80\x8C"
        "b", // ZWNJ
        "a\xE2\x80\x8D"
        "b", // ZWJ
        "a\xE2\x80\x8E"
        "b", // LRM
        "a\xE2\x80\x8F"
        "b", // RLM
        "a\xC2\xA0"
        "b", // NBSP
        "a\xE2\x80\xAF"
        "b",                            // NNBSP
        "\xE2\x9D\xA4\xEF\xB8\x8F",     // U+2764 U+FE0F
        "\xE8\xBE\xBB\xF3\xA0\x84\x80", // 辻 + IVS U+E0100
        "a\xD8\x9C"
        "b", // ALM U+061C
        "a\xCD\x8F"
        "b", // CGJ U+034F
        "a\xE1\xA0\x8B"
        "b", // 몽골 자형 선택자 U+180B
    };
    for (const StringView text : allowed) {
        CheckKo(checker, "ab", text);
        CHECK(CountIssues(checker, TranslatedTextIssue::InvisibleCharacter) == 0);
    }
}

TEST(TranslatedText_PatternSyntaxErrorsSkipPatternComparisons) {
    TranslatedTextChecker checker;
    const TranslatedTextSource source{"{Count} files", {}, 1};
    REQUIRE(checker.Check(source, "{Amount", MakeCulture("ko"), false));
    CHECK(CountIssues(checker, TranslatedTextIssue::PatternSyntax) == 1);
    CHECK(MessageHas(checker, TranslatedTextIssue::PatternSyntax, "unclosed argument"));
    CHECK(CountIssues(checker, TranslatedTextIssue::UnknownArgument) == 0);
    CHECK(CountIssues(checker, TranslatedTextIssue::MissingArgument) == 0);
    CHECK(CountIssues(checker, TranslatedTextIssue::TooLong) == 0);

    // 복수 키워드를 번역함.
    CheckKo(checker, "{Count, plural, one {# file} other {# files}}",
            "{Count, plural, 하나 {#} other {#}}");
    CHECK(CountIssues(checker, TranslatedTextIssue::PatternSyntax) == 1);
    // 뒤의 글자 검사(리치 텍스트)는 계속한다.
    CheckKo(checker, "<b>{Count}</>", "{Count");
    CHECK(CountIssues(checker, TranslatedTextIssue::PatternSyntax) == 1);
    CHECK(CountIssues(checker, TranslatedTextIssue::RichTextTags) == 1);
}

TEST(TranslatedText_ArgumentNames) {
    TranslatedTextChecker checker;
    CheckKo(checker, "{Name} has {Count} files", "{Name} {Amount}");
    CHECK(CountIssues(checker, TranslatedTextIssue::UnknownArgument) == 1);
    CHECK(MessageHas(checker, TranslatedTextIssue::UnknownArgument, "'Amount'"));
    CHECK(CountIssues(checker, TranslatedTextIssue::MissingArgument) == 1);
    CHECK(MessageHas(checker, TranslatedTextIssue::MissingArgument, "'Count'"));
    CHECK(checker.ErrorCount() == 1);

    // 빠진 인자는 경고뿐이다(언어에 따라 생략할 수 있다).
    CheckKo(checker, "{Name} has {Count} files", "{Name}의 파일");
    CHECK(CountIssues(checker, TranslatedTextIssue::MissingArgument) == 1);
    CHECK(checker.ErrorCount() == 0);
}

TEST(TranslatedText_ArgumentKinds) {
    TranslatedTextChecker checker;
    const CultureTag ko = MakeCulture("ko");
    const TextArgumentDeclaration number[] = {{"Count", TextArgumentKind::Number}};
    const TextArgumentDeclaration text[] = {{"Name", TextArgumentKind::Text}};

    const TranslatedTextSource counted{"{Count} files", Span<const TextArgumentDeclaration>(number),
                                       0};
    REQUIRE(checker.Check(counted, "{Count, select, many {많음} other {적음}}", ko, false));
    CHECK(CountIssues(checker, TranslatedTextIssue::ArgumentKind) == 1);
    CHECK(MessageHas(checker, TranslatedTextIssue::ArgumentKind, "number argument 'Count'"));
    REQUIRE(checker.Check(counted, "{Count, plural, other {#개}}", ko, false));
    CHECK(CountIssues(checker, TranslatedTextIssue::ArgumentKind) == 0);

    const TranslatedTextSource named{"Hello {Name}", Span<const TextArgumentDeclaration>(text), 0};
    REQUIRE(checker.Check(named, "{Name, plural, other {#}}", ko, false));
    CHECK(CountIssues(checker, TranslatedTextIssue::ArgumentKind) == 1);
    CHECK(MessageHas(checker, TranslatedTextIssue::ArgumentKind, "text argument 'Name'"));
    REQUIRE(checker.Check(named, "{Name, number}", ko, false));
    CHECK(CountIssues(checker, TranslatedTextIssue::ArgumentKind) == 1);

    // 날짜·시각 인자는 date·time 자리에만 쓴다({Name}·josa는 제약 없음).
    const TextArgumentDeclaration date[] = {{"When", TextArgumentKind::Date}};
    const TranslatedTextSource saved{"Saved {When}", Span<const TextArgumentDeclaration>(date), 0};
    REQUIRE(checker.Check(saved, "{When, date, full} {When, time, short}{When, josa, 을} {When}",
                          ko, false));
    CHECK(CountIssues(checker, TranslatedTextIssue::ArgumentKind) == 0);
    CHECK(checker.ErrorCount() == 0);
    REQUIRE(checker.Check(saved, "{When, number, percent}", ko, false));
    CHECK(CountIssues(checker, TranslatedTextIssue::ArgumentKind) == 1);
    CHECK(MessageHas(checker, TranslatedTextIssue::ArgumentKind, "date argument 'When'"));
    REQUIRE(checker.Check(saved, "{When, select, other {x}}", ko, false));
    CHECK(CountIssues(checker, TranslatedTextIssue::ArgumentKind) == 1);
    REQUIRE(checker.Check(counted, "{Count, date}", ko, false));
    CHECK(MessageHas(checker, TranslatedTextIssue::ArgumentKind,
                     "number argument 'Count' as a date or time"));
    REQUIRE(checker.Check(counted, "{Count, number, percent}", ko, false));
    CHECK(CountIssues(checker, TranslatedTextIssue::ArgumentKind) == 0);
    CheckKo(checker, "On {When, date}", "{When, number}");
    CHECK(MessageHas(checker, TranslatedTextIssue::ArgumentKind, "date argument 'When'"));

    // 기간과 금액도 제 자리에만 쓴다.
    const TextArgumentDeclaration duration[] = {{"Took", TextArgumentKind::Duration}};
    const TranslatedTextSource took{"Took {Took}", Span<const TextArgumentDeclaration>(duration),
                                    0};
    REQUIRE(checker.Check(took, "{Took, duration}{Took, josa, 을} {Took}", ko, false));
    CHECK(CountIssues(checker, TranslatedTextIssue::ArgumentKind) == 0);
    REQUIRE(checker.Check(took, "{Took, time}", ko, false));
    CHECK(MessageHas(checker, TranslatedTextIssue::ArgumentKind, "duration argument 'Took'"));
    REQUIRE(checker.Check(counted, "{Count, duration}", ko, false));
    CHECK(MessageHas(checker, TranslatedTextIssue::ArgumentKind,
                     "number argument 'Count' as a duration"));
    const TextArgumentDeclaration currency[] = {{"Price", TextArgumentKind::Currency}};
    const TranslatedTextSource priced{"{Price}", Span<const TextArgumentDeclaration>(currency), 0};
    REQUIRE(checker.Check(priced, "{Price, number, currency}{Price, josa, 을}", ko, false));
    CHECK(CountIssues(checker, TranslatedTextIssue::ArgumentKind) == 0);
    REQUIRE(checker.Check(priced, "{Price, number}", ko, false));
    CHECK(MessageHas(checker, TranslatedTextIssue::ArgumentKind, "currency argument 'Price'"));
    REQUIRE(checker.Check(counted, "{Count, number, currency}", ko, false));
    CHECK(MessageHas(checker, TranslatedTextIssue::ArgumentKind,
                     "number argument 'Count' as an amount of money"));

    // 선언이 없으면 원문 서식의 사용이다(Any는 제약 없음).
    CheckKo(checker, "{Count, plural, one {# file} other {# files}}",
            "{Count, select, other {파일}}");
    CHECK(CountIssues(checker, TranslatedTextIssue::ArgumentKind) == 1);
    CheckKo(checker, "{Name} joined", "{Name, plural, other {#}}");
    CHECK(CountIssues(checker, TranslatedTextIssue::ArgumentKind) == 0);
    CheckKo(checker, "{Name} joined", "{Name, select, other {누군가}}");
    CHECK(CountIssues(checker, TranslatedTextIssue::ArgumentKind) == 0);
}

TEST(TranslatedText_SelectSelectors) {
    TranslatedTextChecker checker;
    const StringView source = "{Gender, select, female {She} male {He} other {They}} left";
    CheckKo(checker, source, "{Gender, select, female {그녀} other {그들}}가 떠남");
    CHECK(CountIssues(checker, TranslatedTextIssue::UnknownSelector) == 0);
    CHECK(checker.ErrorCount() == 0);

    CheckKo(checker, source, "{Gender, select, woman {그녀} other {그들}}가 떠남");
    CHECK(CountIssues(checker, TranslatedTextIssue::UnknownSelector) == 1);
    CHECK(MessageHas(checker, TranslatedTextIssue::UnknownSelector, "'woman' for 'Gender'"));

    // 같은 이름의 select가 여럿이면 selector를 합한다.
    CheckKo(checker, "{Kind, select, a {x} other {y}} {Kind, select, b {x} other {y}}",
            "{Kind, select, a {z} b {z} other {w}}");
    CHECK(CountIssues(checker, TranslatedTextIssue::UnknownSelector) == 0);

    // 원문에 그 이름의 select가 없으면 other만 된다.
    CheckKo(checker, "{Gender} joined", "{Gender, select, female {x} other {y}}");
    CHECK(CountIssues(checker, TranslatedTextIssue::UnknownSelector) == 1);
    CheckKo(checker, "{Gender} joined", "{Gender, select, other {y}}");
    CHECK(CountIssues(checker, TranslatedTextIssue::UnknownSelector) == 0);
}

TEST(TranslatedText_FullwidthBraces) {
    TranslatedTextChecker checker;
    CheckKo(checker, "{Count} files",
            "\xEF\xBD\x9B"
            "Count"
            "\xEF\xBD\x9D"
            "개");
    CHECK(CountIssues(checker, TranslatedTextIssue::FullwidthBraces) == 1);
    CHECK(MessageHas(checker, TranslatedTextIssue::FullwidthBraces, "use ASCII braces"));

    // 안쪽 공백과 쉼표 뒤를 뗀다.
    CheckKo(checker, "{Count} files",
            "\xE3\x80\x94"
            " Count, number "
            "\xE3\x80\x95"
            "개");
    CHECK(CountIssues(checker, TranslatedTextIssue::FullwidthBraces) == 1);

    // 인자 이름이 아니면 통과한다.
    CheckKo(checker, "{Count} files",
            "\xEF\xBD\x9B"
            "메모"
            "\xEF\xBD\x9D"
            " {Count}개");
    CHECK(CountIssues(checker, TranslatedTextIssue::FullwidthBraces) == 0);

    // 전각 공백·전각 쉼표(IME 전각 모드)와 겹친 괄호.
    CheckKo(checker, "{Count} files",
            "\xEF\xBD\x9B"
            "\xE3\x80\x80"
            "Count"
            "\xE3\x80\x80"
            "\xEF\xBD\x9D");
    CHECK(CountIssues(checker, TranslatedTextIssue::FullwidthBraces) == 1);
    CheckKo(checker, "{Count} files",
            "\xEF\xBD\x9B"
            "Count"
            "\xEF\xBC\x8C"
            "number"
            "\xEF\xBD\x9D");
    CHECK(CountIssues(checker, TranslatedTextIssue::FullwidthBraces) == 1);
    CheckKo(checker, "{Count} files",
            "\xEF\xBD\x9B"
            "메모 "
            "\xEF\xBD\x9B"
            "Count"
            "\xEF\xBD\x9D");
    CHECK(CountIssues(checker, TranslatedTextIssue::FullwidthBraces) == 1);

    // 원문에 같은 괄호가 있으면 통과한다.
    CheckKo(checker,
            "\xEF\xBD\x9B"
            "{Count}"
            "\xEF\xBD\x9D",
            "\xEF\xBD\x9B"
            "Count"
            "\xEF\xBD\x9D"
            " {Count}");
    CHECK(CountIssues(checker, TranslatedTextIssue::FullwidthBraces) == 0);
}

TEST(TranslatedText_JosaOnlyInKorean) {
    TranslatedTextChecker checker;
    const TranslatedTextSource source{"Save {Name}", {}, 0};
    REQUIRE(checker.Check(source, "{Name, josa, 을} 저장", MakeCulture("ko"), false));
    CHECK(CountIssues(checker, TranslatedTextIssue::JosaOutsideKorean) == 0);
    REQUIRE(checker.Check(source, "{Name, josa, 을} 저장", MakeCulture("ko-KR"), false));
    CHECK(CountIssues(checker, TranslatedTextIssue::JosaOutsideKorean) == 0);
    REQUIRE(checker.Check(source, "{Name, josa, 을}保存", MakeCulture("ja"), false));
    CHECK(CountIssues(checker, TranslatedTextIssue::JosaOutsideKorean) == 1);
    CHECK(checker.ErrorCount() == 0);
}

TEST(TranslatedText_RichTextTags) {
    TranslatedTextChecker checker;
    CheckKo(checker, "Press <b>Save</>", "<b>저장</>을 누르세요");
    CHECK(CountIssues(checker, TranslatedTextIssue::RichTextTags) == 0);

    // 개수는 보지 않는다(복수 case마다 되풀이).
    CheckKo(checker, "{Count, plural, one {<b>#</> file} other {<b>#</> files}}",
            "<b>{Count}</>개");
    CHECK(CountIssues(checker, TranslatedTextIssue::RichTextTags) == 0);

    CheckKo(checker, "Press <b>Save</>", "저장을 누르세요");
    CHECK(CountIssues(checker, TranslatedTextIssue::RichTextTags) == 1);
    CHECK(MessageHas(checker, TranslatedTextIssue::RichTextTags, "<b> of the source"));

    // 짝이 깨진 태그는 글자가 되어 빠진다.
    CheckKo(checker, "Press <b>Save</>", "<b>저장을 누르세요");
    CHECK(CountIssues(checker, TranslatedTextIssue::RichTextTags) == 1);

    // 속성 값이 바뀜.
    CheckKo(checker, "<link id=\"open\">Open</>", "<link id=\"열기\">열기</>");
    CHECK(CountIssues(checker, TranslatedTextIssue::RichTextTags) == 1);

    // 원문에 없는 태그.
    CheckKo(checker, "Save", "<b>저장</>");
    CHECK(CountIssues(checker, TranslatedTextIssue::RichTextTags) == 1);
    CHECK(MessageHas(checker, TranslatedTextIssue::RichTextTags, "<b> that the source"));

    // 같은 종류가 다른 자리에 남아도 깨진 짝은 거부한다.
    CheckKo(checker, "<b>A</> and <b>B</>", "<b>A</> 그리고 <b>B");
    CHECK(CountIssues(checker, TranslatedTextIssue::RichTextTags) == 1);
    CHECK(MessageHas(checker, TranslatedTextIssue::RichTextTags, "not a complete tag"));

    // 자체 닫힘은 범위 태그와 다른 종류다.
    CheckKo(checker, "<icon src=\"Save\"/> Save", "<icon src=\"Save\">저장</>");
    CHECK(CountIssues(checker, TranslatedTextIssue::RichTextTags) == 1);
}

TEST(TranslatedText_LeadingAndTrailingWhitespace) {
    TranslatedTextChecker checker;
    CheckKo(checker, "Name: ", "이름:");
    CHECK(CountIssues(checker, TranslatedTextIssue::Whitespace) == 1);
    CHECK(MessageHas(checker, TranslatedTextIssue::Whitespace, "has 0 leading and 0 trailing"));
    CHECK(checker.ErrorCount() == 0);

    CheckKo(checker, "Name: ", "이름: ");
    CHECK(CountIssues(checker, TranslatedTextIssue::Whitespace) == 0);
    CheckKo(checker, "\nTotal", "합계");
    CHECK(CountIssues(checker, TranslatedTextIssue::Whitespace) == 1);
    // NBSP와 전각 공백도 공백 글자다.
    CheckKo(checker, "Name: ",
            "이름:"
            "\xE3\x80\x80");
    CHECK(CountIssues(checker, TranslatedTextIssue::Whitespace) == 0);
}

TEST(TranslatedText_UntranslatedCopy) {
    TranslatedTextChecker checker;
    CheckKo(checker, "OK", "ok");
    CHECK(CountIssues(checker, TranslatedTextIssue::UntranslatedCopy) == 1);
    CHECK(checker.ErrorCount() == 0);
    CheckKo(checker, "Open File", "openfile");
    CHECK(CountIssues(checker, TranslatedTextIssue::UntranslatedCopy) == 1);
    CheckKo(checker, "OK", "OK", true);
    CHECK(CountIssues(checker, TranslatedTextIssue::UntranslatedCopy) == 0);
    CheckKo(checker, "OK", "확인");
    CHECK(CountIssues(checker, TranslatedTextIssue::UntranslatedCopy) == 0);
    // 서식 밖 문자가 없는 원문은 같을 수밖에 없다.
    CheckKo(checker, "{Count}", "{Count}");
    CHECK(CountIssues(checker, TranslatedTextIssue::UntranslatedCopy) == 0);
    CheckKo(checker, "{Left}/{Right}", "{Left}/{Right}");
    CHECK(CountIssues(checker, TranslatedTextIssue::UntranslatedCopy) == 0);
    // case 본문의 글자는 서식 밖 글자다.
    CheckKo(checker, "{Count, plural, other {# files}}", "{Count, plural, other {# files}}");
    CHECK(CountIssues(checker, TranslatedTextIssue::UntranslatedCopy) == 1);
}

TEST(TranslatedText_MaxChars) {
    TranslatedTextChecker checker;
    const CultureTag ko = MakeCulture("ko");
    const TranslatedTextSource limited{"OK", {}, 2};
    REQUIRE(checker.Check(limited, "확인", ko, false));
    CHECK(CountIssues(checker, TranslatedTextIssue::TooLong) == 0);
    REQUIRE(checker.Check(limited, "확인됨", ko, false));
    CHECK(CountIssues(checker, TranslatedTextIssue::TooLong) == 1);
    CHECK(
        MessageHas(checker, TranslatedTextIssue::TooLong, "has 3 characters, over the limit of 2"));
    CHECK(checker.ErrorCount() == 1);

    // 서식 자리는 세지 않는다.
    const TranslatedTextSource counted{"{Count} files", {}, 2};
    REQUIRE(checker.Check(counted, "{Count}개", ko, false));
    CHECK(CountIssues(checker, TranslatedTextIssue::TooLong) == 0);
}

TEST(TranslatedText_InvalidSourceIsAnError) {
    TranslatedTextChecker checker;
    const CultureTag ko = MakeCulture("ko");
    CheckKo(checker, "{Count} files", "{Amount}");
    REQUIRE(!checker.Findings().IsEmpty());

    const TranslatedTextSource broken{"{Count", {}, 0};
    auto checked = checker.Check(broken, "열기", ko, false);
    REQUIRE(!checked);
    CHECK(checked.Error() == ErrorCode::InvalidArgument);
    CHECK(checker.Findings().IsEmpty());
    CHECK(checker.ErrorCount() == 0);

    const TranslatedTextSource notUtf8{"Op\xC3\x28n", {}, 0};
    CHECK(checker.Check(notUtf8, "열기", ko, false).Error() == ErrorCode::InvalidArgument);
}

TEST(TranslatedText_CheckerIsReused) {
    TranslatedTextChecker checker;
    CheckKo(checker, "Press <b>Save</> for {Count} files", "{Amount}");
    CHECK(checker.ErrorCount() >= 2);
    CheckKo(checker, "Press <b>Save</> for {Count} files", "<b>저장</>: 파일 {Count}개");
    CHECK(checker.Findings().IsEmpty());
    CHECK(checker.ErrorCount() == 0);
}

TEST(TranslatedText_AllocationFailuresAreReported) {
    SystemAllocator allocator;
    const StringView source = "Press <b>Save</> for {Count, plural, one {# file} other {# files}} ";
    const StringView text = "<i>{Amount}</> 저장";
    usize expected = 0;
    {
        TranslatedTextChecker checker;
        CheckKo(checker, source, text);
        expected = checker.Findings().Size();
        REQUIRE(expected >= 3);
    }

    // n번째 할당을 실패시키며 끝까지 성공할 때까지 늘린다. 실패는 언제나 OutOfMemory이고 실패하면
    // 찾은 것이 비어 있으며, 성공한 결과는 실패 주입이 없을 때와 같다.
    constexpr uint64 MaxAttempts = 10000;
    bool succeeded = false;
    const CultureTag ko = MakeCulture("ko");
    for (uint64 attempt = 1; attempt <= MaxAttempts && !succeeded; ++attempt) {
        test::NFailAllocator failing(allocator);
        failing.FailOnAttempt(attempt);
        ScopedTextAllocatorOverride scope(failing);
        TranslatedTextChecker checker;
        const TranslatedTextSource original{source, {}, 0};
        auto checked = checker.Check(original, text, ko, false);
        if (!checked) {
            CHECK(checked.Error() == ErrorCode::OutOfMemory);
            CHECK(checker.Findings().IsEmpty());
            continue;
        }

        succeeded = true;
        CHECK(checker.Findings().Size() == expected);
    }

    CHECK(succeeded);
}

TEST(TranslatedText_EmptyText) {
    TranslatedTextChecker checker;
    CheckKo(checker, "Open", "");
    REQUIRE(checker.Findings().Size() == 1);
    CHECK(checker.Findings()[0].issue == TranslatedTextIssue::EmptyText);
    CHECK(checker.ErrorCount() == 1);
    CheckKo(checker, "", "");
    CHECK(checker.Findings().IsEmpty());
}

TEST(TranslatedText_FindingsFollowRuleOrder) {
    TranslatedTextChecker checker;
    CheckKo(checker, "{Count, plural, other {# files}} by {Name}", "{Count, select, other {파일}}");
    REQUIRE(checker.Findings().Size() == 2);
    CHECK(checker.Findings()[0].issue == TranslatedTextIssue::MissingArgument);
    CHECK(checker.Findings()[1].issue == TranslatedTextIssue::ArgumentKind);
}

TEST(TranslatedText_SourceDeclarationsMustMatchSourceUse) {
    TranslatedTextChecker checker;
    const CultureTag ko = MakeCulture("ko");
    const TextArgumentDeclaration text[] = {{"Count", TextArgumentKind::Text}};
    const TranslatedTextSource plural{"{Count, plural, other {# files}}",
                                      Span<const TextArgumentDeclaration>(text), 0};
    CHECK(checker.Check(plural, "{Count}개", ko, false).Error() == ErrorCode::InvalidArgument);

    const TextArgumentDeclaration number[] = {{"Kind", TextArgumentKind::Number}};
    const TranslatedTextSource select{"{Kind, select, other {x}}",
                                      Span<const TextArgumentDeclaration>(number), 0};
    CHECK(checker.Check(select, "{Kind}", ko, false).Error() == ErrorCode::InvalidArgument);

    // 선언에 없는 사용(Any)은 어느 선언과도 맞는다.
    const TranslatedTextSource plain{"{Kind} items", Span<const TextArgumentDeclaration>(number),
                                     0};
    CHECK(checker.Check(plain, "{Kind}개", ko, false));
}

// 규칙 13(LZ4d1): 번역문 plural·selectordinal이 그 언어의 CLDR 범주를 모두 가진다.
void CheckIn(TranslatedTextChecker& checker, StringView culture, StringView source,
             StringView text) noexcept {
    const TranslatedTextSource original{source, {}, 0};
    if (!checker.Check(original, text, MakeCulture(culture), false)) {
        platform::Fatal("The test check failed");
    }
}

TEST(TranslatedText_PluralCategoriesFollowTheCulture) {
    TranslatedTextChecker checker;
    constexpr StringView Files = "{Count, plural, one {# file} other {# files}}";

    // ru는 one·few·many·other다. 빠진 범주마다 거부한다.
    CheckIn(checker, "ru", Files, "{Count, plural, one {# файл} other {# файлов}}");
    CHECK(CountIssues(checker, TranslatedTextIssue::MissingPluralCategory) == 2);
    CHECK(checker.ErrorCount() == 2);
    CHECK(MessageHas(checker, TranslatedTextIssue::MissingPluralCategory,
                     "has no 'few' case in the plural of 'Count' (at byte 0), which ru needs"));
    CHECK(!MessageHas(checker, TranslatedTextIssue::MissingPluralCategory, "=N"));
    CHECK(TranslatedTextIssueSeverity(TranslatedTextIssue::MissingPluralCategory) ==
          TextCatalogSeverity::Error);

    // =1은 one을 대신하지 않는다(21도 one이다). =N case가 있으면 그 말을 덧붙인다.
    CheckIn(checker, "ru", Files, "{Count, plural, =1 {один файл} other {# файла}}");
    CHECK(CountIssues(checker, TranslatedTextIssue::MissingPluralCategory) == 3);
    CHECK(MessageHas(checker, TranslatedTextIssue::MissingPluralCategory,
                     "which ru needs (an =N case does not replace a category)"));

    CheckIn(checker, "ru", Files,
            "{Count, plural, =1 {один файл} one {# файл} few {# файла} many {# файлов} "
            "other {# файла}}");
    CHECK(checker.Findings().IsEmpty());

    // ko는 other만이다. 그 언어가 고르지 않는 범주는 경고다.
    CheckIn(checker, "ko", Files, "{Count, plural, other {#개}}");
    CHECK(checker.Findings().IsEmpty());
    CheckIn(checker, "ko", Files, "{Count, plural, one {#개} other {#개}}");
    CHECK(CountIssues(checker, TranslatedTextIssue::UnusedPluralCategory) == 1);
    CHECK(checker.ErrorCount() == 0);
    CHECK(MessageHas(checker, TranslatedTextIssue::UnusedPluralCategory,
                     "has a 'one' case in the plural of 'Count' (at byte 0), which ko never "
                     "chooses"));

    // fr는 one·many·other다(many는 백만 단위의 큰 수).
    CheckIn(checker, "fr", Files, "{Count, plural, one {# fichier} other {# fichiers}}");
    CHECK(CountIssues(checker, TranslatedTextIssue::MissingPluralCategory) == 1);
    CHECK(MessageHas(checker, TranslatedTextIssue::MissingPluralCategory, "has no 'many' case"));
}

TEST(TranslatedText_PluralCategoryCheckPlacement) {
    TranslatedTextChecker checker;
    constexpr StringView Files = "{Count, plural, one {# file} other {# files}}";

    // 문법 오류면 범주를 보지 않는다(PatternSyntax 하나뿐).
    CheckIn(checker, "ru", Files, "{Count, plural, other {# файла}");
    REQUIRE(checker.Findings().Size() == 1);
    CHECK(checker.Findings()[0].issue == TranslatedTextIssue::PatternSyntax);

    // 길이 초과 뒤에 범주를 본다(규칙 순서).
    const TranslatedTextSource limited{Files, {}, 3};
    REQUIRE(checker.Check(limited, "{Count, plural, other {# файла}}", MakeCulture("ru"), false));
    REQUIRE(checker.Findings().Size() == 4);
    CHECK(checker.Findings()[0].issue == TranslatedTextIssue::TooLong);
    CHECK(checker.Findings()[1].issue == TranslatedTextIssue::MissingPluralCategory);

    // 같은 인자의 두 plural은 byte 위치로 구별한다.
    CheckIn(checker, "ru", "{Count, plural, other {a}} {Count, plural, other {b}}",
            "{Count, plural, one {a} few {a} many {a} other {a}} {Count, plural, one {b} few {b} "
            "other {b}}");
    REQUIRE(checker.Findings().Size() == 1);
    CHECK(MessageHas(checker, TranslatedTextIssue::MissingPluralCategory,
                     "has no 'many' case in the plural of 'Count' (at byte 52)"));

    // 의사 culture는 번역문 culture가 아니다: InvalidArgument, 찾은 것은 비운다(plural이 없어도 —
    // TranslatedText_ScriptMismatchCountsOnlyLiteralText).
    const TranslatedTextSource original{Files, {}, 0};
    auto pseudo =
        checker.Check(original, "{Count, plural, other {x}}", MakeCulture("en-XA"), false);
    REQUIRE(!pseudo);
    CHECK(pseudo.Error() == ErrorCode::InvalidArgument);
    CHECK(checker.Findings().IsEmpty());
}

TEST(TranslatedText_OrdinalNestedAndFallbackCategories) {
    TranslatedTextChecker checker;

    // selectordinal은 서수 범주다(en은 one·two·few·other, ko는 other만).
    constexpr StringView Place =
        "{Place, selectordinal, one {#st} two {#nd} few {#rd} other {#th}}";
    CheckIn(checker, "en-GB", Place, "{Place, selectordinal, other {#th}}");
    CHECK(CountIssues(checker, TranslatedTextIssue::MissingPluralCategory) == 3);
    CHECK(MessageHas(checker, TranslatedTextIssue::MissingPluralCategory,
                     "in the selectordinal of 'Place' (at byte 0), which en-GB needs"));
    CheckIn(checker, "ko", Place, "{Place, selectordinal, one {#st} other {#번째}}");
    CHECK(CountIssues(checker, TranslatedTextIssue::UnusedPluralCategory) == 1);
    CHECK(checker.ErrorCount() == 0);

    // 중첩 plural도 각각 본다(안쪽 B에 one·few·many 빠짐).
    CheckIn(checker, "ru", "{A, plural, other {{B, plural, other {x}}}}",
            "{A, plural, one {a} few {a} many {a} other {{B, plural, other {b}}}}");
    CHECK(CountIssues(checker, TranslatedTextIssue::MissingPluralCategory) == 3);
    CHECK(MessageHas(checker, TranslatedTextIssue::MissingPluralCategory, "plural of 'B'"));

    // CLDR 숫자 데이터가 없는 mt도 그 언어 복수 규칙을 요구한다(one·two·few·many).
    CheckIn(checker, "mt", "{Count, plural, other {# files}}", "{Count, plural, other {#}}");
    CHECK(CountIssues(checker, TranslatedTextIssue::MissingPluralCategory) == 4);

    // 모르는 언어는 root(other만)다.
    CheckIn(checker, "xx", "{Count, plural, other {# files}}",
            "{Count, plural, one {#} other {#}}");
    CHECK(CountIssues(checker, TranslatedTextIssue::MissingPluralCategory) == 0);
    CHECK(CountIssues(checker, TranslatedTextIssue::UnusedPluralCategory) == 1);

    // select는 범주를 보지 않는다.
    CheckIn(checker, "ru", "{Kind, select, file {f} other {o}}",
            "{Kind, select, file {ф} other {о}}");
    CHECK(checker.Findings().IsEmpty());
}

// 규칙 14(LZ4d2b): 번역문 문자가 그 언어의 문자 체계와 다르면 경고한다.
usize ScriptWarnings(TranslatedTextChecker& checker, StringView culture, StringView source,
                     StringView text) noexcept {
    CheckIn(checker, culture, source, text);
    return CountIssues(checker, TranslatedTextIssue::ScriptMismatch);
}

TEST(TranslatedText_ScriptMismatch) {
    TranslatedTextChecker checker;
    constexpr StringView Open = "Open file";

    // ja 파일에 한국어: 다름 Hang 4, 맞음 0.
    CHECK(ScriptWarnings(checker, "ja", Open, "파일 열기") == 1);
    CHECK(
        MessageHas(checker, TranslatedTextIssue::ScriptMismatch,
                   "has 4 letters in other scripts (most in Hang) and 0 in Jpan, the script of ja "
                   "(text for another language? set 'state: reviewed' if that is intended)"));
    CHECK(checker.ErrorCount() == 0);
    CHECK(TranslatedTextIssueSeverity(TranslatedTextIssue::ScriptMismatch) ==
          TextCatalogSeverity::Warning);
    TranslatedTextIssue parsed = TranslatedTextIssue::InvalidUtf8;
    CHECK(TryParseTranslatedTextIssue("script-mismatch", parsed) &&
          parsed == TranslatedTextIssue::ScriptMismatch);

    // 기대에 Latn이 없으면 라틴 글자는 세지 않는다(상표·기술 용어).
    CHECK(ScriptWarnings(checker, "ko", "Use DirectX 12", "DirectX 12 사용") == 0);
    CHECK(ScriptWarnings(checker, "ja", "Unreal Engine", "Unreal Engine") == 0);
    // 다름이 둘보다 적으면 내지 않는다.
    CHECK(ScriptWarnings(checker, "ko", "Alpha channel", "α 채널") == 0);
    CHECK(ScriptWarnings(checker, "ko", "ab", "αβ") == 1);
    CHECK(MessageHas(checker, TranslatedTextIssue::ScriptMismatch, "(most in Grek) and 0 in Kore"));
    // 다름이 맞음 이상이면 낸다(다른 문자 체계의 이름은 검수 끝으로 둔다).
    CHECK(ScriptWarnings(checker, "ja", "Mr. Kim", "김철수さん") == 1);
    CHECK(ScriptWarnings(checker, "ja", "Kim", "あい김철") == 1);
    CHECK(ScriptWarnings(checker, "ja", "Kim", "あいう김철") == 0);

    // 묶음: Jpan·Kore는 한자를, Hant·Hanb는 주음 부호를 받는다. Hrkt는 가나만이다.
    CHECK(ScriptWarnings(checker, "zh-Hanb", "Bopomofo", "ㄅㄆㄇ注音") == 0);
    CHECK(ScriptWarnings(checker, "ja-Hrkt", "Save", "保存") == 1);
    CHECK(ScriptWarnings(checker, "ja-Hrkt", "Save", "ほぞん") == 0);
    CHECK(ScriptWarnings(checker, "ja", "Save", "保存") == 0);
    CHECK(ScriptWarnings(checker, "ko", "Save", "保存하기") == 0);
    CHECK(ScriptWarnings(checker, "zh-TW", "Bopomofo", "ㄅㄆㄇ注音") == 0);
    CHECK(ScriptWarnings(checker, "zh", "Bopomofo", "ㄅㄆㄇ") == 1);

    // Latn 언어에 키릴 문자: 라틴은 맞음이다.
    CHECK(ScriptWarnings(checker, "fr", Open, "Открыть файл") == 1);
    CHECK(MessageHas(checker, TranslatedTextIssue::ScriptMismatch,
                     "has 11 letters in other scripts (most in Cyrl) and 0 in Latn, the script of "
                     "fr"));
    CHECK(ScriptWarnings(checker, "fr", Open, "Ouvrir le файл") == 0);

    // sr은 Cyrl이다(라틴 글은 가리지 못한다). sr-Latn은 적힌 Latn이다.
    CHECK(ScriptWarnings(checker, "sr", Open, "Otvori datoteku") == 0);
    CHECK(ScriptWarnings(checker, "sr-Latn", Open, "Отвори датотеку") == 1);

    // 수가 같은 다른 문자 체계는 code byte 순 앞을 댄다.
    CHECK(ScriptWarnings(checker, "ja", "ab", "αβаб") == 1);
    CHECK(MessageHas(checker, TranslatedTextIssue::ScriptMismatch,
                     "4 letters in other scripts (most in Cyrl)"));
}

TEST(TranslatedText_ScriptMismatchCountsOnlyLiteralText) {
    TranslatedTextChecker checker;

    // 인자 이름·selector는 세지 않고(맞음 0), case 본문은 센다.
    CHECK(ScriptWarnings(checker, "fr", "{Count, plural, one {# file} other {# files}}",
                         "{Count, plural, one {# Файл} many {# Файлов} other {# Файлы}}") == 1);
    CHECK(ScriptWarnings(checker, "ja", "{Count, plural, other {# files}}",
                         "{Count, plural, other {#개}}") == 0);
    CHECK(ScriptWarnings(checker, "ja", "{Count, plural, other {# files}}",
                         "{Count, plural, other {#개 파일}}") == 1);
    // 태그 이름도 세지 않는다(strong 6글자가 맞음이었다면 내지 않았다).
    CHECK(ScriptWarnings(checker, "fr", "<strong>File</>", "<strong>Фай</>") == 1);

    // 검수 끝 항목은 내지 않는다.
    const TranslatedTextSource open{"Open file", {}, 0};
    REQUIRE(checker.Check(open, "파일 열기", MakeCulture("ja"), true));
    CHECK(checker.Findings().IsEmpty());

    // 문법 오류 번역문은 하지 않는다.
    CheckIn(checker, "ja", "{Count, plural, other {# files}}", "{Count, plural, other {파일 열기}");
    REQUIRE(checker.Findings().Size() == 1);
    CHECK(checker.Findings()[0].issue == TranslatedTextIssue::PatternSyntax);

    // likely subtags 표에 없는 언어, Script 값이 아닌 변형 code, 세지 않는 Zyyy는 기대를 모른다.
    CHECK(ScriptWarnings(checker, "xx", "Open file", "파일 열기") == 0);
    CHECK(ScriptWarnings(checker, "de-Latf", "Open file", "Открыть файл") == 0);
    CHECK(ScriptWarnings(checker, "en-Zyyy", "Open file", "Открыть файл") == 0);

    // 확장형이 길이 한도를 넘으면 그 오류다(64 byte 태그).
    auto longTag = checker.Check(open, "Datei",
                                 MakeCulture("de-0123456-aaaaaaaa-bbbbbbbb-"
                                             "cccccccc-dddddddd-eeeeeeee-ffffffff"),
                                 false);
    REQUIRE(!longTag);
    CHECK(longTag.Error() == ErrorCode::CapacityExceeded);

    // 빈 culture와 pseudo culture는 번역 언어가 아니다(plural이 없어도).
    auto empty = checker.Check(open, "파일 열기", CultureTag(), false);
    REQUIRE(!empty);
    CHECK(empty.Error() == ErrorCode::InvalidArgument);
    // 앞 Check의 발견이 남아 있어도 실패하면 비운다.
    CHECK(ScriptWarnings(checker, "ja", "Open file", "파일 열기") == 1);
    auto pseudo = checker.Check(open, "Open file", MakeCulture("en-XA"), false);
    REQUIRE(!pseudo);
    CHECK(pseudo.Error() == ErrorCode::InvalidArgument);
    CHECK(checker.Findings().IsEmpty());
}

// 글자 그대로의 문구(pattern = false — 메타데이터, LZ5a2b)로 검사한다. 실패하면 Fatal이다.
void CheckLiteral(TranslatedTextChecker& checker, StringView culture, StringView source,
                  StringView text, bool reviewed = false) noexcept {
    TranslatedTextSource original{source, {}, 0};
    original.pattern = false;
    if (!checker.Check(original, text, MakeCulture(culture), reviewed)) {
        platform::Fatal("The test check failed");
    }
}

// 메타데이터 문구는 서식이 아니므로 규칙 1·2·9·10·11·14만 본다(7.2절 "LZ5a2b 구현 규칙").
TEST(TranslatedText_LiteralTextKeepsOnlyTextRules) {
    TranslatedTextChecker checker;

    // 서식 문법 오류인 원문도 글자다(서식 모드면 InvalidArgument).
    CheckLiteral(checker, "ko", "Use {Name", "{Name 사용");
    CHECK(checker.Findings().IsEmpty());
    // 3 문법 오류, 4 인자 이름, 7 전각 괄호, 8 josa를 보지 않는다.
    CheckLiteral(checker, "en-GB", "Count {Count}", "{Count, plural, other {#}");
    CHECK(checker.Findings().IsEmpty());
    CheckLiteral(checker, "ko", "{Count} files", "{Amount} 파일");
    CHECK(checker.Findings().IsEmpty());
    CheckLiteral(checker, "ko", "{Count} files",
                 "\xEF\xBD\x9B"
                 "Count"
                 "\xEF\xBD\x9D"
                 "개");
    CHECK(checker.Findings().IsEmpty());
    CheckLiteral(checker, "en-GB", "Open {Name}", "Open {Name, josa, 을}");
    CHECK(checker.Findings().IsEmpty());
    // 13 복수 범주도 보지 않는다(서식 모드면 few·many 두 오류).
    CheckLiteral(checker, "ru", "{Count, plural, one {# file} other {# files}}",
                 "{Count, plural, one {# файл} other {# файлов}}");
    CHECK(checker.Findings().IsEmpty());

    // 1 UTF-8·빈 번역, 2 보이지 않는 문자는 오류다.
    CheckLiteral(checker, "ko", "Open", "열기 \xC3\x28");
    CHECK(CountIssues(checker, TranslatedTextIssue::InvalidUtf8) == 1);
    CheckLiteral(checker, "ko", "Open", "");
    CHECK(CountIssues(checker, TranslatedTextIssue::EmptyText) == 1);
    CheckLiteral(checker, "ko", "Open",
                 "열"
                 "\xE2\x80\x8B"
                 "기");
    CHECK(checker.ErrorCount() == 1);
    // 9 리치 텍스트 태그는 오류, 10 앞뒤 공백·11 원문 복사·14 문자 체계는 경고다.
    CheckLiteral(checker, "ko", "Press <b>Save</>", "저장을 누르세요");
    CHECK(CountIssues(checker, TranslatedTextIssue::RichTextTags) == 1);
    CHECK(checker.ErrorCount() == 1);
    CheckLiteral(checker, "ko", "Name: ", "이름:");
    CHECK(CountIssues(checker, TranslatedTextIssue::Whitespace) == 1);
    CheckLiteral(checker, "ko", "OK", "ok");
    CHECK(CountIssues(checker, TranslatedTextIssue::UntranslatedCopy) == 1);
    CheckLiteral(checker, "ja", "Open file", "파일 열기");
    CHECK(CountIssues(checker, TranslatedTextIssue::ScriptMismatch) == 1);
    CHECK(checker.ErrorCount() == 0);
    // 중괄호는 글자다: 짝 없는 `{` 뒤나 `{}` 안의 글자도 11·14가 센다.
    CheckLiteral(checker, "ko", "{OK}", "{OK}");
    CHECK(CountIssues(checker, TranslatedTextIssue::UntranslatedCopy) == 1);
    CheckLiteral(checker, "ja", "{Open file", "{파일 열기");
    CHECK(CountIssues(checker, TranslatedTextIssue::ScriptMismatch) == 1);
    // 검수 끝이면 11·14를 끈다.
    CheckLiteral(checker, "ko", "OK", "ok", true);
    CHECK(checker.Findings().IsEmpty());
    CheckLiteral(checker, "ja", "Open file", "파일 열기", true);
    CHECK(checker.Findings().IsEmpty());

    // args 선언·글자 수 한도는 서식 문구만 갖는다(호출 계약).
    const TextArgumentDeclaration declared[] = {{"Count", TextArgumentKind::Number}};
    TranslatedTextSource withArgs{"{Count}", Span<const TextArgumentDeclaration>(declared), 0};
    withArgs.pattern = false;
    CHECK(checker.Check(withArgs, "{Count}", MakeCulture("ko"), false).Error() ==
          ErrorCode::InvalidArgument);
    TranslatedTextSource limited{"OK", {}, 2};
    limited.pattern = false;
    CHECK(checker.Check(limited, "확인", MakeCulture("ko"), false).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(checker.Findings().IsEmpty());
}

} // namespace translated_text_check_tests_file
