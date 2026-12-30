#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// ControlRigComponent의 함수가 요소의 자리를 주고받는 기준이다(Docs/Design/ControlRig 12.6절).
// rig의 원점은 컴포넌트의 원점과 같다.
ROCKS_ENUM(ScriptType)
enum class ControlRigSpace : uint8 {
    World,
    // Actor의 루트 기준이다.
    Actor,
    Component,
    // 요소의 부모 기준이다. 컨트롤이면 오프셋을 뺀 값이다.
    Parent
};

} // namespace rocks
