#pragma once

#include <Abilities/Script/AbilityEffectNotice.h>
#include <Abilities/Script/AbilityWait.h>
#include <Abilities/Script/AbilityWaitResults.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// Ability의 WaitEffectReceived, WaitEffectGiven, WaitEffectBlocked, WaitEffectStacks가 주는
// 기다리기다(Docs/Design/Abilities 9.5절).
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityEffectWait final : public AbilityWait {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityEffectWait(Allocator& allocator) noexcept;
    ~AbilityEffectWait() noexcept;

    // 마지막 알림이다. 없으면 비었다.
    ROCKS_FUNCTION(ScriptCallable, Pure) AbilityEffectNotice Notice() const noexcept;

    ROCKS_FUNCTION(ScriptCallable) Array<AbilityEffectNotice> TakeNotices() noexcept;

private:
    friend struct detail::AbilityWaitAccess;

    ROCKS_NATIVE() detail::AbilityWaitResults<AbilityEffectNotice> results_;
};

} // namespace rocks
