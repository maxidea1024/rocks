// subsurface profile atlas 배치와 인코딩 값, profile 셰이딩 상수·view 표지다(Docs/Design/Renderer
// 32.6.1·32.6.5·32.6.13절, UE SubsurfaceProfile.cpp:368–437의 SSSS_*·ENC_* 정의). C++ atlas 행
// 계산(Renderer SubsurfaceProfileAtlas)·CPU 조명 기준과 HLSL 해독이 같은 값을 쓴다. 배치를
// 바꾸면 32.6.1절 표· 셰이더·CPU 행 계산을 함께 바꾼다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_SUBSURFACE_UINT static const uint
#define ROCKS_SUBSURFACE_FLOAT static const float
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_SUBSURFACE_UINT inline constexpr rocks::uint32
#define ROCKS_SUBSURFACE_FLOAT inline constexpr float
#endif

// 행 하나의 texel 열 번호다. 행 = profile 하나(행 0은 기본 사람 피부).
// rgb = Tint, a = WorldUnitScale × SubsurfaceWorldUnitScaleEncode.
ROCKS_SUBSURFACE_UINT SubsurfaceTintScaleColumn = 0;
// rgba = 표면 albedo, a = 표본 채널(설정 render.subsurface.profile.sampling_channel)이 고른 채널
// 값.
ROCKS_SUBSURFACE_UINT SubsurfaceSurfaceAlbedoColumn = 1;
// rgba = DMFP(mm) × SubsurfaceDiffuseMeanFreePathEncode, a = 표본 채널 값.
ROCKS_SUBSURFACE_UINT SubsurfaceDiffuseMeanFreePathColumn = 2;
// r = ExtinctionScale × SubsurfaceExtinctionScaleEncode, g = NormalScale, b =
// (ScatteringDistribution
// + 1) / 2, a = 1 / IOR.
ROCKS_SUBSURFACE_UINT SubsurfaceTransmissionColumn = 3;
// rgb = BoundaryColorBleed, a = 구현(SubsurfaceTypeBurley·SubsurfaceTypeSeparable).
ROCKS_SUBSURFACE_UINT SubsurfaceBoundaryColorBleedColumn = 4;
// r = Roughness0 / 2, g = Roughness1 / 2, b = LobeMix, a = 평균 거칠기 / 2(rg·a는 [0, 1]로 자름).
ROCKS_SUBSURFACE_UINT SubsurfaceDualSpecularColumn = 5;
// 분리형 커널 셋(중심 + 양의 절반 표본 — rgb = 가중, a = 위치 ÷ SubsurfaceKernelTableMaxA ×
// ScatterRadius / SubsurfaceRadiusScale)이다.
ROCKS_SUBSURFACE_UINT SubsurfaceKernel0Column = 6;
ROCKS_SUBSURFACE_UINT SubsurfaceKernel0Size = 13;
ROCKS_SUBSURFACE_UINT SubsurfaceKernel1Column = 19;
ROCKS_SUBSURFACE_UINT SubsurfaceKernel1Size = 9;
ROCKS_SUBSURFACE_UINT SubsurfaceKernel2Column = 28;
ROCKS_SUBSURFACE_UINT SubsurfaceKernel2Size = 6;
ROCKS_SUBSURFACE_UINT SubsurfaceKernelTotalSize = 28;
// 투과 profile(rgb = Burley 투과 × TransmissionTintColor, a = exp(−거리 × ExtinctionScale), 마지막
// 칸 0)이다. 칸 i의 거리는 i / 크기 × SubsurfaceMaxTransmissionProfileDistance(cm)다.
ROCKS_SUBSURFACE_UINT SubsurfaceTransmissionProfileColumn = 34;
ROCKS_SUBSURFACE_UINT SubsurfaceTransmissionProfileSize = 32;
// 행의 texel 수와 텍스처의 최소 행 수(UE — 다시 만드는 일을 줄인다)다.
ROCKS_SUBSURFACE_UINT SubsurfaceAtlasWidth = 66;
ROCKS_SUBSURFACE_UINT SubsurfaceAtlasMinRows = 64;
// 구현 표지(BOUNDARY_COLOR_BLEED a — UE SSS_TYPE_BURLEY·SSS_TYPE_SSSS)다.
ROCKS_SUBSURFACE_UINT SubsurfaceTypeBurley = 0;
ROCKS_SUBSURFACE_UINT SubsurfaceTypeSeparable = 1;

// 인코딩 배율이다(해독은 역수를 곱한다). UE와 같은 float 식이라 값이 bit까지 같다.
ROCKS_SUBSURFACE_FLOAT SubsurfaceWorldUnitScaleEncode = 0.02f;
ROCKS_SUBSURFACE_FLOAT SubsurfaceDiffuseMeanFreePathEncode = 0.01f * 0.2f;
ROCKS_SUBSURFACE_FLOAT SubsurfaceExtinctionScaleEncode = 0.01f;
// 투과 profile이 덮는 최대 거리(cm)다.
ROCKS_SUBSURFACE_FLOAT SubsurfaceMaxTransmissionProfileDistance = 5.0f;
// 이중 반사 거칠기의 최댓값(인코딩 분모)이다.
ROCKS_SUBSURFACE_FLOAT SubsurfaceMaxDualSpecularRoughness = 2.0f;
// 커널 a를 [0, 1]에 넣는 분모 둘이다(UE TableMaxA·SUBSURFACE_RADIUS_SCALE).
ROCKS_SUBSURFACE_FLOAT SubsurfaceKernelTableMaxA = 3.0f;
ROCKS_SUBSURFACE_FLOAT SubsurfaceRadiusScale = 1024.0f;

// 이중 반사 lobe 해독이다(32.6.13절 RS9b2a — UE GetSubsurfaceProfileDualSpecular,
// SubsurfaceProfileCommon.ush:82–95): 배율 = lerp(1, 열 5 값 × 최대 거칠기, saturate((opacity −
// 문턱) × fade 배율)), lobe 0 거칠기 하한(UE "specular explosion" 방지)이다.
ROCKS_SUBSURFACE_FLOAT SubsurfaceDualSpecularOpacityThreshold = 0.1f;
ROCKS_SUBSURFACE_FLOAT SubsurfaceDualSpecularFadeScale = 10.0f;
ROCKS_SUBSURFACE_FLOAT SubsurfaceDualSpecularMinRoughness = 0.02f;

// View 상수 subsurfaceViewFlags bit다(32.6.13절 RS9b2a). DualSpecular: profile 반사가 atlas의 이중
// lobe다(Deferred view — UE FORWARD_SHADING 0, 그 view의 반투명 pass 포함). Forward+ view는 단일
// lobe다. Scattering: 산란 분리·재합성이 켜진 view다(RS9b2b).
ROCKS_SUBSURFACE_UINT SubsurfaceViewDualSpecular = 1;
ROCKS_SUBSURFACE_UINT SubsurfaceViewScattering = 2;

ROCKS_SHADER_STATIC_ASSERT(SubsurfaceKernel1Column ==
                               SubsurfaceKernel0Column + SubsurfaceKernel0Size,
                           "subsurface kernel 1 must follow kernel 0");
ROCKS_SHADER_STATIC_ASSERT(SubsurfaceKernel2Column ==
                               SubsurfaceKernel1Column + SubsurfaceKernel1Size,
                           "subsurface kernel 2 must follow kernel 1");
ROCKS_SHADER_STATIC_ASSERT(SubsurfaceKernelTotalSize == SubsurfaceKernel0Size +
                                                            SubsurfaceKernel1Size +
                                                            SubsurfaceKernel2Size,
                           "subsurface kernel total size must be the sum of the three kernels");
ROCKS_SHADER_STATIC_ASSERT(SubsurfaceTransmissionProfileColumn ==
                               SubsurfaceKernel0Column + SubsurfaceKernelTotalSize,
                           "subsurface transmission profile must follow the kernels");
ROCKS_SHADER_STATIC_ASSERT(SubsurfaceAtlasWidth == SubsurfaceTransmissionProfileColumn +
                                                       SubsurfaceTransmissionProfileSize,
                           "subsurface atlas width must end at the transmission profile");

#undef ROCKS_SUBSURFACE_UINT
#undef ROCKS_SUBSURFACE_FLOAT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
