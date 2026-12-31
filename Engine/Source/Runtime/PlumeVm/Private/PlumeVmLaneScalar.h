#pragma once

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>

// 폭 1 lane 기본 연산이다(Docs/Design/Plume/07-PlumeVm.ko.md 7.13절). 모든 lane 헤더는 같은
// 이름·같은 뜻의 연산을 두고, 그 밖의 연산은 PlumeVmKernelBody.h가 이 연산만으로 만든다. 그래서
// 폭과 아키텍처가 달라도 결과 bit가 같다. 정수 lane은 uint32이고 부호 있는 뜻은 함수 이름이 정한다.
namespace rocks::detail::plume_scalar {

using VecF = float;
using VecI = uint32;

inline constexpr uint32 LaneWidth = 1;

inline VecI LoadI(const uint32* source) noexcept {
    return *source;
}

inline void StoreI(uint32* destination, VecI value) noexcept {
    *destination = value;
}

inline VecF AsF(VecI value) noexcept {
    return platform::BitCast<float>(value);
}

inline VecI AsI(VecF value) noexcept {
    return platform::BitCast<uint32>(value);
}

inline VecF SplatF(float value) noexcept {
    return value;
}

inline VecI SplatI(uint32 value) noexcept {
    return value;
}

// lane 번호(0, 1, …)다.
inline VecI IotaI() noexcept {
    return 0;
}

// NaN 결과의 bit를 x64(SSE)와 같게 맞춘다(7.13절): 첫 피연산자가 NaN이면 그것, 아니면 둘째 NaN(둘
// 다 quiet bit를 켠다), 입력에 NaN이 없으면(∞ − ∞, 0 × ∞ 등) 부호가 켜진 기본 NaN이다. x64는 명령이
// 이미 이 규칙이라 그대로 돌려준다.
inline VecF MatchX64NaN(VecF result, VecF a, VecF b) noexcept {
    if constexpr (ROCKS_ARCH_ARM64) {
        if (result != result) [[unlikely]] {
            constexpr uint32 QuietBit = 0x00400000u;
            constexpr uint32 DefaultNaN = 0xFFC00000u;
            const uint32 picked = a != a ? AsI(a) : (b != b ? AsI(b) : DefaultNaN);
            return AsF(picked | QuietBit);
        }
    }

    return result;
}

inline VecF AddF(VecF a, VecF b) noexcept {
    return MatchX64NaN(a + b, a, b);
}

inline VecF SubF(VecF a, VecF b) noexcept {
    return MatchX64NaN(a - b, a, b);
}

inline VecF MulF(VecF a, VecF b) noexcept {
    return MatchX64NaN(a * b, a, b);
}

// b가 0이 아닌 값만 넘긴다(호출자가 보호한다).
inline VecF DivF(VecF a, VecF b) noexcept {
    return MatchX64NaN(a / b, a, b);
}

inline VecF SqrtF(VecF a) noexcept {
    return MatchX64NaN(platform::PlatformMath::Sqrt(a), a, a);
}

inline VecI Mask(bool value) noexcept {
    return value ? NumericLimits<uint32>::Max() : 0u;
}

// 결과에 x64(SSE)와 bit가 다를 수 있는 NaN이 있는가다. 연산마다 이미 맞춰(MatchX64NaN) 없다.
inline bool HasForeignNaN(VecF) noexcept {
    return false;
}

inline VecI CmpLtF(VecF a, VecF b) noexcept {
    return Mask(a < b);
}

inline VecI CmpLeF(VecF a, VecF b) noexcept {
    return Mask(a <= b);
}

inline VecI CmpEqF(VecF a, VecF b) noexcept {
    return Mask(a == b);
}

inline VecI AddI(VecI a, VecI b) noexcept {
    return a + b;
}

inline VecI SubI(VecI a, VecI b) noexcept {
    return a - b;
}

inline VecI MulI(VecI a, VecI b) noexcept {
    return a * b;
}

inline VecI AndI(VecI a, VecI b) noexcept {
    return a & b;
}

inline VecI OrI(VecI a, VecI b) noexcept {
    return a | b;
}

inline VecI XorI(VecI a, VecI b) noexcept {
    return a ^ b;
}

// ~a & b다.
inline VecI AndNotI(VecI a, VecI b) noexcept {
    return ~a & b;
}

inline VecI CmpEqI(VecI a, VecI b) noexcept {
    return Mask(a == b);
}

// 부호 있는 비교다.
inline VecI CmpLtI(VecI a, VecI b) noexcept {
    return Mask(static_cast<int32>(a) < static_cast<int32>(b));
}

// 즉치 shift다(1 ≤ Count ≤ 31).
template <int Count>
inline VecI ShlI(VecI a) noexcept {
    static_assert(Count >= 1 && Count <= 31);
    return a << Count;
}

template <int Count>
inline VecI ShrLI(VecI a) noexcept {
    static_assert(Count >= 1 && Count <= 31);
    return a >> Count;
}

template <int Count>
inline VecI ShrAI(VecI a) noexcept {
    static_assert(Count >= 1 && Count <= 31);
    return static_cast<uint32>(static_cast<int32>(a) >> Count);
}

// lane마다 다른 shift다(count는 0–31).
inline VecI ShlVarI(VecI a, VecI count) noexcept {
    return a << count;
}

inline VecI ShrAVarI(VecI a, VecI count) noexcept {
    return static_cast<uint32>(static_cast<int32>(a) >> count);
}

// 0 쪽 버림 변환이다. |a| < 2³¹인 값만 넘긴다(호출자가 보호한다).
inline VecI CvtTruncI(VecF a) noexcept {
    return static_cast<uint32>(static_cast<int32>(a));
}

// 부호 있는 정수 → float, 가장 가까운 값(짝수)이다.
inline VecF CvtIF(VecI a) noexcept {
    return static_cast<float>(static_cast<int32>(a));
}

} // namespace rocks::detail::plume_scalar
