#pragma once

#include <Core/Containers/Span.h>
#include <PolyteBuild/PolyteClusterSet.h>

// 점과 구를 감싸는 구다(Docs/Design/Polyte 2.4절 5).
namespace rocks::polyte_build {

// 점을 모두 감싸는 구다. 반지름은 double로 잰 거리보다 작지 않게 올린다. 점이 없으면 0이다.
PolyteSphere EnclosePoints(Span<const Vec3> points) noexcept;

// 구를 모두 감싸는 구다: 구마다 (가운데 사이 거리 + 반지름) ≤ 결과 반지름이 double로 성립한다.
PolyteSphere EncloseSpheres(Span<const PolyteSphere> spheres) noexcept;

// 두 점 사이 거리를 double로 잰다.
double PointDistance(const Vec3& a, const Vec3& b) noexcept;

} // namespace rocks::polyte_build
