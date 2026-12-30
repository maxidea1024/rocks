#pragma once

#include <Abilities/EffectCaptureModifier.h>
#include <Abilities/EffectExecution.h>
#include <Abilities/EffectLink.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRefArray.h>

namespace rocks {

// 효과가 실행할 때마다 하는 계산 하나다(UE FGameplayEffectExecutionDefinition —
// Docs/Design/Abilities 5.6절). AbilityEffect::executions의 하위 객체다.
ROCKS_CLASS()
class ROCKS_ABILITIES_API EffectExecutionEntry final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectExecutionEntry(Allocator& allocator) noexcept
        : captureModifiers(allocator), links(allocator) {
    }

    // 비면 실행할 때마다 links를 건다.
    ROCKS_PROPERTY(Edit, Category = "Execution") ObjectRef<EffectExecution> execution;
    // 계산이 읽는 수치를 이 효과에서만 고친다.
    ROCKS_PROPERTY(Edit, Category = "Execution")
    ObjectRefArray<EffectCaptureModifier> captureModifiers;
    // 계산이 EffectExecutionOutput::ApplyLinks를 부르면 이어서 거는 효과다. 레벨과 문맥만 넘긴다.
    ROCKS_PROPERTY(Edit, Category = "Execution") ObjectRefArray<EffectLink> links;
};

} // namespace rocks
