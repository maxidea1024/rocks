#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <GameplayStateTree/Script/StateTreeScriptReference.h>
#include <Meta/Annotations.h>
#include <Object/PropertyBag.h>

namespace rocks {

// 스크립트 condition과 consideration의 값이다(Docs/Design/StateTree 13.4절). 객체는 평가 사이에
// 남아야 하므로 StateTreeScriptTestRuntimeData에 있다.
ROCKS_STRUCT()
struct StateTreeScriptTestInstanceData {
    ROCKS_GENERATED_BODY()

    explicit StateTreeScriptTestInstanceData(Allocator& allocator) noexcept
        : references(allocator) {
    }

    // 스크립트의 같은 이름 필드에 평가마다 쓸 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") PropertyBag inputs;
    // 스크립트가 ReadReference와 WriteReference로 읽고 쓰는 자리들이다.
    ROCKS_PROPERTY(Edit, Category = "Reference") Array<StateTreeScriptReference> references;
};

} // namespace rocks
