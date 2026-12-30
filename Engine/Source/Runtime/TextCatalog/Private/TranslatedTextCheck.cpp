#include <TextCatalog/TranslatedTextCheck.h>

#include <Core/Algorithms.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/Unicode.h>
#include <Localization/CultureRules.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>

namespace rocks {

namespace {

// 보이지 않는 문자 허용 목록이다(7.9절).
constexpr char32_t CheckZeroWidthNonJoiner = 0x200C;
constexpr char32_t CheckZeroWidthJoiner = 0x200D;
constexpr char32_t CheckLeftToRightMark = 0x200E;
constexpr char32_t CheckRightToLeftMark = 0x200F;
constexpr char32_t CheckVariationSelectorFirst = 0xFE00;
constexpr char32_t CheckVariationSelectorLast = 0xFE0F;
constexpr char32_t CheckIdeographicVariationFirst = 0xE0100;
constexpr char32_t CheckIdeographicVariationLast = 0xE01EF;
constexpr char32_t CheckArabicLetterMark = 0x061C;
constexpr char32_t CheckCombiningGraphemeJoiner = 0x034F;
constexpr char32_t CheckMongolianSelectorFirst = 0x180B;
constexpr char32_t CheckMongolianSelectorLast = 0x180F;

// 앞뒤 공백과 원문 복사 비교에서 공백으로 보는 글자다.
constexpr char32_t CheckNoBreakSpace = 0x00A0;
constexpr char32_t CheckNarrowNoBreakSpace = 0x202F;
constexpr char32_t CheckIdeographicSpace = 0x3000;

// select에 늘 있어도 되는 selector다.
constexpr StringView CheckOtherSelector = "other";

// 발견 종류마다의 이름과 수준이다(TranslatedTextIssue 값 순).
struct CheckIssueInfo {
    TranslatedTextIssue issue;
    StringView name;
    TextCatalogSeverity severity;
};

constexpr CheckIssueInfo CheckIssues[] = {
    {TranslatedTextIssue::InvalidUtf8, "invalid-utf8", TextCatalogSeverity::Error},
    {TranslatedTextIssue::EmptyText, "empty-text", TextCatalogSeverity::Error},
    {TranslatedTextIssue::InvisibleCharacter, "invisible-character", TextCatalogSeverity::Error},
    {TranslatedTextIssue::PatternSyntax, "pattern-syntax", TextCatalogSeverity::Error},
    {TranslatedTextIssue::UnknownArgument, "unknown-argument", TextCatalogSeverity::Error},
    {TranslatedTextIssue::MissingArgument, "missing-argument", TextCatalogSeverity::Warning},
    {TranslatedTextIssue::ArgumentKind, "argument-kind", TextCatalogSeverity::Error},
    {TranslatedTextIssue::UnknownSelector, "unknown-selector", TextCatalogSeverity::Error},
    {TranslatedTextIssue::FullwidthBraces, "fullwidth-braces", TextCatalogSeverity::Error},
    {TranslatedTextIssue::JosaOutsideKorean, "josa-outside-korean", TextCatalogSeverity::Warning},
    {TranslatedTextIssue::RichTextTags, "rich-text-tags", TextCatalogSeverity::Error},
    {TranslatedTextIssue::Whitespace, "whitespace", TextCatalogSeverity::Warning},
    {TranslatedTextIssue::UntranslatedCopy, "untranslated-copy", TextCatalogSeverity::Warning},
    {TranslatedTextIssue::TooLong, "too-long", TextCatalogSeverity::Error},
    {TranslatedTextIssue::MissingPluralCategory, "missing-plural-category",
     TextCatalogSeverity::Error},
    {TranslatedTextIssue::UnusedPluralCategory, "unused-plural-category",
     TextCatalogSeverity::Warning},
    {TranslatedTextIssue::ScriptMismatch, "script-mismatch", TextCatalogSeverity::Warning},
};

constexpr usize CheckIssueCount = sizeof(CheckIssues) / sizeof(CheckIssues[0]);
static_assert(CheckIssueCount == TranslatedTextIssueCount,
              "every TranslatedTextIssue needs a name and a severity");

// 표가 TranslatedTextIssue 값 순인지다(색인으로 찾는다).
constexpr bool CheckIssuesAreInOrder() noexcept {
    for (usize index = 0; index < CheckIssueCount; ++index) {
        if (usize(CheckIssues[index].issue) != index) {
            return false;
        }
    }

    return true;
}

static_assert(CheckIssuesAreInOrder(), "CheckIssues must follow the TranslatedTextIssue order");

// issue의 표 항목이다. 범위 밖 값은 호출자의 계약 위반이라 Fatal이다.
const CheckIssueInfo& CheckFindIssue(TranslatedTextIssue issue) noexcept {
    const usize index = usize(issue);
    if (index >= CheckIssueCount) {
        platform::Fatal("A TranslatedTextIssue value is out of range");
    }

    return CheckIssues[index];
}

// 번역문 josa를 받는 언어다.
constexpr StringView CheckJosaLanguage = "ko";

// 빠진 범주 메시지에 덧붙이는 말이다(그 plural에 =N case가 있을 때).
constexpr StringView CheckExactNote = " (an =N case does not replace a category)";

// 문자 체계 검사(규칙 14)의 상수다. 다름이 이 수 이상이고 맞음 이상이면 경고한다.
constexpr usize CheckScriptMismatchMinLetters = 2;
// 메시지에 이름을 대려고 따로 세는 다른 문자 체계 수다(처음 나온 이만큼 안에서 가장 많은 것을
// 대고, 넘는 문자 체계는 다름 수에만 든다 — 7.9절 규칙 14).
constexpr usize CheckMaxForeignScripts = 8;
constexpr StringView CheckLatinScript = "Latn";
constexpr StringView CheckCommonScript = "Zyyy";
constexpr StringView CheckInheritedScript = "Zinh";
constexpr StringView CheckUnknownScript = "Zzzz";

// ISO 15924 묶음 code를 UCD Script 값으로 푼 것이다(7.9절 규칙 14). 표에 없는 code는 그 code
// 하나다(IsScriptCode가 참일 때).
constexpr usize CheckMaxGroupMembers = 3;

struct CheckScriptGroup {
    StringView group;
    StringView members[CheckMaxGroupMembers];
    usize count;
};

constexpr CheckScriptGroup CheckScriptGroups[] = {
    {"Hanb", {"Hani", "Bopo"}, 2},         {"Hans", {"Hani"}, 1},
    {"Hant", {"Hani", "Bopo"}, 2},         {"Hrkt", {"Hira", "Kana"}, 2},
    {"Jpan", {"Hira", "Kana", "Hani"}, 3}, {"Kore", {"Hang", "Hani"}, 2},
};

// 문자(General_Category L*)인지다.
bool CheckIsLetter(char32_t point) noexcept {
    switch (GetGeneralCategory(point)) {
    case GeneralCategory::Lu:
    case GeneralCategory::Ll:
    case GeneralCategory::Lt:
    case GeneralCategory::Lm:
    case GeneralCategory::Lo:
        return true;
    default:
        return false;
    }
}

// 다른 문자 체계 하나와 그 글자 수다.
struct CheckForeignScript {
    StringView code;
    usize count = 0;
};

// selectors에 keyword가 name인 것(=N이 아닌)이 있는지다.
bool CheckHasKeyword(Span<const TextPatternOutline::Selector> selectors, StringView name) noexcept {
    for (const TextPatternOutline::Selector& selector : selectors) {
        if (!selector.exact && selector.keyword == name) {
            return true;
        }
    }

    return false;
}

// keyword가 needed 범주 중 하나의 이름인지다.
bool CheckIsNeededCategory(Span<const PluralCategory> needed, StringView keyword) noexcept {
    for (const PluralCategory category : needed) {
        if (PluralCategoryName(category) == keyword) {
            return true;
        }
    }

    return false;
}

// 인자를 잘못 감싼 것으로 보는 전각·비슷한 괄호 짝이다(UTF-8): ｛｝ U+FF5B·U+FF5D, ﹛﹜ U+FE5B·
// U+FE5C, 〔〕 U+3014·U+3015, 〘〙 U+3018·U+3019, ⦃⦄ U+2983·U+2984.
struct CheckBracePair {
    StringView open;
    StringView close;
};

constexpr CheckBracePair CheckBracePairs[] = {
    {"\xEF\xBD\x9B", "\xEF\xBD\x9D"}, {"\xEF\xB9\x9B", "\xEF\xB9\x9C"},
    {"\xE3\x80\x94", "\xE3\x80\x95"}, {"\xE3\x80\x98", "\xE3\x80\x99"},
    {"\xE2\xA6\x83", "\xE2\xA6\x84"},
};

// 괄호 안 인자 이름 뒤를 끊는 쉼표다(ASCII와 전각 ， U+FF0C).
constexpr StringView CheckCommas[] = {",", "\xEF\xBC\x8C"};

// 리치 텍스트 태그 모양의 시작이다('<' 뒤 이름 글자나 '/').
constexpr char CheckTagOpen = '<';
constexpr char CheckTagClose = '/';

bool CheckIsInvisible(char32_t point) noexcept {
    if (point == U'\t' || point == U'\n') {
        return false;
    }

    if (point == CheckZeroWidthNonJoiner || point == CheckZeroWidthJoiner ||
        point == CheckLeftToRightMark || point == CheckRightToLeftMark) {
        return false;
    }

    if (point == CheckArabicLetterMark || point == CheckCombiningGraphemeJoiner) {
        return false;
    }

    if ((point >= CheckVariationSelectorFirst && point <= CheckVariationSelectorLast) ||
        (point >= CheckIdeographicVariationFirst && point <= CheckIdeographicVariationLast) ||
        (point >= CheckMongolianSelectorFirst && point <= CheckMongolianSelectorLast)) {
        return false;
    }

    switch (GetGeneralCategory(point)) {
    case GeneralCategory::Cc:
    case GeneralCategory::Cf:
    case GeneralCategory::Zl:
    case GeneralCategory::Zp:
        return true;
    default:
        break;
    }

    return IsDefaultIgnorable(point);
}

bool CheckIsSpace(char32_t point) noexcept {
    return point == U' ' || point == U'\t' || point == U'\n' || point == CheckNoBreakSpace ||
           point == CheckNarrowNoBreakSpace || point == CheckIdeographicSpace;
}

// 앞의 공백 글자 수와 뒤의 공백 글자 수다(text는 유효한 UTF-8).
struct CheckSpaceCounts {
    usize leading = 0;
    usize trailing = 0;
};

CheckSpaceCounts CheckCountSpaces(StringView text) noexcept {
    CheckSpaceCounts counts;
    bool leading = true;
    for (const char32_t point : text.TryCodePoints().Value()) {
        if (CheckIsSpace(point)) {
            if (leading) {
                ++counts.leading;
            }

            ++counts.trailing;
        } else {
            leading = false;
            counts.trailing = 0;
        }
    }

    return counts;
}

// 공백 글자를 빼고 단순 case folding한 코드 포인트열이 같은지다(둘 다 유효한 UTF-8).
bool CheckIsSameIgnoringCaseAndSpace(StringView left, StringView right) noexcept {
    const CodePointRange leftPoints = left.TryCodePoints().Value();
    const CodePointRange rightPoints = right.TryCodePoints().Value();
    auto leftAt = leftPoints.begin();
    auto rightAt = rightPoints.begin();
    while (true) {
        while (leftAt != leftPoints.end() && CheckIsSpace(*leftAt)) {
            ++leftAt;
        }

        while (rightAt != rightPoints.end() && CheckIsSpace(*rightAt)) {
            ++rightAt;
        }

        const bool leftDone = leftAt == leftPoints.end();
        const bool rightDone = rightAt == rightPoints.end();
        if (leftDone || rightDone) {
            return leftDone && rightDone;
        }

        if (SimpleCaseFold(*leftAt) != SimpleCaseFold(*rightAt)) {
            return false;
        }

        ++leftAt;
        ++rightAt;
    }
}

// 앞뒤 공백 글자(CheckIsSpace)를 뗀다(text는 유효한 UTF-8).
StringView CheckTrimSpaces(StringView text) noexcept {
    const CodePointRange points = text.TryCodePoints().Value();
    usize begin = text.ByteCount();
    usize end = 0;
    for (auto at = points.begin(); at != points.end(); ++at) {
        if (CheckIsSpace(*at)) {
            continue;
        }

        const usize position = usize(at.Position() - text.Data());
        begin = begin < position ? begin : position;
        auto next = at;
        ++next;
        end = next == points.end() ? text.ByteCount() : usize(next.Position() - text.Data());
    }

    return begin < end ? text.SliceBytes(begin, end - begin) : StringView();
}

// 리치 텍스트 태그 이름 글자다([A-Za-z0-9_.-] — RichTextMarkup.h 문법).
bool CheckIsTagNameByte(char byte) noexcept {
    return (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') ||
           (byte >= '0' && byte <= '9') || byte == '_' || byte == '.' || byte == '-';
}

// 태그 모양('<' 뒤 이름 글자나 '/')의 수다. 짝이 깨져 글자로 남은 태그를 센다.
usize CheckCountTagShapes(StringView plain) noexcept {
    usize count = 0;
    for (usize index = 0; index + 1 < plain.ByteCount(); ++index) {
        const char next = plain.Data()[index + 1];
        if (plain.Data()[index] == CheckTagOpen &&
            (next == CheckTagClose || CheckIsTagNameByte(next))) {
            ++count;
        }
    }

    return count;
}

// 서식 밖 글자(중괄호 깊이가 짝수인 자리 — 0은 문구, 2는 case 본문)에 문자(L*)가 있는지다.
// pattern이 거짓이면(글자 그대로의 문구) 중괄호도 글자라 깊이를 세지 않는다.
bool CheckHasLiteralLetter(StringView text, bool pattern) noexcept {
    usize depth = 0;
    for (const char32_t point : text.TryCodePoints().Value()) {
        if (pattern && point == U'{') {
            ++depth;
        } else if (pattern && point == U'}') {
            depth = depth == 0 ? 0 : depth - 1;
        } else if (depth % 2 == 0 && CheckIsLetter(point)) {
            return true;
        }
    }

    return false;
}

// 두 태그의 종류(이름·자체 닫힘·속성 이름과 값 — 적힌 순)를 비교한다.
int CheckCompareTagKinds(const RichTextMarkup& leftMarkup, const RichTextMarkup::Tag& left,
                         const RichTextMarkup& rightMarkup,
                         const RichTextMarkup::Tag& right) noexcept {
    if (const int names = StringView::CompareBytes(leftMarkup.Name(left), rightMarkup.Name(right));
        names != 0) {
        return names;
    }

    if (left.selfClosing != right.selfClosing) {
        return left.selfClosing ? 1 : -1;
    }

    const usize shared =
        left.attributeCount < right.attributeCount ? left.attributeCount : right.attributeCount;
    for (usize index = 0; index < shared; ++index) {
        if (const int names = StringView::CompareBytes(leftMarkup.AttributeName(left, index),
                                                       rightMarkup.AttributeName(right, index));
            names != 0) {
            return names;
        }

        if (const int values = StringView::CompareBytes(leftMarkup.AttributeValue(left, index),
                                                        rightMarkup.AttributeValue(right, index));
            values != 0) {
            return values;
        }
    }

    if (left.attributeCount != right.attributeCount) {
        return left.attributeCount < right.attributeCount ? -1 : 1;
    }

    return 0;
}

} // namespace

StringView TranslatedTextIssueName(TranslatedTextIssue issue) noexcept {
    return CheckFindIssue(issue).name;
}

bool TryParseTranslatedTextIssue(StringView name, TranslatedTextIssue& out) noexcept {
    for (const CheckIssueInfo& info : CheckIssues) {
        if (info.name == name) {
            out = info.issue;
            return true;
        }
    }

    return false;
}

TextCatalogSeverity TranslatedTextIssueSeverity(TranslatedTextIssue issue) noexcept {
    return CheckFindIssue(issue).severity;
}

TranslatedTextChecker::TranslatedTextChecker() noexcept
    : findings_(TextAllocator()), sourceMarkup_(TextAllocator()), textMarkup_(TextAllocator()),
      sourceTags_(TextAllocator()), textTags_(TextAllocator()) {
}

template <typename... Args>
Result<void> TranslatedTextChecker::Add(TranslatedTextIssue issue, StringView format,
                                        const Args&... args) noexcept {
    // 수준은 종류마다 한 곳(CheckIssues)에서 정한다 — Waivers가 보는 수준과 같다.
    const TextCatalogSeverity severity = TranslatedTextIssueSeverity(issue);
    TranslatedTextFinding finding;
    finding.issue = issue;
    finding.severity = severity;
    StringBuilder<256> message(TextAllocator());
    if (auto formatted = message.TryAppendFormat(format, args...); !formatted) {
        return formatted;
    }

    if (auto assigned = finding.message.TryAssign(message.View()); !assigned) {
        return assigned;
    }

    if (auto pushed = findings_.TryPushBack(Move(finding)); !pushed) {
        return pushed;
    }

    if (severity == TextCatalogSeverity::Error) {
        ++errorCount_;
    }

    return Result<void>::Success();
}

Result<void> TranslatedTextChecker::Check(const TranslatedTextSource& source, StringView text,
                                          const CultureTag& culture, bool reviewed) noexcept {
    findings_.Clear();
    errorCount_ = 0;
    auto result = [&]() noexcept -> Result<void> {
        // 번역 언어가 아닌 culture다(pseudo 글은 원문에서 만든다 — 번역 파일이 없다).
        if (culture.IsEmpty() || IsPseudoCulture(culture)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!source.text.IsValidUtf8()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 글자 그대로의 문구(메타데이터)는 서식이 없다 — 인자 선언·글자 수 한도도 없다.
        if (!source.pattern && (!source.args.IsEmpty() || source.maxChars != 0)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (source.pattern) {
            auto sourceRead = sourceOutline_.Read(source.text);
            if (!sourceRead) {
                return Result<void>::Failure(sourceRead.Error());
            }

            if (sourceRead.Value().Failed() || !AreDeclarationsConsistent(source)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        if (const usize invalid = text.FindInvalidUtf8(); invalid != IndexNone) {
            return Add(TranslatedTextIssue::InvalidUtf8, "is not valid UTF-8 (at byte {})",
                       invalid);
        }

        if (text.IsEmpty() && !source.text.IsEmpty()) {
            return Add(TranslatedTextIssue::EmptyText,
                       "is empty (remove 'text' to show the source text)");
        }

        if (auto characters = CheckCharacters(text); !characters) {
            return characters;
        }

        TextPatternFailure failure;
        if (source.pattern) {
            auto textRead = textOutline_.Read(text);
            if (!textRead) {
                return Result<void>::Failure(textRead.Error());
            }

            failure = textRead.Value();
            if (failure.Failed()) {
                if (auto added = Add(TranslatedTextIssue::PatternSyntax,
                                     "has a text pattern error ({} at byte {})",
                                     TextPatternErrorName(failure.error), failure.offset);
                    !added) {
                    return added;
                }
            } else {
                if (auto arguments = CheckArguments(source); !arguments) {
                    return arguments;
                }

                if (auto selectors = CheckSelectors(); !selectors) {
                    return selectors;
                }

                if (auto braces = CheckFullwidthBraces(source.text, text); !braces) {
                    return braces;
                }

                if (textOutline_.UsesJosa() && culture.Language() != CheckJosaLanguage) {
                    if (auto added = Add(TranslatedTextIssue::JosaOutsideKorean,
                                         "uses josa, which only Korean (ko) text can use");
                        !added) {
                        return added;
                    }
                }
            }
        }

        if (auto rich = CheckRichText(source.text, text); !rich) {
            return rich;
        }

        if (auto spaces = CheckWhitespace(source.text, text); !spaces) {
            return spaces;
        }

        if (!reviewed && CheckHasLiteralLetter(sourceMarkup_.Plain(), source.pattern) &&
            CheckIsSameIgnoringCaseAndSpace(source.text, text)) {
            if (auto added = Add(TranslatedTextIssue::UntranslatedCopy,
                                 "is the same as the source text (untranslated copy; set "
                                 "'state: reviewed' if that is intended)");
                !added) {
                return added;
            }
        }

        if (!source.pattern) {
            if (reviewed) {
                return Result<void>::Success();
            }

            return CheckScripts(culture, false);
        }

        if (!failure.Failed() && source.maxChars != 0 &&
            textOutline_.LiteralChars() > source.maxChars) {
            if (auto added = Add(TranslatedTextIssue::TooLong,
                                 "has {} characters, over the limit of {} (maxChars)",
                                 textOutline_.LiteralChars(), source.maxChars);
                !added) {
                return added;
            }
        }

        if (failure.Failed()) {
            return Result<void>::Success();
        }

        if (auto plural = CheckPluralCategories(culture); !plural) {
            return plural;
        }

        // 검수 끝 항목은 사람이 본 것이다(다른 문자 체계의 이름·상표를 일부러 둔 글).
        if (reviewed) {
            return Result<void>::Success();
        }

        return CheckScripts(culture, true);
    }();

    if (!result) {
        findings_.Clear();
        errorCount_ = 0;
    }

    return result;
}

Result<void> TranslatedTextChecker::CheckCharacters(StringView text) noexcept {
    const CodePointRange points = text.TryCodePoints().Value();
    for (auto at = points.begin(); at != points.end(); ++at) {
        if (CheckIsInvisible(*at)) {
            return Add(TranslatedTextIssue::InvisibleCharacter,
                       "has an invisible character U+{:04X} (at byte {})", uint32(*at),
                       usize(at.Position() - text.Data()));
        }
    }

    return Result<void>::Success();
}

Result<void> TranslatedTextChecker::CheckArguments(const TranslatedTextSource& source) noexcept {
    for (const TextPatternOutline::Argument& argument : textOutline_.Arguments()) {
        if (sourceOutline_.FindArgument(argument.name) == nullptr) {
            if (auto added =
                    Add(TranslatedTextIssue::UnknownArgument,
                        "uses argument '{}' that the source text does not have", argument.name);
                !added) {
                return added;
            }
        }
    }

    for (const TextPatternOutline::Argument& argument : sourceOutline_.Arguments()) {
        if (textOutline_.FindArgument(argument.name) == nullptr) {
            if (auto added = Add(TranslatedTextIssue::MissingArgument,
                                 "does not use argument '{}' of the source text", argument.name);
                !added) {
                return added;
            }
        }
    }

    for (const TextPatternOutline::Argument& argument : textOutline_.Arguments()) {
        const TextPatternOutline::Argument* original = sourceOutline_.FindArgument(argument.name);
        if (original == nullptr) {
            continue;
        }

        TextArgumentUse expected = original->use;
        if (const TextArgumentDeclaration* declaration = FindDeclaration(source, argument.name);
            declaration != nullptr) {
            expected = TextArgumentUseOf(declaration->kind);
        }

        if (argument.use == TextArgumentUse::Any || expected == TextArgumentUse::Any ||
            argument.use == expected) {
            continue;
        }

        if (auto added = AddArgumentKind(argument, expected); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 번역문이 expected 형식인 인자를 다른 형식의 자리에 썼다(규칙 5).
Result<void> TranslatedTextChecker::AddArgumentKind(const TextPatternOutline::Argument& argument,
                                                    TextArgumentUse expected) noexcept {
    const StringView kind = TextArgumentKindName(TextArgumentKindOf(expected));
    switch (argument.use) {
    case TextArgumentUse::Number:
        return Add(TranslatedTextIssue::ArgumentKind,
                   "uses {} argument '{}' as a number (number, plural or selectordinal)", kind,
                   argument.name);
    case TextArgumentUse::Text:
        return Add(TranslatedTextIssue::ArgumentKind, "uses {} argument '{}' in a select", kind,
                   argument.name);
    case TextArgumentUse::DateTime:
        return Add(TranslatedTextIssue::ArgumentKind,
                   "uses {} argument '{}' as a date or time (date or time)", kind, argument.name);
    case TextArgumentUse::Duration:
        return Add(TranslatedTextIssue::ArgumentKind,
                   "uses {} argument '{}' as a duration (duration)", kind, argument.name);
    case TextArgumentUse::Currency:
        return Add(TranslatedTextIssue::ArgumentKind,
                   "uses {} argument '{}' as an amount of money (number, currency)", kind,
                   argument.name);
    case TextArgumentUse::Any:
        break;
    }

    return Result<void>::Success();
}

const TextArgumentDeclaration*
TranslatedTextChecker::FindDeclaration(const TranslatedTextSource& source,
                                       StringView name) noexcept {
    for (const TextArgumentDeclaration& declaration : source.args) {
        if (declaration.name == name) {
            return &declaration;
        }
    }

    return nullptr;
}

bool TranslatedTextChecker::AreDeclarationsConsistent(
    const TranslatedTextSource& source) const noexcept {
    for (const TextPatternOutline::Argument& argument : sourceOutline_.Arguments()) {
        const TextArgumentDeclaration* declaration = FindDeclaration(source, argument.name);
        if (declaration == nullptr) {
            continue;
        }

        if (argument.use != TextArgumentUse::Any &&
            argument.use != TextArgumentUseOf(declaration->kind)) {
            return false;
        }
    }

    return true;
}

Result<void> TranslatedTextChecker::CheckSelectors() noexcept {
    for (const TextPatternOutline::Choice& choice : textOutline_.Choices()) {
        if (choice.kind != TextPatternChoice::Select) {
            continue;
        }

        for (const TextPatternOutline::Selector& selector : textOutline_.Selectors(choice)) {
            if (selector.keyword == CheckOtherSelector) {
                continue;
            }

            bool known = false;
            for (const TextPatternOutline::Choice& original : sourceOutline_.Choices()) {
                if (original.kind != TextPatternChoice::Select || original.name != choice.name) {
                    continue;
                }

                for (const TextPatternOutline::Selector& candidate :
                     sourceOutline_.Selectors(original)) {
                    known = known || candidate.keyword == selector.keyword;
                }
            }

            if (!known) {
                if (auto added =
                        Add(TranslatedTextIssue::UnknownSelector,
                            "has select case '{}' for '{}' that the source text does not have "
                            "(select cases are not translated)",
                            selector.keyword, choice.name);
                    !added) {
                    return added;
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> TranslatedTextChecker::CheckFullwidthBraces(StringView source,
                                                         StringView text) noexcept {
    for (const CheckBracePair& pair : CheckBracePairs) {
        if (source.Contains(pair.open, StringComparison::CaseSensitive)) {
            continue;
        }

        usize from = 0;
        while (from < text.ByteCount()) {
            const usize open = text.Find(pair.open, StringComparison::CaseSensitive,
                                         StringSearchDirection::FromStart, from);
            if (open == StringView::NotFound) {
                break;
            }

            // 겹친 괄호는 닫는 글자 바로 앞의 여는 글자부터 본다.
            usize opened = open;
            const usize inner = open + pair.open.ByteCount();
            const usize close = inner < text.ByteCount()
                                    ? text.Find(pair.close, StringComparison::CaseSensitive,
                                                StringSearchDirection::FromStart, inner)
                                    : StringView::NotFound;
            if (close == StringView::NotFound) {
                break;
            }

            while (true) {
                const usize next =
                    text.Find(pair.open, StringComparison::CaseSensitive,
                              StringSearchDirection::FromStart, opened + pair.open.ByteCount());
                if (next == StringView::NotFound || next >= close) {
                    break;
                }

                opened = next;
            }

            const usize start = opened + pair.open.ByteCount();
            StringView name = text.SliceBytes(start, close - start);
            for (const StringView comma : CheckCommas) {
                if (const usize at = name.Find(comma, StringComparison::CaseSensitive);
                    at != StringView::NotFound) {
                    name = name.SliceBytes(0, at);
                }
            }

            name = CheckTrimSpaces(name);
            if (!name.IsEmpty() && sourceOutline_.FindArgument(name) != nullptr) {
                if (auto added = Add(TranslatedTextIssue::FullwidthBraces,
                                     "writes argument '{}' in '{}{}' (use ASCII braces)", name,
                                     pair.open, pair.close);
                    !added) {
                    return added;
                }
            }

            from = close + pair.close.ByteCount();
        }
    }

    return Result<void>::Success();
}

Result<void> TranslatedTextChecker::SortTagKinds(const RichTextMarkup& markup,
                                                 Array<usize>& order) noexcept {
    if (auto sized = order.TryResize(markup.Tags().Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < order.Size(); ++index) {
        order[index] = index;
    }

    const Span<const RichTextMarkup::Tag> tags = markup.Tags();
    algo::Sort(order.View(), [&](usize left, usize right) noexcept {
        return CheckCompareTagKinds(markup, tags[left], markup, tags[right]) < 0;
    });

    return Result<void>::Success();
}

Result<void> TranslatedTextChecker::CheckRichText(StringView source, StringView text) noexcept {
    if (auto parsed = sourceMarkup_.Parse(source); !parsed) {
        return parsed;
    }

    if (auto parsed = textMarkup_.Parse(text); !parsed) {
        return parsed;
    }

    if (auto sorted = SortTagKinds(sourceMarkup_, sourceTags_); !sorted) {
        return sorted;
    }

    if (auto sorted = SortTagKinds(textMarkup_, textTags_); !sorted) {
        return sorted;
    }

    // 정렬한 두 목록을 종류 집합으로 맞춰 걷는다(같은 종류가 되풀이되면 건너뛴다).
    const Span<const RichTextMarkup::Tag> sourceTags = sourceMarkup_.Tags();
    const Span<const RichTextMarkup::Tag> textTags = textMarkup_.Tags();
    usize left = 0;
    usize right = 0;
    while (left < sourceTags_.Size() || right < textTags_.Size()) {
        int compared = 0;
        if (left == sourceTags_.Size()) {
            compared = 1;
        } else if (right == textTags_.Size()) {
            compared = -1;
        } else {
            compared = CheckCompareTagKinds(sourceMarkup_, sourceTags[sourceTags_[left]],
                                            textMarkup_, textTags[textTags_[right]]);
        }

        if (compared < 0) {
            return Add(TranslatedTextIssue::RichTextTags,
                       "is missing or changes rich text tag <{}> of the source text",
                       sourceMarkup_.Name(sourceTags[sourceTags_[left]]));
        }

        if (compared > 0) {
            return Add(TranslatedTextIssue::RichTextTags,
                       "has rich text tag <{}> that the source text does not have",
                       textMarkup_.Name(textTags[textTags_[right]]));
        }

        const usize sourceKind = sourceTags_[left];
        while (left < sourceTags_.Size() &&
               CheckCompareTagKinds(sourceMarkup_, sourceTags[sourceTags_[left]], sourceMarkup_,
                                    sourceTags[sourceKind]) == 0) {
            ++left;
        }

        const usize textKind = textTags_[right];
        while (right < textTags_.Size() &&
               CheckCompareTagKinds(textMarkup_, textTags[textTags_[right]], textMarkup_,
                                    textTags[textKind]) == 0) {
            ++right;
        }
    }

    // 같은 종류가 다른 자리에 남아 있어도 짝이 깨진 태그는 글자 모양으로 남는다.
    if (CheckCountTagShapes(textMarkup_.Plain()) > CheckCountTagShapes(sourceMarkup_.Plain())) {
        return Add(TranslatedTextIssue::RichTextTags,
                   "has rich text markup that is not a complete tag (check the tag pairs)");
    }

    return Result<void>::Success();
}

Result<void> TranslatedTextChecker::CheckWhitespace(StringView source, StringView text) noexcept {
    const CheckSpaceCounts original = CheckCountSpaces(source);
    const CheckSpaceCounts translated = CheckCountSpaces(text);
    if (original.leading == translated.leading && original.trailing == translated.trailing) {
        return Result<void>::Success();
    }

    return Add(TranslatedTextIssue::Whitespace,
               "has {} leading and {} trailing whitespace characters, but the source text has {} "
               "and {}",
               translated.leading, translated.trailing, original.leading, original.trailing);
}

Result<void> TranslatedTextChecker::CheckPluralCategories(const CultureTag& culture) noexcept {
    bool needsRules = false;
    for (const TextPatternOutline::Choice& choice : textOutline_.Choices()) {
        needsRules = needsRules || choice.kind != TextPatternChoice::Select;
    }

    if (!needsRules) {
        return Result<void>::Success();
    }

    // 해석과 같은 길로 고른 규칙이다(CultureRules::FindForText — 숫자 표기는 보지 않는다). 같은
    // culture의 항목을 이어 검사하므로 마지막 culture의 규칙을 기억한다.
    if (!rulesKnown_ || !(rulesCulture_ == culture)) {
        bool rootNumbers = false;
        auto found = CultureRules::FindForText(culture, rootNumbers);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        rules_ = found.Value();
        rulesCulture_ = culture;
        rulesKnown_ = true;
    }

    for (const TextPatternOutline::Choice& choice : textOutline_.Choices()) {
        if (choice.kind == TextPatternChoice::Select) {
            continue;
        }

        const bool ordinal = choice.kind == TextPatternChoice::Ordinal;
        const Span<const PluralCategory> needed =
            ordinal ? rules_.OrdinalCategories() : rules_.CardinalCategories();
        const StringView kind = ordinal ? StringView("selectordinal") : StringView("plural");
        const Span<const TextPatternOutline::Selector> selectors = textOutline_.Selectors(choice);
        bool exact = false;
        for (const TextPatternOutline::Selector& selector : selectors) {
            exact = exact || selector.exact;
        }

        // =N case가 있으면 범주를 대신하지 않는다는 것을 덧붙인다(=1이 one을 다 덮지 못한다).
        const StringView exactNote = exact ? CheckExactNote : StringView();
        for (const PluralCategory category : needed) {
            const StringView name = PluralCategoryName(category);
            if (CheckHasKeyword(selectors, name)) {
                continue;
            }

            if (auto added = Add(TranslatedTextIssue::MissingPluralCategory,
                                 "has no '{}' case in the {} of '{}' (at byte {}), which {} "
                                 "needs{}",
                                 name, kind, choice.name, choice.offset, culture.View(), exactNote);
                !added) {
                return added;
            }
        }

        for (const TextPatternOutline::Selector& selector : selectors) {
            if (selector.exact || CheckIsNeededCategory(needed, selector.keyword)) {
                continue;
            }

            if (auto added =
                    Add(TranslatedTextIssue::UnusedPluralCategory,
                        "has a '{}' case in the {} of '{}' (at byte {}), which {} never "
                        "chooses (the case is never shown)",
                        selector.keyword, kind, choice.name, choice.offset, culture.View());
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> TranslatedTextChecker::FindScriptExpectation(const CultureTag& culture) noexcept {
    scripts_ = ScriptExpectation{};
    scriptsKnown_ = false;
    // 기대 문자 체계는 likely subtags 확장형의 Script다. 표에 없는 언어(Unsupported)는 기대를
    // 모른다(규칙 13의 Root와 같은 경우 — 검사하지 않는다).
    auto expanded = ExpandCultureTag(culture);
    if (!expanded) {
        if (expanded.Error() != ErrorCode::Unsupported) {
            return Result<void>::Failure(expanded.Error());
        }

        scriptsCulture_ = culture;
        scriptsKnown_ = true;
        return Result<void>::Success();
    }

    const StringView script = expanded.Value().Script();
    if (script.ByteCount() != ScriptCodeBytes) {
        platform::Fatal("ExpandCultureTag returned a tag without a four-letter script");
    }

    static_assert(CheckMaxGroupMembers <= MaxExpectedScriptCount,
                  "a script group must fit in the checker's expectation");
    platform::MemoryCopy(scripts_.script, script.Data(), ScriptCodeBytes);
    const CheckScriptGroup* group = nullptr;
    for (const CheckScriptGroup& candidate : CheckScriptGroups) {
        if (candidate.group == script) {
            group = &candidate;
        }
    }

    if (group != nullptr) {
        for (usize index = 0; index < group->count; ++index) {
            platform::MemoryCopy(scripts_.members[index], group->members[index].Data(),
                                 ScriptCodeBytes);
        }

        scripts_.memberCount = group->count;
    } else if (IsScriptCode(script) && script != CheckCommonScript &&
               script != CheckInheritedScript) {
        // 변형 code(Latf·Aran)처럼 Script 값이 아니거나, 세지 않는 Zyyy·Zinh면 기대를 모른다
        // (memberCount 0).
        platform::MemoryCopy(scripts_.members[0], script.Data(), ScriptCodeBytes);
        scripts_.memberCount = 1;
    }

    scriptsCulture_ = culture;
    scriptsKnown_ = true;
    return Result<void>::Success();
}

Result<void> TranslatedTextChecker::CheckScripts(const CultureTag& culture, bool pattern) noexcept {
    if (!scriptsKnown_ || !(scriptsCulture_ == culture)) {
        if (auto found = FindScriptExpectation(culture); !found) {
            return found;
        }
    }

    if (scripts_.memberCount == 0) {
        return Result<void>::Success();
    }

    bool latinExpected = false;
    for (usize index = 0; index < scripts_.memberCount; ++index) {
        latinExpected = latinExpected ||
                        StringView(scripts_.members[index], ScriptCodeBytes) == CheckLatinScript;
    }

    // 서식 밖 글자(태그를 벗기고 중괄호 깊이가 짝수인 자리 — 규칙 11과 같다)의 문자를 센다.
    // 글자 그대로의 문구(pattern이 거짓)는 중괄호도 글자라 깊이를 세지 않는다.
    usize matching = 0;
    usize foreign = 0;
    CheckForeignScript named[CheckMaxForeignScripts];
    usize namedCount = 0;
    usize depth = 0;
    for (const char32_t point : textMarkup_.Plain().TryCodePoints().Value()) {
        if (pattern && point == U'{') {
            ++depth;
            continue;
        }

        if (pattern && point == U'}') {
            depth = depth == 0 ? 0 : depth - 1;
            continue;
        }

        if (depth % 2 != 0 || !CheckIsLetter(point)) {
            continue;
        }

        const StringView code = GetScript(point);
        if (code == CheckCommonScript || code == CheckInheritedScript ||
            code == CheckUnknownScript) {
            continue;
        }

        bool expected = false;
        for (usize index = 0; index < scripts_.memberCount; ++index) {
            expected = expected || StringView(scripts_.members[index], ScriptCodeBytes) == code;
        }

        if (expected) {
            ++matching;
            continue;
        }

        // 상표·기술 용어(DirectX·FPS)는 어느 언어에나 흔하다. 기대에 Latn이 없으면 세지 않는다.
        if (!latinExpected && code == CheckLatinScript) {
            continue;
        }

        ++foreign;
        usize slot = 0;
        while (slot < namedCount && named[slot].code != code) {
            ++slot;
        }

        if (slot < namedCount) {
            ++named[slot].count;
        } else if (namedCount < CheckMaxForeignScripts) {
            named[namedCount].code = code;
            named[namedCount].count = 1;
            ++namedCount;
        }
    }

    if (foreign < CheckScriptMismatchMinLetters || foreign < matching) {
        return Result<void>::Success();
    }

    // 가장 많은 다른 문자 체계다(수가 같으면 code byte 순 앞).
    usize top = 0;
    for (usize slot = 1; slot < namedCount; ++slot) {
        const bool more = named[slot].count > named[top].count;
        const bool tieEarlier = named[slot].count == named[top].count &&
                                StringView::CompareBytes(named[slot].code, named[top].code) < 0;
        if (more || tieEarlier) {
            top = slot;
        }
    }

    return Add(TranslatedTextIssue::ScriptMismatch,
               "has {} letters in other scripts (most in {}) and {} in {}, the script of {} (text "
               "for another language? set 'state: reviewed' if that is intended)",
               foreign, named[top].code, matching, StringView(scripts_.script, ScriptCodeBytes),
               culture.View());
}

} // namespace rocks
