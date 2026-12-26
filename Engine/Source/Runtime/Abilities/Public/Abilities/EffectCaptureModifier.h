#pragma once

#include <Abilities/AttributeCaptureSide.h>
#include <Abilities/AttributeOp.h>
#include <Abilities/AttributeRef.h>
#include <Abilities/EffectMagnitude.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <Tags/TagRequirements.h>

namespace rocks {

// 실행 계산이 읽는 수치에 이 효과에서만 더하는 변경이다(UE
// FGameplayEffectExecutionScopedModifierInfo — Docs/Design/Abilities 5.6절). 대상에는 붙지 않는다.
// EffectExecutionEntry의 하위 객체다. 예: 이 화살의 피해는 대상의 방어력을 절반으로 본다.
ROCKS_CLASS()
class ROCKS_ABILITIES_API EffectCaptureModifier final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectCaptureModifier(Allocator& allocator) noexcept
        : sourceTags(allocator), targetTags(allocator) {
    }

    // 계산이 읽는 수치와 그 주인이다.
    ROCKS_PROPERTY(Edit, Category = "Modifier") AttributeRef attribute;
    ROCKS_PROPERTY(Edit, Category = "Modifier")
    AttributeCaptureSide side = AttributeCaptureSide::Target;
    ROCKS_PROPERTY(Edit, Category = "Modifier", DisplayName = "Operation")
    AttributeOp op = AttributeOp::Add;
    // EffectModifier의 것과 같다.
    ROCKS_PROPERTY(Edit, Category = "Modifier") uint8 channel = 0;
    // 이 크기는 고치기 전의 수치를 읽는다.
    ROCKS_PROPERTY(Edit, Category = "Modifier") ObjectRef<EffectMagnitude> magnitude;
    ROCKS_PROPERTY(Edit, Category = "Tags") tags::TagRequirements sourceTags;
    ROCKS_PROPERTY(Edit, Category = "Tags") tags::TagRequirements targetTags;
};

} // namespace rocks
