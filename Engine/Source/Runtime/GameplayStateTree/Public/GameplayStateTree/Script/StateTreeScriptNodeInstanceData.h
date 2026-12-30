#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <GameplayStateTree/Script/StateTreeScriptReference.h>
#include <Meta/Annotations.h>
#include <Object/PropertyBag.h>

namespace rocks {

class StateTreeScriptInstance;

// 스크립트 evaluator의 값과 객체다(Docs/Design/StateTree 13.4·13.5절). task는
// StateTreeScriptTaskInstanceData다.
ROCKS_STRUCT()
struct StateTreeScriptNodeInstanceData {
    ROCKS_GENERATED_BODY()

    explicit StateTreeScriptNodeInstanceData(Allocator& allocator) noexcept
        : references(allocator) {
    }

    // 스크립트의 같은 이름 필드에 쓸 값이다. 만들 때 모두 쓰고, 그 뒤에는 binding이 걸린 것만
    // 부르기 전에 다시 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") PropertyBag inputs;
    // 스크립트의 같은 이름 필드에서 부른 뒤마다 읽어 오는 값이다. 다른 노드가 읽는다.
    ROCKS_PROPERTY(Edit, Category = "Output", BindOutput) PropertyBag outputs;
    // 스크립트가 ReadReference와 WriteReference로 읽고 쓰는 자리들이다.
    ROCKS_PROPERTY(Edit, Category = "Reference") Array<StateTreeScriptReference> references;

    // World에 만든 객체다(들어간 뒤에만 있다).
    ROCKS_NATIVE() SharedPtr<StateTreeScriptInstance> object;
};

} // namespace rocks
