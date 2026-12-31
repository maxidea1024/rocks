#pragma once

#include <Base/Types.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

// 문자 구간 칸의 글자다(Docs/Design/Font 17.5절 — UE SCharacterRangeEditor). 처음과 끝을 글자,
// 16진, 10진으로 보이고 읽는다. 읽을 수 없는 글이면 빈 값이고, 칸은 앞 값으로 되돌린다.
//
// 사용 예:
//   String shown(allocator);
//   (void)WriteCodePointHex(0xAC00, shown);                    // "0xac00"
//   if (const auto typed = ReadCodePointHex("AC00"); typed) { ... *typed ... }
namespace rocks::editor {

inline constexpr uint32 MaxFontCodePoint = 0x10FFFF;

// 글자 칸의 글이다. 제어 문자, 짝 없는 surrogate 자리, 쓰지 않는 자리, U+10FFFF 밖처럼 보일 것이
// 없으면 빈 글이다. 오류: 할당 실패.
Result<void> WriteCodePointCharacter(uint32 codePoint, String& out) noexcept;

// `0x%04x`다. 오류: 할당 실패.
Result<void> WriteCodePointHex(uint32 codePoint, String& out) noexcept;

// 글자 하나만 든 글을 읽는다. 결합 문자가 붙은 글처럼 문자가 둘 이상이면 어느 것인지 모르므로 읽지
// 않는다.
Optional<uint32> ReadCodePointCharacter(StringView text) noexcept;

// 16진 수를 읽는다. `0x`와 `U+`는 있어도 되고 앞뒤 빈칸은 버린다. U+10FFFF를 넘으면 읽지 않는다.
Optional<uint32> ReadCodePointHex(StringView text) noexcept;

} // namespace rocks::editor
