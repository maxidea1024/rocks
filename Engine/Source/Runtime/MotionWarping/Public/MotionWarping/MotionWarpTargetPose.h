#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <MotionWarping/MotionWarpTargetMode.h>

namespace rocks {

// 이번 진행에서 읽은 목표의 자리다(Docs/Design/MotionWarping 2.2절).
struct MotionWarpTargetPose {
    // 거짓이면 목표가 없다. 구간은 애니메이션 그대로 움직인다.
    bool exists = false;
    // 참이면 매 진행 움직이는 목표다. 자리가 바뀌어도 처음부터 다시 맞추지 않는다.
    bool follows = false;
    MotionWarpTargetMode mode = MotionWarpTargetMode::Warp;
    // World 공간(cm)이다.
    Vec3d location;
    // Actor가 향할 World 방향이다. 메시의 상대 회전을 넣지 않는다.
    Quatd rotation = Quatd::Identity();
};

} // namespace rocks
