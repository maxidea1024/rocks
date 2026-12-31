#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <MotionWarping/MotionWarpWindowPhase.h>
#include <Object/ObjectHandle.h>

namespace rocks::detail {

// 마지막 진행이 지난 구간 하나에서 그릴 것이다. 자리는 모두 World의 것이다.
struct MotionWarpDrawnTarget {
    Name name;
    MotionWarpWindowPhase phase = MotionWarpWindowPhase::NoTarget;
    // 목표의 규칙이 멈췄다.
    bool isPausedByRule = false;
    ObjectHandle mesh;
    Vec3d location;
    Quatd rotation = Quatd::Identity();
    // 메시가 가야 할 자리다. 이동을 맞추지 않는 구간이면 비어 있다.
    Optional<Vec3d> goal;
    // 남은 거리에서 뺄 높이의 방향이다. 높이도 맞추면 0이다.
    Vec3d ignoredHeight = Vec3d::Zero();
};

} // namespace rocks::detail
