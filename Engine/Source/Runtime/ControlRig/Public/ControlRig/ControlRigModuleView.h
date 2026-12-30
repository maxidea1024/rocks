#pragma once

#include <ControlRig/ControlRigModuleBinding.h>
#include <ControlRig/ControlRigModuleConnection.h>
#include <ControlRig/ControlRigModuleValue.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>

namespace rocks {

class ControlRig;

// 조립 rig의 모듈 하나를 읽는 데 필요한 것이다(ControlRigModuleEntry). 에셋의 목록과 편집기가 아직
// 에셋에 넣지 않은 목록을 같은 규칙으로 읽게 한다. 가리키는 것이 살아 있는 동안만 쓴다.
struct ControlRigModuleView {
    Name name;
    Name parent;
    // 찾지 못했으면 nullptr이다.
    const ControlRig* rig = nullptr;
    Span<const ControlRigModuleValue> values;
    Span<const ControlRigModuleBinding> bindings;
    Span<const ControlRigModuleConnection> connections;
};

} // namespace rocks
