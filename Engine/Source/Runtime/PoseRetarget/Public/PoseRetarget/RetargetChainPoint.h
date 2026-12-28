#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>

namespace rocks {

// 사슬 위의 한 곳이다. link번째 본과 그다음 본 사이를 alpha(0 이상 1 미만)로 나눈 자리다. alpha가
// 0이면 link번째 본이다.
struct ROCKS_POSERETARGET_API RetargetChainPoint {
    // transforms는 사슬의 본마다의 변환이다. 자리와 회전을 섞고(회전은 짧은 쪽) 크기는 1이다.
    Transform3d Sample(Span<const Transform3d> transforms) const noexcept;

    uint32 link = 0;
    double alpha = 0.0;
};

} // namespace rocks
