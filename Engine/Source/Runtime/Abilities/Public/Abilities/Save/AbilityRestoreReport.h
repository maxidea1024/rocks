#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// AbilitySystemComponent::RestoreState가 저장한 대로 하지 못한 것의 수다(Docs/Design/Abilities
// 10.3절). 게임을 고친 뒤에 옛 저장을 읽으면 생긴다.
ROCKS_STRUCT(ScriptType)
struct AbilityRestoreReport {
    ROCKS_GENERATED_BODY()

    // 저장한 그대로 복구했는지다.
    bool IsClean() const noexcept {
        return skippedAttributes == 0 && clampedAttributes == 0 && skippedTags == 0 &&
               skippedEffects == 0 && reducedStacks == 0 && skippedAbilities == 0 &&
               skippedKits == 0;
    }

    // 지금 컴포넌트에 없는 수치다. 다시 세지 못했으면 하나를 더한다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) uint32 skippedAttributes = 0;
    // ClampBase가 바탕값을 바꾼 수치다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) uint32 clampedAttributes = 0;
    // 태그 사전에 없는 태그다. 효과와 능력에 든 것도 센다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) uint32 skippedTags = 0;
    // 에셋이 없거나 크기를 셈하지 못한 효과와, 그것과 함께 떨어질 효과다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) uint32 skippedEffects = 0;
    // 쌓인 수를 지금 한도까지 줄이거나, 빠진 효과의 몫만큼 줄인 효과다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) uint32 reducedStacks = 0;
    // 에셋이 없거나 능력 객체를 만들지 못한 능력과, 빠진 AbilityKit이 준 능력이다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) uint32 skippedAbilities = 0;
    // 에셋이 없는 AbilityKit이다. 그것이 준 효과의 몫과 능력도 뺀다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) uint32 skippedKits = 0;
};

} // namespace rocks
