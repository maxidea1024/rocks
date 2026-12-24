#pragma once

#include <Abilities/AbilityInputEntry.h>
#include <AssetRuntime/Package.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/StructRefArray.h>

namespace rocks {

// 플레이어의 입력 액션과 능력의 입력 태그를 잇는 표다(Docs/Design/Abilities 6.7절).
// AbilitySystemComponent의 inputMap으로 고르고 BindInput으로 잇는다. 능력은 태그만 알므로 무기를
// 바꿔 다른 능력을 받아도 이 표는 그대로다.
//
// 예: entries = [{action: IA_Fire, inputTag: Input.Ability.Primary},
//                {action: IA_Dash, inputTag: Input.Ability.Dash}]
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_ABILITIES_API AbilityInputMap final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityInputMap(Allocator& allocator) noexcept : entries(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Input") StructRefArray<AbilityInputEntry> entries;
};

} // namespace rocks
