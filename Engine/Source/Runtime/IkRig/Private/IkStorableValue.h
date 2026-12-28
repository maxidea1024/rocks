#pragma once

#include <Core/Math/Vector3.h>

// 풀이의 결과를 pose에 담을 수 있는지 보는 함수다.
namespace rocks::ik_detail {

// 이보다 먼 자리나 큰 크기는 받지 않는다(cm). 부모와의 차이나 부모의 크기로 나눈 local도 float에
// 담겨야 한다.
constexpr double MaximumIkCoordinate = 1.0e18;

inline bool IsStorableIkVector(const Vec3d& vector) noexcept {
    return vector.IsFinite() && vector.GetAbs().MaxComponent() <= MaximumIkCoordinate;
}

} // namespace rocks::ik_detail
