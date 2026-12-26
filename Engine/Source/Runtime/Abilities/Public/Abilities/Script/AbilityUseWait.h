#pragma once

#include <Abilities/Script/AbilityUse.h>
#include <Abilities/Script/AbilityWait.h>
#include <Abilities/Script/AbilityWaitResults.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// Ability의 WaitAbilityStarted, WaitAbilityCommitted, WaitAbilityEnded가 주는
// 기다리기다(Docs/Design/Abilities 9.5절).
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityUseWait final : public AbilityWait {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityUseWait(Allocator& allocator) noexcept;
    ~AbilityUseWait() noexcept;

    // 마지막 것이다. 없으면 비었다.
    ROCKS_FUNCTION(ScriptCallable, Pure) AbilityUse Use() const noexcept;

    ROCKS_FUNCTION(ScriptCallable) Array<AbilityUse> TakeUses() noexcept;

private:
    friend struct detail::AbilityWaitAccess;

    ROCKS_NATIVE() detail::AbilityWaitResults<AbilityUse> results_;
};

} // namespace rocks
