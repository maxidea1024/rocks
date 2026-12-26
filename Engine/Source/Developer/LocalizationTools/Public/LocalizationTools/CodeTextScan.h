#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

// C++ 소스의 코드 문구 lexer다(Docs/Design/Localization 7.3절 "LZ3h 구현 규칙", LZ3h1). text-sync가
// 모듈 소스 파일마다 불러 `Loc`·`Invariant` 호출의 키·원문·메모·글자 수 한도를 모은다. 주석·문자열·
// raw 문자열·전처리 줄을 건너뛰고, 다른 이름(`obj.Loc(`·`other::Loc(`)과 선언(`TextLiteral Loc(`)을
// 가른다. 인자가 리터럴이 아니거나 `#define` 본문에 `Loc`이 있으면 오류다(수집 도구가 읽을 수 없는
// 꼴). 값은 컴파일 때 검사와 같은 규칙으로 다시 본다(lexer는 `#if`의 모든 갈래를 읽으므로 이
// 플랫폼에서 컴파일되지 않은 코드도 본다). 빌드 규칙(`.Build.cs`)의 묶음 문구도 같은 lexer로 읽는다
// (6.6절): `PackageText.Loc(`도 호출이고, 메모·글자 수 한도는 이름 붙은 인자 `note:`·`maxChars:`다.
//
// 사용 예:
//   CodeTextScanResult scan;
//   if (auto scanned = ScanCodeTexts(fileText, scan); !scanned) { /* 할당 실패 */ }
//   for (const CodeTextScanError& error : scan.errors) {
//       // "<파일>:<error.line>:<error.column>: error: <error.message>"
//   }
//   for (const ScannedCodeText& text : scan.texts) { /* text.key, text.source … */ }
namespace rocks {

// 찾은 호출의 종류다.
enum class ScannedCodeTextKind : uint8 {
    Loc,
    Invariant
};

// 찾은 문구 하나다. 문자열은 이스케이프를 푼 UTF-8이다. line·column은 `Loc`·`Invariant` 식별자의
// 자리(1부터, 열은 그 줄의 byte 위치)다.
struct ScannedCodeText {
    ROCKS_LOCALIZATIONTOOLS_API ScannedCodeText() noexcept;

    ScannedCodeTextKind kind = ScannedCodeTextKind::Loc;
    // Invariant이면 비어 있다.
    String key;
    String source;
    // `LocInfo::note`(빌드 규칙은 `note:`)다(없으면 비어 있다).
    String note;
    // `LocInfo::maxChars`(빌드 규칙은 `maxChars:`)다(없으면 0).
    uint32 maxChars = 0;
    uint32 line = 0;
    uint32 column = 0;
};

// 오류 하나다. 위치는 문제의 토큰이다: 이스케이프 오류는 그 리터럴, 키·원문·메모 값 오류는 그
// 인자의 첫 리터럴, maxChars 오류는 그 숫자, 끝나지 않은 호출은 `Loc`·`Invariant` 식별자. 메시지는
// 영어다.
struct CodeTextScanError {
    ROCKS_LOCALIZATIONTOOLS_API CodeTextScanError() noexcept;

    uint32 line = 0;
    uint32 column = 0;
    String message;
};

// 파일 하나의 결과다. 문구는 소스에 나온 순이다. 오류가 난 호출은 texts에 없고, 한 호출은 오류를
// 하나만 낸다(첫 오류). 목록은 문구 allocator(Localization TextAllocator)에 둔다.
struct CodeTextScanResult {
    ROCKS_LOCALIZATIONTOOLS_API CodeTextScanResult() noexcept;

    Array<ScannedCodeText> texts;
    Array<CodeTextScanError> errors;
};

// text(파일 하나의 byte — UTF-8이 아니어도 읽는다. 문구 값만 UTF-8을 검사한다)를 읽어 out을 채운다
// (out을 먼저 비운다). 오류: 할당 실패 OutOfMemory(그때 out은 부분 결과다). 소스의 문제는 실패가
// 아니라 out.errors다.
ROCKS_LOCALIZATIONTOOLS_API Result<void> ScanCodeTexts(StringView text,
                                                       CodeTextScanResult& out) noexcept;

} // namespace rocks
