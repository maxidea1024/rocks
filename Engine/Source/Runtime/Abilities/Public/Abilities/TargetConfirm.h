#pragma once

#include <Base/InitializerList.h>
#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 조준한 대상을 언제 고르는지다(UE EGameplayTargetingConfirmation — Docs/Design/Abilities 7.4절).
ROCKS_ENUM(ScriptType)
enum class TargetConfirm : uint8 {
    // 시작하자마자 고른다.
    Instant,
    // 플레이어의 확인(AbilitySystemComponent::Confirm)을 기다린다.
    Ask,
    // 확인을 듣지 않는다. 조준 Actor가 SubmitTargets로 고르거나, 보기만 한다.
    Never,
};

} // namespace rocks
