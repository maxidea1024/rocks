#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Renderer/VirtualShadowSettings.h>

// 화면 화소가 가상 그림자의 어느 단계나 mip을 읽는지 정하는 식이다(Docs/Design/VirtualShadows
// 2.2·2.3절). 셰이더(VirtualShadowCommon.rsh)가 요청할 때와 읽을 때 같은 식을 쓰고, CPU는 표의
// 크기를 정할 때 쓴다.
namespace rocks::render {

struct RenderLightDesc;
struct RenderView;
struct VirtualShadowScreen;

// 설정의 치우침이다. movement는 광원의 최근 움직임(0 멈춤 – 1 움직임 —
// VirtualShadowMapList::Movement)이고 두 값을 잇는다. 움직일 때의 값이 멈춘 때의 값보다 작으면 멈춘
// 때의 값을 쓴다.
// 광원의 shadowResolutionScale이 2면 한 단계 또렷해진다.
ROCKS_RENDERER_API double VirtualShadowSettingBias(const VirtualShadowResolutionBias& bias,
                                                   double movement,
                                                   float shadowResolutionScale) noexcept;

// 화면의 해상도와 시야각에서 나오는 치우침이다. 시야가 좁거나 화면이 크면 작아진다(또렷해진다).
ROCKS_RENDERER_API double VirtualShadowScreenBias(const RenderView& view) noexcept;

// 원근 화면에서 방향광의 단계를 고르는 치우침이다. 고른 단계가 그 점을 담지 못하는 일이 없게 0
// 아래로 내려가지 않는다. poolBias는 풀이 찰 때의 전역 치우침(0 이상 — 3.7절)이다.
ROCKS_RENDERER_API double VirtualShadowClipmapBias(double settingBias, double screenBias,
                                                   double poolBias) noexcept;

// 카메라에서 distance(cm)만큼 떨어진 점이 읽는 단계다. 단계 범위로 자르기 전 값이다. bias는
// VirtualShadowClipmapBias다.
ROCKS_RENDERER_API int32 VirtualShadowClipmapLevelAt(double distance, double bias) noexcept;

// 직교 화면의 점이 읽는 단계다. 화소 크기에 맞는 단계(settingBias + screenBias + poolBias)와 그
// 점을 담는 단계 가운데 성긴 쪽이다.
ROCKS_RENDERER_API int32 VirtualShadowOrthoClipmapLevelAt(double distance, double settingBias,
                                                          double screenBias,
                                                          double poolBias) noexcept;

// 방향광의 맵에서 WPO를 거리로 끄는 물체를 언제 WPO 없이 그리는지 정하는 값이다(9.7절). 단계
// L에서는 끄는 거리가 2^(L + shift) cm보다 작으면 끈다. bias는 VirtualShadowClipmapBias, lodBias는
// VirtualShadowSettings::worldOffsetLodBias다. 원근 화면에만 쓴다.
ROCKS_RENDERER_API int32 VirtualShadowWorldOffsetShift(double bias, int32 lodBias) noexcept;

// 단계 level에서 끄는 거리의 제곱과 견줄 값(cm²), 곧 4^(level + shift)다. 맵 자료의
// VirtualShadowMapWorldOffsetRange에 넣는다.
ROCKS_RENDERER_API double VirtualShadowWorldOffsetRange(int32 level, int32 shift) noexcept;

// 방향광의 단계 level을 읽는 표면들보다 광원에서 먼 쪽의 경계를, 그 맵의 깊이(가까울수록 크다)로 준
// 것이다(10.10절). 그 단계를 읽는 점은 camera에서 2^(level + 1 − bias) cm 안에 있다. 물체가 모두 이
// 경계의 너머면 그림자를 드리울 표면이 없다. 직교 화면은 단계를 치우침으로 좁히지 않으므로 bias에
// 0을 준다.
ROCKS_RENDERER_API double VirtualShadowDynamicDepthEnd(const VirtualShadowProjection& projection,
                                                       const Vec3d& camera, int32 level,
                                                       double bias) noexcept;

// 화면 화소 하나가 view 깊이 depth(cm)에서 덮는 폭(cm)이다. 직교 화면은 depth와 상관없다.
ROCKS_RENDERER_API double VirtualShadowPixelSize(const RenderView& view, double depth) noexcept;

// 지역 광원에서 화소 크기 pixelSize인 점이 읽는 mip이다. 자르기 전의 실수이고 읽을 때 내림한다.
// lightDepth는 맵의 축으로 잰 광원에서의 거리(cm), bias는 settingBias + poolBias다. 어느 mip이든 맵
// 전체를 담으므로 치우침은 음수여도 된다.
ROCKS_RENDERER_API double VirtualShadowLocalMip(const VirtualShadowProjection& projection,
                                                double lightDepth, double pixelSize,
                                                double bias) noexcept;

// 이 화면이 지역 광원 하나에서 읽을 수 있는 가장 또렷한 mip의 하한이다(실수). 감쇠 구 안의 어느
// 점도 VirtualShadowLocalMip이 이 값보다 작지 않다. 화면이 여럿이면 가장 작은 값을 쓴다.
ROCKS_RENDERER_API double
VirtualShadowFinestMip(const RenderView& view, const RenderLightDesc& light, double bias) noexcept;

// 방향광의 각반지름의 sin(0–1)이다. 광원마다의 배율(shadowSourceAngleFactor)을 곱한 값이다.
ROCKS_RENDERER_API double VirtualShadowSourceSine(const RenderLightDesc& light) noexcept;

// 받는 곳 mask(3.4·10.10절)를 쓰는 가장 큰 각반지름의 sin이다. 이보다 넓은 광원은 화소가 읽는
// 범위가 넓어 칸을 거의 다 켜게 되고, mask가 그리는 양을 줄이지 못한다. 화면의 값으로는 정하지
// 않는다. 시야각이 바뀔 때마다 페이지를 버리게 되기 때문이다. 빛이 지나는 표면은 광선을 이 폭까지
// 넓혀 쏜다(VirtualShadowRays.rsh의 VirtualShadowMaskedSinRadius와 같다).
inline constexpr double VirtualShadowMaxMaskSine = 0.02;

// 화소 하나가 방향광의 맵에서 읽는 범위의 반지름(texel)이다. 이 안의 칸에 물체를 그려야 한다.
struct VirtualShadowMaskReach {
    double radius = 0.0;
    // 빛이 지나는 표면의 화소다. 광선을 VirtualShadowMaxMaskSine까지 넓혀 쏜다.
    double thick = 0.0;
};

// 화면의 표면은 카메라까지의 거리의 VirtualShadowDirectionalRayLength배만큼 광원 쪽으로 광선을
// 따라간다(6.2절).
inline constexpr double VirtualShadowDirectionalRayLength = 1.5;

// 각반지름의 sin이 sourceSine인 방향광의 맵에서, screen의 화소가 읽는 범위다. texelSize는 그 맵의
// texel 폭(cm)이다. 광원의 폭만큼 벌어지는 광선, 화면의 깊이를 따라 건너뛰는 거리, 점을 법선 쪽으로
// 미는 거리, texel 흩뜨리기를 모두 더한다. clipmap의 마지막 단계에는 맞지 않는다(그 앞의 단계에서는
// 점이 카메라에서 4096 texel 안에 있다).
//
// 사용 예:
//   const VirtualShadowMaskReach reach =
//       VirtualShadowMaskReachOf(map.sourceSine, texelSize, VirtualShadowScreenOf(view, settings));
ROCKS_RENDERER_API VirtualShadowMaskReach VirtualShadowMaskReachOf(
    double sourceSine, double texelSize, const VirtualShadowScreen& screen) noexcept;

// 표를 만들 가장 또렷한 mip을 [0, 7]에서 고른다. finest는 VirtualShadowFinestMip이다. previous는
// 지난 프레임의 값(없으면 VirtualShadowNoMip)이다. 또렷해지는 쪽은 바로 따르고, 성겨지는 쪽은 반
// 단계 넘게 벗어났을 때만 따른다. 값이 오갈 때마다 표의 크기를 바꾸지 않게 한다.
inline constexpr uint32 VirtualShadowNoMip = NumericLimits<uint32>::Max();
ROCKS_RENDERER_API uint32 SelectVirtualShadowFirstMip(double finest, uint32 previous) noexcept;

} // namespace rocks::render
