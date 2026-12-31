#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Font/PrebakedFontImportOptions.h>

namespace rocks {

// 굽기 설정이 잘못된 까닭이다(CheckPrebakedFontOptions).
struct PrebakedFontOptionIssue {
    enum class Kind : uint8 {
        None,
        // value가 minimum–maximum을 벗어났다(수가 아닌 값도).
        OutOfRange,
        // characterSet이 없는 값이다.
        UnknownCharacterSet,
        // 글자의 높이에 곱하기에 distanceFieldScale이 너무 크다. value는 2의 거듭제곱으로 올린
        // 배율이고 maximum은 쓸 수 있는 가장 큰 배율이다.
        ScaleTooLarge,
        // characters가 UTF-8이 아니다.
        InvalidCharacters,
        // unicodeRanges[item]이 뒤집혔거나 유니코드를 벗어났다.
        InvalidRange,
    };

    Kind kind = Kind::None;
    // 옵션의 도구 이름이다("height", "padding.x"). 문자열 상수다.
    StringView option{};
    double value = 0.0;
    int32 minimum = 0;
    int32 maximum = 0;
    uint32 item = 0;
};

// options로 구울 수 있는지 본다(Docs/Design/Font 16.3절). 처음 만난 잘못 하나를 돌려주고, 없으면
// kind가 None이다. 편집기가 굽기 전에 까닭을 보일 때 쓴다. 임포터도 같은 검사를 하므로 부르지
// 않아도 잘못된 설정으로 굽지는 않는다. 글꼴 파일을 읽어야 아는 잘못은 임포트가 알린다. 스레드를
// 가리지 않는다.
//
// 사용 예:
//   const PrebakedFontOptionIssue issue = CheckPrebakedFontOptions(options);
//   if (issue.kind != PrebakedFontOptionIssue::Kind::None) { /* 까닭을 보인다 */ }
ROCKS_FONTTOOLS_API PrebakedFontOptionIssue
CheckPrebakedFontOptions(const PrebakedFontImportOptions& options) noexcept;

} // namespace rocks
