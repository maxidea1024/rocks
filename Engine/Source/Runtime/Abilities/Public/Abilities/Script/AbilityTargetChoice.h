#pragma once

#include <Abilities/Script/AbilityTargets.h>
#include <Abilities/TargetAnswer.h>
#include <Base/InitializerList.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// 조준이 한 번 답한 것이다(Docs/Design/Abilities 9.5절).
ROCKS_STRUCT(ScriptType)
struct AbilityTargetChoice {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Transient, ScriptReadOnly) TargetAnswer answer = TargetAnswer::Cancelled;
    // 고른 대상이다. Chosen이 아니면 null이다. 아무도 없는 빈 목록일 수 있다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) WeakObjectRef<AbilityTargets> targets;
};

} // namespace rocks
