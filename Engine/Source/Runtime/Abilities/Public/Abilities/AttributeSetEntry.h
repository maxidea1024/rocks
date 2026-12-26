#pragma once

#include <Abilities/AttributeInitial.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>

namespace rocks {

class AttributeSet;

// AbilitySystemComponent가 깨어날 때 만드는 수치 묶음 하나다(Docs/Design/Abilities 2.2절).
ROCKS_STRUCT()
struct AttributeSetEntry {
    ROCKS_GENERATED_BODY()

    explicit AttributeSetEntry(Allocator& allocator) noexcept : initial(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Attribute") ClassRef<AttributeSet> set;
    // 클래스에 적힌 처음 값을 바꿀 수치다.
    ROCKS_PROPERTY(Edit, Category = "Attribute") Array<AttributeInitial> initial;
};

} // namespace rocks
