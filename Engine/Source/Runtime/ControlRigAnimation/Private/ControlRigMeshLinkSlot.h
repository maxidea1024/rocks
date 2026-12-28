#pragma once

#include <Base/Types.h>
#include <ControlRigAnimation/ControlRigLinkState.h>
#include <Object/ObjectHandle.h>

namespace rocks::detail {

// ControlRigMeshLink 하나를 핸들로 바꾼 것이다.
struct ControlRigMeshLinkSlot {
    ObjectHandle component;
    // 찾은 메시 자료의 번호다(SkinnedMeshShared::generation).
    uint64 meshGeneration = 0;
    // 아래 셋은 ControlRigLinkSlot과 같다.
    ControlRigLinkState found = ControlRigLinkState::NotReady;
    ControlRigLinkState state = ControlRigLinkState::NotReady;
    ControlRigLinkState reported = ControlRigLinkState::Linked;
    // 이 메시의 자세를 준다.
    bool givesPose = false;
    // 이번 프레임에 쓸 수 없는 자리가 있었다.
    bool hasRefused = false;
};

} // namespace rocks::detail
