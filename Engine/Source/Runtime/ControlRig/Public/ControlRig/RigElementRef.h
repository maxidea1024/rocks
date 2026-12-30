#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <ControlRig/RigElementKey.h>

namespace rocks {

// 핀이 나르는 rig 요소다. 이름으로 가리키고, 찾은 번호를 함께 기억한다. 노드는
// RigNodeContext::FindElement로 번호를 얻는다. key는 마음대로 바꿔도 된다. 기억한 번호의 요소가
// key와 다르면 다시 찾는다. 계층에서 얻은 요소는 RigHierarchy::Reference로 만든다.
struct RigElementRef {
    // 노드가 도는 모듈이다.
    static constexpr uint32 RunningModule = NumericLimits<uint32>::Max() - 1;

    RigElementKey key;
    // 마지막으로 key를 찾은 번호다. 낡았을 수 있다.
    uint32 lastFound = NumericLimits<uint32>::Max();
    // key를 어느 모듈의 이름으로 읽는지다(Docs/Design/ControlRig 18.3절). 그래프에 적은 것은
    // RunningModule이고, 전체 이름이면 RigHierarchy::NoModule이다. 이것이 없으면 바탕의 hand가
    // hand를 가진 모듈에서 그 모듈의 것이 된다.
    uint32 scope = RunningModule;

    // 키가 같은지다. 기억한 번호와 scope는 보지 않는다. 모듈의 노드는 RigNodeContext::Resolve로 푼
    // 뒤 견준다.
    friend bool operator==(const RigElementRef& left, const RigElementRef& right) noexcept {
        return left.key == right.key;
    }
};

} // namespace rocks
