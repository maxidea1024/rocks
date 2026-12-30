// 화소별 산란(머티리얼의 MFP로 번지는 slab)의 GBuffer D 부호와 상수다(Docs/Design/LayeredSurface
// 11.1절 LS4a). C++ CPU 기준(Renderer SubsurfacePerPixel)과 HLSL이 같은 값을 쓴다.
#pragma once

#include "ShaderStaticAssert.h"
#include "SubsurfaceSeparableLayout.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_SUBSURFACE_PIXEL_UINT static const uint
#define ROCKS_SUBSURFACE_PIXEL_FLOAT static const float
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_SUBSURFACE_PIXEL_UINT inline constexpr rocks::uint32
#define ROCKS_SUBSURFACE_PIXEL_FLOAT inline constexpr float
#endif

// GBuffer D r의 profile 번호 자리에 쓰는 예약 번호다. profile 표는 이 번호를 쓰지 않는다.
ROCKS_SUBSURFACE_PIXEL_UINT SubsurfacePerPixelProfileRow = 254;
// 산란 거리 d(mm)의 부호다: (log2 d − 최솟값) ÷ 범위.
ROCKS_SUBSURFACE_PIXEL_FLOAT SubsurfacePerPixelLog2Minimum = -6.0f;
ROCKS_SUBSURFACE_PIXEL_FLOAT SubsurfacePerPixelLog2Range = 16.0f;
// 표본용 확산 평균 자유 경로를 정하는 기준 알베도다(LSD31).
ROCKS_SUBSURFACE_PIXEL_FLOAT SubsurfacePerPixelReferenceAlbedo = 0.8f;
// UE GetPerpendicularScalingFactor3D의 상수다.
ROCKS_SUBSURFACE_PIXEL_FLOAT SubsurfacePerPixelMeanFreePathScale = 0.6f;
// 화소마다 적분하는 분리형 커널의 값이다(UE GetSubsurfaceProfileKernel): 반지름 하한(mm), 대칭
// 표본 수가 문턱보다 많을 때와 아닐 때의 범위, 위치 배율이다.
ROCKS_SUBSURFACE_PIXEL_FLOAT SubsurfacePerPixelMinimumRadius = 1.0f;
ROCKS_SUBSURFACE_PIXEL_UINT SubsurfacePerPixelWideKernelSamples = 20;
ROCKS_SUBSURFACE_PIXEL_FLOAT SubsurfacePerPixelWideKernelRange = 3.0f;
ROCKS_SUBSURFACE_PIXEL_FLOAT SubsurfacePerPixelKernelRange = 2.0f;
ROCKS_SUBSURFACE_PIXEL_FLOAT SubsurfacePerPixelKernelPositionScale = 2.0f;
// 투과의 법선 축소 배율이다(기본 profile의 NormalScale).
ROCKS_SUBSURFACE_PIXEL_FLOAT SubsurfacePerPixelNormalScale = 0.08f;
// 평균 MFP의 하한(cm)이다.
ROCKS_SUBSURFACE_PIXEL_FLOAT SubsurfacePerPixelMinimumMeanFreePath = 0.00001f;

ROCKS_SHADER_STATIC_ASSERT(SubsurfacePerPixelProfileRow + 1u == SubsurfaceInvalidProfileRow,
                           "the per-pixel scatter row precedes the invalid row");

#undef ROCKS_SUBSURFACE_PIXEL_UINT
#undef ROCKS_SUBSURFACE_PIXEL_FLOAT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
