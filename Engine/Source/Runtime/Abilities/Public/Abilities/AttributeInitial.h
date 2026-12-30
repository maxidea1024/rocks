#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 묶음을 만들 때 수치 하나에 주는 처음 바탕값이다(AttributeSetEntry).
ROCKS_STRUCT()
struct AttributeInitial {
    ROCKS_GENERATED_BODY()

    // 묶음의 필드 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Attribute") Name attribute;
    ROCKS_PROPERTY(Edit, Category = "Attribute") float value = 0.0f;
};

} // namespace rocks
