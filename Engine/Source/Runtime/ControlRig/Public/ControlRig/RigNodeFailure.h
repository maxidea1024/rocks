#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <ControlRig/RigElementKey.h>
#include <ControlRig/RigNodeError.h>

namespace rocks {

// 노드 하나가 일을 하지 못한 기록이다.
struct RigNodeFailure {
    // 노드에서 난 것이 아니면(값을 옮기다 메모리가 모자랐을 때 등) NoNode다.
    static constexpr uint32 NoNode = NumericLimits<uint32>::Max();

    // RigProgram의 노드 번호다. 이름은 RigProgram::NodeKey로 얻는다.
    uint32 node = NoNode;
    RigNodeError error = RigNodeError::InvalidValue;
    // 노드가 이 오류를 처음 알린 요소다. 요소의 일이 아니면 이름이 비어 있다. 배열로 여럿을 다루는
    // 노드에서 어느 것이 틀렸는지 안다.
    RigElementKey element;
    // node의 프로그램을 가진 모듈이다(RigHierarchy의 모듈). 조립 rig의 모듈에서 난 것이 아니면
    // RigHierarchy::NoModule이다.
    uint32 module = NumericLimits<uint32>::Max();

    friend bool operator==(const RigNodeFailure&, const RigNodeFailure&) noexcept = default;
};

} // namespace rocks
