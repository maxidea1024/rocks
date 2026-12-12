// 화면 공간 산란 Burley AFIS의 상수다(Docs/Design/Renderer 32.9절 RS9b4 — UE
// SubsurfaceBurleyNormalized.ush·BurleyNormalizedSSSCommon.ush·PostProcessSubsurfaceCommon.ush·
// PostProcessSubsurface.usf, MonteCarlo.ush R2Sequence, RandomPCG.ush Rand3DPCG16). C++ CPU
// 기준(Renderer SubsurfaceBurley)과 HLSL CS(Deferred/SubsurfaceBurley.rsf)가 같은 값을 쓴다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_SUBSURFACE_BURLEY_UINT static const uint
#define ROCKS_SUBSURFACE_BURLEY_FLOAT static const float
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_SUBSURFACE_BURLEY_UINT inline constexpr rocks::uint32
#define ROCKS_SUBSURFACE_BURLEY_FLOAT inline constexpr float
#endif

// 픽셀 종류 비트다(UE TYPE_SEPARABLE·TYPE_BURLEY·TYPE_IN_VIEWPORT). 타일 종류 표지는 그 타일
// 픽셀들의 OR이다.
ROCKS_SUBSURFACE_BURLEY_UINT SubsurfacePixelTypeSeparable = 1;
ROCKS_SUBSURFACE_BURLEY_UINT SubsurfacePixelTypeBurley = 2;
ROCKS_SUBSURFACE_BURLEY_UINT SubsurfacePixelTypeInViewport = 4;
// atlas 열 4 a(구현 — Burley 0·Separable 1)를 Burley로 보는 허용 폭이다(UE
// GetSubsurfaceProfileUseBurley: |a − SSS_TYPE_BURLEY| < 0.01).
ROCKS_SUBSURFACE_BURLEY_FLOAT SubsurfaceBurleyTypeTolerance = 0.01f;
// 표본 수의 최댓값·최솟값이다(UE BURLEY_NUM_SAMPLES·BETA_LIMIT).
ROCKS_SUBSURFACE_BURLEY_UINT SubsurfaceBurleyMaxSamples = 64;
ROCKS_SUBSURFACE_BURLEY_UINT SubsurfaceBurleyMinSamples = 8;
// 목표 분산(UE VARIANCE_LEVEL)과 history 지수 가중(UE EXPONENTIAL_WEIGHT)이다.
ROCKS_SUBSURFACE_BURLEY_FLOAT SubsurfaceBurleyVarianceLevel = 0.0001f;
ROCKS_SUBSURFACE_BURLEY_FLOAT SubsurfaceBurleyExponentialWeight = 0.2f;
// mip 단계 상수(UE MIP_CONSTANT_FACTOR), 표본 mip 최댓값(UE clamp(·, 0, 5)), Setup 텍스처 mip 수
// 상한(UE min(6, …))이다.
ROCKS_SUBSURFACE_BURLEY_FLOAT SubsurfaceBurleyMipConstant = 0.0625f;
ROCKS_SUBSURFACE_BURLEY_UINT SubsurfaceBurleyMaxSampleMip = 5;
ROCKS_SUBSURFACE_BURLEY_UINT SubsurfaceBurleySetupMipLimit = 6;
// Pdf 아래 한계(UE CLAMP_PDF)·반경 아래 한계(UE max(root, 0.00001))·확산 profile 아래 한계(UE
// 0.000000000001f)다.
ROCKS_SUBSURFACE_BURLEY_FLOAT SubsurfaceBurleyMinPdf = 0.00001f;
ROCKS_SUBSURFACE_BURLEY_FLOAT SubsurfaceBurleyMinRadius = 0.00001f;
ROCKS_SUBSURFACE_BURLEY_FLOAT SubsurfaceBurleyMinProfile = 0.000000000001f;
// 반경 근사(UE RadiusRootFindByApproximation: D × ((2 − 2.6)x − 2) × ln(1 − x))의 기울기·상수다.
ROCKS_SUBSURFACE_BURLEY_FLOAT SubsurfaceBurleyRadiusSlope = 2.0f - 2.6f;
ROCKS_SUBSURFACE_BURLEY_FLOAT SubsurfaceBurleyRadiusOffset = 2.0f;
// 에너지 보정 분모(UE 1 ÷ 0.99995)와 opacity lerp 문턱(UE SSSS_OPACITY_THRESHOLD_EPS)이다.
ROCKS_SUBSURFACE_BURLEY_FLOAT SubsurfaceBurleyEnergyNormalization = 0.99995f;
ROCKS_SUBSURFACE_BURLEY_FLOAT SubsurfaceBurleyOpacityThreshold = 0.1f;
// control variate 휘도의 gamma(UE pow(·, 1 / 2.2))다.
ROCKS_SUBSURFACE_BURLEY_FLOAT SubsurfaceBurleyGamma = 2.2f;
// R2 수열의 걸음 a = (1/φ, 1/φ²)다(UE R2Sequence — float 식 frac(a × 번호), φ = 1.324717957244746).
// UE는 셰이더 안에서 float φ로 나눠 a를 만든다. 그 float 값(1/φ_f, 1/(φ_f × φ_f) — 정확히 그
// float)을 상수로 둔다: 컴파일러마다 상수 접기 정밀도가 달라(FXC는 더 정밀하게 접어 1 ulp 다른 a를
// 냈다 — 번호 6만대에서 표본 위치가 어긋남, D3D11 측정) 식으로 두면 장치마다 표본열이 갈린다.
ROCKS_SUBSURFACE_BURLEY_FLOAT SubsurfaceBurleyR2StepX = 0.75487762689590454f;
ROCKS_SUBSURFACE_BURLEY_FLOAT SubsurfaceBurleyR2StepY = 0.56984025239944458f;
// Rand3DPCG16의 LCG 곱·더함(UE RandomPCG.ush — Numerical Recipes)과 16 bit 자리 이동이다.
ROCKS_SUBSURFACE_BURLEY_UINT SubsurfaceBurleyPcgMultiplier = 1664525u;
ROCKS_SUBSURFACE_BURLEY_UINT SubsurfaceBurleyPcgIncrement = 1013904223u;
ROCKS_SUBSURFACE_BURLEY_UINT SubsurfaceBurleyPcgShift = 16;
// 상수 controls.y 비트다: HalfRes(표본 mip −1, 실제 분포 분산), profile id cache, bilateral 법선(UE
// BILATERAL_FILTER_KERNEL_FUNCTION_DEPTH_AND_NORMAL), passthrough setup(종류 표지를 쓰지 않는다).
// mip을 쓸지는 셰이더가 AFIS 개수와 문턱으로 정한다(UE ShouldGenerateMipmaps).
ROCKS_SUBSURFACE_BURLEY_UINT SubsurfaceBurleyFlagHalfRes = 1;
ROCKS_SUBSURFACE_BURLEY_UINT SubsurfaceBurleyFlagProfileIdCache = 2;
ROCKS_SUBSURFACE_BURLEY_UINT SubsurfaceBurleyFlagBilateralNormal = 4;
ROCKS_SUBSURFACE_BURLEY_UINT SubsurfaceBurleyFlagPassthrough = 8;
// PassOne·PassTwo가 velocity 텍스처를 읽는다(32.9.5절 RS9b4b — 없으면 카메라 이동만, GTAO 시간
// 필터와 같다).
ROCKS_SUBSURFACE_BURLEY_UINT SubsurfaceBurleyFlagVelocity = 16;
// 과거 screen 위치가 이 값 이상이면 OffScreen이다(UE GetHistoryState max(|x|, |y|) >= 1).
ROCKS_SUBSURFACE_BURLEY_FLOAT SubsurfaceBurleyOffScreenLimit = 1.0f;
// 분리형 CS 표지 비트(SubsurfaceSeparableLayout.h SubsurfaceSeparableFlag*와 겹치지 않는 값):
// 중심 profile이 Burley면 쓰지 않는다(강제 분리형이 아닐 때 — UE MainIndirectDispatchCS).
ROCKS_SUBSURFACE_BURLEY_UINT SubsurfaceSeparableFlagSkipBurley = 8;
// Burley setup(분리형 상수 controls.y)의 profile id cache 쓰기 비트다(SubsurfaceSeparableFlag*와
// 겹치지 않는 값 — Burley CS의 SubsurfaceBurleyFlagProfileIdCache와 다른 상수 묶음이다).
ROCKS_SUBSURFACE_BURLEY_UINT SubsurfaceSeparableFlagProfileIdCache = 16;

ROCKS_SHADER_STATIC_ASSERT(SubsurfaceBurleyMinSamples <= SubsurfaceBurleyMaxSamples,
                           "the Burley sample count range is ordered");
ROCKS_SHADER_STATIC_ASSERT(SubsurfaceBurleyMaxSampleMip < SubsurfaceBurleySetupMipLimit,
                           "Burley samples read an existing setup mip");

#undef ROCKS_SUBSURFACE_BURLEY_UINT
#undef ROCKS_SUBSURFACE_BURLEY_FLOAT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
