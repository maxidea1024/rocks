#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Renderer/VirtualShadowProjection.h>

namespace rocks::render {

struct RenderLightDesc;

// 방향광의 clipmap 단계 하나다(Docs/Design/VirtualShadows 2.2절). 단계 L은 카메라 둘레 2^(L+1) cm를
// 맡고, 투영의 반폭은 그 두 배다. 중심은 맡는 반지름의 배수(페이지 32개 단위)로만 움직이므로,
// 카메라가 움직여도 겹치는 페이지의 내용은 그대로이고 주소만 달라진다.
struct VirtualShadowClipmapLevel {
    int32 level = 0;
    // 중심의 자리다. 광원 기저의 x와 −y(맵의 아래쪽)를 맡는 반지름으로 센 정수다.
    int64 centerX = 0;
    int64 centerY = 0;
    // 깊이 중심(광원 기저의 z, cm)이다. 그 단계의 캐시를 버릴 때까지 바꾸지 않는다.
    double depthCenter = 0.0;
    VirtualShadowProjection projection;
};

// 단계가 맡는 반지름(cm)이다.
ROCKS_RENDERER_API double VirtualShadowClipmapRadius(int32 level) noexcept;

// 카메라의 광원 기저 z(cm)다. 새로 만드는 단계의 깊이 중심이다.
ROCKS_RENDERER_API double VirtualShadowCameraDepth(const RenderLightDesc& light,
                                                   const Vec3d& cameraLocation) noexcept;

// 저장한 깊이 중심을 계속 쓸 수 있는가다. 거짓이면 그 단계의 페이지를 모두 버리고 깊이 중심을
// VirtualShadowCameraDepth로 새로 정한다(4.2절).
ROCKS_RENDERER_API bool VirtualShadowDepthHolds(int32 level, double cameraDepth,
                                                double depthCenter) noexcept;

// 단계 하나를 만든다. light는 directional이어야 한다.
//
// 사용 예(처음 만들 때):
//   const double depth = VirtualShadowCameraDepth(light, camera);
//   const VirtualShadowClipmapLevel level = MakeVirtualShadowClipmapLevel(light, camera, 6, depth);
ROCKS_RENDERER_API VirtualShadowClipmapLevel
MakeVirtualShadowClipmapLevel(const RenderLightDesc& light, const Vec3d& cameraLocation,
                              int32 level, double depthCenter) noexcept;

// 바로 다음(한 단계 성긴) 단계에서 같은 자리를 덮는 페이지로 가는 이동이다: 다음 단계의 페이지 =
// (이 단계의 페이지 >> 1) + 이동. 이 단계의 모든 페이지가 다음 단계의 맵 안에 든다. next.level은
// current.level + 1이고 같은 카메라로 만든 것이어야 한다.
ROCKS_RENDERER_API IntVec2 VirtualShadowNextLevelOffset(
    const VirtualShadowClipmapLevel& current, const VirtualShadowClipmapLevel& next) noexcept;

// 같은 단계의 지난 맵에서 지금 맵으로 페이지 주소를 옮기는 이동을 out에 넣는다: 지금의 페이지 =
// 지난 페이지 + 이동. 겹치는 페이지가 하나도 없으면 거짓을 돌려주고 out은 그대로다. 두 맵의 광원
// 방향은 같아야 한다.
ROCKS_RENDERER_API bool VirtualShadowClipmapPageShift(const VirtualShadowClipmapLevel& previous,
                                                      const VirtualShadowClipmapLevel& current,
                                                      IntVec2& out) noexcept;

} // namespace rocks::render
