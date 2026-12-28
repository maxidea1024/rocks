#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <ControlRig/RigNodeError.h>

namespace rocks {

// 노드 하나가 일을 하지 못한 기록이다.
struct RigNodeFailure {
    // 노드에서 난 것이 아니면(값을 옮기다 메모리가 모자랐을 때 등) NoNode다.
    static constexpr uint32 NoNode = NumericLimits<uint32>::Max();

    // RigProgram의 노드 번호다. 이름은 RigProgram::NodeKey로 얻는다.
    uint32 node = NoNode;
    RigNodeError error = RigNodeError::InvalidValue;

    friend constexpr bool operator==(const RigNodeFailure&,
                                     const RigNodeFailure&) noexcept = default;
};

} // namespace rocks
