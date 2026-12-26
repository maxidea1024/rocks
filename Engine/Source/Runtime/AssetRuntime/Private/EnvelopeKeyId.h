#pragma once

#include <Base/Types.h>
#include <Crypto/KeyId.h>

// KeyId의 byte 표기다(RFC 9562 순서 — BE64(high) ‖ BE64(low), Crypto KeyId 규칙). 봉투 헤더와 신뢰
// 키 텍스트가 함께 쓴다.
namespace rocks::detail {

inline constexpr usize EnvelopeKeyIdBytes = 16;

inline void StoreEnvelopeKeyId(uint8* out, crypto::KeyId id) noexcept {
    for (usize index = 0; index < sizeof(uint64); ++index) {
        out[index] = static_cast<uint8>(id.value.high >> (8 * (7 - index)));
        out[8 + index] = static_cast<uint8>(id.value.low >> (8 * (7 - index)));
    }
}

inline crypto::KeyId LoadEnvelopeKeyId(const uint8* in) noexcept {
    crypto::KeyId id;
    for (usize index = 0; index < sizeof(uint64); ++index) {
        id.value.high = (id.value.high << 8) | in[index];
        id.value.low = (id.value.low << 8) | in[8 + index];
    }

    return id;
}

} // namespace rocks::detail
