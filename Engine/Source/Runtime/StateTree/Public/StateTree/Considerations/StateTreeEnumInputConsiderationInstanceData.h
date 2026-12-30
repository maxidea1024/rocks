#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeAnyEnum.h>

namespace rocks {

// StateTreeEnumInputConsideration의 입력이다(binding이 닿는다).
ROCKS_STRUCT()
struct StateTreeEnumInputConsiderationInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) StateTreeAnyEnum input;
};

} // namespace rocks
