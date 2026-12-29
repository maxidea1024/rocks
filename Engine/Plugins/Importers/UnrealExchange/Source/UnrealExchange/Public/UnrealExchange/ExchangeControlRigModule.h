#pragma once

#include <ControlRig/ControlRigModuleBinding.h>
#include <ControlRig/ControlRigModuleConnection.h>
#include <ControlRig/ControlRigModuleValue.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>

namespace rocks {

// 조립 rig의 모듈 하나를 옮긴 것이다(Docs/Design/UnrealExchange 27.12절). ControlRigModuleEntry와
// 같지만 모듈 rig를 id로 가리킨다.
struct ExchangeControlRigModule {
    explicit ExchangeControlRigModule(Allocator& allocator) noexcept
        : values(allocator), bindings(allocator), connections(allocator) {
    }

    Name name;
    // 뿌리면 비어 있다. 아니면 언제나 같은 목록에 있는 모듈이다.
    Name parent;
    AssetId rig;
    Array<ControlRigModuleValue> values;
    Array<ControlRigModuleBinding> bindings;
    Array<ControlRigModuleConnection> connections;
};

} // namespace rocks
