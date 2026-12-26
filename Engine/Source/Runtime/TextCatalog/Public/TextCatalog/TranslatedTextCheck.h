#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/CultureRules.h>
#include <Localization/CultureTag.h>
#include <Localization/RichTextMarkup.h>
#include <Localization/TextMemory.h>
#include <Localization/TextPatternOutline.h>
#include <TextCatalog/CatalogFiles.h>

namespace rocks {

// 원문 항목 args 선언의 형식이다(Docs/Design/Localization 7.2절 — "number"·"text"·"date"·
// "duration"·"currency").
enum class TextArgumentKind : uint8 {
    Number,
    Text,
    // 날짜·시각이다(date·time 자리 — 5.7절).
    Date,
    // 기간이다(duration 자리 — 5.8절).
    Duration,
    // 통화가 붙은 금액이다(number의 currency 자리 — 5.8절).
    Currency
};

// 선언 글자다(원문 언어 파일의 args 값, 내보낸 파일의 인자 설명).
//
// 사용 예:
//   TextArgumentKindName(TextArgumentKind::Date);  // "date"
constexpr StringView TextArgumentKindName(TextArgumentKind kind) noexcept {
    switch (kind) {
    case TextArgumentKind::Number:
        return "number";
    case TextArgumentKind::Date:
        return "date";
    case TextArgumentKind::Duration:
        return "duration";
    case TextArgumentKind::Currency:
        return "currency";
    case TextArgumentKind::Text:
        break;
    }

    return "text";
}

// 선언 글자(대소문자 구분)의 형식이다. 모르는 글자면 거짓이고 out은 그대로다.
//
// 사용 예:
//   TextArgumentKind kind;
//   if (!FindTextArgumentKind(value.GetString(), kind)) { ... }
constexpr bool FindTextArgumentKind(StringView name, TextArgumentKind& out) noexcept {
    constexpr TextArgumentKind Kinds[] = {TextArgumentKind::Number, TextArgumentKind::Text,
                                          TextArgumentKind::Date, TextArgumentKind::Duration,
                                          TextArgumentKind::Currency};
    for (const TextArgumentKind kind : Kinds) {
        if (name == TextArgumentKindName(kind)) {
            out = kind;
            return true;
        }
    }

    return false;
}

// 그 형식의 값을 받는 서식 자리다(5.3절).
constexpr TextArgumentUse TextArgumentUseOf(TextArgumentKind kind) noexcept {
    switch (kind) {
    case TextArgumentKind::Number:
        return TextArgumentUse::Number;
    case TextArgumentKind::Date:
        return TextArgumentUse::DateTime;
    case TextArgumentKind::Duration:
        return TextArgumentUse::Duration;
    case TextArgumentKind::Currency:
        return TextArgumentUse::Currency;
    case TextArgumentKind::Text:
        break;
    }

    return TextArgumentUse::Text;
}

// 서식 자리의 쓰임을 선언하는 형식이다(TextArgumentUseOf의 반대). Any({Name}만 쓴 인자)는 Text다.
constexpr TextArgumentKind TextArgumentKindOf(TextArgumentUse use) noexcept {
    switch (use) {
    case TextArgumentUse::Number:
        return TextArgumentKind::Number;
    case TextArgumentUse::DateTime:
        return TextArgumentKind::Date;
    case TextArgumentUse::Duration:
        return TextArgumentKind::Duration;
    case TextArgumentUse::Currency:
        return TextArgumentKind::Currency;
    case TextArgumentUse::Any:
    case TextArgumentUse::Text:
        break;
    }

    return TextArgumentKind::Text;
}

// args 선언 하나다.
struct TextArgumentDeclaration {
    StringView name;
    TextArgumentKind kind = TextArgumentKind::Text;
};

// 번역문을 대조할 원문 항목이다. text는 서식 문구(5.2절), args는 선언(없으면 빈 Span — 그 인자의
// 기대 형식은 원문 서식의 사용으로 정한다), maxChars는 서식 밖 글자 수 한도(0은 한도 없음)다.
// view는 빌린 것이다(Check 호출 동안 살아 있으면 된다).
//
// pattern이 거짓이면 원문·번역이 서식이 아닌 글자 그대로의 문구다(메타데이터 문구 — Docs/Design/
// Localization 7.2절 "LZ5a2b 구현 규칙"). 그때 검사기는 서식 규칙(3–8, 12 maxChars, 13 복수
// 범주)을 건너뛰고 글자 규칙(1 UTF-8·빈 번역, 2 보이지 않는 문자, 9 리치 텍스트 태그, 10 앞뒤 공백,
// 11 원문 복사, 14 문자 체계)만 본다. args는 비어 있고 maxChars는 0이어야 한다.
struct TranslatedTextSource {
    StringView text;
    Span<const TextArgumentDeclaration> args;
    uint64 maxChars = 0;
    bool pattern = true;
};

// 항목 검사가 찾은 것의 종류다(7.9절 "실행 중 항목 검사" 규칙 번호 순).
enum class TranslatedTextIssue : uint8 {
    InvalidUtf8,           // 1. 잘못된 UTF-8(거부)
    EmptyText,             // 1. 빈 번역문(원문이 비어 있지 않을 때 — 거부)
    InvisibleCharacter,    // 2. 보이지 않는 문자(거부)
    PatternSyntax,         // 3. 서식 문법 오류(거부)
    UnknownArgument,       // 4. 원문에 없는 인자(거부)
    MissingArgument,       // 4. 원문 인자가 빠짐(경고)
    ArgumentKind,          // 5. 인자 형식이 원문과 다름(거부)
    UnknownSelector,       // 6. 원문에 없는 select selector(거부)
    FullwidthBraces,       // 7. 전각 괄호로 쓴 인자(거부)
    JosaOutsideKorean,     // 8. ko가 아닌 언어의 josa(경고)
    RichTextTags,          // 9. 리치 텍스트 태그 집합이 원문과 다름(거부)
    Whitespace,            // 10. 앞뒤 공백 수가 원문과 다름(경고)
    UntranslatedCopy,      // 11. 원문을 그대로 둠(경고)
    TooLong,               // 12. 글자 수 한도 초과(거부)
    MissingPluralCategory, // 13. 그 언어에 필요한 복수 범주가 빠짐(거부)
    UnusedPluralCategory,  // 13. 그 언어가 고르지 않는 복수 범주(경고)
    ScriptMismatch         // 14. 번역문 문자 체계가 그 언어와 다름(경고)
};

// 발견 종류의 수다(열거 값은 0부터 이 수 미만).
inline constexpr usize TranslatedTextIssueCount = usize(TranslatedTextIssue::ScriptMismatch) + 1;

// 발견 종류의 이름이다(kebab-case — Waivers.json5와 도구 출력이 쓴다, Docs/Design/Localization
// 7.7절 "LZ3i 구현 규칙"). 열거 밖 값은 계약 위반이라 Fatal이다.
//
// 사용 예:
//   TranslatedTextIssueName(TranslatedTextIssue::UntranslatedCopy);  // "untranslated-copy"
ROCKS_TEXTCATALOG_API StringView TranslatedTextIssueName(TranslatedTextIssue issue) noexcept;

// name(TranslatedTextIssueName의 값 — 대소문자 구분)의 종류다. 모르는 이름이면 거짓이고 out은
// 그대로다.
ROCKS_TEXTCATALOG_API bool TryParseTranslatedTextIssue(StringView name,
                                                       TranslatedTextIssue& out) noexcept;

// 종류의 수준이다(종류마다 정해져 있다 — Error는 거부, Warning은 Waivers로 승인할 수 있다). 모르는
// 값(열거 밖)은 Fatal이다.
ROCKS_TEXTCATALOG_API TextCatalogSeverity
TranslatedTextIssueSeverity(TranslatedTextIssue issue) noexcept;

// 찾은 것 하나다. severity가 Error면 그 번역을 쓰지 않는다. message는 영어 술부다 — 부르는 쪽이
// 주어를 붙인다(예: "text 'File.Open' " + message).
struct TranslatedTextFinding {
    TranslatedTextFinding() noexcept : message(TextAllocator()) {
    }

    TranslatedTextIssue issue = TranslatedTextIssue::InvalidUtf8;
    TextCatalogSeverity severity = TextCatalogSeverity::Error;
    String message;
};

// 번역문 하나를 원문 항목과 대조하는 항목 검사다(Docs/Design/Localization 7.9절 "실행 중 항목
// 검사", LZ3c2c). ReadCultureCatalog가 쓰고, 뒤에 text-check·가져오기·text-accept·쿠킹이 같은
// 검사를 쓴다. 복수 범주는 culture의 CLDR 규칙으로 보고(규칙 13 — LZ4d1), 문자 체계는 culture의
// likely subtags 문자 체계와 대조한다(규칙 14 — LZ4d2b).
//
// 검사기 하나를 여러 항목에 다시 쓴다(안쪽 목록을 재사용한다). 목록은 만든 때의 문구
// allocator(TextAllocator)에 둔다. 한 객체를 여러 스레드가 동시에 쓰지 않는다.
//
// 사용 예:
//   TranslatedTextChecker checker;
//   const TranslatedTextSource source{"Delete {Count} files?", {}, 0};
//   if (auto checked = checker.Check(source, "{Count}개 파일을 지울까요?", culture, false);
//       checked && checker.ErrorCount() == 0) {
//       // 번역을 쓴다. checker.Findings()에 경고가 있을 수 있다.
//   }
class ROCKS_TEXTCATALOG_API TranslatedTextChecker {
public:
    TranslatedTextChecker() noexcept;
    TranslatedTextChecker(const TranslatedTextChecker&) = delete;
    TranslatedTextChecker& operator=(const TranslatedTextChecker&) = delete;

    // text를 source와 대조한다(앞 결과는 버린다). culture는 번역 언어 폴더 태그다(josa 규칙, 복수
    // 범주 — 해석과 같은 CLDR 규칙 CultureRules::FindForText, 문자 체계 — ExpandCultureTag의
    // Script). reviewed는 그 항목이 검수 끝(state: reviewed)인지다(원문 복사·문자 체계 경고를
    // 끈다). 찾은 것은 Findings()에 남는다 — 오류가 아니다. 오류: culture가 비었거나 pseudo
    // 언어(번역 파일이 없다 — 읽는 함수가 먼저 거부한다), 원문이 잘못된 UTF-8이거나 서식 문법에
    // 어긋나거나 args 선언이 원문 서식의 사용과 어긋남(text 선언을 number·plural에, number 선언을
    // select에) InvalidArgument, source.pattern이 거짓인데 args가 있거나 maxChars가 0이 아님
    // InvalidArgument, culture 사슬·확장형이 길이 한도를 넘음 CapacityExceeded, 할당 실패
    // OutOfMemory(기본 문구 allocator는 실패를 Fatal로 바꾼다). 실패하면 Findings()는 비어 있다.
    Result<void> Check(const TranslatedTextSource& source, StringView text,
                       const CultureTag& culture, bool reviewed) noexcept;

    // 마지막 Check가 찾은 것이다(규칙 순). 다음 Check 전까지 유효하다.
    Span<const TranslatedTextFinding> Findings() const noexcept {
        return findings_.View();
    }

    // 마지막 Check가 찾은 것 중 Error 수다.
    usize ErrorCount() const noexcept {
        return errorCount_;
    }

private:
    // 한 언어가 기대하는 UCD Script 값의 최대 수다(규칙 14 — Jpan = Hira·Kana·Hani).
    static constexpr usize MaxExpectedScriptCount = 3;
    static constexpr usize ScriptCodeBytes = 4;

    // 문자 체계 기대(규칙 14): culture의 Script subtag와 그것을 푼 UCD Script 값이다.
    // memberCount가 0이면 기대를 모른다(검사하지 않는다).
    struct ScriptExpectation {
        char script[ScriptCodeBytes] = {};
        char members[MaxExpectedScriptCount][ScriptCodeBytes] = {};
        usize memberCount = 0;
    };

    template <typename... Args>
    Result<void> Add(TranslatedTextIssue issue, StringView format, const Args&... args) noexcept;

    Result<void> CheckCharacters(StringView text) noexcept;
    Result<void> CheckArguments(const TranslatedTextSource& source) noexcept;
    static const TextArgumentDeclaration* FindDeclaration(const TranslatedTextSource& source,
                                                          StringView name) noexcept;
    Result<void> AddArgumentKind(const TextPatternOutline::Argument& argument,
                                 TextArgumentUse expected) noexcept;
    bool AreDeclarationsConsistent(const TranslatedTextSource& source) const noexcept;
    Result<void> CheckSelectors() noexcept;
    Result<void> CheckFullwidthBraces(StringView source, StringView text) noexcept;
    Result<void> CheckRichText(StringView source, StringView text) noexcept;
    Result<void> CheckWhitespace(StringView source, StringView text) noexcept;
    Result<void> CheckPluralCategories(const CultureTag& culture) noexcept;
    Result<void> FindScriptExpectation(const CultureTag& culture) noexcept;
    // pattern이 거짓이면 번역문의 중괄호를 서식으로 보지 않는다(글자 그대로의 문구).
    Result<void> CheckScripts(const CultureTag& culture, bool pattern) noexcept;
    static Result<void> SortTagKinds(const RichTextMarkup& markup, Array<usize>& order) noexcept;

    Array<TranslatedTextFinding> findings_;
    usize errorCount_ = 0;
    TextPatternOutline sourceOutline_;
    TextPatternOutline textOutline_;
    RichTextMarkup sourceMarkup_;
    RichTextMarkup textMarkup_;
    Array<usize> sourceTags_;
    Array<usize> textTags_;
    // 복수 범주 규칙과 그 culture다(같은 culture를 이어 검사할 때 다시 찾지 않는다).
    CultureTag rulesCulture_;
    CultureRules rules_ = CultureRules::Root();
    bool rulesKnown_ = false;
    // 문자 체계 기대와 그 culture다(같은 culture를 이어 검사할 때 다시 찾지 않는다).
    CultureTag scriptsCulture_;
    ScriptExpectation scripts_;
    bool scriptsKnown_ = false;
};

} // namespace rocks
