#pragma once

#include <Core/Math/Matrix4.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>

namespace rocks::hlod_build {

// 기울어진(shear) 행렬을 Transform 둘로 나눈 것이다. child.ToMatrix() * parent.ToMatrix()가 원래
// 행렬이다.
struct HlodShearSplit {
    // 회전만 있다.
    Transform child;
    Transform parent;
};

// matrix를 나눈다. 한 축이 납작한 행렬도 된다. 오류: 비유한 값, affine이 아님, 세 축이 모두 0
// InvalidArgument.
//
// 사용 예:
//   auto split = SplitHlodShear(world);
//   if (split) { /* parent 아래에 child를 붙인다 */ }
Result<HlodShearSplit> SplitHlodShear(const Mat4d& matrix) noexcept;

} // namespace rocks::hlod_build
