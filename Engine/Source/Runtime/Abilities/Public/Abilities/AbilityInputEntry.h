#pragma once

#include <InputActions/InputAction.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Tags/Tag.h>

namespace rocks {

// 입력 액션 하나가 누르는 입력 태그다(UE FAbilityInputAction — Docs/Design/Abilities 6.7절).
// AbilityInputMap::entries의 원소로만 둔다.
ROCKS_STRUCT()
struct AbilityInputEntry {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Input") ObjectRef<input::InputAction> action;
    // 이 태그를 inputTag로 받은 능력이 듣는다. 예: Input.Ability.Primary.
    ROCKS_PROPERTY(Edit, Category = "Input") tags::Tag inputTag;
};

} // namespace rocks
