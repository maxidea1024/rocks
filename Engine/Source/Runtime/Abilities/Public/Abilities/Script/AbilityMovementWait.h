#pragma once

#include <Abilities/MovementModeChange.h>
#include <Abilities/Script/AbilityWait.h>
#include <Abilities/Script/AbilityWaitResults.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// Ability의 WaitMovementMode, WaitMovementModeChange가 주는
// 기다리기다(Docs/Design/Abilities 9.5절).
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityMovementWait final : public AbilityWait {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityMovementWait(Allocator& allocator) noexcept;
    ~AbilityMovementWait() noexcept;

    // 마지막 변화다. 없으면 둘 다 None이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) MovementModeChange Change() const noexcept;

    ROCKS_FUNCTION(ScriptCallable) Array<MovementModeChange> TakeChanges() noexcept;

private:
    friend struct detail::AbilityWaitAccess;

    ROCKS_NATIVE() detail::AbilityWaitResults<MovementModeChange> results_;
};

} // namespace rocks
