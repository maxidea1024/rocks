#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 32비트 FNV-1a의 시작 값과 곱하는 소수다(알고리즘 정의 — 바꾸면 값이 달라진다).
inline constexpr uint32 Fnv1a32OffsetBasis = 2166136261u;
inline constexpr uint32 Fnv1a32Prime = 16777619u;

// byte 열의 32비트 FNV-1a 원값이다(섞지 않음). 알고리즘이 고정이라 저장되는 값(생성 코드에 굽는
// 상수 등)에 쓸 수 있다 — 실행 중 해시 표 분포용이면 TypeHash.h의 HashStringBytes를 쓴다.
// constexpr이라 컴파일 타임과 런타임 값이 같다. 빈 문자열은 Fnv1a32OffsetBasis다.
//
// 사용 예:
//   const uint32 base = Fnv1a32(emitterName); // UTF-8 byte 그대로
constexpr uint32 Fnv1a32(StringView text) noexcept {
    uint32 hash = Fnv1a32OffsetBasis;
    for (usize index = 0; index < text.ByteCount(); ++index) {
        hash ^= static_cast<uint8>(text.Data()[index]);
        hash *= Fnv1a32Prime;
    }

    return hash;
}

} // namespace rocks
