#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <MotionWarping/MotionWarpWindowPhase.h>

namespace rocks {

// 구간 하나의 실행 상태다(Docs/Design/MotionWarping 3.6절). 네트워크 예측은 값으로 복사해 저장하고
// 되감을 때 되돌린다.
struct MotionWarpWindowState {
    MotionWarpWindowPhase phase = MotionWarpWindowPhase::Waiting;
    // phase가 Disabled이고 아직 들어서지 않았다. 들어섰다가 벗어날 때까지 꺼져 있다.
    bool isDisabledAhead = false;
    // 이동을 나누는 방법이다(3.3절). 참이면 애니메이션의 움직임을 따라, 거짓이면 곡선을 따라
    // 나눈다.
    bool followsMotion = false;
    // facing을 구한 적이 있는지다.
    bool hasFacing = false;
    // 맞추기 시작한 자리다(타임라인 초).
    float startedAt = 0.0f;
    // 마지막으로 본 목표의 자리와 방향이다(World).
    Vec3d targetLocation;
    Quatd targetRotation = Quatd::Identity();
    // 마지막으로 구한, 목표를 바라보는 Actor의 World 방향이다.
    Quatd facing = Quatd::Identity();
    // 구간의 끝에서 root에서 본 기준점이다(2.3절의 P). 메시의 scale을 곱하기 전이다.
    Transform3f pointInRoot = Transform3f::Identity();
};

} // namespace rocks
