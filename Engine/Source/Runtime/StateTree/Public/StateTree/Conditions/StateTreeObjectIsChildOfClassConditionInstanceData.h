#pragma once

#include <Base/Guid.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// StateTreeObjectIsChildOfClassCondition의 입력이다(binding이 닿는다).
ROCKS_STRUCT()
struct StateTreeObjectIsChildOfClassConditionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) WeakObjectRef<Object> object;
    // 클래스 타입 id다. ClassRef 멤버를 묶을 수 있다. 비면 결과는 거짓이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") Guid classType;
};

} // namespace rocks
