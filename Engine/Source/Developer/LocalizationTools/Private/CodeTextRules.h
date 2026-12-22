#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

// 코드 문구 값의 검사다(Docs/Design/Localization 4.5절, 7.3절 "LZ6 구현 규칙"). C++ lexer
// (CodeTextScan.cpp)와 Sparks 수집(TextToolScripts.cpp)이 함께 쓴다. 모듈 안에서만 쓴다.
namespace rocks {

// 키 문법 오류 메시지의 서식이다. 인자는 MaxTextKeyBytes 하나다(UTF-8이 아닌 C++ 키도 같은 글로
// 알린다 — CodeTextScan.cpp).
inline constexpr StringView CodeTextKeyFormat =
    "the key is not a valid text key (segments of A-Z, a-z, 0-9 and _ joined by '.', at most {} "
    "bytes)";

// 위반한 값이다(부른 쪽이 그 값의 자리에 알린다).
enum class CodeTextPart : uint8 {
    Key,
    Note,
    Source,
    MaxChars
};

// 메시지에 쓰는 이름이다(C++은 `LocInfo note`·`maxChars`, Sparks는 `Note`·`MaxChars`).
struct CodeTextPartNames {
    StringView note;
    StringView maxChars;
};

// 볼 값이다. 문자열은 이스케이프를 푼 UTF-8이다. note가 없으면 비우고 maxChars가 없으면 0이다.
struct CodeTextValues {
    StringView key;
    StringView source;
    StringView note;
    uint32 maxChars = 0;
};

// 키 문법, note(NUL·`MaxTextNoteBytes`), 원문(빈 값·NUL·`MaxTextLiteralBytes`·서식
// 문법·maxChars보다 긴 글자)을 차례로 본다. 모두 맞으면 참이다. 아니면 처음 위반한 값을 part에,
// 영어 메시지를 message에 두고(비운 뒤 쓴다) 거짓이다. 오류: message의 할당 실패.
Result<bool> CheckCodeTextValues(const CodeTextValues& values, const CodeTextPartNames& names,
                                 CodeTextPart& part, StringBuilderBase& message) noexcept;

// 서식이 아닌 원문(`Invariant`)에도 거는 원문 검사다(빈 값·NUL·`MaxTextLiteralBytes`). 결과와
// message는 CheckCodeTextValues와 같다.
Result<bool> CheckCodeTextSource(StringView source, StringBuilderBase& message) noexcept;

} // namespace rocks
