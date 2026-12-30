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

// View 상수 viewFlags의 subsurface bit다(32.6.13절 RS9b2a). DualSpecular: profile 반사가 atlas의 이중
// lobe다(Deferred view — UE FORWARD_SHADING 0, 그 view의 반투명 pass 포함). Forward+ view는 단일
// lobe다. Scattering: 산란 분리·재합성이 켜진 view다(RS9b2b).
ROCKS_SUBSURFACE_UINT SubsurfaceViewDualSpecular = 1;
ROCKS_SUBSURFACE_UINT SubsurfaceViewScattering = 2;

// 투과 광학 깊이다(32.6.19절 RS9b2c1 — UE TransmissionThickness.ush CalculateOpticalDepth·
// CalculateEncodedOpticalDepth): 법선 축소 배율(UE NormalScale × 0.5 — 위치 축소와 광학 깊이에 같이
// 쓴다), 광학 깊이 clamp 범위와 그 뒤에 더하는 값, Poisson 표본 수(UE PoissonMethod 4 — 원판 표
// 15–30)다. 표본 반경은 그림자 atlas texel 하나(UE ShadowBufferSize.w)다.
ROCKS_SUBSURFACE_FLOAT SubsurfaceTransmissionNormalScaleFactor = 0.5f;
ROCKS_SUBSURFACE_FLOAT SubsurfaceOpticalDepthMin = 0.15f;
ROCKS_SUBSURFACE_FLOAT SubsurfaceOpticalDepthMax = 5.0f;
ROCKS_SUBSURFACE_FLOAT SubsurfaceOpticalDepthOffset = 0.25f;
ROCKS_SUBSURFACE_UINT SubsurfaceTransmissionSampleCount = 16;

// 투과 Poisson 원판(UE PoissonDisk[15..30] — 순서도 같다)이다.
#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_SUBSURFACE_POINT(x, y) float2(x, y)
static const float2 SubsurfaceTransmissionPoissonDisk[] = {
#else
#define ROCKS_SUBSURFACE_POINT(x, y) {x, y}
inline constexpr float SubsurfaceTransmissionPoissonDisk[SubsurfaceTransmissionSampleCount][2] = {
#endif
    ROCKS_SUBSURFACE_POINT(0.4036454f, -0.793536f),
    ROCKS_SUBSURFACE_POINT(0.3826454f, -0.2730118f),
    ROCKS_SUBSURFACE_POINT(-0.04124885f, -0.5971786f),
    ROCKS_SUBSURFACE_POINT(-0.3709261f, -0.9179904f),
    ROCKS_SUBSURFACE_POINT(-0.3795351f, -0.3353493f),
    ROCKS_SUBSURFACE_POINT(-0.3154466f, 0.1069074f),
    ROCKS_SUBSURFACE_POINT(-0.7671808f, -0.6143452f),
    ROCKS_SUBSURFACE_POINT(-0.4865215f, 0.6395131f),
    ROCKS_SUBSURFACE_POINT(0.2359872f, 0.1510548f),
    ROCKS_SUBSURFACE_POINT(0.03092861f, 0.7309022f),
    ROCKS_SUBSURFACE_POINT(-0.82846f, -0.1055831f),
    ROCKS_SUBSURFACE_POINT(-0.8732378f, 0.3034171f),
    ROCKS_SUBSURFACE_POINT(0.9268684f, -0.116035f),
    ROCKS_SUBSURFACE_POINT(0.6980102f, 0.3764873f),
    ROCKS_SUBSURFACE_POINT(0.8239923f, -0.515003f),
    ROCKS_SUBSURFACE_POINT(0.5084407f, 0.7533528f),
};

// point 광원 투과(32.7절 RS9b2c2 — UE TransmissionThickness.ush:171–223)다: 표본 수, 소광 배율(UE
// ExtinctionScale × 10 / LightInvRadius — 두께 cm × 소광 × 10), 표본 방향이 Z축과 거의 평행할 때 cross 축을
// (1, 0, 0)으로 바꾸는 |d.z| 한계(32.6.13절 — UE는 0을 정규화해 NaN)다.
ROCKS_SUBSURFACE_UINT SubsurfacePointTransmissionSampleCount = 5;
ROCKS_SUBSURFACE_FLOAT SubsurfacePointExtinctionScale = 10.0f;
ROCKS_SUBSURFACE_FLOAT SubsurfacePointAxisParallelLimit = 0.999f;

// point 투과 원판(UE ShadowProjectionCommon.ush:64–71 DiscSamples5 — 반경 2.5, 순서도 같다)이다.
#if defined(ROCKS_SHADER_MODEL_MAJOR)
static const float2 SubsurfacePointTransmissionDisk[] = {
#else
inline constexpr float SubsurfacePointTransmissionDisk[SubsurfacePointTransmissionSampleCount][2] = {
#endif
    ROCKS_SUBSURFACE_POINT(0.000000f, 2.500000f),
    ROCKS_SUBSURFACE_POINT(2.377641f, 0.772542f),
    ROCKS_SUBSURFACE_POINT(1.469463f, -2.022543f),
    ROCKS_SUBSURFACE_POINT(-1.469463f, -2.022542f),
    ROCKS_SUBSURFACE_POINT(-2.377641f, 0.772543f),
};
#undef ROCKS_SUBSURFACE_POINT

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
