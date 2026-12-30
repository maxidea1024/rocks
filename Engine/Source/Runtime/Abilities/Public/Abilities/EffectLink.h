#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <Tags/Tag.h>

namespace rocks {

// 이 헤더를 AbilityEffect.h가 싣는다.
class AbilityEffect;

// 효과를 적용하거나 실행할 때 함께 적용하는 효과 하나다(UE FConditionalGameplayEffect —
// Docs/Design/Abilities 5.8절). EffectAdditional과 EffectExecutionEntry의 하위 객체다.
ROCKS_CLASS()
class ROCKS_ABILITIES_API EffectLink final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectLink(Allocator& allocator) noexcept : requiredSourceTags(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Link") ObjectRef<AbilityEffect> effect;
    // 효과를 쓴 Actor가 이 태그를 모두 가졌을 때만 적용한다.
    ROCKS_PROPERTY(Edit, Category = "Link") tags::TagSet requiredSourceTags;
    // 부른 효과가 떨어질 때 함께 뺀다. 두 효과 모두 즉시 효과가 아니어야 한다.
    ROCKS_PROPERTY(Edit, Category = "Link") bool endWithOwner = false;
    // 함께 뺄 때의 수다. 0이면 모두 뺀다.
    ROCKS_PROPERTY(Edit, Category = "Link") uint32 stacksToRemove = 0;
};

} // namespace rocks
