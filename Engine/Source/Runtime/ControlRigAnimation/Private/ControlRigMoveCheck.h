#pragma once

#include <Core/Math/Transform.h>

namespace rocks::detail {

// 이보다 많이 움직여야 다시 푼다(Docs/Design/ControlRig 12.5절). 0이면 조금만 달라도 움직인
// 것이고, 음수면 그 성분을 보지 않는다.
struct ControlRigMoveThresholds {
    double distance = 0.0;
    double degrees = 0.0;
    double scale = 0.0;
};

// 수가 아닌 값이 있으면 언제나 움직인 것이다.
ROCKS_CONTROLRIGANIMATION_API bool HasMoved(const Transform3d& from, const Transform3d& to,
                                            const ControlRigMoveThresholds& thresholds) noexcept;

} // namespace rocks::detail
