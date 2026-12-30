#pragma once

#include <Base/Compiler.h>

// Arm64 전용이다. 다른 CPU에서 include하면 아무 선언도 만들지 않는다.
#if ROCKS_ARCH_ARM64

#include <Base/Types.h>

#include <arm_neon.h>

// NEON 4폭 lane 기본 연산이다. 이름·뜻은 PlumeVmLaneScalar.h와 같다. min·max·fma 명령은 쓰지 않는다
// (NaN 규칙과 융합이 다르다 — 7.12절).
namespace rocks::detail::plume_neon {

using VecF = float32x4_t;
using VecI = uint32x4_t;

inline constexpr uint32 LaneWidth = 4;

inline VecI LoadI(const uint32* source) noexcept {
    return vld1q_u32(source);
}

inline void StoreI(uint32* destination, VecI value) noexcept {
    vst1q_u32(destination, value);
}

inline VecF AsF(VecI value) noexcept {
    return vreinterpretq_f32_u32(value);
}

inline VecI AsI(VecF value) noexcept {
    return vreinterpretq_u32_f32(value);
}

inline VecF SplatF(float value) noexcept {
    return vdupq_n_f32(value);
}

inline VecI SplatI(uint32 value) noexcept {
    return vdupq_n_u32(value);
}

inline VecI IotaI() noexcept {
    alignas(16) static constexpr uint32 Lanes[4] = {0, 1, 2, 3};
    return vld1q_u32(Lanes);
}

inline VecF AddF(VecF a, VecF b) noexcept {
    return vaddq_f32(a, b);
}

inline VecF SubF(VecF a, VecF b) noexcept {
    return vsubq_f32(a, b);
}

inline VecF MulF(VecF a, VecF b) noexcept {
    return vmulq_f32(a, b);
}

inline VecF DivF(VecF a, VecF b) noexcept {
    return vdivq_f32(a, b);
}

inline VecF SqrtF(VecF a) noexcept {
    return vsqrtq_f32(a);
}

// 결과에 x64(SSE)와 bit가 다를 수 있는 NaN이 있는가다. Arm은 signaling NaN을 먼저
// 고르고 기본 NaN의 부호가 꺼져 있어 NaN이면 다시 구한다(PlumeVmKernelBody.h KeepX64NaN).
inline bool HasForeignNaN(VecF value) noexcept {
    return vminvq_u32(vceqq_f32(value, value)) == 0;
}

inline VecI CmpLtF(VecF a, VecF b) noexcept {
    return vcltq_f32(a, b);
}

inline VecI CmpLeF(VecF a, VecF b) noexcept {
    return vcleq_f32(a, b);
}

inline VecI CmpEqF(VecF a, VecF b) noexcept {
    return vceqq_f32(a, b);
}

inline VecI AddI(VecI a, VecI b) noexcept {
    return vaddq_u32(a, b);
}

inline VecI SubI(VecI a, VecI b) noexcept {
    return vsubq_u32(a, b);
}

inline VecI MulI(VecI a, VecI b) noexcept {
    return vmulq_u32(a, b);
}

inline VecI AndI(VecI a, VecI b) noexcept {
    return vandq_u32(a, b);
}

inline VecI OrI(VecI a, VecI b) noexcept {
    return vorrq_u32(a, b);
}

inline VecI XorI(VecI a, VecI b) noexcept {
    return veorq_u32(a, b);
}

// ~a & b다(vbic(x, y) = x & ~y).
inline VecI AndNotI(VecI a, VecI b) noexcept {
    return vbicq_u32(b, a);
}

inline VecI CmpEqI(VecI a, VecI b) noexcept {
    return vceqq_u32(a, b);
}

inline VecI CmpLtI(VecI a, VecI b) noexcept {
    return vcltq_s32(vreinterpretq_s32_u32(a), vreinterpretq_s32_u32(b));
}

template <int Count>
inline VecI ShlI(VecI a) noexcept {
    static_assert(Count >= 1 && Count <= 31);
    return vshlq_n_u32(a, Count);
}

template <int Count>
inline VecI ShrLI(VecI a) noexcept {
    static_assert(Count >= 1 && Count <= 31);
    return vshrq_n_u32(a, Count);
}

template <int Count>
inline VecI ShrAI(VecI a) noexcept {
    static_assert(Count >= 1 && Count <= 31);
    return vreinterpretq_u32_s32(vshrq_n_s32(vreinterpretq_s32_u32(a), Count));
}

// count는 0–31이다. NEON 변수 shift는 음수 count가 오른쪽 shift다.
inline VecI ShlVarI(VecI a, VecI count) noexcept {
    return vshlq_u32(a, vreinterpretq_s32_u32(count));
}

inline VecI ShrAVarI(VecI a, VecI count) noexcept {
    return vreinterpretq_u32_s32(
        vshlq_s32(vreinterpretq_s32_u32(a), vnegq_s32(vreinterpretq_s32_u32(count))));
}

inline VecI CvtTruncI(VecF a) noexcept {
    return vreinterpretq_u32_s32(vcvtq_s32_f32(a));
}

inline VecF CvtIF(VecI a) noexcept {
    return vcvtq_f32_s32(vreinterpretq_s32_u32(a));
}

} // namespace rocks::detail::plume_neon

#endif
