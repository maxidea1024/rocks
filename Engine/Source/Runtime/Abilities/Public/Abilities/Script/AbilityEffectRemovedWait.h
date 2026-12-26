#pragma once

#include <Abilities/AbilityEffectRemoval.h>
#include <Abilities/Script/AbilityWait.h>
#include <Abilities/Script/AbilityWaitResults.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// Ability의 WaitEffectRemoved가 주는 기다리기다(Docs/Design/Abilities 9.5절).
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityEffectRemovedWait final : public AbilityWait {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityEffectRemovedWait(Allocator& allocator) noexcept;
    ~AbilityEffectRemovedWait() noexcept;

    // 사라진 까닭이다. 시작할 때 이미 없었거나 아직 있으면 None이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) AbilityEffectRemoval Removal() const noexcept;

private:
    friend struct detail::AbilityWaitAccess;

    ROCKS_NATIVE() detail::AbilityWaitResults<AbilityEffectRemoval> results_;
};

} // namespace rocks
