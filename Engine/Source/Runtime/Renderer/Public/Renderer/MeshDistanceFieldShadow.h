#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Renderer/MeshDistanceFieldSampling.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

// 이보다 작은 빛의 몫은 다 가려진 것이다.
inline constexpr double DistanceFieldShadowMinimum = 0.01;

// 객체 하나의 거리장이 광선을 얼마나 가리는가의 CPU 짝이다(Docs/Design/Renderer 37.5i절 —
// DistanceField/DistanceFieldShadowTrace.rsh와 같은 식을 double로 계산한다). 돌려주는 값은 닿는
// 빛의 몫(0–1)이고, 여러 객체의 결과는 가장 작은 값이다.
//
// world 광선이다. direction은 단위 벡터이고 maxDistance는 cm다. objectRow·mips·residentMips의 뜻은
// DistanceToObjectSurface와 같다. residentMips가 0이면 1이다.
//
// 사용 예:
//   const double visibility =
//       TraceDistanceFieldObjectShadow(row, mips, 3, surface + toLight * 2.0, toLight, 20000.0);
ROCKS_RENDERER_API double TraceDistanceFieldObjectShadow(Span<const shader::ShaderFloat4> objectRow,
                                                         Span<const MeshDistanceFieldMipBytes> mips,
                                                         uint32 residentMips, const Vec3d& start,
                                                         const Vec3d& direction,
                                                         double maxDistance) noexcept;

} // namespace rocks::render
