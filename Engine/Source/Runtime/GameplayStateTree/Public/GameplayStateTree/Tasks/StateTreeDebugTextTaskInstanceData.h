#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>

namespace rocks {

// StateTreeDebugTextTask의 매개변수다(UE FStateTreeDebugTextTaskInstanceData). 상태에 들어갈 때의
// 값을 나갈 때까지 쓴다. 그 사이에 묶은 값이 바뀌어도 글자는 그대로다.
ROCKS_STRUCT()
struct StateTreeDebugTextTaskInstanceData {
    ROCKS_GENERATED_BODY()

    explicit StateTreeDebugTextTaskInstanceData(Allocator& allocator) noexcept
        : bindableText(allocator) {
    }

    // 글자를 띄울지다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool enabled = true;
    // 글자를 띄울 기준 Actor다. 묶지 않아도 된다. 비었으면 노드의 offset이 월드 자리다.
    ROCKS_PROPERTY(Edit, Category = "Input", BindInput, BindOptional)
    WeakObjectRef<Actor> referenceActor;
    // 노드의 text와 함께 띄울 글이다. 실행 중에 정해지는 값을 묶는다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") String bindableText;
};

} // namespace rocks
