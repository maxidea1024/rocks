#pragma once

#include <Base/Types.h>
#include <ControlRig/ControlRigModuleRig.h>
#include <ControlRig/RigArray.h>
#include <ControlRig/RigConnections.h>
#include <ControlRig/RigHierarchy.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/Name.h>

namespace rocks {

// 조립 rig의 모듈 하나를 돌리는 데 필요한 자료다(Docs/Design/ControlRig 18.6절). 만든 뒤 바꾸지
// 않는다. ControlRigData::modules에 도는 차례로 있고, 그 번호가 계층의 모듈 번호다.
struct ControlRigModuleData {
    // 기본값 대신 주는 값이다.
    struct Value {
        explicit Value(Allocator& allocator) noexcept : value(RigValueType::Float, allocator) {
        }

        uint32 variable = 0;
        RigArray value;
    };

    // 다른 변수에서 받는 값이다.
    struct Binding {
        uint32 variable = 0;
        // RigHierarchy::NoModule이면 조립 rig 자신이다.
        uint32 sourceModule = RigHierarchy::NoModule;
        uint32 sourceVariable = 0;
        // ControlRigModuleEntry::bindings의 번호다.
        uint32 item = 0;
    };

    explicit ControlRigModuleData(Allocator& allocator) noexcept
        : elementNames(allocator), variableNames(allocator), connections(allocator),
          values(allocator), bindings(allocator) {
    }

    Name name;
    // 부모 모듈의 번호다. 뿌리면 RigHierarchy::NoModule이다.
    uint32 parent = RigHierarchy::NoModule;
    // ControlRig::modules의 번호다. 편집기가 잘못을 표시할 때 쓴다.
    uint32 entry = 0;
    SharedPtr<const ControlRigModuleRig> rig;
    // rig->elements의 전체 이름이다. 예: arm_l/hand
    Array<Name> elementNames;
    // rig->variables의 전체 이름이다. 예: arm_l/speed
    Array<Name> variableNames;
    // 조립 rig 전체에서 이 모듈의 첫 변수의 번호다.
    uint32 firstVariable = 0;
    // 인스턴스마다 사본을 만들어 쓴다.
    RigConnections connections;
    Array<Value> values;
    Array<Binding> bindings;
};

} // namespace rocks
