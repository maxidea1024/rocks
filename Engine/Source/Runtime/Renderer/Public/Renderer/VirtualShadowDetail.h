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
// L에서는 끄는 거리가 2^(L + shift) cm보다 작으면 끈다. bias는 VirtualShadowClipmapBias다. 원근
// 화면에만 쓴다.
ROCKS_RENDERER_API int32 VirtualShadowWorldOffsetShift(double bias) noexcept;

// 단계 level에서 끄는 거리의 제곱과 견줄 값(cm²), 곧 4^(level + shift)다. 맵 자료의
// VirtualShadowMapWorldOffsetRange에 넣는다.
ROCKS_RENDERER_API double VirtualShadowWorldOffsetRange(int32 level, int32 shift) noexcept;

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

// 화소 하나가 방향광의 맵에서 읽는 범위의 반지름(texel)이다. 화면의 표면은 카메라까지의 거리의
// VirtualShadowDirectionalRayLength배만큼 광원 쪽으로 광선을 따라가므로(6.2절), 광원의 각반지름만큼
// 옆으로 움직인다. 이 안의 칸에 물체를 그려야 한다(받는 곳 mask — 3.4절).
inline constexpr double VirtualShadowDirectionalRayLength = 1.5;
ROCKS_RENDERER_API double VirtualShadowMaskRadius(const RenderLightDesc& light) noexcept;

// 받는 곳 mask를 쓰는 가장 큰 반지름(texel)이다. 이보다 넓게 읽으면 칸을 거의 다 켜게 되어 mask가
// 그리는 양을 줄이지 못한다.
inline constexpr double VirtualShadowMaxMaskRadius = 128.0;

// 표를 만들 가장 또렷한 mip을 [0, 7]에서 고른다. finest는 VirtualShadowFinestMip이다. previous는
// 지난 프레임의 값(없으면 VirtualShadowNoMip)이다. 또렷해지는 쪽은 바로 따르고, 성겨지는 쪽은 반
// 단계 넘게 벗어났을 때만 따른다. 값이 오갈 때마다 표의 크기를 바꾸지 않게 한다.
inline constexpr uint32 VirtualShadowNoMip = NumericLimits<uint32>::Max();
ROCKS_RENDERER_API uint32 SelectVirtualShadowFirstMip(double finest, uint32 previous) noexcept;

} // namespace rocks::render
