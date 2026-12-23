#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Meta/Annotations.h>
#include <Object/PropertyBag.h>

namespace rocks {

class StateTreeScriptInstance;

// 스크립트 evaluator의 값과 객체다(Docs/Design/StateTree 13.4·13.5절). task는
// StateTreeScriptTaskInstanceData다.
ROCKS_STRUCT()
struct StateTreeScriptNodeInstanceData {
    ROCKS_GENERATED_BODY()

    // 스크립트의 같은 이름 필드에 쓸 값이다. 만들 때 모두 쓰고, 그 뒤에는 binding이 걸린 것만
    // 부르기 전에 다시 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") PropertyBag inputs;
    // 스크립트의 같은 이름 필드에서 부른 뒤마다 읽어 오는 값이다. 다른 노드가 읽는다.
    ROCKS_PROPERTY(Edit, Category = "Output", BindOutput) PropertyBag outputs;

    // World에 만든 객체다(들어간 뒤에만 있다).
    ROCKS_NATIVE() SharedPtr<StateTreeScriptInstance> object;
};

} // namespace rocks
