// 화면 공간 산란 setup·분리형 합성곱의 상수다(Docs/Design/Renderer 32.8.4절 RS9b3b — UE
// PostProcessSubsurface.usf SetupIndirectCS·MainIndirectDispatchCS, SeparableSSS.ush SSSSBlurPS,
// RandomInterleavedGradientNoise.ush, ShadingCommon.ush SSS_PROFILE_ID_INVALID). C++ CPU 기준
// (Renderer SubsurfaceSeparable)과 HLSL CS가 같은 값을 쓴다.
#pragma once

#include "ShaderStaticAssert.h"
#include "SubsurfaceTileLayout.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_SUBSURFACE_SEPARABLE_UINT static const uint
#define ROCKS_SUBSURFACE_SEPARABLE_FLOAT static const float
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_SUBSURFACE_SEPARABLE_UINT inline constexpr rocks::uint32
#define ROCKS_SUBSURFACE_SEPARABLE_FLOAT inline constexpr float
#endif

// 무효 profile 행이다(UE SSS_PROFILE_ID_INVALID — GBuffer D r = 1). 이 행의 이웃은 tint 1, mask
// 0이다.
ROCKS_SUBSURFACE_SEPARABLE_UINT SubsurfaceInvalidProfileRow = 255;
// 깊이 차 가중(UE SSSS_FOLLOW_SURFACE 1): s = saturate(분자 ÷ 분모 × SSSScaleZ × |깊이 차|)다.
ROCKS_SUBSURFACE_SEPARABLE_FLOAT SubsurfaceFollowSurfaceNumerator = 12000.0f;
ROCKS_SUBSURFACE_SEPARABLE_FLOAT SubsurfaceFollowSurfaceDenominator = 400000.0f;
// 가중 합의 0 나눔 방지 시작값이다(UE initColorInvDiv). 합이 이 값 그대로면 결과는 중심 색이다.
ROCKS_SUBSURFACE_SEPARABLE_FLOAT SubsurfaceInitialColorInvDiv = 0.00001f;
// FullRes setup 깊이 잡음의 분모다(UE: 깊이 + IGN × 깊이 ÷ 1024 — 반정밀 가수 10비트).
ROCKS_SUBSURFACE_SEPARABLE_FLOAT SubsurfaceDepthNoiseDivisor = 1024.0f;
// UE InterleavedGradientNoise(uv, FrameId)의 프레임 offset(픽셀 — uv += FrameId × (47, 17) ×
// 0.695)이다. Rocks ScreenNoise.rsh의 프레임 회전과 다르다(UE 산란 setup 식을 그대로 둔다).
ROCKS_SUBSURFACE_SEPARABLE_FLOAT SubsurfaceNoiseFrameStepX = 47.0f * 0.695f;
ROCKS_SUBSURFACE_SEPARABLE_FLOAT SubsurfaceNoiseFrameStepY = 17.0f * 0.695f;
// CS 한 그룹(타일 하나 — SubsurfaceTileSize²)의 스레드 수다. 1차원이다(32.8.3절 WARP 규칙).
ROCKS_SUBSURFACE_SEPARABLE_UINT SubsurfaceSeparableThreads = 64;
// 상수 controls.y 비트다: setup HalfRes, setup passthrough(알파를 mask로), 분리형 세로(출력 알파를
// mask로).
ROCKS_SUBSURFACE_SEPARABLE_UINT SubsurfaceSeparableFlagHalfRes = 1;
ROCKS_SUBSURFACE_SEPARABLE_UINT SubsurfaceSeparableFlagPassthrough = 2;
ROCKS_SUBSURFACE_SEPARABLE_UINT SubsurfaceSeparableFlagVertical = 4;
// 재합성 모드(상수 controls.x — 32.8.5절 RS9b3c)다: Bypass(산란 없이 재구성 — UE
// SUBSURFACE_RECOMBINE_MODE_NO_SCATTERING), FullRes(LerpFactor 1), HalfRes(UE ComputeFullResLerp).
ROCKS_SUBSURFACE_SEPARABLE_UINT SubsurfaceRecombineModeBypass = 0;
ROCKS_SUBSURFACE_SEPARABLE_UINT SubsurfaceRecombineModeFullRes = 1;
ROCKS_SUBSURFACE_SEPARABLE_UINT SubsurfaceRecombineModeHalfRes = 2;
// HalfRes 섞기 비율(UE ComputeFullResLerp)은 saturate(PixelSizeRadius − 4) × saturate(opacity ×
// 10)이다.
ROCKS_SUBSURFACE_SEPARABLE_FLOAT SubsurfaceFullResLerpPixelSize = 4.0f;
ROCKS_SUBSURFACE_SEPARABLE_FLOAT SubsurfaceFullResLerpOpacityScale = 10.0f;
// 산란 결과 재정규화(rgb ÷ max(a, 이 값))의 알파 하한이다(UE SubsurfaceRecombinePS 0.00001).
ROCKS_SUBSURFACE_SEPARABLE_FLOAT SubsurfaceRecombineMinAlpha = 0.00001f;

ROCKS_SHADER_STATIC_ASSERT(SubsurfaceSeparableThreads == SubsurfaceTileSize * SubsurfaceTileSize,
                           "a separable subsurface group covers one tile");

#undef ROCKS_SUBSURFACE_SEPARABLE_UINT
#undef ROCKS_SUBSURFACE_SEPARABLE_FLOAT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
