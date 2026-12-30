#pragma once

#include <Abilities/AbilityInputEntry.h>
#include <AssetRuntime/Package.h>
#include <Core/Memory/Allocator.h>
#include <InputActions/InputAction.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/StructRefArray.h>

namespace rocks {

// 플레이어의 입력 액션과 능력의 입력 태그를 잇는 표다(Docs/Design/Abilities 6.7절).
// AbilitySystemComponent의 inputMap으로 고르고 BindInput으로 잇는다. 능력은 태그만 알므로 무기를
// 바꿔 다른 능력을 받아도 이 표는 그대로다.
//
// 예: entries = [{action: IA_Fire, inputTag: Input.Ability.Primary},
//                {action: IA_Dash, inputTag: Input.Ability.Dash}]
//     confirmAction = IA_Fire, cancelAction = IA_Dash
// 조준하는 동안에는 IA_Fire가 쏘지 않고 대상을 고른다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_ABILITIES_API AbilityInputMap final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityInputMap(Allocator& allocator) noexcept : entries(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Input") StructRefArray<AbilityInputEntry> entries;
    // 누르면 조준을 확인하고 취소한다(AbilitySystemComponent의 Confirm과 CancelTargeting). 비면
    // 쓰지 않는다. 둘은 달라야 한다. entries의 액션과 같아도 된다. 그러면 듣는 조준이 있는 누름은
    // 능력에 가지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Targeting") ObjectRef<input::InputAction> confirmAction;
    ROCKS_PROPERTY(Edit, Category = "Targeting") ObjectRef<input::InputAction> cancelAction;
};

} // namespace rocks
