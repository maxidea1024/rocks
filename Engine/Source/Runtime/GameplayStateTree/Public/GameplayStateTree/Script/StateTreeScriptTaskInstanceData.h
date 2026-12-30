#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <GameplayStateTree/Script/StateTreeScriptDispatcher.h>
#include <GameplayStateTree/Script/StateTreeScriptListener.h>
#include <GameplayStateTree/Script/StateTreeScriptReference.h>
#include <Meta/Annotations.h>
#include <Object/PropertyBag.h>

namespace rocks {

class StateTreeScriptInstance;

// 스크립트 task의 값과 객체다(Docs/Design/StateTree 13.4·13.5·13.8절). inputs·outputs·references의
// 뜻은 StateTreeScriptNodeInstanceData와 같다.
ROCKS_STRUCT()
struct StateTreeScriptTaskInstanceData {
    ROCKS_GENERATED_BODY()

    explicit StateTreeScriptTaskInstanceData(Allocator& allocator) noexcept
        : references(allocator), dispatchers(allocator), listeners(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Parameter") PropertyBag inputs;
    ROCKS_PROPERTY(Edit, Category = "Output", BindOutput) PropertyBag outputs;
    ROCKS_PROPERTY(Edit, Category = "Reference") Array<StateTreeScriptReference> references;
    // 스크립트가 BroadcastDelegate(이름)로 알리는 것들이다.
    ROCKS_PROPERTY(Edit, Category = "Event") Array<StateTreeScriptDispatcher> dispatchers;
    // 알림이 오면 ReceiveDelegate(이름)를 부를 것들이다.
    ROCKS_PROPERTY(Edit, Category = "Event") Array<StateTreeScriptListener> listeners;

    // World에 만든 객체다(들어간 뒤에만 있다).
    ROCKS_NATIVE() SharedPtr<StateTreeScriptInstance> object;
};

} // namespace rocks
