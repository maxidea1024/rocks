#pragma once

#include <Base/Types.h>
#include <ControlRig/RigHierarchy.h>
#include <Core/Text/Name.h>

namespace rocks {

// 이름을 붙인 이벤트 하나를 어디서 돌지다(Docs/Design/ControlRig 18.7절). 글에서 만드는 것은
// ControlRigData::FindEvent다.
struct ControlRigEventTarget {
    // 비어 있으면 그런 이벤트가 없다.
    Name event;
    // 이 모듈만 돈다. RigHierarchy::NoModule이면 그 이벤트를 가진 것이 모두 돈다.
    uint32 module = RigHierarchy::NoModule;

    bool IsFound() const noexcept {
        return !event.IsNone();
    }
};

} // namespace rocks
