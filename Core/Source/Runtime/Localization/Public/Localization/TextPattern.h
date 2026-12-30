#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Localization/TextDateTimeSkeleton.h>
#include <Platform/Memory.h>

// 화면 문구의 서식 문법이다(Docs/Design/Localization 5.2절 — ICU MessageFormat 부분집합 + josa).
// constexpr 파서 하나를 Loc의 컴파일 때 검사, intern 때 인자 목록, Format 인자 대조, 해석이 같이
// 쓴다(파서가 갈라지지 않게).
//
//   message  := ( literal | argument )*
//   argument := '{' Name '}'
//             | '{' Name ',' 'number' [ ',' ( '::group-off' | 'percent' | 'currency' ) ]
//               '}'
//             | '{' Name ',' ( 'date' | 'time' ) [ ',' dateStyle ] '}'
//             | '{' Name ',' 'duration' '}'
//             | '{' Name ',' choice ',' ( selector '{' message '}' )+ '}'
//             | '{' Name ',' 'josa' ',' particle '}'
//   dateStyle := 'short' | 'medium' | 'long' | 'full'
//             | '::' skeleton (TextDateTimeSkeleton.h — date와 time의 이름이 다르다)
//   choice   := 'plural' | 'selectordinal' | 'select'
//   Name     := [A-Z][A-Za-z0-9]*   (PascalCase, MaxTextArgumentNameBytes 이하)
//
// - 따옴표는 ICU DOUBLE_OPTIONAL 규칙이다: '' 는 따옴표 하나다. ' 가 { 나 } 앞(plural·
//   selectordinal 바로 아래 문구에서는 # 앞도)에 오면 다음 ' 까지 글자 그대로다. 그 밖의 ' 는
//   글자다(Don't는 그대로).
// - plural·selectordinal 바로 아래 case 문구의 # 는 그 숫자다. 안쪽 select 문구의 # 는 글자다
//   (ICU와 같다).
// - plural·selectordinal의 selector는 zero·one·two·few·many·other와 =N, select는
//   [A-Za-z0-9_]+다. other가 반드시 있어야 하고 같은 selector는 두 번 쓸 수 없다.
// - 인자 자리 안 공백(스페이스·탭·줄바꿈)은 넘어간다.
namespace rocks {

// 서식 인자의 최대 개수다(서로 다른 이름 기준).
inline constexpr uint32 MaxTextArguments = 64;

// 인자 이름의 최대 byte 수다.
inline constexpr usize MaxTextArgumentNameBytes = 64;

// 인자 문구 중첩의 최대 깊이다(맨 위 인자가 1).
inline constexpr uint32 MaxTextFormatDepth = 8;

// 선택 인자(plural·selectordinal·select) 하나의 최대 case 수다.
inline constexpr uint32 MaxTextFormatCases = 32;

// 문법 오류다. 위치는 오류를 알아챈 byte다.
enum class TextPatternError : uint8 {
    None,
    UnmatchedCloseBrace,   // 짝 없는 }
    UnclosedArgument,      // { 를 닫지 않음
    InvalidArgumentName,   // 이름이 PascalCase가 아니거나 너무 김
    InvalidArgumentSyntax, // 이름 뒤에 , 나 } 가 아닌 것
    // number·date·time·duration·plural·selectordinal·select·josa 밖
    UnknownArgumentType,
    InvalidNumberStyle,       // ::group-off·percent·currency 밖의 숫자 스타일
    InvalidDateTimeStyle,     // date·time이 받지 않는 스타일
    InvalidSelector,          // 받지 않는 selector
    DuplicateSelector,        // 같은 selector 두 번
    MissingCaseBody,          // selector 뒤 { 없음
    UnclosedCase,             // case 문구를 닫지 않음
    MissingOtherCase,         // other 없음
    TooManyCases,             // MaxTextFormatCases 초과
    TooDeep,                  // MaxTextFormatDepth 초과
    InvalidJosaParticle,      // josa 목록 밖 조사
    TooManyArguments,         // 서로 다른 인자 이름이 MaxTextArguments 초과
    ConflictingArgumentKinds, // 같은 이름을 종류가 다른 자리(숫자·날짜·select 등)에 섞어 씀
    Stopped,                  // 처리기가 멈춤(해석 한도 등 — 문법 오류가 아니다)
    ScratchFull               // 검사의 작은 칸이 참(큰 칸으로 다시 읽는다 — 문법 오류가 아니다)
};

// 진단용 오류 이름이다(영어 — 로그·Fatal 문구가 쓴다).
constexpr StringView TextPatternErrorName(TextPatternError error) noexcept {
    switch (error) {
    case TextPatternError::None:
        return "none";
    case TextPatternError::UnmatchedCloseBrace:
        return "unmatched close brace";
    case TextPatternError::UnclosedArgument:
        return "unclosed argument";
    case TextPatternError::InvalidArgumentName:
        return "invalid argument name";
    case TextPatternError::InvalidArgumentSyntax:
        return "invalid argument syntax";
    case TextPatternError::UnknownArgumentType:
        return "unknown argument type";
    case TextPatternError::InvalidNumberStyle:
        return "invalid number style";
    case TextPatternError::InvalidDateTimeStyle:
        return "invalid date or time style";
    case TextPatternError::InvalidSelector:
        return "invalid selector";
    case TextPatternError::DuplicateSelector:
        return "duplicate selector";
    case TextPatternError::MissingCaseBody:
        return "missing case body";
    case TextPatternError::UnclosedCase:
        return "unclosed case";
    case TextPatternError::MissingOtherCase:
        return "missing other case";
    case TextPatternError::TooManyCases:
        return "too many cases";
    case TextPatternError::TooDeep:
        return "too deeply nested";
    case TextPatternError::InvalidJosaParticle:
        return "invalid josa particle";
    case TextPatternError::TooManyArguments:
        return "too many arguments";
    case TextPatternError::ConflictingArgumentKinds:
        return "conflicting argument kinds";
    case TextPatternError::Stopped:
        return "stopped";
    case TextPatternError::ScratchFull:
        return "scratch full";
    }

    return "unknown";
}

// 오류 위치다. error가 None이면 성공이다.
struct TextPatternFailure {
    TextPatternError error = TextPatternError::None;
    usize offset = 0;

    constexpr bool Failed() const noexcept {
        return error != TextPatternError::None;
    }
};

// 인자 자리가 요구하는 값이다. {Name}·josa는 Any, number·plural·selectordinal은 Number, select는
// Text, date·time은 DateTime, duration은 Duration, number의 currency는 Currency다(5.3절).
enum class TextArgumentUse : uint8 {
    Any,
    Number,
    Text,
    DateTime,
    Duration,
    Currency
};

// 선택 인자의 종류다.
enum class TextPatternChoice : uint8 {
    Plural,
    Ordinal,
    Select
};

// 단순 인자 자리의 표기다.
enum class TextPatternValueStyle : uint8 {
    Plain,           // {Name}
    Number,          // {Name, number}
    NumberUngrouped, // {Name, number, ::group-off}
    Percent,         // {Name, number, percent}
    Currency,        // {Name, number, currency}
    Josa,            // {Name, josa, 을}
    DateShort,       // {Name, date, short}
    DateMedium,      // {Name, date, medium}·{Name, date}
    DateLong,        // {Name, date, long}
    DateFull,        // {Name, date, full}
    TimeShort,       // {Name, time, short}
    TimeMedium,      // {Name, time, medium}·{Name, time}
    TimeLong,        // {Name, time, long}
    TimeFull,        // {Name, time, full}
    Skeleton,        // {Name, date, ::yMMMd}·{Name, time, ::Hm}
    Duration         // {Name, duration}
};

// 조사 쌍이다(5.4절). 앞은 받침 있는 말 뒤, 뒤는 받침 없는 말 뒤의 형태다. rieulTakesVowel이면 ㄹ
// 받침 뒤에도 뒤 형태다(으로/로 — "길로", "서울로").
struct TextJosaPair {
    StringView consonant;
    StringView vowel;
    bool rieulTakesVowel = false;
};

inline constexpr TextJosaPair TextJosaPairs[] = {
    {"\xEC\x9D\x84", "\xEB\xA5\xBC"},                   // 을/를
    {"\xEC\x9D\xB4", "\xEA\xB0\x80"},                   // 이/가
    {"\xEC\x9D\x80", "\xEB\x8A\x94"},                   // 은/는
    {"\xEA\xB3\xBC", "\xEC\x99\x80"},                   // 과/와
    {"\xEC\x9C\xBC\xEB\xA1\x9C", "\xEB\xA1\x9C", true}, // 으로/로
    {"\xEC\x95\x84", "\xEC\x95\xBC"},                   // 아/야
    {"\xEC\x9D\xB4\xEB\x9E\x91", "\xEB\x9E\x91"},       // 이랑/랑
    {"\xEC\x9D\xB4\xEB\x82\x98", "\xEB\x82\x98"},       // 이나/나
    {"\xEC\x9D\xB4\xEB\xA9\xB0", "\xEB\xA9\xB0"},       // 이며/며
    {"\xEC\x9D\xB4\xEC\x97\xAC", "\xEC\x97\xAC"},       // 이여/여
};

inline constexpr usize TextJosaPairCount = sizeof(TextJosaPairs) / sizeof(TextJosaPairs[0]);

// 출력 모드에서 선택 인자의 case를 고르는 기준이다(처리기가 case를 읽기 전에 정한다 — 파서는 case를
// 배열로 모으지 않고 "같은 =N, 같은 키워드, other" 위치만 기억한다. 중첩된 Text를 풀며 깊어지는
// 스택에 case 배열이 쌓이지 않게).
struct TextPatternChoiceTarget {
    // 거짓이면 case를 내지 않는다(처리기가 그 자리를 이미 처리했다 — 값이 없는 인자 등).
    bool render = true;
    // 참이면 =exactValue case가 키워드보다 먼저다.
    bool exactComparable = false;
    uint64 exactValue = 0;
    // 고를 키워드(plural 범주 이름이나 select 값). 없으면 other다.
    StringView keyword;
};

// 선택 인자의 case 하나다. 위치는 원문 byte다(body는 { } 안쪽). 기본 초기화가 없는 trivial
// 타입이다(파서가 case 배열을 0으로 채우지 않게 — consteval 검사의 비용, Docs/Design/Localization
// 4.5절). 파서가 모든 칸을 채운다.
struct TextPatternCase {
    const char* selectorData; // 키워드나 식별자(=N이면 null)
    usize selectorBytes;
    uint64 exactValue; // =N의 N
    usize bodyBegin;
    usize bodyEnd;
    bool exact; // =N

    constexpr StringView Selector() const noexcept {
        return StringView(selectorData, selectorBytes);
    }
};

namespace detail {

constexpr bool IsTextPatternSpace(char value) noexcept {
    return value == ' ' || value == '\t' || value == '\n' || value == '\r';
}

constexpr bool IsTextPatternUpper(char value) noexcept {
    return static_cast<uint8>(value - 'A') <= 25;
}

constexpr bool IsTextPatternWordCharacter(char value) noexcept {
    return static_cast<uint8>(value - 'a') <= 25 || static_cast<uint8>(value - 'A') <= 25 ||
           static_cast<uint8>(value - '0') <= 9 || value == '_';
}

constexpr bool IsTextPluralKeyword(StringView word) noexcept {
    return word == StringView("zero") || word == StringView("one") || word == StringView("two") ||
           word == StringView("few") || word == StringView("many") || word == StringView("other");
}

// 파서다. Handler는 아래 함수를 가진다(검사 모드는 OnArgument와 선택 hook, 출력 모드는 나머지를
// 부른다).
//   constexpr TextPatternError OnArgument(StringView name, TextArgumentUse use);
//   bool OnLiteral(StringView bytes);
//   bool OnValue(StringView name, TextPatternValueStyle style, usize detail, StringView raw);
//     detail은 Josa면 TextJosaPairs 번호, Skeleton이면 TextDateTimeSkeleton 번호, 그 밖은 IndexNone
//   bool OnChoiceTarget(StringView name, TextPatternChoice kind, StringView raw,
//                       TextPatternChoiceTarget& target);
//   bool OnPluralNumber(StringView name);
// 검사 모드의 선택 hook(5.2절 구조 꺼내기 — 처리기가 정의할 때만 부른다, 정의하지 않으면 코드가
// 없다). 둘 다 그 자리의 인자를 OnArgument로 받은 뒤 한 번 부르고, false면 파서는 그 자리의 '{'
// 위치로 Stopped다. 선택 인자는 안쪽이 먼저다(닫는 순서). 시그니처가 다르면 hook이 불리지 않으므로
// 정의하는 처리기는 static_assert로 맞는지 확인한다(TextPatternOutline.cpp).
//   bool OnCheckedValue(StringView name, TextPatternValueStyle style, usize offset);
//   bool OnCheckedChoice(StringView name, TextPatternChoice kind, const TextPatternCase* cases,
//                        usize count, usize offset); // cases는 이 호출 동안만 유효
//   bool OnCheckedLiteral(StringView bytes, usize offset); // 글자 구간(모든 case — 따옴표 규칙을
//                        // 푼 조각, offset은 조각 첫 byte의 문구 안 위치). false면 그 위치로
//                        Stopped다.
// 출력 모드는 문법을 먼저 검사한 pattern에만 쓴다(RenderTextPattern이 그렇게 한다).
// 출력 함수가 false를 돌려주면 파서는 Stopped로 멈춘다(처리기가 자기 오류를 가진다). raw는 인자
// 자리 원문({ 부터 } 까지 — 값이 없을 때 그대로 보이려고)이다. CaseCapacity는 선택 인자 하나가 담는
// case 칸 수다(MaxTextFormatCases보다 작으면 넘칠 때 ScratchFull로 멈춘다 — ValidateTextPattern의
// 첫 단계).
template <typename Handler, uint32 CaseCapacity = MaxTextFormatCases>
class TextPatternParser {
public:
    // countChars면 검사 모드가 서식 자리를 뺀 글자 수를 센다(Loc의 maxChars가 있을 때만 — 세지
    // 않으면 글자 구간을 byte마다 보지 않는다).
    constexpr TextPatternParser(StringView pattern, Handler& handler, bool render,
                                bool countChars) noexcept
        : data_(pattern.Data()), size_(pattern.ByteCount()), handler_(handler), render_(render),
          countChars_(countChars) {
    }

    // 전체를 읽는다. literalChars는 서식 자리를 뺀 글자(코드포인트) 수다(선택 인자는 가장 긴 case).
    constexpr TextPatternFailure Run(usize& literalChars) noexcept {
        literalChars = 0;
        if (!Message(0, render_, StringView(), false, literalChars)) {
            return failure_;
        }

        return {};
    }

private:
    constexpr bool Fail(TextPatternError error, usize offset) noexcept {
        failure_ = {error, offset};
        return false;
    }

    constexpr void SkipSpaces() noexcept {
        while (pos_ < size_ && IsTextPatternSpace(data_[pos_])) {
            ++pos_;
        }
    }

    constexpr StringView Slice(usize begin, usize end) const noexcept {
        return StringView(data_ + begin, end - begin);
    }

    // [begin, end)를 글자로 낸다(출력이면 처리기로, 검사면 글자 수만 센다).
    constexpr bool Flush(usize begin, usize end, bool emit, usize& chars) noexcept {
        if (begin == end) {
            return true;
        }

        if (!render_) {
            if constexpr (requires { handler_.OnCheckedLiteral(Slice(begin, end), begin); }) {
                if (!handler_.OnCheckedLiteral(Slice(begin, end), begin)) {
                    return Fail(TextPatternError::Stopped, begin);
                }
            }

            for (usize index = begin; countChars_ && index < end; ++index) {
                if ((static_cast<uint8>(data_[index]) & 0xC0u) != 0x80u) {
                    ++chars;
                }
            }

            return true;
        }

        return !emit || handler_.OnLiteral(Slice(begin, end)) ||
               Fail(TextPatternError::Stopped, begin);
    }

    // from 뒤에서 처음 나오는 문법 문자(' { } 와 plural 안의 #)의 위치다(없으면 끝). 내장 memchr라
    // 상수 평가에서도 글자 구간을 byte마다 돌지 않는다.
    constexpr usize NextSyntax(usize from, bool plural) const noexcept {
        usize next = size_;
        const char syntax[] = {'\'', '{', '}', '#'};
        const usize kinds = plural ? 4 : 3;
        for (usize kind = 0; kind < kinds; ++kind) {
            const char* found = platform::FindByte(data_ + from, syntax[kind], next - from);
            if (found) {
                next = static_cast<usize>(found - data_);
            }
        }

        return next;
    }

    // 문구를 읽는다. nested면 case 문구라 닫는 } 앞에서 멈춘다(} 는 읽지 않는다). plural은 이
    // 문구가 바로 속한 plural·selectordinal 인자 이름이다(아니면 데이터가 null — # 는 글자).
    constexpr bool Message(uint32 depth, bool emit, StringView plural, bool nested,
                           usize& chars) noexcept {
        usize run = pos_;
        while (pos_ < size_) {
            const char value = data_[pos_];
            if (value == '\'') {
                const char next = pos_ + 1 < size_ ? data_[pos_ + 1] : '\0';
                if (next == '\'') {
                    // '' 는 따옴표 하나다.
                    if (!Flush(run, pos_ + 1, emit, chars)) {
                        return false;
                    }

                    pos_ += 2;
                    run = pos_;
                    continue;
                }

                if (next == '{' || next == '}' || (plural.Data() && next == '#')) {
                    if (!Flush(run, pos_, emit, chars)) {
                        return false;
                    }

                    // 인용: 다음 홀로 선 ' 까지 글자 그대로다(안의 '' 는 따옴표 하나). 닫지 않으면
                    // 끝까지다(ICU와 같다).
                    ++pos_;
                    usize quoted = pos_;
                    while (pos_ < size_) {
                        if (data_[pos_] == '\'') {
                            if (pos_ + 1 < size_ && data_[pos_ + 1] == '\'') {
                                if (!Flush(quoted, pos_ + 1, emit, chars)) {
                                    return false;
                                }

                                pos_ += 2;
                                quoted = pos_;
                                continue;
                            }

                            break;
                        }

                        ++pos_;
                    }

                    if (!Flush(quoted, pos_, emit, chars)) {
                        return false;
                    }

                    if (pos_ < size_) {
                        ++pos_;
                    }

                    run = pos_;
                    continue;
                }

                ++pos_;
                continue;
            }

            if (value == '{') {
                if (!Flush(run, pos_, emit, chars) || !Argument(depth + 1, emit, chars)) {
                    return false;
                }

                run = pos_;
                continue;
            }

            if (value == '}') {
                if (!nested) {
                    return Fail(TextPatternError::UnmatchedCloseBrace, pos_);
                }

                return Flush(run, pos_, emit, chars);
            }

            if (value == '#' && plural.Data()) {
                if (!Flush(run, pos_, emit, chars)) {
                    return false;
                }

                if (render_ && emit && !handler_.OnPluralNumber(plural)) {
                    return Fail(TextPatternError::Stopped, pos_);
                }

                ++pos_;
                run = pos_;
                continue;
            }

            pos_ = value == '#' ? pos_ + 1 : NextSyntax(pos_, plural.Data() != nullptr);
        }

        if (nested) {
            return Fail(TextPatternError::UnclosedCase, pos_);
        }

        return Flush(run, pos_, emit, chars);
    }

    // 단어(인자 형식)를 읽는다. 비교는 부르는 쪽이 한다(pluralX 같은 것도 한 단어로 읽어 알 수 없는
    // 형식으로 알린다).
    constexpr StringView Word() noexcept {
        const usize begin = pos_;
        while (pos_ < size_ && IsTextPatternWordCharacter(data_[pos_])) {
            ++pos_;
        }

        return Slice(begin, pos_);
    }

    constexpr bool Expect(char value, TextPatternError error) noexcept {
        SkipSpaces();
        if (pos_ >= size_ || data_[pos_] != value) {
            return Fail(pos_ >= size_ ? TextPatternError::UnclosedArgument : error, pos_);
        }

        ++pos_;
        return true;
    }

    constexpr bool Note(StringView name, TextArgumentUse use, usize offset) noexcept {
        if (render_) {
            return true;
        }

        const TextPatternError error = handler_.OnArgument(name, use);
        return error == TextPatternError::None || Fail(error, offset);
    }

    // 검사 모드의 값 자리 hook이다(5.2절 구조 꺼내기). 처리기가 OnCheckedValue를 정의할 때만
    // 부른다 — 정의하지 않은 처리기(Loc 컴파일 때 검사·intern)는 코드도 비용도 없다. 처리기가
    // false를 돌려주면 Stopped다.
    constexpr bool NoteValue(StringView name, TextPatternValueStyle style, usize start) noexcept {
        if constexpr (requires { handler_.OnCheckedValue(name, style, start); }) {
            if (!render_ && !handler_.OnCheckedValue(name, style, start)) {
                return Fail(TextPatternError::Stopped, start);
            }
        }

        return true;
    }

    // 검사 모드의 선택 인자 hook이다(case 배열은 이 호출 동안만 유효 — selector 뷰는 문구를
    // 빌린다). 처리기가 OnCheckedChoice를 정의할 때만 부른다.
    constexpr bool NoteChoice(StringView name, TextPatternChoice kind, const TextPatternCase* cases,
                              usize count, usize start) noexcept {
        if constexpr (requires { handler_.OnCheckedChoice(name, kind, cases, count, start); }) {
            if (!render_ && !handler_.OnCheckedChoice(name, kind, cases, count, start)) {
                return Fail(TextPatternError::Stopped, start);
            }
        }

        return true;
    }

    // 인자 자리 하나를 읽는다(pos_는 { ). depth는 이 인자의 깊이다(맨 위 1).
    constexpr bool Argument(uint32 depth, bool emit, usize& chars) noexcept {
        const usize start = pos_;
        if (depth > MaxTextFormatDepth) {
            return Fail(TextPatternError::TooDeep, start);
        }

        ++pos_;
        SkipSpaces();
        const usize nameBegin = pos_;
        if (pos_ >= size_ || !IsTextPatternUpper(data_[pos_])) {
            return Fail(pos_ >= size_ ? TextPatternError::UnclosedArgument
                                      : TextPatternError::InvalidArgumentName,
                        pos_);
        }

        while (pos_ < size_ && IsTextPatternWordCharacter(data_[pos_]) && data_[pos_] != '_') {
            ++pos_;
        }

        const StringView name = Slice(nameBegin, pos_);
        // 이름 바로 뒤의 단어 글자(_ 등)는 이름 규칙 위반이다(공백 뒤의 것은 문법 오류).
        if (name.ByteCount() > MaxTextArgumentNameBytes ||
            (pos_ < size_ && IsTextPatternWordCharacter(data_[pos_]))) {
            return Fail(TextPatternError::InvalidArgumentName,
                        name.ByteCount() > MaxTextArgumentNameBytes ? nameBegin : pos_);
        }

        SkipSpaces();
        if (pos_ >= size_) {
            return Fail(TextPatternError::UnclosedArgument, pos_);
        }

        if (data_[pos_] == '}') {
            ++pos_;
            if (!Note(name, TextArgumentUse::Any, nameBegin) ||
                !NoteValue(name, TextPatternValueStyle::Plain, start)) {
                return false;
            }

            return !(render_ && emit) ||
                   handler_.OnValue(name, TextPatternValueStyle::Plain, IndexNone,
                                    Slice(start, pos_)) ||
                   Fail(TextPatternError::Stopped, start);
        }

        if (data_[pos_] != ',') {
            return Fail(TextPatternError::InvalidArgumentSyntax, pos_);
        }

        ++pos_;
        SkipSpaces();
        const usize typeBegin = pos_;
        const StringView type = Word();
        if (type == StringView("number")) {
            return NumberArgument(start, name, nameBegin, emit);
        }

        if (type == StringView("josa")) {
            return JosaArgument(start, name, nameBegin, emit);
        }

        if (type == StringView("date") || type == StringView("time")) {
            return DateTimeArgument(start, name, nameBegin, type == StringView("time"), emit);
        }

        if (type == StringView("duration")) {
            return ValueArgument(start, name, nameBegin, TextArgumentUse::Duration,
                                 TextPatternValueStyle::Duration,
                                 TextPatternError::InvalidArgumentSyntax, emit, IndexNone);
        }

        TextPatternChoice kind = TextPatternChoice::Select;
        if (type == StringView("plural")) {
            kind = TextPatternChoice::Plural;
        } else if (type == StringView("selectordinal")) {
            kind = TextPatternChoice::Ordinal;
        } else if (type != StringView("select")) {
            return Fail(TextPatternError::UnknownArgumentType, typeBegin);
        }

        if (!Expect(',', TextPatternError::InvalidArgumentSyntax)) {
            return false;
        }

        return render_ ? RenderChoice(start, depth, name, kind, emit)
                       : CheckChoice(start, depth, name, nameBegin, kind, chars);
    }

    // case 문구의 # 는 plural·selectordinal에서만 그 숫자다.
    static constexpr StringView HashScope(TextPatternChoice kind, StringView name) noexcept {
        return kind == TextPatternChoice::Select ? StringView() : name;
    }

    // selector 하나를 읽는다(pos_는 selector 처음). 실패면 false.
    constexpr bool Selector(TextPatternChoice kind, TextPatternCase& entry) noexcept {
        const usize selectorBegin = pos_;
        entry = {nullptr, 0, 0, 0, 0, false};
        if (data_[pos_] == '=') {
            if (kind == TextPatternChoice::Select) {
                return Fail(TextPatternError::InvalidSelector, selectorBegin);
            }

            ++pos_;
            const usize digits = pos_;
            uint64 value = 0;
            while (pos_ < size_ && static_cast<uint8>(data_[pos_] - '0') <= 9) {
                const uint64 digit = static_cast<uint64>(data_[pos_] - '0');
                if (value > (NumericLimits<uint64>::Max() - digit) / 10) {
                    return Fail(TextPatternError::InvalidSelector, selectorBegin);
                }

                value = value * 10 + digit;
                ++pos_;
            }

            if (pos_ == digits) {
                return Fail(TextPatternError::InvalidSelector, selectorBegin);
            }

            entry.exact = true;
            entry.exactValue = value;
            return true;
        }

        while (pos_ < size_ && IsTextPatternWordCharacter(data_[pos_])) {
            ++pos_;
        }

        entry.selectorData = data_ + selectorBegin;
        entry.selectorBytes = pos_ - selectorBegin;
        const StringView selector = entry.Selector();
        if (selector.IsEmpty() ||
            (kind != TextPatternChoice::Select && !IsTextPluralKeyword(selector))) {
            return Fail(TextPatternError::InvalidSelector, selectorBegin);
        }

        return true;
    }

    // case 본문의 { 를 확인하고 넘긴다.
    constexpr bool OpenCaseBody() noexcept {
        SkipSpaces();
        if (pos_ >= size_ || data_[pos_] != '{') {
            return Fail(TextPatternError::MissingCaseBody, pos_);
        }

        ++pos_;
        return true;
    }

    // case들을 읽어 넘긴다(pos_는 첫 selector 앞, 끝나면 닫는 } 뒤). target이 있으면 고를 case
    // 본문의 위치를 chosen에 둔다: 같은 =N, 같은 키워드, other 순서다.
    constexpr bool ScanCases(uint32 depth, TextPatternChoice kind, StringView scope,
                             const TextPatternChoiceTarget* target, usize& chosen) noexcept {
        usize exact = IndexNone;
        usize keyword = IndexNone;
        usize other = IndexNone;
        while (true) {
            SkipSpaces();
            if (pos_ >= size_) {
                return Fail(TextPatternError::UnclosedArgument, pos_);
            }

            if (data_[pos_] == '}') {
                break;
            }

            TextPatternCase entry;
            if (!Selector(kind, entry) || !OpenCaseBody()) {
                return false;
            }

            const usize body = pos_;
            usize ignored = 0;
            if (!Message(depth, false, scope, true, ignored)) {
                return false;
            }

            ++pos_;
            if (!target) {
                continue;
            }

            if (entry.exact) {
                if (exact == IndexNone && target->exactComparable &&
                    entry.exactValue == target->exactValue) {
                    exact = body;
                }
            } else if (entry.Selector() == StringView("other")) {
                other = body;
            } else if (keyword == IndexNone && entry.Selector() == target->keyword) {
                keyword = body;
            }
        }

        ++pos_;
        chosen = exact != IndexNone ? exact : keyword != IndexNone ? keyword : other;
        return true;
    }

    // 출력 모드의 선택 인자다(문법은 이미 검사했다). case를 배열로 모으지 않는다: 끝까지 읽어 원문
    // 자리를 얻고, 처리기에 고를 기준을 물은 뒤, 다시 읽으며 고를 위치만 기억하고 그 본문을 낸다.
    constexpr bool RenderChoice(usize start, uint32 depth, StringView name, TextPatternChoice kind,
                                bool emit) noexcept {
        const StringView scope = HashScope(kind, name);
        const usize casesBegin = pos_;
        usize chosen = IndexNone;
        if (!ScanCases(depth, kind, scope, nullptr, chosen) || !emit) {
            return !failure_.Failed();
        }

        TextPatternChoiceTarget target;
        if (!handler_.OnChoiceTarget(name, kind, Slice(start, pos_), target)) {
            return Fail(TextPatternError::Stopped, start);
        }

        if (!target.render) {
            return true;
        }

        const usize resume = pos_;
        pos_ = casesBegin;
        if (!ScanCases(depth, kind, scope, &target, chosen)) {
            return false;
        }

        // other는 검사가 보장한다.
        pos_ = chosen;
        usize ignored = 0;
        if (!Message(depth, true, scope, true, ignored)) {
            return false;
        }

        pos_ = resume;
        return true;
    }

    // 검사 모드의 선택 인자다(문법·중복·other·글자 수).
    constexpr bool CheckChoice(usize start, uint32 depth, StringView name, usize nameBegin,
                               TextPatternChoice kind, usize& chars) noexcept {
        TextPatternCase cases[CaseCapacity];
        usize count = 0;
        bool hasOther = false;
        usize longest = 0;
        const StringView scope = HashScope(kind, name);
        while (true) {
            SkipSpaces();
            if (pos_ >= size_) {
                return Fail(TextPatternError::UnclosedArgument, pos_);
            }

            if (data_[pos_] == '}') {
                break;
            }

            const usize selectorBegin = pos_;
            TextPatternCase entry;
            if (!Selector(kind, entry)) {
                return false;
            }

            hasOther = hasOther || (!entry.exact && entry.Selector() == StringView("other"));
            for (usize prior = 0; prior < count; ++prior) {
                if (cases[prior].exact == entry.exact &&
                    (entry.exact ? cases[prior].exactValue == entry.exactValue
                                 : cases[prior].Selector() == entry.Selector())) {
                    return Fail(TextPatternError::DuplicateSelector, selectorBegin);
                }
            }

            if (count == CaseCapacity) {
                return Fail(CaseCapacity == MaxTextFormatCases ? TextPatternError::TooManyCases
                                                               : TextPatternError::ScratchFull,
                            selectorBegin);
            }

            if (!OpenCaseBody()) {
                return false;
            }

            entry.bodyBegin = pos_;
            usize caseChars = 0;
            if (!Message(depth, false, scope, true, caseChars)) {
                return false;
            }

            entry.bodyEnd = pos_;
            ++pos_;
            longest = caseChars > longest ? caseChars : longest;
            cases[count++] = entry;
        }

        ++pos_;
        if (!hasOther) {
            return Fail(TextPatternError::MissingOtherCase, start);
        }

        chars += longest;
        return Note(name,
                    kind == TextPatternChoice::Select ? TextArgumentUse::Text
                                                      : TextArgumentUse::Number,
                    nameBegin) &&
               NoteChoice(name, kind, cases, count, start);
    }

    constexpr bool NumberArgument(usize start, StringView name, usize nameBegin,
                                  bool emit) noexcept {
        TextPatternValueStyle style = TextPatternValueStyle::Number;
        SkipSpaces();
        if (pos_ < size_ && data_[pos_] == ',') {
            ++pos_;
            SkipSpaces();
            constexpr StringView GroupOff = "::group-off";
            const usize styleBegin = pos_;
            if (size_ - pos_ >= GroupOff.ByteCount() &&
                Slice(pos_, pos_ + GroupOff.ByteCount()) == GroupOff) {
                pos_ += GroupOff.ByteCount();
                style = TextPatternValueStyle::NumberUngrouped;
            } else {
                const StringView word = Word();
                if (word == StringView("percent")) {
                    style = TextPatternValueStyle::Percent;
                } else if (word == StringView("currency")) {
                    style = TextPatternValueStyle::Currency;
                } else {
                    return Fail(TextPatternError::InvalidNumberStyle, styleBegin);
                }
            }
        }

        const TextArgumentUse use = style == TextPatternValueStyle::Currency
                                        ? TextArgumentUse::Currency
                                        : TextArgumentUse::Number;
        return ValueArgument(start, name, nameBegin, use, style,
                             TextPatternError::InvalidNumberStyle, emit, IndexNone);
    }

    // 형식과 스타일을 읽은 값 자리를 끝낸다: 닫는 } , 인자 쓰임, 출력. unclosed는 } 자리에 다른
    // 것이 있을 때의 오류다. detail은 OnValue로 넘기는 값이다.
    constexpr bool ValueArgument(usize start, StringView name, usize nameBegin, TextArgumentUse use,
                                 TextPatternValueStyle style, TextPatternError unclosed, bool emit,
                                 usize detail) noexcept {
        if (!Expect('}', unclosed) || !Note(name, use, nameBegin) ||
            !NoteValue(name, style, start)) {
            return false;
        }

        return !(render_ && emit) || handler_.OnValue(name, style, detail, Slice(start, pos_)) ||
               Fail(TextPatternError::Stopped, start);
    }

    // {Name, date[, 스타일]}·{Name, time[, 스타일]}이다(5.7절). 스타일이 없으면 medium이다(ICU).
    constexpr bool DateTimeArgument(usize start, StringView name, usize nameBegin, bool time,
                                    bool emit) noexcept {
        TextPatternValueStyle style =
            time ? TextPatternValueStyle::TimeMedium : TextPatternValueStyle::DateMedium;
        usize skeleton = IndexNone;
        SkipSpaces();
        if (pos_ < size_ && data_[pos_] == ',') {
            ++pos_;
            SkipSpaces();
            const usize styleBegin = pos_;
            const bool named = size_ - pos_ >= 2 && Slice(pos_, pos_ + 2) == StringView("::");
            pos_ += named ? 2 : 0;
            const StringView word = Word();
            if (named) {
                style = TextPatternValueStyle::Skeleton;
                skeleton = FindSkeleton(word, time);
                if (skeleton == IndexNone) {
                    return Fail(TextPatternError::InvalidDateTimeStyle, styleBegin);
                }
            } else if (word == StringView("short")) {
                style = time ? TextPatternValueStyle::TimeShort : TextPatternValueStyle::DateShort;
            } else if (word == StringView("long")) {
                style = time ? TextPatternValueStyle::TimeLong : TextPatternValueStyle::DateLong;
            } else if (word == StringView("full")) {
                style = time ? TextPatternValueStyle::TimeFull : TextPatternValueStyle::DateFull;
            } else if (word != StringView("medium")) {
                return Fail(TextPatternError::InvalidDateTimeStyle, styleBegin);
            }
        }

        return ValueArgument(start, name, nameBegin, TextArgumentUse::DateTime, style,
                             TextPatternError::InvalidDateTimeStyle, emit, skeleton);
    }

    // date(time이 거짓)나 time 자리에서 쓰는 skeleton의 번호다. 없으면 IndexNone이다.
    static constexpr usize FindSkeleton(StringView word, bool time) noexcept {
        constexpr usize FirstTime = static_cast<usize>(FirstTimeSkeleton);
        const usize end = time ? TextDateTimeSkeletonCount : FirstTime;
        for (usize index = time ? FirstTime : 0; index < end; ++index) {
            if (word == TextDateTimeSkeletonNames[index]) {
                return index;
            }
        }

        return IndexNone;
    }

    constexpr bool JosaArgument(usize start, StringView name, usize nameBegin, bool emit) noexcept {
        if (!Expect(',', TextPatternError::InvalidArgumentSyntax)) {
            return false;
        }

        SkipSpaces();
        const usize particleBegin = pos_;
        while (pos_ < size_ && data_[pos_] != '}' && !IsTextPatternSpace(data_[pos_])) {
            ++pos_;
        }

        const StringView particle = Slice(particleBegin, pos_);
        usize pair = IndexNone;
        for (usize index = 0; index < TextJosaPairCount; ++index) {
            if (particle == TextJosaPairs[index].consonant ||
                particle == TextJosaPairs[index].vowel) {
                pair = index;
                break;
            }
        }

        if (pair == IndexNone) {
            return Fail(TextPatternError::InvalidJosaParticle, particleBegin);
        }

        if (!Expect('}', TextPatternError::InvalidArgumentSyntax) ||
            !Note(name, TextArgumentUse::Any, nameBegin) ||
            !NoteValue(name, TextPatternValueStyle::Josa, start)) {
            return false;
        }

        return !(render_ && emit) ||
               handler_.OnValue(name, TextPatternValueStyle::Josa, pair, Slice(start, pos_)) ||
               Fail(TextPatternError::Stopped, start);
    }

    const char* data_;
    usize size_;
    usize pos_ = 0;
    Handler& handler_;
    bool render_;
    bool countChars_;
    TextPatternFailure failure_{};
};

// 검사 모드의 인자 모음이다(서로 다른 이름과 요구 값 — 같은 이름의 Any·Number는 Number로 합친다).
// 칸은 기본 초기화가 없는 trivial 타입이고 count 앞의 칸만 읽는다. Capacity가 MaxTextArguments보다
// 작으면 넘칠 때 ScratchFull이다(ValidateTextPattern의 첫 단계 — clang 상수 평가기는 초기화하지
// 않은 배열도 칸마다 값을 만들어 64칸이 Loc마다 비싸다, Docs/Design/Localization 4.5절 측정).
template <uint32 Capacity>
struct BasicTextPatternArgumentSet {
    struct Entry {
        const char* name;
        usize nameBytes;
        TextArgumentUse use;
    };

    Entry entries[Capacity];
    uint32 count = 0;

    constexpr StringView Name(uint32 index) const noexcept {
        return StringView(entries[index].name, entries[index].nameBytes);
    }

    constexpr TextArgumentUse Use(uint32 index) const noexcept {
        return entries[index].use;
    }

    constexpr TextPatternError OnArgument(StringView name, TextArgumentUse use) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            if (Name(index) != name) {
                continue;
            }

            const TextArgumentUse prior = entries[index].use;
            if (prior == TextArgumentUse::Any || prior == use) {
                entries[index].use = use;
                return TextPatternError::None;
            }

            return use == TextArgumentUse::Any ? TextPatternError::None
                                               : TextPatternError::ConflictingArgumentKinds;
        }

        if (count == Capacity) {
            return Capacity == MaxTextArguments ? TextPatternError::TooManyArguments
                                                : TextPatternError::ScratchFull;
        }

        entries[count] = {name.Data(), name.ByteCount(), use};
        ++count;
        return TextPatternError::None;
    }

    // 검사 모드는 출력 함수를 부르지 않는다(인스턴스화만 된다).
    bool OnLiteral(StringView) noexcept {
        return false;
    }

    bool OnValue(StringView, TextPatternValueStyle, usize, StringView) noexcept {
        return false;
    }

    bool OnChoiceTarget(StringView, TextPatternChoice, StringView,
                        TextPatternChoiceTarget&) noexcept {
        return false;
    }

    bool OnPluralNumber(StringView) noexcept {
        return false;
    }
};

using TextPatternArgumentSet = BasicTextPatternArgumentSet<MaxTextArguments>;

// ValidateTextPattern 첫 단계의 칸 수다(대부분의 문구는 인자 4개·case 6개 안 — plural 키워드는
// 6개).
inline constexpr uint32 QuickTextPatternArguments = 4;
inline constexpr uint32 QuickTextPatternCases = 6;

} // namespace detail

// pattern의 문법을 보고 인자를 모은다(검사 모드). literalChars가 null이 아니면 서식 자리를 뺀 글자
// 수(선택 인자는 가장 긴 case)를 둔다.
//
// 사용 예:
//   detail::TextPatternArgumentSet arguments;
//   const TextPatternFailure failure = CheckTextPattern("{Count} items", arguments);
constexpr TextPatternFailure CheckTextPattern(StringView pattern,
                                              detail::TextPatternArgumentSet& arguments,
                                              usize* literalChars = nullptr) noexcept {
    detail::TextPatternParser<detail::TextPatternArgumentSet> parser(pattern, arguments, false,
                                                                     literalChars != nullptr);
    usize chars = 0;
    const TextPatternFailure failure = parser.Run(chars);
    if (literalChars) {
        *literalChars = chars;
    }

    return failure;
}

// pattern의 문법만 본다(인자 목록을 돌려주지 않는다 — Loc의 컴파일 때 검사). 작은 칸으로 먼저 읽고
// 칸이 차면 전체 칸으로 다시 읽는다(결과는 CheckTextPattern과 같다).
constexpr TextPatternFailure ValidateTextPattern(StringView pattern,
                                                 usize* literalChars = nullptr) noexcept {
    usize chars = 0;
    TextPatternFailure failure{};
    {
        detail::BasicTextPatternArgumentSet<detail::QuickTextPatternArguments> quick;
        detail::TextPatternParser<decltype(quick), detail::QuickTextPatternCases> parser(
            pattern, quick, false, literalChars != nullptr);
        failure = parser.Run(chars);
    }

    if (failure.error == TextPatternError::ScratchFull) {
        detail::TextPatternArgumentSet full;
        detail::TextPatternParser<detail::TextPatternArgumentSet> parser(pattern, full, false,
                                                                         literalChars != nullptr);
        failure = parser.Run(chars);
    }

    if (literalChars) {
        *literalChars = chars;
    }

    return failure;
}

// pattern을 처리기로 낸다(출력 모드 — 해석이 쓴다). 문법을 먼저 검사하고(그 검사의 칸은 출력 전에
// 끝난다), 틀리면 아무것도 내지 않고 그 오류를 돌려준다. 처리기가 멈추면 Stopped다.
template <typename Handler>
TextPatternFailure RenderTextPattern(StringView pattern, Handler& handler) noexcept {
    if (const TextPatternFailure invalid = ValidateTextPattern(pattern); invalid.Failed()) {
        return invalid;
    }

    detail::TextPatternParser<Handler> parser(pattern, handler, true, false);
    usize ignored = 0;
    return parser.Run(ignored);
}

} // namespace rocks
