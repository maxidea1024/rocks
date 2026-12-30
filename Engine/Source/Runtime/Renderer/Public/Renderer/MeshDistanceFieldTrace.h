#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Renderer/MeshDistanceFieldSampling.h>
#include <ShaderCore/ShaderParameterTypes.h>

// 객체 하나의 거리장을 따라가는 광선 추적의 CPU 짝이다(Docs/Design/Renderer 37.5d절 —
// DistanceField/DistanceFieldObjectTrace.rsh와 같은 식을 double로 계산한다).
//
// 사용 예:
//   const DistanceFieldObjectHit hit =
//       TraceDistanceFieldObject(row, mips, 2, start, direction, 10000.0);
//   if (hit.found) {
//       const Vec3d normal = DistanceFieldObjectHitNormal(row, mips, 2,
//                                                         start + direction * hit.distance);
//   }
namespace rocks::render {

struct DistanceFieldObjectHit {
    bool found = false;
    // 시작에서 맞은 자리까지의 거리(cm)다. 맞지 않으면 최대 거리다.
    double distance = 0.0;
    uint32 steps = 0;
};

// world 광선이다. direction은 단위 벡터이고 maxDistance는 cm다. objectRow·mips·residentMips의 뜻은
// DistanceToObjectSurface와 같다. residentMips가 0이면 맞지 않는다.
ROCKS_RENDERER_API DistanceFieldObjectHit TraceDistanceFieldObject(
    Span<const shader::ShaderFloat4> objectRow, Span<const MeshDistanceFieldMipBytes> mips,
    uint32 residentMips, const Vec3d& start, const Vec3d& direction, double maxDistance) noexcept;

// 맞은 자리의 바깥 방향이다(world 단위 벡터, 올라온 것 가운데 가장 고운 mip). 기울기가 없으면 +Z다.
ROCKS_RENDERER_API Vec3d DistanceFieldObjectHitNormal(Span<const shader::ShaderFloat4> objectRow,
                                                      Span<const MeshDistanceFieldMipBytes> mips,
                                                      uint32 residentMips,
                                                      const Vec3d& position) noexcept;

} // namespace rocks::render
