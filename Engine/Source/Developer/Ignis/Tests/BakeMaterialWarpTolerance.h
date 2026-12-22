#pragma once

#include <Base/Types.h>

// WARP 대조 성분 하나의 허용 오차다(Docs/Design/Ignis 14.9.7절 "허용 오차"). 유한 값 둘은
// |GPU − CPU| ≤ absolute + ulps × ulp(|CPU|)이면 같다(ulp는 그 크기의 float 한 칸 — 정규 수 아래는
// 최소 정규 수의 칸). 특수값은 분류(NaN·±inf·±0과 비정규 수·유한)로 본다(IGD50).
//
// 값의 묶음(14.9.2절 "값의 뜻"):
// - (a) D3D11.3 정밀도가 정해진 DXIL 연산: 더하기·빼기·곱하기·비교·정수·bit·Convert·floor류·
//   min·max는 0이고, 나누기·rsqrt·sqrt·exp2·log2·sin·cos는 functional spec 3.1절 값이다.
//   Reciprocal은 원문이 (1.0 / x)라 나누기다(DXIL에 rcp가 없다 — 개정 40).
// - (b) DXC 전개와 곱한 뒤 더하기(축약 여부를 드라이버가 정한다): 전개식에 (a) 오차를 전파한
// 값이다.
// - (c) 드라이버가 값을 정하는 연산: WARP에서 잰 오차에 여유를 둔 값이다.
// 값은 IG4 묶음 끝 첫 실행에서 쟀다(14.9.7절 "첫 실행 결과" — 개정 64).
namespace rocks::bake_material_warp {

struct WarpTolerance {
    // 허용하는 float 칸 수다.
    uint32 ulps = 0;
    // 허용하는 절대 오차다.
    float absolute = 0.0f;
};

// (a) 오차 0이다(정확한 연산 — 담기 연산도 정확하다).
inline constexpr WarpTolerance WarpExact{};
// (a) 나누기(2.5 ulp — Reciprocal 포함)·rsqrt(2 ulp)·sqrt(3 ulp — 위쪽으로 둔다)·exp2(3 ulp)다.
inline constexpr WarpTolerance WarpDivide{3, 0.0f};
inline constexpr WarpTolerance WarpRsqrt{2, 0.0f};
inline constexpr WarpTolerance WarpSqrt{3, 0.0f};
inline constexpr WarpTolerance WarpExp2{3, 0.0f};
// (a) log2: [0.5, 2] 밖은 3 ulp, 안은 절대 2^-21이다.
inline constexpr WarpTolerance WarpLog2{3, 4.76837158e-7f};
// (a) sin·cos: [−100π, 100π] 안 절대 0.0008이다.
inline constexpr WarpTolerance WarpSinCos{0, 0.0008f};
// (b) 전개식·곱한 뒤 더하기·보간이다(전개 단계마다 (a) 오차가 쌓인다 — 첫 실행에서 줄인다).
inline constexpr WarpTolerance WarpExpanded{64, 1.0e-6f};
// (b) 초월 전개(exp·log·log10·pow·atan2 — 안의 exp2·log2 오차가 결과 크기에 비례해 커진다)다.
inline constexpr WarpTolerance WarpTranscendentalExpanded{256, 1.0e-5f};
// (c) 드라이버가 정하는 연산(tan·asin·acos·atan·float %)이다(첫 실행 값에 여유).
inline constexpr WarpTolerance WarpDriverDefined{4096, 1.0e-4f};
// (c) 쌍곡 함수(sinh·cosh·tanh)다. D3D는 정밀도를 정하지 않고 WARP는 근사식을 쓴다: 경우 입력에서
// 잰 가장 큰 값은 상대 1.4e-3(cosh), 절대 7.9e-4(tanh)다. 상대 2^-9–2^-8(32768칸)과 절대 2^-10을
// 함께 준다.
inline constexpr WarpTolerance WarpHyperbolic{32768, 0.0009765625f};
// (c) Noise LUT 3D(함수 2 — 3D bilinear 표본)다. D3D는 filter 무게를 최소 8 bit subtexel로만
// 정한다: 축마다 무게 오차 2^-9 × 축 셋 × 이웃 texel 평면 값 차(6 이하) → 표본 한 번 약 0.035,
// × levels 합(1 + 1/2 + 1/4) × 출력 폭 2 → 0.125다(14.9.7절 "허용 오차", 개정 40 — 첫 실행에서
// WARP 값을 재어 줄인다).
inline constexpr WarpTolerance WarpLutVolume{0, 0.125f};

} // namespace rocks::bake_material_warp
