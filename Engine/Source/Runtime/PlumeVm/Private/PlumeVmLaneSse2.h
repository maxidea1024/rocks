#pragma once

#include <Base/Compiler.h>

// x64 전용이다. 다른 CPU에서 include하면 아무 선언도 만들지 않는다.
#if ROCKS_ARCH_X64

#include <Base/Types.h>

#include <emmintrin.h>

// SSE2 4폭 lane 기본 연산이다. 이름·뜻은 PlumeVmLaneScalar.h와 같다. SSE2에 없는 32 bit 곱셈과
// lane별 shift는 SSE2 명령으로 흉내 낸다.
namespace rocks::detail::plume_sse2 {

using VecF = __m128;
using VecI = __m128i;

inline constexpr uint32 LaneWidth = 4;

inline VecI LoadI(const uint32* source) noexcept {
    return _mm_loadu_si128(reinterpret_cast<const __m128i*>(source));
}

inline void StoreI(uint32* destination, VecI value) noexcept {
    _mm_storeu_si128(reinterpret_cast<__m128i*>(destination), value);
}

inline VecF AsF(VecI value) noexcept {
    return _mm_castsi128_ps(value);
}

inline VecI AsI(VecF value) noexcept {
    return _mm_castps_si128(value);
}

inline VecF SplatF(float value) noexcept {
    return _mm_set1_ps(value);
}

inline VecI SplatI(uint32 value) noexcept {
    return _mm_set1_epi32(static_cast<int32>(value));
}

inline VecI IotaI() noexcept {
    return _mm_setr_epi32(0, 1, 2, 3);
}

inline VecF AddF(VecF a, VecF b) noexcept {
    return _mm_add_ps(a, b);
}

inline VecF SubF(VecF a, VecF b) noexcept {
    return _mm_sub_ps(a, b);
}

inline VecF MulF(VecF a, VecF b) noexcept {
    return _mm_mul_ps(a, b);
}

inline VecF DivF(VecF a, VecF b) noexcept {
    return _mm_div_ps(a, b);
}

inline VecF SqrtF(VecF a) noexcept {
    return _mm_sqrt_ps(a);
}

// 결과에 x64(SSE)와 bit가 다를 수 있는 NaN이 있는가다. x64 명령이라 없다.
inline bool HasForeignNaN(VecF) noexcept {
    return false;
}

inline VecI CmpLtF(VecF a, VecF b) noexcept {
    return _mm_castps_si128(_mm_cmplt_ps(a, b));
}

inline VecI CmpLeF(VecF a, VecF b) noexcept {
    return _mm_castps_si128(_mm_cmple_ps(a, b));
}

inline VecI CmpEqF(VecF a, VecF b) noexcept {
    return _mm_castps_si128(_mm_cmpeq_ps(a, b));
}

inline VecI AddI(VecI a, VecI b) noexcept {
    return _mm_add_epi32(a, b);
}

inline VecI SubI(VecI a, VecI b) noexcept {
    return _mm_sub_epi32(a, b);
}

// 아래 32 bit 곱이다(SSE4.1 pmulld 대신 짝·홀 lane 64 bit 곱 둘).
inline VecI MulI(VecI a, VecI b) noexcept {
    const __m128i even = _mm_mul_epu32(a, b);
    const __m128i odd = _mm_mul_epu32(_mm_srli_epi64(a, 32), _mm_srli_epi64(b, 32));
    return _mm_unpacklo_epi32(_mm_shuffle_epi32(even, _MM_SHUFFLE(0, 0, 2, 0)),
                              _mm_shuffle_epi32(odd, _MM_SHUFFLE(0, 0, 2, 0)));
}

inline VecI AndI(VecI a, VecI b) noexcept {
    return _mm_and_si128(a, b);
}

inline VecI OrI(VecI a, VecI b) noexcept {
    return _mm_or_si128(a, b);
}

inline VecI XorI(VecI a, VecI b) noexcept {
    return _mm_xor_si128(a, b);
}

inline VecI AndNotI(VecI a, VecI b) noexcept {
    return _mm_andnot_si128(a, b);
}

inline VecI CmpEqI(VecI a, VecI b) noexcept {
    return _mm_cmpeq_epi32(a, b);
}

inline VecI CmpLtI(VecI a, VecI b) noexcept {
    return _mm_cmplt_epi32(a, b);
}

template <int Count>
inline VecI ShlI(VecI a) noexcept {
    static_assert(Count >= 1 && Count <= 31);
    return _mm_slli_epi32(a, Count);
}

template <int Count>
inline VecI ShrLI(VecI a) noexcept {
    static_assert(Count >= 1 && Count <= 31);
    return _mm_srli_epi32(a, Count);
}

template <int Count>
inline VecI ShrAI(VecI a) noexcept {
    static_assert(Count >= 1 && Count <= 31);
    return _mm_srai_epi32(a, Count);
}

// SSE2에는 lane별 shift가 없어 lane마다 스칼라로 한다(드문 연산).
inline VecI ShlVarI(VecI a, VecI count) noexcept {
    alignas(16) uint32 values[4];
    alignas(16) uint32 counts[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(values), a);
    _mm_store_si128(reinterpret_cast<__m128i*>(counts), count);
    for (uint32 lane = 0; lane < 4; ++lane) {
        values[lane] <<= counts[lane];
    }

    return _mm_load_si128(reinterpret_cast<const __m128i*>(values));
}

inline VecI ShrAVarI(VecI a, VecI count) noexcept {
    alignas(16) uint32 values[4];
    alignas(16) uint32 counts[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(values), a);
    _mm_store_si128(reinterpret_cast<__m128i*>(counts), count);
    for (uint32 lane = 0; lane < 4; ++lane) {
        values[lane] = static_cast<uint32>(static_cast<int32>(values[lane]) >> counts[lane]);
    }

    return _mm_load_si128(reinterpret_cast<const __m128i*>(values));
}

inline VecI CvtTruncI(VecF a) noexcept {
    return _mm_cvttps_epi32(a);
}

inline VecF CvtIF(VecI a) noexcept {
    return _mm_cvtepi32_ps(a);
}

} // namespace rocks::detail::plume_sse2

#endif
