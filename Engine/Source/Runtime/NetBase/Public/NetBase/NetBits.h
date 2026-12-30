#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

namespace rocks::net {

inline constexpr uint32 NetBitsPerByte = 8;

// WriteBits·ReadBits 한 번이 다루는 최대 bit 수다.
inline constexpr uint32 NetMaxFieldBits = 64;

// 가변 길이 정수 한 묶음의 값 bit 수다. 묶음마다 이어짐 bit 하나가 앞에 붙어 byte 하나가 된다.
inline constexpr uint32 NetVarIntGroupBits = 7;

// 64 bit 값을 담는 가변 길이 정수의 최대 묶음 수다(64 / 7 올림).
inline constexpr uint32 NetVarIntMaxGroups =
    (NetMaxFieldBits + NetVarIntGroupBits - 1) / NetVarIntGroupBits;

// [0, maximum]의 모든 값을 담는 데 필요한 bit 수다. maximum이 0이면 0이다(값이 하나뿐이라 싣지
// 않는다).
constexpr uint32 NetBitsForRange(uint64 maximum) noexcept {
    uint32 bits = 0;
    while (maximum != 0) {
        ++bits;
        maximum >>= 1;
    }

    return bits;
}

// 하위 bitCount bit가 1인 값이다. bitCount는 0–64다.
constexpr uint64 NetLowBitMask(uint32 bitCount) noexcept {
    return bitCount == 0 ? 0 : NumericLimits<uint64>::Max() >> (NetMaxFieldBits - bitCount);
}

} // namespace rocks::net
