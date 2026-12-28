#pragma once

#include <ControlRig/RigChildMotion.h>
#include <ControlRig/RigPoseKind.h>

namespace rocks {

// ControlRigComponent::SetElementTransform이 요소를 옮기는 방법이다.
struct ControlRigSetOptions {
    // Initial이면 처음 자세를 바꾼다. 다음 만들기까지 남는다.
    RigPoseKind pose = RigPoseKind::Current;
    RigChildMotion children = RigChildMotion::Follow;
    // 지금 자리와 섞는 정도다. 0에서 1이고 밖의 값은 끊어서 쓴다.
    float weight = 1.0f;
};

} // namespace rocks
