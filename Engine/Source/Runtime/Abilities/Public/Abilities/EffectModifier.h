#pragma once

#include <Abilities/AttributeOp.h>
#include <Abilities/AttributeRef.h>
#include <Abilities/EffectMagnitude.h>
#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <Tags/TagRequirements.h>

namespace rocks {

// 효과 안의 변경 한 줄이다(UE FGameplayModifierInfo — Docs/Design/Abilities 3.1절). AbilityEffect의
// 하위 객체다. 예: 체력에 −25를 더한다.
ROCKS_CLASS()
class ROCKS_ABILITIES_API EffectModifier final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectModifier(Allocator& allocator) noexcept
        : sourceTags(allocator), targetTags(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Modifier") AttributeRef attribute;
    ROCKS_PROPERTY(Edit, Category = "Modifier", DisplayName = "Operation")
    AttributeOp op = AttributeOp::Add;
    // 앞 단계의 결과가 다음 단계의 바탕값이다. 0부터 9까지다.
    ROCKS_PROPERTY(Edit, Category = "Modifier") uint8 channel = 0;
    ROCKS_PROPERTY(Edit, Category = "Modifier") ObjectRef<EffectMagnitude> magnitude;
    // 원본과 대상의 태그가 이 조건에 맞을 때만 듣는다.
    ROCKS_PROPERTY(Edit, Category = "Tags") tags::TagRequirements sourceTags;
    ROCKS_PROPERTY(Edit, Category = "Tags") tags::TagRequirements targetTags;
};

} // namespace rocks
