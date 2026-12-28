#pragma once

#include <ControlRig/RigNodePin.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks {

// 문서의 노드가 갖는 rig 핀 하나와 그 핀 타입이다. pin의 type이 Enum이어도 enumType은 없을 수 있다.
// 열거형은 타입 번호로 안다.
struct ControlRigNodePin {
    RigNodePin pin;
    nodegraph::PinTypeId type = nodegraph::UnresolvedPinType;
};

} // namespace rocks
