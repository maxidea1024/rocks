#pragma once

#include <Core/Math/Vector3.h>

// UE GeometryCore ExactPredicates::Orient3<float>의 부호를 옮긴 것이다(Docs/Design/ClothSimulation
// 11.5.2절). convex hull(11.5.4절)과 면 묶음(11.5.5절)이 이 부호만 쓴다.
namespace rocks::cloth_convex {

// orient3d(a, b, c, d) = det[[a − d], [b − d], [c − d]](행마다 x, y, z)의 정확한 부호를 돌려준다.
// 1이면 d가 삼각형 (a, b, c)의 "보이는" 쪽이고(UE hull의 IsVisible), 0이면 네 점이 정확히 같은
// 평면이다. 입력은 float라 넘침·아래넘침이 없다.
// 예: ClothOrient3Sign(Vec3(0, 0, 0), Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1)) == −1.
ROCKS_CLOTH_API int32 ClothOrient3Sign(const Vec3& a, const Vec3& b, const Vec3& c,
                                       const Vec3& d) noexcept;

} // namespace rocks::cloth_convex
