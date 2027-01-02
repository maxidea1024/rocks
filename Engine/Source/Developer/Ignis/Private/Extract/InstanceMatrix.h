#pragma once

#include <Core/Math/Matrix4.h>
#include <Core/Math/Transform.h>

namespace rocks::bake_extract {

// 인스턴스의 world 행렬이다(지역 변환 × 컴포넌트, 행 벡터). 화면의 ISM과 같이 shear를
// 없앤다(Docs/Design/Ignis 14.8.4절 IG3e1).
Mat4d InstanceMatrix(const Transform& local, const Mat4d& component) noexcept;

} // namespace rocks::bake_extract
