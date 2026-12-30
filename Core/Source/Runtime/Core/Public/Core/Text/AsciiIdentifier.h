#pragma once

#include <Core/Text/StringView.h>

// ASCII 식별자 판정이다([A-Za-z_][A-Za-z0-9_]* — 리플렉션 필드·이벤트 이름, 도구 이름, 설정
// 키처럼 언어 식별자와 같은 규칙을 쓰는 이름).
//
// 사용 예:
//   if (!IsAsciiIdentifier(name)) { return Result<void>::Failure(ErrorCode::InvalidArgument); }
//
// 인자: text — 판정할 글자(널 종료가 필요 없다). 빈 글자는 거짓이다.
namespace rocks {

constexpr bool IsAsciiIdentifier(StringView text) noexcept {
    if (text.IsEmpty()) {
        return false;
    }

    for (usize index = 0; index < text.ByteCount(); ++index) {
        const char c = text.Data()[index];
        const bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
        if (!letter && (index == 0 || c < '0' || c > '9')) {
            return false;
        }
    }

    return true;
}

} // namespace rocks
