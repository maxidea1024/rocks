#pragma once

#include <Base/Compiler.h>

// x64 전용이다. 이 헤더의 함수는 AVX2 함수 단위 target 속성을 갖고, CPU가 AVX2를 지원할 때만 불린다
// (ExecutePlumeVm이 platform::QueryCpuFeatures로 고른다).
#if ROCKS_ARCH_X64

#include <Base/Types.h>

#include <immintrin.h>

// AVX2 8폭 lane 기본 연산이다. 이름·뜻은 PlumeVmLaneScalar.h와 같다. FMA는 켜지 않는다(융합 금지).
namespace rocks::detail::plume_avx2 {

using VecF = __m256;
using VecI = __m256i;

inline constexpr uint32 LaneWidth = 8;

ROCKS_TARGET_X64_AVX2 inline VecI LoadI(const uint32* source) noexcept {
    return _mm256_loadu_si256(reinterpret_cast<const __m256i*>(source));
}

ROCKS_TARGET_X64_AVX2 inline void StoreI(uint32* destination, VecI value) noexcept {
    _mm256_storeu_si256(reinterpret_cast<__m256i*>(destination), value);
}

ROCKS_TARGET_X64_AVX2 inline VecF AsF(VecI value) noexcept {
    return _mm256_castsi256_ps(value);
}

ROCKS_TARGET_X64_AVX2 inline VecI AsI(VecF value) noexcept {
    return _mm256_castps_si256(value);
}

ROCKS_TARGET_X64_AVX2 inline VecF SplatF(float value) noexcept {
    return _mm256_set1_ps(value);
}

ROCKS_TARGET_X64_AVX2 inline VecI SplatI(uint32 value) noexcept {
    return _mm256_set1_epi32(static_cast<int32>(value));
}

ROCKS_TARGET_X64_AVX2 inline VecI IotaI() noexcept {
    return _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
}

ROCKS_TARGET_X64_AVX2 inline VecF AddF(VecF a, VecF b) noexcept {
    return _mm256_add_ps(a, b);
}

ROCKS_TARGET_X64_AVX2 inline VecF SubF(VecF a, VecF b) noexcept {
    return _mm256_sub_ps(a, b);
}

ROCKS_TARGET_X64_AVX2 inline VecF MulF(VecF a, VecF b) noexcept {
    return _mm256_mul_ps(a, b);
}

ROCKS_TARGET_X64_AVX2 inline VecF DivF(VecF a, VecF b) noexcept {
    return _mm256_div_ps(a, b);
}

ROCKS_TARGET_X64_AVX2 inline VecF SqrtF(VecF a) noexcept {
    return _mm256_sqrt_ps(a);
}

// 결과에 x64(SSE)와 bit가 다를 수 있는 NaN이 있는가다. x64 명령이라 없다.
ROCKS_TARGET_X64_AVX2 inline bool HasForeignNaN(VecF) noexcept {
    return false;
}

ROCKS_TARGET_X64_AVX2 inline VecI CmpLtF(VecF a, VecF b) noexcept {
    return _mm256_castps_si256(_mm256_cmp_ps(a, b, _CMP_LT_OQ));
}

ROCKS_TARGET_X64_AVX2 inline VecI CmpLeF(VecF a, VecF b) noexcept {
    return _mm256_castps_si256(_mm256_cmp_ps(a, b, _CMP_LE_OQ));
}

ROCKS_TARGET_X64_AVX2 inline VecI CmpEqF(VecF a, VecF b) noexcept {
    return _mm256_castps_si256(_mm256_cmp_ps(a, b, _CMP_EQ_OQ));
}

ROCKS_TARGET_X64_AVX2 inline VecI AddI(VecI a, VecI b) noexcept {
    return _mm256_add_epi32(a, b);
}

ROCKS_TARGET_X64_AVX2 inline VecI SubI(VecI a, VecI b) noexcept {
    return _mm256_sub_epi32(a, b);
}

ROCKS_TARGET_X64_AVX2 inline VecI MulI(VecI a, VecI b) noexcept {
    return _mm256_mullo_epi32(a, b);
}

ROCKS_TARGET_X64_AVX2 inline VecI AndI(VecI a, VecI b) noexcept {
    return _mm256_and_si256(a, b);
}

ROCKS_TARGET_X64_AVX2 inline VecI OrI(VecI a, VecI b) noexcept {
    return _mm256_or_si256(a, b);
}

ROCKS_TARGET_X64_AVX2 inline VecI XorI(VecI a, VecI b) noexcept {
    return _mm256_xor_si256(a, b);
}

ROCKS_TARGET_X64_AVX2 inline VecI AndNotI(VecI a, VecI b) noexcept {
    return _mm256_andnot_si256(a, b);
}

ROCKS_TARGET_X64_AVX2 inline VecI CmpEqI(VecI a, VecI b) noexcept {
    return _mm256_cmpeq_epi32(a, b);
}

ROCKS_TARGET_X64_AVX2 inline VecI CmpLtI(VecI a, VecI b) noexcept {
    return _mm256_cmpgt_epi32(b, a);
}

template <int Count>
ROCKS_TARGET_X64_AVX2 inline VecI ShlI(VecI a) noexcept {
    static_assert(Count >= 1 && Count <= 31);
    return _mm256_slli_epi32(a, Count);
}

template <int Count>
ROCKS_TARGET_X64_AVX2 inline VecI ShrLI(VecI a) noexcept {
    static_assert(Count >= 1 && Count <= 31);
    return _mm256_srli_epi32(a, Count);
}

template <int Count>
ROCKS_TARGET_X64_AVX2 inline VecI ShrAI(VecI a) noexcept {
    static_assert(Count >= 1 && Count <= 31);
    return _mm256_srai_epi32(a, Count);
}

ROCKS_TARGET_X64_AVX2 inline VecI ShlVarI(VecI a, VecI count) noexcept {
    return _mm256_sllv_epi32(a, count);
}

ROCKS_TARGET_X64_AVX2 inline VecI ShrAVarI(VecI a, VecI count) noexcept {
    return _mm256_srav_epi32(a, count);
}

ROCKS_TARGET_X64_AVX2 inline VecI CvtTruncI(VecF a) noexcept {
    return _mm256_cvttps_epi32(a);
}

ROCKS_TARGET_X64_AVX2 inline VecF CvtIF(VecI a) noexcept {
    return _mm256_cvtepi32_ps(a);
}

} // namespace rocks::detail::plume_avx2

#endif
