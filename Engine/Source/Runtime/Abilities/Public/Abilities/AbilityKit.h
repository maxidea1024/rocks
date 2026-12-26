#pragma once

#include <Abilities/AbilityKitAbility.h>
#include <Abilities/AbilityKitEffect.h>
#include <Abilities/AttributeSetEntry.h>
#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/StructRefArray.h>

namespace rocks {

// 한꺼번에 주고 빼는 수치 묶음, 효과, 능력의 목록이다(Lyra ULyraAbilitySet —
// Docs/Design/Abilities 11.2.1절). 무기나 직업마다 하나씩 만들고
// AbilitySystemComponent::GiveKit으로 준다. 수치 묶음, 효과, 능력의 순서로 준다.
//
// 예(도끼): attributeSets = [AxeSet], effects = [{effect: AxePower}],
//           abilities = [{ability: Swing, inputTag: Input.Ability.Primary}]
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityKit final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityKit(Allocator& allocator) noexcept
        : attributeSets(allocator), effects(allocator), abilities(allocator) {
    }

    // 컴포넌트가 이미 가진 묶음이면 처음 값을 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Kit") Array<AttributeSetEntry> attributeSets;
    ROCKS_PROPERTY(Edit, Category = "Kit") StructRefArray<AbilityKitEffect> effects;
    ROCKS_PROPERTY(Edit, Category = "Kit") StructRefArray<AbilityKitAbility> abilities;
};

} // namespace rocks
