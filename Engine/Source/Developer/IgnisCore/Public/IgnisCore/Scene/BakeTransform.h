#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 굽기 장면의 지역 → world 변환이다(Docs/Design/Ignis 14.8.3절). 장면 원점(BakeScene::origin)
// 기준이라 float로 충분하다. 행렬 행·열 규약 없이 축 벡터로 담는다:
// world = x·axisX + y·axisY + z·axisZ + translation.
//
// 예(지역 점 p의 world 위치):
//   const Vec3 world = transform.axisX * p.x + transform.axisY * p.y + transform.axisZ * p.z +
//                      transform.translation;
struct BakeTransform {
    Vec3 axisX{1.0f, 0.0f, 0.0f};
    Vec3 axisY{0.0f, 1.0f, 0.0f};
    Vec3 axisZ{0.0f, 0.0f, 1.0f};
    Vec3 translation;

    friend constexpr bool operator==(const BakeTransform&, const BakeTransform&) noexcept = default;
};

} // namespace rocks
