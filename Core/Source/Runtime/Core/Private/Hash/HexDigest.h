#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 고정 길이 digest의 16진 변환이다(Sha256Digest·ContentHash·BuildFingerprint가 함께 쓴다 — 같은
// 규칙을 두 곳에 두지 않는다).
namespace rocks::detail {

// bytes의 count byte를 소문자 16진수 2 × count자로 out에 쓰고 NUL을 붙인다(out은 2 × count + 1자).
void WriteHexDigest(const uint8* bytes, usize count, char* out) noexcept;

// text(정확히 2 × count자, 대소문자 무관)를 bytes에 읽는다. 길이·문자가 잘못되면 false이고 bytes는
// 정의되지 않는다.
[[nodiscard]] bool ReadHexDigest(StringView text, uint8* bytes, usize count) noexcept;

} // namespace rocks::detail
