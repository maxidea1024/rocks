#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <LocalizationTools/CodeTextScan.h>

// C++ 소스의 `Text::Format`·`TextLiteral::Format` 호출 읽기다(Docs/Design/Localization 7.7절
// text-check (3a) — LZ21a). 호출마다 패턴이 될 수 있는 문구와 넘긴 인자 이름을 모은다. 토큰만
// 읽으므로 이 파일에서 따라가지 못하는 꼴은 까닭(CodeFormatGap)을 남긴다. 견주는 것은
// CodeFormatMatch.h다. 모듈 안에서만 쓴다.
namespace rocks {

// 호출을 끝까지 따라가지 못한 까닭이다.
enum class CodeFormatGap : uint8 {
    // 모두 따라갔다.
    None,
    // 괄호의 짝이 맞지 않는다(`#if` 갈래가 괄호를 나누는 파일).
    Unbalanced,
    // 인자가 중괄호 목록이나 그것으로 초기화한 TextArgument 배열이 아니다.
    Arguments,
    // 패턴이 함수나 람다의 매개변수다.
    Parameter,
    // 패턴이 멤버다.
    Member,
    // 패턴이 함수가 돌려준 값이다.
    CallResult,
    // 패턴을 포인터로 가리킨다.
    Pointer,
    // 패턴이나 인자의 변수에 선언한 뒤 값을 넣거나, 바꿀 수 있는 곳에 넘긴다.
    Reassigned,
    // 문구나 인자 이름의 상수를 찾지 못했거나 후보가 여럿이다.
    UnknownName,
    // 인자의 이름이 문자열도, 그것을 값으로 가진 상수도 아니다(매개변수·바뀌는 변수·식).
    ArgumentName,
    // 쓰는 이름의 선언일 수 있는 자리를 읽지 못한다(`Text x(…)`, 구조화 바인딩, 초기 캡처 등).
    Declaration,
    // `#if` 갈래가 호출이나 초깃값을 나누거나, 선언이 다른 갈래에 있다.
    Preprocessor,
    // 그 밖의 식이다.
    Expression
};

// 까닭의 영어 설명이다(`--formats` 목록). None이면 빈 뷰다.
StringView CodeFormatGapText(CodeFormatGap gap) noexcept;

// 패턴 후보 하나다. name이 비면 문구(key·source — Invariant이면 key가 비어 있다)이고, 아니면 이
// 파일에 선언이 없는 상수의 적은 그대로의 이름(`ui::CommonText::Undo`)이다.
struct CodeFormatPattern {
    CodeFormatPattern() noexcept;

    String name;
    // name이 문구 배열이고 그 원소를 쓴다. element는 그 자리다(모르면 IndexNone — 모두 본다).
    bool isElement = false;
    usize element = IndexNone;
    // 문구 배열 상수(CodeFormatConstant)의 후보면 그 원소의 자리다.
    usize position = IndexNone;
    String key;
    String source;
};

// 넘긴 인자 하나다. isConstant면 text는 이름이 아니라 이 파일에 선언이 없는 글자 상수의 이름이다.
struct CodeFormatArgument {
    CodeFormatArgument() noexcept;

    String text;
    bool isConstant = false;
};

// 호출 하나다. line·column은 `Format` 식별자의 자리(1부터)다.
struct CodeFormatCall {
    CodeFormatCall() noexcept;

    uint32 line = 0;
    uint32 column = 0;
    // 처음 만난 까닭이다. None이 아니어도 patterns에는 따라간 후보가 있을 수 있다.
    CodeFormatGap gap = CodeFormatGap::None;
    // 넘긴 이름을 모두 읽었다. 아니면 arguments는 비어 있고 뜻이 없다.
    bool argumentsRead = false;
    // 문구의 Format인지 이 파일만으로는 모른다(`Title.Format(arguments)`). patterns의 이름이 문구
    // 상수일 때만 호출이다.
    bool isUncertain = false;
    // 호출이 속한 클래스(`Outer::Inner`)다. 클래스 밖이면 비어 있다.
    String classContext;
    Array<CodeFormatPattern> patterns;
    Array<CodeFormatArgument> arguments;
};

// 다른 파일이 쓸 수 있는 상수 하나다(헤더의 namespace·클래스 범위). name은 범위까지 적은
// 이름(`rocks::ui::CommonText::Undo`)이다.
struct CodeFormatConstant {
    CodeFormatConstant() noexcept;

    String name;
    // 클래스 범위의 상수다(그 클래스 밖에서는 한정자를 적어야 한다).
    bool inClass = false;
    // 문구 상수다(아니면 글자 상수).
    bool isText = false;
    // 문구 배열이다(patterns는 원소 모두).
    bool isArray = false;
    // 문구 상수면 후보, 글자 상수면 비어 있다.
    Array<CodeFormatPattern> patterns;
    CodeFormatGap gap = CodeFormatGap::None;
    // 글자 상수의 값이다(문구 상수면 비어 있다).
    String value;
};

// 파일 하나의 결과다. 소스에 나온 순이다.
struct CodeFormatScanResult {
    CodeFormatScanResult() noexcept;

    Array<CodeFormatCall> calls;
    Array<CodeFormatConstant> constants;
};

// 범위까지 적은 이름 qualified를 written으로 가리킬 수 있는지다(`rocks::ui::A`는 `A`·`ui::A`로
// 가리킨다 — 이름의 경계에서 끝이 같다).
bool CodeFormatNameEndsWith(StringView qualified, StringView written) noexcept;

// 클래스 범위의 이름 qualified(`rocks::ui::Row::Title`)를 클래스 context(`Row`, `Row::Inner`)의
// 코드가 한정자 없이 쓸 수 있는지다. 상속은 모르므로 거짓이다.
bool CodeFormatIsMemberVisible(StringView qualified, StringView context) noexcept;

// text(파일 하나)를 읽어 out을 채운다(out을 먼저 비운다). texts는 같은 text를 ScanCodeTexts로 읽은
// 문구다(소스 순). collectConstants면 상수도 모은다(헤더). 오류: 할당 실패(그때 out은 부분
// 결과다).
//
// 사용 예:
//   CodeFormatScanResult formats;
//   if (auto scanned = ScanCodeFormats(fileText, scan.texts.View(), isHeader, formats); !scanned) {
//       return scanned;
//   }
Result<void> ScanCodeFormats(StringView text, Span<const ScannedCodeText> texts,
                             bool collectConstants, CodeFormatScanResult& out) noexcept;

} // namespace rocks
