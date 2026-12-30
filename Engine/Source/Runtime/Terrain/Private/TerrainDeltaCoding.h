#pragma once

#include <Base/Types.h>

// 부호 있는 차이를 압축이 잘 되는 작은 번호로 바꾸는 함수다(Docs/Design/Terrain 9.7.2절). 텍스처와
// 충돌 높이의 압축이 함께 쓴다.
//
// 사용 예:
//   const uint32 code = terrain::EncodeDelta(value - predicted, 16);
//   const uint32 value = predicted + terrain::DecodeDelta(code);   // 아래 16 bit만 뜻이 있다
namespace rocks::terrain {

// 0, −1, 1, −2, … → 0, 1, 2, 3, …이다. delta는 mod 2^bits의 차이다(bits는 1–31).
constexpr uint32 EncodeDelta(uint32 delta, uint32 bits) noexcept {
    const uint32 mask = (1u << bits) - 1;
    const uint32 sign = (delta >> (bits - 1)) & 1u;
    return ((delta << 1) ^ (0u - sign)) & mask;
}

// EncodeDelta의 역이다. 결과의 아래 bits bit만 뜻이 있다.
constexpr uint32 DecodeDelta(uint32 code) noexcept {
    return (code >> 1) ^ (0u - (code & 1u));
}

} // namespace rocks::terrain
