#pragma once

#include <Base/Types.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>

namespace rocks::render {

struct RenderLightDesc;

// 가상 그림자 맵 하나의 투영이다(Docs/Design/VirtualShadows 2장). 깊이는 가까울수록
// 크다(reversed-Z).
//
// - 직교(방향광): clip = (x · scale, y · scale, 0.5 − z ÷ depthRange ÷ 2, 1)이다. 광원 쪽 끝이 1,
//   먼 쪽 끝이 0이다.
// - 원근(지역 광원): clip = (x · scale, y · scale, nearZ, z)다. 깊이는 nearZ ÷ z이고 먼 면이 없다.
//
// x, y, z는 origin에서의 상대 위치를 광원 기저로 잰 값이다. 상대 위치만 곱하므로 origin이 세계의
// 원점에서 멀어도 정밀도를 잃지 않는다.
struct VirtualShadowProjection {
    // 방향광은 단계의 중심(깊이 중심 포함), 지역 광원은 광원의 위치다.
    Vec3d origin;
    // axisZ는 빛이 나아가는 방향, axisY는 맵의 위쪽이다.
    Vec3d axisX{1.0, 0.0, 0.0};
    Vec3d axisY{0.0, 1.0, 0.0};
    Vec3d axisZ{0.0, 0.0, 1.0};
    bool orthographic = false;
    // 직교는 1 ÷ 반폭, 원근은 cot(반화각)이다.
    double scale = 1.0;
    // 직교만 쓴다. 깊이 중심에서 앞뒤로 이만큼(cm)을 담는다.
    double depthRange = 1.0;
    // 원근만 쓴다(cm).
    double nearZ = 1.0;
};

// 세계의 점을 clip 좌표로 옮긴다. 원근에서 광원 뒤의 점은 w가 0 이하다.
ROCKS_RENDERER_API Vec4d VirtualShadowClipOf(const VirtualShadowProjection& projection,
                                             const Vec3d& worldPoint) noexcept;

// (세계의 점 − origin)을 clip으로 옮기는 행렬이다. VirtualShadowClipOf와 같은 값을 낸다.
//
// 사용 예:
//   const Mat4d toClip = VirtualShadowOriginToClip(projection);
//   const Vec3d local = point - projection.origin;
//   const Vec4d clip = toClip.TransformVector4(Vec4d(local.x, local.y, local.z, 1.0));
ROCKS_RENDERER_API Mat4d
VirtualShadowOriginToClip(const VirtualShadowProjection& projection) noexcept;

// clip 좌표가 맵의 어느 texel인지다(mip 0 기준, 왼쪽 위가 0). [0, 16384) 밖이면 맵 밖이다. w는
// 0보다 커야 한다.
ROCKS_RENDERER_API Vec2d VirtualShadowTexelOf(const Vec4d& clip) noexcept;

// 깊이 z에서 mip 0의 texel 하나가 덮는 폭(cm)이다. 직교는 z와 상관없다.
ROCKS_RENDERER_API double VirtualShadowTexelSize(const VirtualShadowProjection& projection,
                                                 double depth) noexcept;

// 지역 광원의 맵 수다. spot은 1, point와 rect는 6, directional은 0이다(clipmap을 쓴다 —
// VirtualShadowClipmap.h).
ROCKS_RENDERER_API uint32 VirtualShadowLocalMapCount(const RenderLightDesc& light) noexcept;

// 지역 광원의 맵 하나의 투영이다. spot은 바깥 원뿔을 담고, point와 rect는 면 map의 90°
// 투영이다(면의 순서는 ShadowPointFaceCount). map은 VirtualShadowLocalMapCount보다 작아야 한다.
ROCKS_RENDERER_API VirtualShadowProjection
MakeVirtualShadowLocalProjection(const RenderLightDesc& light, uint32 map) noexcept;

} // namespace rocks::render
