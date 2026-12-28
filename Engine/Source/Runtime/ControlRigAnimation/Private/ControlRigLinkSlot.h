#pragma once

#include "ControlRigBlendBase.h"
#include "ControlRigElementValue.h"

#include <Base/Types.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRigAnimation/ControlRigLinkState.h>
#include <Core/Math/Transform.h>
#include <Object/ObjectHandle.h>
#include <WorldIntegration/Components/PrimitiveInstanceId.h>

namespace rocks::detail {

// ControlRigLink 하나를 핸들과 번호로 바꾼 것과, 프레임 사이에 기억하는 것이다.
struct ControlRigLinkSlot {
    ObjectHandle component;
    // 인스턴스를 가리키는 잇기가 처음 찾은 인스턴스다.
    PrimitiveInstanceId instance;
    uint32 element = RigHierarchy::NoElement;
    // 이 줄만 보고 정한 것이다. state는 다른 줄과 겹치는지까지 본다.
    ControlRigLinkState found = ControlRigLinkState::NotReady;
    ControlRigLinkState state = ControlRigLinkState::NotReady;
    // 마지막으로 알린 까닭이다.
    ControlRigLinkState reported = ControlRigLinkState::Linked;

    // 입력이면 요소의 값이고, 출력이면 컴포넌트(인스턴스)의 부모 기준 자리다. 뒤의 것은 local만
    // 쓴다.
    ControlRigBlendBase<ControlRigElementValue> base;
    // 출력할 요소의 rig 기준 자리다. rig를 풀지 않은 프레임에도 쓴다.
    Transform3d value;
    bool hasValue = false;
    // 마지막으로 풀 때 넣은 요소의 자리다(12.5절). 입력에만 있다.
    Transform3d solvedInput;
    bool hasSolvedInput = false;
};

} // namespace rocks::detail
