#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <ControlRig/RigElementKey.h>

namespace rocks {

// 핀이 나르는 rig 요소다. 이름으로 가리키고, 찾은 번호를 함께 기억한다. 노드는
// RigNodeContext::FindElement로 번호를 얻는다. key는 마음대로 바꿔도 된다. 기억한 번호의 요소가
// key와 다르면 다시 찾는다.
struct RigElementRef {
    RigElementKey key;
    // 마지막으로 key를 찾은 번호다. 낡았을 수 있다.
    uint32 lastFound = NumericLimits<uint32>::Max();

    // 같은 요소를 가리키는지다. 기억한 번호는 보지 않는다.
    friend bool operator==(const RigElementRef& left, const RigElementRef& right) noexcept {
        return left.key == right.key;
    }
};

} // namespace rocks
