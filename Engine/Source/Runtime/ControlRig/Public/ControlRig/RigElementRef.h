#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <ControlRig/RigElementKey.h>

namespace rocks {

// 핀이 나르는 rig 요소다. 이름으로 가리키고, 찾은 번호를 함께 기억한다. 노드는
// RigNodeContext::FindElement로 번호를 얻는다. 기억한 것이 맞으면 이름을 다시 찾지 않는다.
struct RigElementRef {
    RigElementKey key;
    // key를 찾은 번호와 그때의 RigHierarchy::TopologyVersion()이다.
    uint32 element = NumericLimits<uint32>::Max();
    uint32 topologyVersion = 0;

    // 같은 요소를 가리키는지다. 기억한 번호는 보지 않는다.
    friend bool operator==(const RigElementRef& left, const RigElementRef& right) noexcept {
        return left.key == right.key;
    }
};

} // namespace rocks
